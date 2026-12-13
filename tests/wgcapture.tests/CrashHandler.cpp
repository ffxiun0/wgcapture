// テストホストがクラッシュしたときに原因を追えるよう、未処理例外 / abort / terminate 時の
// スタックトレースを %TEMP%\wgcapture_tests_crash.txt に書き出す。

#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <CppUnitTest.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>

#pragma comment(lib, "dbghelp.lib")

namespace
{
    void WriteFrames(FILE* f, void* const* frames, USHORT count)
    {
        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(process, nullptr, TRUE);
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512];
        for (USHORT i = 0; i < count; ++i)
        {
            auto addr = reinterpret_cast<DWORD64>(frames[i]);
            auto sym = reinterpret_cast<SYMBOL_INFO*>(buf);
            ZeroMemory(buf, sizeof(buf));
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 511;
            char module[MAX_PATH] = "?";
            HMODULE hm = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(frames[i]), &hm))
                GetModuleFileNameA(hm, module, MAX_PATH);
            DWORD64 disp = 0;
            IMAGEHLP_LINE64 line{sizeof(line)};
            DWORD lineDisp = 0;
            const char* name = SymFromAddr(process, addr, &disp, sym) ? sym->Name : "?";
            if (SymGetLineFromAddr64(process, addr, &lineDisp, &line))
                std::fprintf(f, "  #%02u %s!%s+0x%llx  %s:%lu\n", i, std::strrchr(module, '\\') ? std::strrchr(module, '\\') + 1 : module,
                             name, static_cast<unsigned long long>(disp), line.FileName, line.LineNumber);
            else
                std::fprintf(f, "  #%02u %s!%s+0x%llx\n", i, std::strrchr(module, '\\') ? std::strrchr(module, '\\') + 1 : module,
                             name, static_cast<unsigned long long>(disp));
        }
    }

    FILE* OpenLog()
    {
        char path[MAX_PATH];
        GetTempPathA(MAX_PATH, path);
        strcat_s(path, "wgcapture_tests_crash.txt");
        FILE* f = nullptr;
        fopen_s(&f, path, "a");
        return f;
    }

    void Dump(const char* reason, DWORD code)
    {
        FILE* f = OpenLog();
        if (!f)
            return;
        std::fprintf(f, "==== %s code=0x%08lX thread=%lu\n", reason, code, GetCurrentThreadId());
        void* frames[62];
        USHORT n = CaptureStackBackTrace(0, 62, frames, nullptr);
        WriteFrames(f, frames, n);
        std::fclose(f);
    }

    LONG WINAPI OnUnhandled(EXCEPTION_POINTERS* ep)
    {
        FILE* f = OpenLog();
        if (f)
        {
            std::fprintf(f, "==== unhandled exception code=0x%08lX addr=%p thread=%lu\n", ep->ExceptionRecord->ExceptionCode,
                         ep->ExceptionRecord->ExceptionAddress, GetCurrentThreadId());
            void* fault[1] = {ep->ExceptionRecord->ExceptionAddress};
            std::fprintf(f, " fault:\n");
            WriteFrames(f, fault, 1);
            std::fclose(f);
        }
        Dump("unhandled (handler stack)", ep->ExceptionRecord->ExceptionCode);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void OnAbort(int)
    {
        Dump("abort", 0);
    }

    void OnTerminate()
    {
        Dump("terminate", 0);
        std::abort();
    }
}

namespace
{
    // 他スレッドのスタックを StackWalk64 で書き出す
    void DumpThread(FILE* f, DWORD tid)
    {
        HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
        if (!th)
            return;
        if (SuspendThread(th) == static_cast<DWORD>(-1))
        {
            CloseHandle(th);
            return;
        }
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_FULL;
        void* frames[64];
        USHORT n = 0;
        if (GetThreadContext(th, &ctx))
        {
            STACKFRAME64 sf{};
#ifdef _WIN64
            DWORD machine = IMAGE_FILE_MACHINE_AMD64;
            sf.AddrPC.Offset = ctx.Rip;
            sf.AddrStack.Offset = ctx.Rsp;
            sf.AddrFrame.Offset = ctx.Rbp;
#else
            DWORD machine = IMAGE_FILE_MACHINE_I386;
            sf.AddrPC.Offset = ctx.Eip;
            sf.AddrStack.Offset = ctx.Esp;
            sf.AddrFrame.Offset = ctx.Ebp;
#endif
            sf.AddrPC.Mode = sf.AddrStack.Mode = sf.AddrFrame.Mode = AddrModeFlat;
            while (n < 64 && StackWalk64(machine, GetCurrentProcess(), th, &sf, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) &&
                   sf.AddrPC.Offset != 0)
                frames[n++] = reinterpret_cast<void*>(static_cast<uintptr_t>(sf.AddrPC.Offset));
        }
        ResumeThread(th);
        CloseHandle(th);
        std::fprintf(f, "-- thread %lu\n", tid);
        WriteFrames(f, frames, n);
    }

    HANDLE g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE g_watchdog = nullptr;

    DWORD WINAPI Watchdog(void*)
    {
        if (WaitForSingleObject(g_stop, 25000) == WAIT_OBJECT_0)
            return 0;
        FILE* f = OpenLog();
        if (!f)
            return 0;
        std::fprintf(f, "==== watchdog: tests still running after 25s\n");
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te{sizeof(te)};
        for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        {
            if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != GetCurrentThreadId())
                DumpThread(f, te.th32ThreadID);
        }
        CloseHandle(snap);
        std::fclose(f);
        return 0;
    }
}

TEST_MODULE_INITIALIZE(InstallCrashHandler)
{
    g_watchdog = CreateThread(nullptr, 0, Watchdog, nullptr, 0, nullptr);
    SetUnhandledExceptionFilter(OnUnhandled);
    std::signal(SIGABRT, OnAbort);
    std::set_terminate(OnTerminate);
}

TEST_MODULE_CLEANUP(StopWatchdog)
{
    SetEvent(g_stop);
    if (g_watchdog)
    {
        WaitForSingleObject(g_watchdog, INFINITE);
        CloseHandle(g_watchdog);
        g_watchdog = nullptr;
    }
}
