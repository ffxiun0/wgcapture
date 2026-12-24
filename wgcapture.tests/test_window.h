#pragma once

// テスト用のキャプチャ対象ウィンドウ。専用スレッドでメッセージループを回し、クライアント領域を単色で塗る。

#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

#include <atomic>
#include <thread>

namespace wgcapture_tests
{
    class TestWindow
    {
    public:
        static constexpr UINT WM_SET_COLOR = WM_APP + 1;

        // dpiContext: ウィンドウを作るスレッドの DPI コンテキスト。PMv2 なら clientWidth/Height は物理ピクセル、
        // DPI 非対応 (UNAWARE) なら論理ピクセル (OS が拡大して表示する)
        // exStyle: 拡張ウィンドウスタイル (WS_EX_LAYOUTRTL など)
        TestWindow(int clientWidth, int clientHeight, COLORREF color, DPI_AWARENESS_CONTEXT dpiContext = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2,
                   DWORD exStyle = 0)
            : color_(color)
        {
            HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            thread_ = std::thread([=, this] { Run(clientWidth, clientHeight, dpiContext, exStyle, ready); });
            WaitForSingleObject(ready, INFINITE);
            CloseHandle(ready);
            // 表示直後のウィンドウは DWM がまだ合成しておらず、その時点で始めたキャプチャの最初のフレームが
            // 空 (全画素 0) になることがある。合成が一巡するまで待ってから使う
            DwmFlush();
            DwmFlush();
        }

        ~TestWindow() { Destroy(); }

        TestWindow(const TestWindow&) = delete;
        TestWindow& operator=(const TestWindow&) = delete;

        HWND Handle() const { return hwnd_; }

        // 塗り色を変えて再描画する (描画完了まで待つ)
        void SetColor(COLORREF color) { SendMessageW(hwnd_, WM_SET_COLOR, color, 0); }

        // ウィンドウを破棄してスレッドを終了する
        void Destroy()
        {
            if (thread_.joinable())
            {
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                thread_.join();
            }
        }

        // クライアント領域の大きさ (物理ピクセル)
        SIZE PhysicalClientSize() const
        {
            auto old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            if (old)
                SetThreadDpiAwarenessContext(old);
            return {rc.right - rc.left, rc.bottom - rc.top};
        }

        // 最大化・元に戻す (完了まで待つ)
        void Maximize() { SendMessageW(hwnd_, WM_SYSCOMMAND, SC_MAXIMIZE, 0); DwmFlush(); DwmFlush(); }
        void Restore() { SendMessageW(hwnd_, WM_SYSCOMMAND, SC_RESTORE, 0); DwmFlush(); DwmFlush(); }

        // クライアント領域の大きさを変える (物理ピクセル指定)
        void ResizeClient(int width, int height)
        {
            auto old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            RECT wr{}, cr{};
            GetWindowRect(hwnd_, &wr);
            GetClientRect(hwnd_, &cr);
            int dx = (wr.right - wr.left) - cr.right;
            int dy = (wr.bottom - wr.top) - cr.bottom;
            SetWindowPos(hwnd_, nullptr, 0, 0, width + dx, height + dy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            UpdateWindow(hwnd_); // 描画もここで終わらせ、以後は静止した状態にする
            if (old)
                SetThreadDpiAwarenessContext(old);
        }

    private:
        void Run(int clientWidth, int clientHeight, DPI_AWARENESS_CONTEXT dpiContext, DWORD exStyle, HANDLE ready)
        {
            SetThreadDpiAwarenessContext(dpiContext);
            // 他のウィンドウが閉じたときに OS がこのウィンドウをアクティブにすると、枠が描き直されて新しいフレームが届く。
            // 「静止したウィンドウにはフレームが届かない」ことを確認するテストが失敗しないよう、アクティブにされないようにする
            exStyle |= WS_EX_NOACTIVATE;

            WNDCLASSEXW wc{sizeof(wc)};
            wc.lpfnWndProc = WndProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = L"wgcapture_tests_target";
            RegisterClassExW(&wc);

            const DWORD style = WS_OVERLAPPEDWINDOW;
            RECT rc{0, 0, clientWidth, clientHeight};
            AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, GetDpiFromDpiAwarenessContext(dpiContext) ? GetDpiFromDpiAwarenessContext(dpiContext) : GetDpiForSystem());
            hwnd_ = CreateWindowExW(exStyle, wc.lpszClassName, L"wgcapture test target", style, 100, 100,
                                    rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, this);
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            UpdateWindow(hwnd_);
            SetEvent(ready);

            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
        {
            if (m == WM_NCCREATE)
                SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
            auto self = reinterpret_cast<TestWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
            switch (m)
            {
            case WM_SET_COLOR:
                self->color_ = static_cast<COLORREF>(w);
                RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                return 0;
            case WM_GETMINMAXINFO: // 仮想画面より大きくできるようにする (既定では仮想画面の大きさまで)
                reinterpret_cast<MINMAXINFO*>(l)->ptMaxTrackSize = {30000, 30000};
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(h, &ps);
                RECT rc;
                GetClientRect(h, &rc);
                HBRUSH b = CreateSolidBrush(self ? self->color_.load() : RGB(0, 0, 0));
                FillRect(dc, &rc, b);
                DeleteObject(b);
                EndPaint(h, &ps);
                return 0;
            }
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(h, m, w, l);
        }

        std::thread thread_;
        std::atomic<HWND> hwnd_{nullptr};
        std::atomic<COLORREF> color_;
    };
}
