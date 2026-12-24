#include <windows.h>
#include <objbase.h>
#include <CppUnitTest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "wgcapture.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace wgcapture_tests
{
    TEST_CLASS(ApiTests)
    {
    public:
        TEST_METHOD(GetVersion_ReturnsHeaderVersion)
        {
            Assert::AreEqual(static_cast<unsigned long>(WGC_API_VERSION),
                             static_cast<unsigned long>(WGC_GetVersion()));
        }

        TEST_METHOD(IsSupported_ReturnsTrueOnThisMachine)
        {
            Assert::IsTrue(WGC_IsSupported() != FALSE);
        }

        // STA スレッドが他スレッドからの SendMessage を処理している間に、プロセスで最初に呼んでも正しい結果になる。
        // (そのスレッドで WinRT を呼ぶと COM の外部呼び出しが RPC_E_CANTCALLOUT_ININPUTSYNCCALL で失敗する)
        // 結果は DLL 内に保存されるので、他のテストの影響を受けないよう、別名にコピーした DLL を読み込んで「最初の呼び出し」にする
        TEST_METHOD(IsSupported_FirstCallInsideSentMessageOnSta_ReturnsTrue)
        {
            wchar_t source[MAX_PATH], tempDir[MAX_PATH];
            Assert::IsTrue(GetModuleFileNameW(GetModuleHandleW(L"wgcapture.dll"), source, MAX_PATH) != 0);
            Assert::IsTrue(GetTempPathW(MAX_PATH, tempDir) != 0);
            const std::wstring copy = std::wstring(tempDir) + L"wgcapture_tests_" + std::to_wstring(GetCurrentProcessId()) + L".dll";
            Assert::IsTrue(CopyFileW(source, copy.c_str(), FALSE) != FALSE);
            HMODULE dll = LoadLibraryW(copy.c_str());
            using Fn = decltype(&WGC_IsSupported);
            Fn isSupported = dll ? reinterpret_cast<Fn>(GetProcAddress(dll, "WGC_IsSupported")) : nullptr;

            LRESULT result = -1;
            if (isSupported)
            {
                HWND receiver = nullptr;
                HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                std::thread sta([&] {
                    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                    WNDCLASSW wc{};
                    wc.lpszClassName = L"wgcapture_tests_supported_receiver";
                    wc.hInstance = GetModuleHandleW(nullptr);
                    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
                        return m == WM_APP ? reinterpret_cast<Fn>(l)() : DefWindowProcW(h, m, w, l);
                    };
                    RegisterClassW(&wc);
                    receiver = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
                    SetEvent(ready);
                    MSG msg;
                    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
                        DispatchMessageW(&msg);
                    DestroyWindow(receiver);
                    CoUninitialize();
                });
                WaitForSingleObject(ready, INFINITE);
                CloseHandle(ready);
                result = SendMessageW(receiver, WM_APP, 0, reinterpret_cast<LPARAM>(isSupported));
                PostMessageW(receiver, WM_QUIT, 0, 0);
                sta.join();
            }
            if (dll)
                FreeLibrary(dll);
            DeleteFileW(copy.c_str());
            Assert::IsNotNull(reinterpret_cast<void*>(isSupported));
            Assert::AreEqual(1l, static_cast<long>(result));
        }

        TEST_METHOD(WarmUp_SucceedsAndIsFastWhenRepeated)
        {
            Assert::AreEqual(static_cast<unsigned long>(WGC_STATUS_OK), static_cast<unsigned long>(WGC_WarmUp()));
            const ULONGLONG start = GetTickCount64();
            for (int i = 0; i < 10; ++i)
                Assert::AreEqual(static_cast<unsigned long>(WGC_STATUS_OK), static_cast<unsigned long>(WGC_WarmUp()));
            Assert::IsTrue(GetTickCount64() - start < 200, L"2 回目以降はすぐ戻る");
        }

        TEST_METHOD(WarmUp_ConcurrentCallsSucceed)
        {
            std::atomic<int> failures{0};
            std::vector<std::thread> threads;
            for (int i = 0; i < 8; ++i)
                threads.emplace_back([&] {
                    if (WGC_WarmUp() != WGC_STATUS_OK)
                        ++failures;
                });
            for (auto& t : threads)
                t.join();
            Assert::AreEqual(0, failures.load());
        }
    };
}
