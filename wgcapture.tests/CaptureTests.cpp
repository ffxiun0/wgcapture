#include <windows.h>
#include <objbase.h>
#include <tlhelp32.h>
#include <CppUnitTest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>

#include "wgcapture.h"
#include "test_window.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace wgcapture_tests
{
    namespace
    {
        constexpr COLORREF kRed = RGB(220, 30, 40);
        constexpr COLORREF kGreen = RGB(20, 200, 60);
        constexpr COLORREF kBlue = RGB(30, 60, 210);

        // ---- RAII ----
        struct Window
        {
            WGC_Session* p;
            explicit Window(WGC_Session* w) : p(w) {}
            ~Window() { WGC_Session_Release(p); }
            Window(const Window&) = delete;
            Window& operator=(const Window&) = delete;
        };

        struct Image
        {
            WGC_Image* p;
            explicit Image(WGC_Image* i) : p(i) {}
            ~Image() { WGC_Image_Release(p); }
            Image(Image&& o) noexcept : p(o.p) { o.p = nullptr; }
            Image& operator=(Image&& o) noexcept
            {
                if (this != &o)
                {
                    WGC_Image_Release(p);
                    p = o.p;
                    o.p = nullptr;
                }
                return *this;
            }
            Image(const Image&) = delete;
            Image& operator=(const Image&) = delete;
        };

        WGC_CaptureOptions Options(DWORD region, DWORD flags = 0, DWORD timeoutMs = 0)
        {
            WGC_CaptureOptions o{};
            o.size = sizeof(o);
            o.region = region;
            o.format = WGC_FORMAT_BGRA8;
            o.flags = flags;
            o.timeoutMs = timeoutMs;
            return o;
        }

        // 画像全体を CopyTo で詰めたバッファ (行間隔 = 幅 x bpp) へ読み出す。失敗したら空
        std::vector<uint8_t> CopyPixels(WGC_Image* img, UINT bpp)
        {
            const DWORD stride = WGC_Image_GetWidth(img) * bpp;
            std::vector<uint8_t> buf(static_cast<size_t>(stride) * WGC_Image_GetHeight(img));
            if (buf.empty() || WGC_Image_CopyTo(img, buf.data(), stride, static_cast<DWORD>(buf.size())) != WGC_STATUS_OK)
                buf.clear();
            return buf;
        }

        // BGRA の 1 ピクセルを読む
        std::array<uint8_t, 4> Bgra(WGC_Image* img, UINT x, UINT y)
        {
            std::vector<uint8_t> buf = CopyPixels(img, 4);
            Assert::IsFalse(buf.empty());
            const uint8_t* p = buf.data() + (static_cast<size_t>(y) * WGC_Image_GetWidth(img) + x) * 4;
            return {p[0], p[1], p[2], p[3]};
        }

        // BGRA の 1 ピクセルが color (COLORREF) と一致するか (多少の誤差を許容)
        bool PixelIs(WGC_Image* img, UINT x, UINT y, COLORREF color)
        {
            const auto p = Bgra(img, x, y);
            auto closeTo = [](int a, int b) { return a - b <= 2 && b - a <= 2; };
            return closeTo(p[0], GetBValue(color)) && closeTo(p[1], GetGValue(color)) && closeTo(p[2], GetRValue(color));
        }

        std::wstring Describe(WGC_Image* img, UINT x, UINT y)
        {
            const auto p = Bgra(img, x, y);
            return L"(" + std::to_wstring(x) + L"," + std::to_wstring(y) + L") BGRA=" + std::to_wstring(p[0]) + L"," +
                   std::to_wstring(p[1]) + L"," + std::to_wstring(p[2]) + L"," + std::to_wstring(p[3]);
        }

        // 中心と、四隅から inset 内側の点が color であることを確認する (Win11 の角丸を避けるため inset を取る)
        void AssertFilled(WGC_Image* img, COLORREF color, UINT inset)
        {
            const UINT w = WGC_Image_GetWidth(img);
            const UINT h = WGC_Image_GetHeight(img);
            const UINT pts[][2] = {{w / 2, h / 2}, {inset, inset}, {w - 1 - inset, inset}, {inset, h - 1 - inset}, {w - 1 - inset, h - 1 - inset}};
            for (auto& pt : pts)
                Assert::IsTrue(PixelIs(img, pt[0], pt[1], color), Describe(img, pt[0], pt[1]).c_str());
        }

        // 中心ピクセルが color になるまでキャプチャを繰り返す
        Image CaptureUntilCenter(WGC_Session* w, DWORD region, COLORREF color, int timeoutMs = 2000)
        {
            auto opt = Options(region);
            auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            for (;;)
            {
                Image img(WGC_Session_Capture(w, &opt));
                if (WGC_Image_GetStatus(img.p) == WGC_STATUS_OK &&
                    PixelIs(img.p, WGC_Image_GetWidth(img.p) / 2, WGC_Image_GetHeight(img.p) / 2, color))
                    return img;
                if (std::chrono::steady_clock::now() > end)
                    return img;
                Sleep(10);
            }
        }

        // 仮想画面 (全モニターを囲む矩形) の幅 (物理ピクセル)
        int VirtualScreenWidth()
        {
            auto old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            if (old)
                SetThreadDpiAwarenessContext(old);
            return width;
        }

        void AssertStatus(DWORD expected, DWORD actual)
        {
            Assert::AreEqual(static_cast<unsigned long>(expected), static_cast<unsigned long>(actual));
        }
    }

    TEST_CLASS(ArgumentTests)
    {
    public:
        TEST_METHOD(NullHandles_AreHandledSafely)
        {
            WGC_Session_Release(nullptr);
            WGC_Image_Release(nullptr);
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Session_GetStatus(nullptr));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(nullptr));
            Assert::AreEqual(E_INVALIDARG, WGC_Session_GetHResult(nullptr));
            Assert::AreEqual(0ul, static_cast<unsigned long>(WGC_Image_GetWidth(nullptr)));
            uint8_t buf[4];
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(nullptr, buf, 4, 4));

            Image img(WGC_Session_Capture(nullptr, nullptr));
            Assert::IsNotNull(img.p);
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(img.p));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(img.p, buf, 4, 4));
        }

        TEST_METHOD(Create_InvalidHwnd_ReturnsInvalidWindow)
        {
            Window w(WGC_Session_CreateForWindow(reinterpret_cast<HWND>(static_cast<intptr_t>(0x7FFFFFF0)), nullptr));
            Assert::IsNotNull(w.p);
            AssertStatus(WGC_STATUS_INVALID_WINDOW, WGC_Session_GetStatus(w.p));

            Image img(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_INVALID_WINDOW, WGC_Image_GetStatus(img.p));
        }

        TEST_METHOD(Create_NullHwnd_ReturnsInvalidWindow)
        {
            Window w(WGC_Session_CreateForWindow(nullptr, nullptr));
            AssertStatus(WGC_STATUS_INVALID_WINDOW, WGC_Session_GetStatus(w.p));
        }

        // STA スレッドが他スレッドからの SendMessage (入力同期呼び出し) を処理中に Create しても成功すること。
        // 呼び出し元スレッドで WinRT を呼ぶと RPC_E_CANTCALLOUT_ININPUTSYNCCALL で失敗する
        TEST_METHOD(Create_InsideSentMessageOnSta_Succeeds)
        {
            TestWindow target(320, 240, kRed);

            struct Ctx
            {
                HWND target;
                DWORD createStatus = 0xFFFFFFFF;
                DWORD captureStatus = 0xFFFFFFFF;
                HWND receiver = nullptr;
            } ctx{target.Handle()};

            HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            std::thread sta([&] {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                WNDCLASSW wc{};
                wc.lpszClassName = L"wgcapture_tests_receiver";
                wc.hInstance = GetModuleHandleW(nullptr);
                wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
                    if (m == WM_APP)
                    {
                        auto c = reinterpret_cast<Ctx*>(l);
                        Window win(WGC_Session_CreateForWindow(c->target, nullptr));
                        c->createStatus = WGC_Session_GetStatus(win.p);
                        Image img(WGC_Session_Capture(win.p, nullptr));
                        c->captureStatus = WGC_Image_GetStatus(img.p);
                        return 0;
                    }
                    return DefWindowProcW(h, m, w, l);
                };
                RegisterClassW(&wc);
                ctx.receiver = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
                SetEvent(ready);
                MSG msg;
                while (GetMessageW(&msg, nullptr, 0, 0) > 0)
                    DispatchMessageW(&msg);
                DestroyWindow(ctx.receiver);
                CoUninitialize();
            });
            WaitForSingleObject(ready, INFINITE);
            CloseHandle(ready);

            SendMessageW(ctx.receiver, WM_APP, 0, reinterpret_cast<LPARAM>(&ctx));
            PostMessageW(ctx.receiver, WM_QUIT, 0, 0);
            sta.join();

            AssertStatus(WGC_STATUS_OK, ctx.createStatus);
            AssertStatus(WGC_STATUS_OK, ctx.captureStatus);
        }

        TEST_METHOD(Create_BadOptions_ReturnsInvalidArgument)
        {
            TestWindow tw(320, 240, kRed);
            WGC_SessionOptions tooSmall{};
            tooSmall.size = 4;
            Window w1(WGC_Session_CreateForWindow(tw.Handle(), &tooSmall));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Session_GetStatus(w1.p));

            WGC_SessionOptions unknownFlag{sizeof(WGC_SessionOptions), 0x80000000u};
            Window w2(WGC_Session_CreateForWindow(tw.Handle(), &unknownFlag));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Session_GetStatus(w2.p));
        }

        TEST_METHOD(Capture_BadOptions_ReturnsInvalidArgument)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));

            auto badRegion = Options(99);
            Image i1(WGC_Session_Capture(w.p, &badRegion));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(i1.p));

            auto badFormat = Options(WGC_REGION_WINDOW);
            badFormat.format = 99;
            Image i2(WGC_Session_Capture(w.p, &badFormat));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(i2.p));

            auto badSize = Options(WGC_REGION_WINDOW);
            badSize.size = 8;
            Image i3(WGC_Session_Capture(w.p, &badSize));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(i3.p));
        }
    };

    TEST_CLASS(CaptureTests)
    {
    public:
        TEST_METHOD(ClientRegion_HasClientSizeAndColor)
        {
            TestWindow tw(400, 300, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));

            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            SIZE cs = tw.PhysicalClientSize();
            Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
            Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
            AssertStatus(WGC_FORMAT_BGRA8, WGC_Image_GetFormat(img.p));
            AssertFilled(img.p, kRed, 12);
        }

        TEST_METHOD(WindowRegion_IsLargerThanClient)
        {
            TestWindow tw(400, 300, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image img = CaptureUntilCenter(w.p, WGC_REGION_WINDOW, kGreen);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            SIZE cs = tw.PhysicalClientSize();
            Assert::IsTrue(WGC_Image_GetWidth(img.p) >= static_cast<DWORD>(cs.cx));
            Assert::IsTrue(WGC_Image_GetHeight(img.p) > static_cast<DWORD>(cs.cy)); // タイトルバーの分
        }

        TEST_METHOD(DefaultOptions_CaptureWindowRegion)
        {
            TestWindow tw(400, 300, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image byDefault(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(byDefault.p));
            auto opt = Options(WGC_REGION_WINDOW);
            Image explicitWindow(WGC_Session_Capture(w.p, &opt));
            Assert::AreEqual(WGC_Image_GetWidth(explicitWindow.p), WGC_Image_GetWidth(byDefault.p));
            Assert::AreEqual(WGC_Image_GetHeight(explicitWindow.p), WGC_Image_GetHeight(byDefault.p));
        }

        TEST_METHOD(ColorChange_IsReflected)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image first = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            AssertFilled(first.p, kRed, 12);

            tw.SetColor(kBlue);
            Image second = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(second.p));
            AssertFilled(second.p, kBlue, 12);
            // 先に取得した画像の内容は変わらない
            AssertFilled(first.p, kRed, 12);
        }

        TEST_METHOD(WaitNewFrame_TimesOutOnStaticWindow)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            Sleep(200); // 再描画が落ち着くのを待つ

            auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, 150);
            Image img(WGC_Session_Capture(w.p, &opt));
            AssertStatus(WGC_STATUS_TIMEOUT, WGC_Image_GetStatus(img.p));

            // 静止していても既定 (待たない) なら取得できる
            Image latest(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(latest.p));
        }

        TEST_METHOD(WaitNewFrame_ReturnsFrameAfterRepaint)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);

            std::thread painter([&] {
                Sleep(50);
                tw.SetColor(kGreen);
            });
            auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, 2000);
            Image img(WGC_Session_Capture(w.p, &opt));
            painter.join();
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
        }

        TEST_METHOD(CopyTo_CopiesWithStrideAndChecksSize)
        {
            TestWindow tw(301, 200, kGreen); // 幅を奇数にして行パディングを確認
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            const DWORD width = WGC_Image_GetWidth(img.p);
            const DWORD height = WGC_Image_GetHeight(img.p);
            const DWORD rowBytes = width * 4;

            // 詰めたバッファ
            std::vector<uint8_t> packed(static_cast<size_t>(rowBytes) * height);
            AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, packed.data(), rowBytes, static_cast<DWORD>(packed.size())));
            // パディングありのバッファ (最終行のパディングは不要)
            const DWORD paddedStride = rowBytes + 64;
            std::vector<uint8_t> padded(static_cast<size_t>(paddedStride) * (height - 1) + rowBytes);
            AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, padded.data(), paddedStride, static_cast<DWORD>(padded.size())));

            // 各行の内容は同じで、パディング部分には書き込まない
            std::vector<uint8_t> padded2(padded.size(), 0xCD);
            AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, padded2.data(), paddedStride, static_cast<DWORD>(padded2.size())));
            for (DWORD y = 0; y < height; ++y)
            {
                const uint8_t* row = padded2.data() + static_cast<size_t>(y) * paddedStride;
                Assert::AreEqual(0, std::memcmp(packed.data() + static_cast<size_t>(y) * rowBytes, row, rowBytes));
                Assert::AreEqual(0, std::memcmp(padded.data() + static_cast<size_t>(y) * paddedStride, row, rowBytes));
                if (y + 1 < height)
                    for (DWORD i = rowBytes; i < paddedStride; ++i)
                        Assert::AreEqual(static_cast<int>(0xCD), static_cast<int>(row[i]));
            }

            AssertStatus(WGC_STATUS_BUFFER_TOO_SMALL, WGC_Image_CopyTo(img.p, packed.data(), rowBytes, static_cast<DWORD>(packed.size() - 1)));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(img.p, packed.data(), rowBytes - 1, static_cast<DWORD>(packed.size())));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(img.p, nullptr, rowBytes, static_cast<DWORD>(packed.size())));
        }

        // 行間隔が DLL 内のデータの行間隔と同じになる場合も、行末の余白には書き込まない (大きな画像の一部へコピーする使い方で隣の画素を壊さない)。
        // DLL 内の行間隔は GPU ドライバーによるので、ありそうな境界 (16〜1024 バイト) をすべて試す
        TEST_METHOD(CopyTo_DoesNotWritePadding_ForAlignedStrides)
        {
            TestWindow tw(301, 200, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            const DWORD height = WGC_Image_GetHeight(img.p);
            const DWORD rowBytes = WGC_Image_GetWidth(img.p) * 4;
            const std::vector<uint8_t> packed = CopyPixels(img.p, 4);
            Assert::IsFalse(packed.empty());

            for (DWORD align = 16; align <= 1024; align *= 2)
            {
                const DWORD stride = (rowBytes + align - 1) / align * align;
                std::vector<uint8_t> buf(static_cast<size_t>(stride) * height, 0xCD);
                AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, buf.data(), stride, static_cast<DWORD>(buf.size())));
                size_t written = 0;
                for (DWORD y = 0; y < height; ++y)
                {
                    const uint8_t* row = buf.data() + static_cast<size_t>(y) * stride;
                    Assert::AreEqual(0, std::memcmp(packed.data() + static_cast<size_t>(y) * rowBytes, row, rowBytes));
                    written += std::count_if(row + rowBytes, row + stride, [](uint8_t v) { return v != 0xCD; });
                }
                Assert::AreEqual(size_t{0}, written, (L"stride " + std::to_wstring(stride)).c_str());
            }
        }

        TEST_METHOD(CopyTo_FailedImage_ReturnsImageStatus)
        {
            Image img(WGC_Session_Capture(nullptr, nullptr));
            uint8_t buf[16];
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(img.p, buf, 16, 16));
        }

        TEST_METHOD(Image_OutlivesWindow)
        {
            TestWindow tw(320, 240, kBlue);
            Image img(nullptr);
            {
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            }
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            AssertFilled(img.p, kBlue, 12);
        }

        TEST_METHOD(ManyImagesAtOnce)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            std::vector<Image> images;
            for (int i = 0; i < 5; ++i)
                images.emplace_back(WGC_Session_Capture(w.p, nullptr));
            for (auto& img : images)
            {
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                Assert::IsTrue(PixelIs(img.p, WGC_Image_GetWidth(img.p) / 2, WGC_Image_GetHeight(img.p) / 2, kRed));
            }
        }

        TEST_METHOD(Resize_IsReflected)
        {
            TestWindow tw(320, 240, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);

            // 拡大 → 縮小。どちらもウィンドウは静止したまま (再描画は OS によるもののみ)
            for (SIZE target : {SIZE{500, 350}, SIZE{260, 180}})
            {
                tw.ResizeClient(target.cx, target.cy);
                SIZE cs = tw.PhysicalClientSize();
                auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                DWORD width = 0, height = 0;
                bool filled = false;
                while (std::chrono::steady_clock::now() < end)
                {
                    auto opt = Options(WGC_REGION_CLIENT);
                    Image img(WGC_Session_Capture(w.p, &opt));
                    width = WGC_Image_GetWidth(img.p);
                    height = WGC_Image_GetHeight(img.p);
                    filled = width == static_cast<DWORD>(cs.cx) && height == static_cast<DWORD>(cs.cy) &&
                             PixelIs(img.p, width - 20, height - 20, kGreen);
                    if (filled)
                        break;
                    Sleep(10);
                }
                Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(width));
                Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(height));
                Assert::IsTrue(filled, L"右下の色が一致しない");
            }
        }

        // 開始後に仮想画面より大きく広げても、静止したままで全体が取れる (右側が切り詰められた画像を OK で返さない)
        TEST_METHOD(ResizeBeyondVirtualScreen_IsComplete)
        {
            const int width = VirtualScreenWidth() + 600;
            if (width > 16000)
            {
                Logger::WriteMessage(L"skipped: 仮想画面が広く、テクスチャの上限 (16384px) に収まらない");
                return;
            }
            // 広げた後のフレームが 1 つだけのときに切り詰められた画像が残る。合成のタイミングによるので、何度か試す
            for (int round = 0; round < 4; ++round)
            {
                TestWindow tw(400, 300, kGreen);
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);

                tw.ResizeClient(width, 300);
                Assert::AreEqual(static_cast<long>(width), tw.PhysicalClientSize().cx);
                Sleep(200); // 新しいフレームが届かなくなるまで待つ
                auto opt = Options(WGC_REGION_CLIENT);
                for (int i = 0; i < 2; ++i)
                {
                    Image img(WGC_Session_Capture(w.p, &opt));
                    AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                    Assert::AreEqual(static_cast<unsigned long>(width), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                    Assert::AreEqual(300ul, static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
                    Assert::IsTrue(PixelIs(img.p, 200, 150, kGreen), Describe(img.p, 200, 150).c_str()); // 画面外は OS が描画しないので、画面内の点だけを見る
                }

                // 元の大きさに戻しても同じセッションで取れる
                tw.ResizeClient(400, 300);
                Sleep(200);
                Image img(WGC_Session_Capture(w.p, &opt));
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                Assert::AreEqual(400ul, static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            }
        }

        // 新しいフレームを待っている間に仮想画面より大きくなった場合も、その Capture が全体を返す
        TEST_METHOD(ResizeBeyondVirtualScreen_WhileWaitingNewFrame)
        {
            const int width = VirtualScreenWidth() + 600;
            if (width > 16000)
            {
                Logger::WriteMessage(L"skipped: 仮想画面が広く、テクスチャの上限 (16384px) に収まらない");
                return;
            }
            TestWindow tw(400, 300, kBlue);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            Sleep(200);

            DWORD status = WGC_STATUS_ERROR, captured = 0;
            std::thread waiter([&] {
                auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, 3000);
                Image img(WGC_Session_Capture(w.p, &opt));
                status = WGC_Image_GetStatus(img.p);
                captured = WGC_Image_GetWidth(img.p);
            });
            Sleep(100);
            tw.ResizeClient(width, 300);
            waiter.join();
            AssertStatus(WGC_STATUS_OK, status);
            Assert::AreEqual(static_cast<unsigned long>(width), static_cast<unsigned long>(captured));
        }

        TEST_METHOD(Minimized_ReturnsMinimized)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            ShowWindow(tw.Handle(), SW_MINIMIZE);
            Image img(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_MINIMIZED, WGC_Image_GetStatus(img.p));
            ShowWindow(tw.Handle(), SW_RESTORE);
        }

        TEST_METHOD(ClosedWindow_ReturnsWindowClosed)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            tw.Destroy();

            Image img(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_WINDOW_CLOSED, WGC_Image_GetStatus(img.p));
            AssertStatus(WGC_STATUS_WINDOW_CLOSED, WGC_Session_GetStatus(w.p));
        }

        TEST_METHOD(Performance_LatestFrameRead)
        {
            TestWindow tw(1280, 720, kBlue);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);

            LARGE_INTEGER freq;
            QueryPerformanceFrequency(&freq);
            std::vector<double> ms;
            auto opt = Options(WGC_REGION_CLIENT);
            std::vector<uint8_t> dst;
            for (int i = 0; i < 30; ++i)
            {
                LARGE_INTEGER t0, t1;
                QueryPerformanceCounter(&t0);
                Image img(WGC_Session_Capture(w.p, &opt));
                const DWORD rowBytes = WGC_Image_GetWidth(img.p) * 4;
                dst.resize(static_cast<size_t>(rowBytes) * WGC_Image_GetHeight(img.p));
                const DWORD copied = WGC_Image_CopyTo(img.p, dst.data(), rowBytes, static_cast<DWORD>(dst.size()));
                QueryPerformanceCounter(&t1);
                // 失敗した (何もコピーしていない) 時間を計測値に含めない
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                AssertStatus(WGC_STATUS_OK, copied);
                Assert::AreEqual(static_cast<unsigned long>(tw.PhysicalClientSize().cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                ms.push_back((t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart);
                Sleep(5);
            }
            std::sort(ms.begin(), ms.end());
            wchar_t msg[128];
            swprintf_s(msg, L"Capture+CopyTo 1280x720: median %.3f ms, max %.3f ms", ms[ms.size() / 2], ms.back());
            Logger::WriteMessage(msg);
            // 目標は 16ms。テスト環境の揺らぎを考慮して中央値で判定する
            Assert::IsTrue(ms[ms.size() / 2] < 16.0, msg);
        }

        // 先読み (前回と同じ範囲をあらかじめステージングへコピーしておく) が古い内容・違う範囲を返さない
        TEST_METHOD(Prestage_ReturnsCurrentContentAndRegion)
        {
            TestWindow tw(400, 300, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            const SIZE cs = tw.PhysicalClientSize();
            const COLORREF colors[] = {kRed, kGreen, kBlue};

            for (int i = 0; i < 9; ++i)
            {
                const COLORREF color = colors[i % 3];
                tw.SetColor(color);
                // 色を変えた直後の Capture は、新しいフレームが届くまで前の色のことがある (OS の合成待ち)。届いたら新しい色になること
                Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, color);
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                AssertFilled(img.p, color, 12);
                img = Image(nullptr);

                // 先読み済みの状態で繰り返し取っても同じ内容
                auto opt = Options(WGC_REGION_CLIENT);
                for (int k = 0; k < 3; ++k)
                {
                    Image again(WGC_Session_Capture(w.p, &opt));
                    AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(again.p));
                    AssertFilled(again.p, color, 12);
                }

                // 範囲を切り替えると、その範囲の大きさで返る (先読みした範囲を使い回さない)
                auto wholeOpt = Options(WGC_REGION_WINDOW);
                Image whole(WGC_Session_Capture(w.p, &wholeOpt));
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(whole.p));
                Assert::IsTrue(WGC_Image_GetWidth(whole.p) > static_cast<DWORD>(cs.cx));
                Assert::IsTrue(PixelIs(whole.p, WGC_Image_GetWidth(whole.p) / 2, WGC_Image_GetHeight(whole.p) / 2, color));
                Image client(WGC_Session_Capture(w.p, &opt));
                Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(client.p)));
                Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(client.p)));
                AssertFilled(client.p, color, 12);
            }
        }

        // 画像を保持したまま次の Capture・色の変更をしても、保持中の画像の内容は変わらない
        TEST_METHOD(Prestage_HeldImageIsNotOverwritten)
        {
            TestWindow tw(400, 300, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image first = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            AssertFilled(first.p, kRed, 12);

            tw.SetColor(kGreen);
            Image second = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);
            tw.SetColor(kBlue);
            Image third = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);

            AssertFilled(first.p, kRed, 12);
            AssertFilled(second.p, kGreen, 12);
            AssertFilled(third.p, kBlue, 12);
        }
    };

    namespace
    {
        struct Rgb
        {
            float r, g, b, a;
        };

        float HalfToFloat(uint16_t h)
        {
            const int exp = (h >> 10) & 0x1F;
            const int mant = h & 0x3FF;
            float v = exp == 0 ? std::ldexp(static_cast<float>(mant), -24) : std::ldexp(static_cast<float>(mant | 0x400), exp - 25);
            return (h & 0x8000) ? -v : v;
        }

        // 画像の形式に従って 1 ピクセルを読む (8bit 形式は 0〜255、RGBA16F はそのままの値)
        Rgb ReadPixel(const uint8_t* data, UINT stride, DWORD format, UINT x, UINT y)
        {
            const uint8_t* row = data + static_cast<size_t>(y) * stride;
            switch (format)
            {
            case WGC_FORMAT_BGRA8:
            {
                auto p = row + x * 4;
                return {static_cast<float>(p[2]), static_cast<float>(p[1]), static_cast<float>(p[0]), static_cast<float>(p[3])};
            }
            case WGC_FORMAT_RGBA8:
            {
                auto p = row + x * 4;
                return {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2]), static_cast<float>(p[3])};
            }
            case WGC_FORMAT_BGR24:
            {
                auto p = row + x * 3;
                return {static_cast<float>(p[2]), static_cast<float>(p[1]), static_cast<float>(p[0]), 255.0f};
            }
            case WGC_FORMAT_RGBA16F:
            {
                uint16_t h[4];
                std::memcpy(h, row + x * 8, 8);
                return {HalfToFloat(h[0]), HalfToFloat(h[1]), HalfToFloat(h[2]), HalfToFloat(h[3])};
            }
            default:
                Assert::Fail(L"unknown format");
            }
        }

        Rgb CenterPixel(WGC_Image* img)
        {
            const DWORD format = WGC_Image_GetFormat(img);
            const UINT bpp = format == WGC_FORMAT_BGR24 ? 3 : format == WGC_FORMAT_RGBA16F ? 8 : 4;
            std::vector<uint8_t> buf = CopyPixels(img, bpp);
            Assert::IsFalse(buf.empty());
            return ReadPixel(buf.data(), WGC_Image_GetWidth(img) * bpp, format, WGC_Image_GetWidth(img) / 2, WGC_Image_GetHeight(img) / 2);
        }

        bool RgbNear(const Rgb& p, COLORREF color, float tolerance)
        {
            return std::abs(p.r - GetRValue(color)) <= tolerance && std::abs(p.g - GetGValue(color)) <= tolerance &&
                   std::abs(p.b - GetBValue(color)) <= tolerance;
        }

        std::wstring ToText(const Rgb& p)
        {
            return L"RGBA=" + std::to_wstring(p.r) + L"," + std::to_wstring(p.g) + L"," + std::to_wstring(p.b) + L"," + std::to_wstring(p.a);
        }

        WGC_SessionOptions WindowFlags(DWORD flags)
        {
            return {sizeof(WGC_SessionOptions), flags};
        }

        // 最初のフレームが届き、中心が塗りつぶし色 (8bit の BGRA8 で判定) になるまで待つ
        void WaitForColor(WGC_Session* w, COLORREF color, float tolerance)
        {
            auto opt = Options(WGC_REGION_CLIENT);
            auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
            for (;;)
            {
                Image img(WGC_Session_Capture(w, &opt));
                if (WGC_Image_GetStatus(img.p) == WGC_STATUS_OK && RgbNear(CenterPixel(img.p), color, tolerance))
                    return;
                Assert::IsTrue(std::chrono::steady_clock::now() < end, L"color did not appear");
                Sleep(10);
            }
        }

        Image CaptureFormat(WGC_Session* w, DWORD format)
        {
            auto opt = Options(WGC_REGION_CLIENT);
            opt.format = format;
            Image img(WGC_Session_Capture(w, &opt));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            AssertStatus(format, WGC_Image_GetFormat(img.p));
            return img;
        }

        // 変換を伴う CopyTo の結果が、行間隔によらず・何度呼んでも同じことを確認する
        void AssertCopyIsStable(WGC_Session* w, DWORD format, UINT bpp)
        {
            Image img = CaptureFormat(w, format);
            const UINT width = WGC_Image_GetWidth(img.p);
            const UINT height = WGC_Image_GetHeight(img.p);
            const UINT rowBytes = width * bpp;
            std::vector<uint8_t> packed = CopyPixels(img.p, bpp);
            Assert::IsFalse(packed.empty());

            const UINT dstStride = rowBytes + 12; // わざと行間隔を変える
            for (int i = 0; i < 2; ++i)
            {
                std::vector<uint8_t> copied(static_cast<size_t>(dstStride) * height);
                AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, copied.data(), dstStride, static_cast<DWORD>(copied.size())));
                for (UINT y = 0; y < height; ++y)
                    Assert::IsTrue(std::memcmp(copied.data() + static_cast<size_t>(y) * dstStride, packed.data() + static_cast<size_t>(y) * rowBytes, rowBytes) == 0);
            }
        }
    }

    TEST_CLASS(FormatTests)
    {
    public:
        TEST_METHOD(Rgba16fWithoutHdr_ReturnsInvalidArgument)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            auto opt = Options(WGC_REGION_CLIENT);
            opt.format = WGC_FORMAT_RGBA16F;
            Image img(WGC_Session_Capture(w.p, &opt));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_GetStatus(img.p));
        }

        TEST_METHOD(DefaultFormat_IsBgra8)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            WaitForColor(w.p, kRed, 2);
            auto opt = Options(WGC_REGION_CLIENT);
            opt.format = WGC_FORMAT_DEFAULT;
            Image img(WGC_Session_Capture(w.p, &opt));
            AssertStatus(WGC_FORMAT_BGRA8, WGC_Image_GetFormat(img.p));
        }

        TEST_METHOD(Rgba8_HasRgbaOrder)
        {
            TestWindow tw(321, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            WaitForColor(w.p, kRed, 2);
            Image img = CaptureFormat(w.p, WGC_FORMAT_RGBA8);
            Rgb p = CenterPixel(img.p);
            Assert::IsTrue(RgbNear(p, kRed, 2) && p.a == 255.0f, ToText(p).c_str());
            AssertCopyIsStable(w.p, WGC_FORMAT_RGBA8, 4);
        }

        TEST_METHOD(Bgr24_HasBgrOrder)
        {
            TestWindow tw(323, 240, kBlue); // 幅を奇数にして、4 バイト境界でない行間隔を確認する
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            WaitForColor(w.p, kBlue, 2);
            Image img = CaptureFormat(w.p, WGC_FORMAT_BGR24);
            const UINT width = WGC_Image_GetWidth(img.p);
            const UINT height = WGC_Image_GetHeight(img.p);
            Rgb p = CenterPixel(img.p);
            Assert::IsTrue(RgbNear(p, kBlue, 2), ToText(p).c_str());

            // 詰めた行間隔 (幅 x 3) でもコピーでき、サイズ不足は検出される
            std::vector<uint8_t> tight(static_cast<size_t>(width) * 3 * height);
            AssertStatus(WGC_STATUS_BUFFER_TOO_SMALL, WGC_Image_CopyTo(img.p, tight.data(), width * 3, static_cast<DWORD>(tight.size() - 1)));
            AssertStatus(WGC_STATUS_INVALID_ARGUMENT, WGC_Image_CopyTo(img.p, tight.data(), width * 3 - 1, static_cast<DWORD>(tight.size())));
            AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, tight.data(), width * 3, static_cast<DWORD>(tight.size())));
            Rgb q = ReadPixel(tight.data(), width * 3, WGC_FORMAT_BGR24, width / 2, height / 2);
            Assert::IsTrue(RgbNear(q, kBlue, 2), ToText(q).c_str());

            AssertCopyIsStable(w.p, WGC_FORMAT_BGR24, 3);
        }

        TEST_METHOD(Hdr_8bitFormats_MatchColor)
        {
            TestWindow tw(320, 240, kGreen);
            auto flags = WindowFlags(WGC_SESSION_HDR);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), &flags));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            WaitForColor(w.p, kGreen, 4);
            for (DWORD format : {WGC_FORMAT_BGRA8, WGC_FORMAT_RGBA8, WGC_FORMAT_BGR24})
            {
                Image img = CaptureFormat(w.p, format);
                Rgb p = CenterPixel(img.p);
                Assert::IsTrue(RgbNear(p, kGreen, 4) && p.a == 255.0f, ToText(p).c_str());
            }
            AssertCopyIsStable(w.p, WGC_FORMAT_BGR24, 3);
        }

        // 枠や角丸の縁などの半透明の画素でも、HDR から変換した 8bit の色が乗算済みアルファの範囲 (色 <= アルファ) に収まり、
        // アルファで割って戻した色が SDR で受け取った画像とほぼ同じになる。アルファの値そのものは、OS が SDR と HDR で変えるので比べない。
        // 角で枠とクライアント領域の色が混ざる一部の画素は、OS の混ぜ方が違うので色も一致しない。半透明の画素がない環境では何も確認できない
        TEST_METHOD(Hdr_8bitTranslucentPixels_ArePremultiplied)
        {
            TestWindow tw(320, 240, RGB(255, 255, 255));
            std::vector<uint8_t> px[2];
            for (int hdr = 0; hdr < 2; ++hdr)
            {
                auto flags = WindowFlags(hdr ? WGC_SESSION_HDR : 0);
                Window w(WGC_Session_CreateForWindow(tw.Handle(), &flags));
                Image img = CaptureUntilCenter(w.p, WGC_REGION_WINDOW, RGB(255, 255, 255));
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                px[hdr] = CopyPixels(img.p, 4);
            }
            Assert::IsFalse(px[0].empty());
            Assert::AreEqual(px[0].size(), px[1].size());
            int translucent = 0, over = 0, compared = 0, different = 0;
            for (size_t i = 0; i < px[1].size(); i += 4)
            {
                const uint8_t* p = &px[1][i];
                if (p[3] == 255)
                    continue;
                ++translucent;
                over += std::max({p[0], p[1], p[2]}) > p[3];
                const uint8_t* sdr = &px[0][i];
                if (p[3] < 64 || sdr[3] < 64)
                    continue; // アルファが小さいと、割って戻した色の誤差が大きい
                int worst = 0;
                for (int c = 0; c < 3; ++c)
                    worst = std::max(worst, std::abs(p[c] * 255 / p[3] - sdr[c] * 255 / sdr[3]));
                ++compared;
                different += worst > 8;
            }
            const std::wstring msg = L"translucent " + std::to_wstring(translucent) + L", color > alpha " + std::to_wstring(over) +
                                     L", different from SDR " + std::to_wstring(different) + L" / " + std::to_wstring(compared);
            Logger::WriteMessage(msg.c_str());
            Assert::AreEqual(0, over, msg.c_str());
            Assert::IsTrue(different * 10 <= compared, msg.c_str());
        }

        TEST_METHOD(Hdr_Rgba16f_IsLinear)
        {
            TestWindow tw(320, 240, kRed);
            auto flags = WindowFlags(WGC_SESSION_HDR);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), &flags));
            WaitForColor(w.p, kRed, 4);
            Image img = CaptureFormat(w.p, WGC_FORMAT_RGBA16F);
            Rgb p = CenterPixel(img.p);
            // sRGB (220,30,40) のリニア値は約 (0.72, 0.012, 0.021)。SDR 白レベル分の倍率がかかる
            Assert::IsTrue(p.r > 0.3f && p.r < 20.0f && p.r > p.g * 20 && p.r > p.b * 20, ToText(p).c_str());
            Assert::IsTrue(std::abs(p.a - 1.0f) < 0.01f, ToText(p).c_str());
            AssertCopyIsStable(w.p, WGC_FORMAT_RGBA16F, 8);
        }

        TEST_METHOD(Hdr_WithBorderAndCursorFlags_Succeeds)
        {
            TestWindow tw(320, 240, kBlue);
            auto flags = WindowFlags(WGC_SESSION_HDR | WGC_SESSION_CAPTURE_CURSOR);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), &flags));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            WaitForColor(w.p, kBlue, 4);
        }
    };

    namespace
    {
        // スレッドの DPI コンテキストを一時的に切り替える
        struct ThreadDpiScope
        {
            DPI_AWARENESS_CONTEXT old;
            explicit ThreadDpiScope(DPI_AWARENESS_CONTEXT ctx) : old(SetThreadDpiAwarenessContext(ctx)) {}
            ~ThreadDpiScope()
            {
                if (old)
                    SetThreadDpiAwarenessContext(old);
            }
        };

        double ElapsedMs(std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
    }

    TEST_CLASS(EdgeCaseTests)
    {
    public:
        // 画像の端の行・列まで color であることを確認する (中心を通る縦横の線上)
        static void AssertEdgesFilled(WGC_Image* img, COLORREF color)
        {
            const UINT w = WGC_Image_GetWidth(img);
            const UINT h = WGC_Image_GetHeight(img);
            const UINT pts[][2] = {{w / 2, 0}, {w / 2, h - 1}, {0, h / 2}, {w - 1, h / 2}};
            for (auto& pt : pts)
                Assert::IsTrue(PixelIs(img, pt[0], pt[1], color), Describe(img, pt[0], pt[1]).c_str());
        }

        // 最大化・復元した後のクライアント領域が、端まで正しく切り出されること
        static void AssertClientExact(TestWindow& tw, WGC_Session* w, COLORREF color)
        {
            Image img = CaptureUntilCenter(w, WGC_REGION_CLIENT, color);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            SIZE cs = tw.PhysicalClientSize();
            Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
            Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
            AssertEdgesFilled(img.p, color);
        }

        // キャプチャ開始後に最大化・復元しても、クライアント領域がずれない
        // (OS はセッション開始時の見えない枠の幅でフレームを切り出し続けるため、作り直さないと枠の幅だけずれる)
        TEST_METHOD(MaximizeAfterStart_ClientRegionIsNotShifted)
        {
            TestWindow tw(400, 300, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            AssertClientExact(tw, w.p, kRed);

            tw.Maximize();
            AssertClientExact(tw, w.p, kRed);
            tw.SetColor(kGreen); // 作り直した後も新しいフレームが届く
            AssertClientExact(tw, w.p, kGreen);

            tw.Restore();
            AssertClientExact(tw, w.p, kGreen);
        }

        TEST_METHOD(RestoreAfterMaximizedStart_ClientRegionIsNotShifted)
        {
            TestWindow tw(400, 300, kBlue);
            tw.Maximize();
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            AssertClientExact(tw, w.p, kBlue);

            tw.Restore();
            AssertClientExact(tw, w.p, kBlue);
            tw.Maximize();
            AssertClientExact(tw, w.p, kBlue);
        }

        // WGC_CAPTURE_WAIT_NEW_FRAME で待っているスレッドがある状態で change を行い、待っていた Capture の画像を返す
        template <class Change>
        static Image CaptureWhileChanging(WGC_Session* w, DWORD region, Change change)
        {
            Sleep(200); // 前の描画が落ち着くのを待つ
            WGC_Image* result = nullptr;
            std::chrono::steady_clock::time_point returned;
            std::thread waiter([&] {
                auto opt = Options(region, WGC_CAPTURE_WAIT_NEW_FRAME, 3000);
                result = WGC_Session_Capture(w, &opt);
                returned = std::chrono::steady_clock::now();
            });
            Sleep(100);
            const auto start = std::chrono::steady_clock::now();
            change();
            const auto end = std::chrono::steady_clock::now();
            waiter.join();
            auto us = [&](auto t) { return std::to_wstring(std::chrono::duration_cast<std::chrono::microseconds>(t - start).count()); };
            Logger::WriteMessage((L"waited capture: width " + std::to_wstring(WGC_Image_GetWidth(result)) + L" returned " + us(returned) + L" us, change end " + us(end) + L" us").c_str());
            return Image(result);
        }

        // 新しいフレームを待っている間に大きさが変わったら、変わった後のクライアント領域で切り出す
        TEST_METHOD(ResizeWhileWaitingNewFrame_UsesNewClientArea)
        {
            TestWindow tw(400, 300, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertClientExact(tw, w.p, kGreen);
            for (SIZE size : {SIZE{640, 420}, SIZE{300, 200}})
            {
                Image img = CaptureWhileChanging(w.p, WGC_REGION_CLIENT, [&] { tw.ResizeClient(size.cx, size.cy); });
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                Assert::AreEqual(static_cast<unsigned long>(size.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                Assert::AreEqual(static_cast<unsigned long>(size.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
            }
        }

        // 大きさを変えた直後は、変える前に作られたフレームが遅れて届くことがある。それを使わず、変わった後のフレームを返す
        TEST_METHOD(ResizeThenWaitNewFrame_IgnoresStaleFrame)
        {
            TestWindow tw(400, 300, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertClientExact(tw, w.p, kGreen);

            std::atomic<bool> stop{false}; // 描画し続けて、常にフレームが届く途中の状態にする
            std::thread painter([&] {
                for (int i = 0; !stop; ++i)
                {
                    tw.SetColor(i % 2 ? kGreen : kRed);
                    Sleep(8);
                }
            });
            int stale = 0;
            for (int i = 0; i < 14; ++i)
            {
                const SIZE size = i % 2 ? SIZE{400, 300} : SIZE{640, 420};
                Sleep(60 + i); // リフレッシュの周期に対する位置を変える
                tw.ResizeClient(size.cx, size.cy);
                auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, 3000);
                Image img(WGC_Session_Capture(w.p, &opt));
                if (WGC_Image_GetStatus(img.p) != WGC_STATUS_OK || WGC_Image_GetWidth(img.p) != static_cast<DWORD>(size.cx) ||
                    WGC_Image_GetHeight(img.p) != static_cast<DWORD>(size.cy))
                    ++stale;
            }
            stop = true;
            painter.join();
            Assert::AreEqual(0, stale);
        }

        // 待っている間に最大化・復元されたら、ずれたフレームを返さずにセッションを作り直す。
        // 大きさが変わった直後のフレームは、アプリが描画する前の空 (アルファ 0) の内容のことがあるので、描画済みのときだけ端まで確認する
        TEST_METHOD(MaximizeWhileWaitingNewFrame_IsNotShifted)
        {
            TestWindow tw(400, 300, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertClientExact(tw, w.p, kRed);
            for (bool maximize : {true, false, true, false})
            {
                Image img = CaptureWhileChanging(w.p, WGC_REGION_CLIENT, [&] { maximize ? tw.Maximize() : tw.Restore(); });
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                const SIZE cs = tw.PhysicalClientSize();
                Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
                if (Bgra(img.p, cs.cx / 2, cs.cy / 2)[3] == 0)
                    Logger::WriteMessage(L"resized while waiting: not painted yet");
                else
                    AssertEdgesFilled(img.p, kRed);
            }
        }

        // 待っている間に最小化されたら MINIMIZED を返す (フレームが届かなければ TIMEOUT)
        TEST_METHOD(MinimizeWhileWaitingNewFrame_DoesNotSucceed)
        {
            TestWindow tw(400, 300, kBlue);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertClientExact(tw, w.p, kBlue);
            Image img = CaptureWhileChanging(w.p, WGC_REGION_CLIENT, [&] { ShowWindow(tw.Handle(), SW_MINIMIZE); });
            const DWORD status = WGC_Image_GetStatus(img.p);
            Logger::WriteMessage((L"minimized while waiting: status " + std::to_wstring(status)).c_str());
            Assert::IsTrue(status == WGC_STATUS_MINIMIZED || status == WGC_STATUS_TIMEOUT);
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            tw.Restore();
            Sleep(300); // 復元のアニメーション中は、下端が欠けた一時的なフレームが届くことがある
            AssertClientExact(tw, w.p, kBlue);
        }

        // ウィンドウ全体も、最大化後に下端まで内容が入る (ずれていると下端が欠けて空になる)
        TEST_METHOD(MaximizeAfterStart_WindowRegionReachesBottom)
        {
            TestWindow tw(400, 300, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_WINDOW, kGreen);
            tw.Maximize();
            Image img = CaptureUntilCenter(w.p, WGC_REGION_WINDOW, kGreen);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            const UINT width = WGC_Image_GetWidth(img.p);
            const UINT height = WGC_Image_GetHeight(img.p);
            Assert::IsTrue(PixelIs(img.p, width / 2, height - 1, kGreen), Describe(img.p, width / 2, height - 1).c_str());
            Assert::IsTrue(PixelIs(img.p, width - 1, height / 2, kGreen), Describe(img.p, width - 1, height / 2).c_str());
        }

        // 呼び出し元スレッドが DPI 非対応でも、クライアント領域は物理ピクセルで切り出される
        TEST_METHOD(DpiUnawareCaller_ClientRegionIsPhysical)
        {
            TestWindow tw(400, 300, kRed);
            ThreadDpiScope dpi(DPI_AWARENESS_CONTEXT_UNAWARE);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            SIZE cs = tw.PhysicalClientSize();
            Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
            Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
            AssertFilled(img.p, kRed, 12);
        }

        // DPI 非対応のウィンドウ (OS が拡大表示) でも、クライアント領域だけが拡大後の大きさで切り出される
        TEST_METHOD(DpiUnawareTarget_ClientRegionIsScaled)
        {
            TestWindow tw(400, 300, kBlue, DPI_AWARENESS_CONTEXT_UNAWARE);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));

            // 期待値: 論理サイズ x モニター倍率 (端数は ±1 許容)
            const UINT dpi = [&] {
                ThreadDpiScope pm(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                UINT x = 96;
                HMONITOR mon = MonitorFromWindow(tw.Handle(), MONITOR_DEFAULTTONEAREST);
                using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
                UINT y = 96;
                if (HMODULE shcore = LoadLibraryW(L"shcore.dll"))
                {
                    if (auto fn = reinterpret_cast<Fn>(GetProcAddress(shcore, "GetDpiForMonitor")))
                        fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &x, &y);
                    FreeLibrary(shcore);
                }
                return x;
            }();
            RECT logical{};
            {
                ThreadDpiScope un(DPI_AWARENESS_CONTEXT_UNAWARE);
                GetClientRect(tw.Handle(), &logical);
            }
            const long expectedW = MulDiv(logical.right, dpi, 96);
            const long expectedH = MulDiv(logical.bottom, dpi, 96);
            const long w0 = static_cast<long>(WGC_Image_GetWidth(img.p));
            const long h0 = static_cast<long>(WGC_Image_GetHeight(img.p));
            wchar_t msg[160];
            swprintf_s(msg, L"dpi=%u logical=%ldx%ld expected=%ldx%ld actual=%ldx%ld", dpi, logical.right, logical.bottom, expectedW, expectedH, w0, h0);
            Logger::WriteMessage(msg);
            Assert::IsTrue(std::abs(w0 - expectedW) <= 1 && std::abs(h0 - expectedH) <= 1, msg);
            // 拡大時の補間で縁がわずかに混ざることがあり、下側の角はウィンドウの角丸にかかる (200% で角から 3px まで) ので、
            // 論理 3px 分 (= 3 x 倍率) 内側で確認する (タイトルバー・枠が入っていないこと)
            AssertFilled(img.p, kBlue, static_cast<UINT>(MulDiv(3, dpi, 96)) + 1);
        }

        // 右から左のレイアウト (クライアント座標の原点が右端) でも、クライアント領域が正しく切り出される
        TEST_METHOD(RtlLayoutTarget_ClientRegionIsExact)
        {
            TestWindow tw(400, 300, kBlue, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2, WS_EX_LAYOUTRTL);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            AssertClientExact(tw, w.p, kBlue);
        }

        TEST_METHOD(ChildWindow_ReturnsInvalidWindow)
        {
            TestWindow tw(320, 240, kRed);
            HWND child = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 10, 10, 100, 100, tw.Handle(), nullptr, nullptr, nullptr);
            Assert::IsNotNull(child);
            Window w(WGC_Session_CreateForWindow(child, nullptr));
            const DWORD status = WGC_Session_GetStatus(w.p);
            DestroyWindow(child);
            AssertStatus(WGC_STATUS_INVALID_WINDOW, status);
        }

        // 非表示のウィンドウ: 作成できるかは環境による (OS の CreateForWindow が E_INVALIDARG を返す環境がある)。
        // 作成できた場合はキャプチャもできる (DWM が保持している内容が返る)。専用のステータスは設けない
        TEST_METHOD(HiddenWindow_CanBeCaptured)
        {
            TestWindow tw(320, 240, kRed);
            ShowWindow(tw.Handle(), SW_HIDE);
            auto opt = Options(WGC_REGION_CLIENT, 0, 500);
            {
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                const DWORD status = WGC_Session_GetStatus(w.p);
                Logger::WriteMessage(status == WGC_STATUS_OK ? L"hidden: created" : L"hidden: INVALID_WINDOW (OS refused)");
                if (status == WGC_STATUS_OK)
                {
                    Image img(WGC_Session_Capture(w.p, &opt));
                    AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                }
                else
                {
                    AssertStatus(WGC_STATUS_INVALID_WINDOW, status);
                    Assert::AreEqual(E_INVALIDARG, WGC_Session_GetHResult(w.p));
                }
            }

            // 表示中に開始してから非表示にした場合は、保持している最新フレームが返る
            ShowWindow(tw.Handle(), SW_SHOWNOACTIVATE);
            Window w2(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w2.p, WGC_REGION_CLIENT, kRed);
            ShowWindow(tw.Handle(), SW_HIDE);
            Image img2(WGC_Session_Capture(w2.p, &opt));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img2.p));
            AssertFilled(img2.p, kRed, 12);
        }

        // 最大化してから非表示にすると、セッションの作り直しを OS が拒否する環境がある (HiddenWindow_CanBeCaptured と同じ理由)。
        // その場合もウィンドウが閉じられた扱いにはせず、再び表示すれば同じセッションでキャプチャできる
        TEST_METHOD(HiddenAfterMaximize_RecoversWhenShown)
        {
            for (int showCommand : {SW_SHOW, SW_SHOWNORMAL}) // 最大化のまま表示、開始時と同じ大きさに戻して表示
            {
                TestWindow tw(400, 300, kGreen);
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                AssertClientExact(tw, w.p, kGreen);

                tw.Maximize();
                ShowWindow(tw.Handle(), SW_HIDE);
                Sleep(200); // 非表示にした直後は、OS がまだ作り直しを受け付けることがある
                auto opt = Options(WGC_REGION_CLIENT, 0, 100);
                for (int i = 0; i < 2; ++i)
                {
                    Image hidden(WGC_Session_Capture(w.p, &opt));
                    const DWORD status = WGC_Image_GetStatus(hidden.p);
                    Logger::WriteMessage((L"hidden: status " + std::to_wstring(status)).c_str());
                    Assert::IsTrue(status == WGC_STATUS_OK || status == WGC_STATUS_INVALID_WINDOW || status == WGC_STATUS_NO_FRAME);
                    AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
                }

                ShowWindow(tw.Handle(), showCommand);
                DwmFlush();
                DwmFlush();
                AssertClientExact(tw, w.p, kGreen);
                AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
            }
        }

        TEST_METHOD(ZeroHeightClient_ReturnsEmptyRegion)
        {
            TestWindow tw(320, 240, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);
            tw.ResizeClient(320, 0);
            Assert::AreEqual(0l, tw.PhysicalClientSize().cy);

            auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            DWORD status = WGC_STATUS_OK;
            while (std::chrono::steady_clock::now() < end)
            {
                auto opt = Options(WGC_REGION_CLIENT);
                Image img(WGC_Session_Capture(w.p, &opt));
                status = WGC_Image_GetStatus(img.p);
                if (status == WGC_STATUS_EMPTY_REGION)
                    break;
                Sleep(10);
            }
            AssertStatus(WGC_STATUS_EMPTY_REGION, status);

            // ウィンドウ全体 (タイトルバー) は取得できる
            Image whole(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(whole.p));
        }

        TEST_METHOD(RestoreAfterMinimize_CapturesAgain)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            ShowWindow(tw.Handle(), SW_MINIMIZE);
            Image minimized(WGC_Session_Capture(w.p, nullptr));
            AssertStatus(WGC_STATUS_MINIMIZED, WGC_Image_GetStatus(minimized.p));

            ShowWindow(tw.Handle(), SW_SHOWNOACTIVATE);
            tw.SetColor(kGreen);
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            AssertFilled(img.p, kGreen, 12);
            SIZE cs = tw.PhysicalClientSize();
            Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
        }

        // 画面外にはみ出しても大きさは変わらず、画面内の部分は更新される。
        // (GDI で描くウィンドウは、画面外の部分を OS が再描画しないことがある。その部分は古い内容のまま)
        TEST_METHOD(PartlyOffscreen_KeepsSizeAndUpdates)
        {
            TestWindow tw(400, 300, kBlue);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            {
                ThreadDpiScope pm(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                SetWindowPos(tw.Handle(), nullptr, GetSystemMetrics(SM_XVIRTUALSCREEN) - 200, 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            tw.SetColor(kRed);
            Image img = CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            SIZE cs = tw.PhysicalClientSize();
            const DWORD width = WGC_Image_GetWidth(img.p);
            const DWORD height = WGC_Image_GetHeight(img.p);
            Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(width));
            Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(height));
            // 画面内 (右側) は新しい色
            Assert::IsTrue(PixelIs(img.p, width - 12, 12, kRed), Describe(img.p, width - 12, 12).c_str());
            Assert::IsTrue(PixelIs(img.p, width - 12, height - 12, kRed), Describe(img.p, width - 12, height - 12).c_str());
            // 画面外 (左側) も古い色のまま保持されている (欠けたり黒くなったりしない)
            Assert::IsTrue(PixelIs(img.p, 12, height / 2, kRed) || PixelIs(img.p, 12, height / 2, kBlue), Describe(img.p, 12, height / 2).c_str());
        }

        TEST_METHOD(ConcurrentCapture_FromThreads)
        {
            TestWindow tw(320, 240, kGreen);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kGreen);

            std::atomic<int> ok{0}, bad{0};
            std::vector<std::thread> threads;
            for (int t = 0; t < 4; ++t)
            {
                threads.emplace_back([&, t] {
                    for (int i = 0; i < 25; ++i)
                    {
                        auto opt = Options(i % 2 ? WGC_REGION_CLIENT : WGC_REGION_WINDOW);
                        opt.format = (t % 2) ? WGC_FORMAT_BGR24 : WGC_FORMAT_BGRA8;
                        Image img(WGC_Session_Capture(w.p, &opt));
                        const UINT bpp = opt.format == WGC_FORMAT_BGR24 ? 3 : 4;
                        const DWORD width = WGC_Image_GetWidth(img.p);
                        const DWORD height = WGC_Image_GetHeight(img.p);
                        std::vector<uint8_t> buf(static_cast<size_t>(width) * bpp * height);
                        if (WGC_Image_GetStatus(img.p) == WGC_STATUS_OK &&
                            WGC_Image_CopyTo(img.p, buf.data(), width * bpp, static_cast<DWORD>(buf.size())) == WGC_STATUS_OK)
                            ++ok;
                        else
                            ++bad;
                    }
                });
            }
            for (auto& th : threads)
                th.join();
            Assert::AreEqual(0, bad.load());
            Assert::AreEqual(100, ok.load());
        }

        // 変換が必要な形式の同じ画像に、複数スレッドから同時に CopyTo しても結果は同じ
        TEST_METHOD(ConcurrentCopyTo_SameImage)
        {
            TestWindow tw(320, 240, kBlue);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kBlue);
            auto opt = Options(WGC_REGION_CLIENT);
            opt.format = WGC_FORMAT_RGBA8;
            Image img(WGC_Session_Capture(w.p, &opt));
            AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            const DWORD rowBytes = WGC_Image_GetWidth(img.p) * 4;
            const DWORD height = WGC_Image_GetHeight(img.p);

            std::vector<std::vector<uint8_t>> copies(8, std::vector<uint8_t>(static_cast<size_t>(rowBytes) * height));
            std::vector<DWORD> results(8);
            std::vector<std::thread> threads;
            for (int t = 0; t < 8; ++t)
            {
                threads.emplace_back([&, t] {
                    results[t] = WGC_Image_CopyTo(img.p, copies[t].data(), rowBytes, static_cast<DWORD>(copies[t].size()));
                });
            }
            for (auto& th : threads)
                th.join();
            for (int t = 0; t < 8; ++t)
            {
                AssertStatus(WGC_STATUS_OK, results[t]);
                Assert::IsTrue(copies[t] == copies[0]);
            }
            Rgb p = ReadPixel(copies[0].data(), rowBytes, WGC_FORMAT_RGBA8, rowBytes / 8, height / 2);
            Assert::IsTrue(RgbNear(p, kBlue, 2), ToText(p).c_str());
        }

        TEST_METHOD(TwoWindows_AreIndependent)
        {
            TestWindow a(320, 240, kRed);
            TestWindow b(300, 200, kBlue);
            Window wa(WGC_Session_CreateForWindow(a.Handle(), nullptr));
            Window wb(WGC_Session_CreateForWindow(b.Handle(), nullptr));
            Image ia = CaptureUntilCenter(wa.p, WGC_REGION_CLIENT, kRed);
            Image ib = CaptureUntilCenter(wb.p, WGC_REGION_CLIENT, kBlue);
            AssertFilled(ia.p, kRed, 12);
            AssertFilled(ib.p, kBlue, 12);
            Assert::AreEqual(static_cast<unsigned long>(b.PhysicalClientSize().cx), static_cast<unsigned long>(WGC_Image_GetWidth(ib.p)));

            // 片方を閉じてももう片方は動き続ける
            a.Destroy();
            b.SetColor(kGreen);
            Image ib2 = CaptureUntilCenter(wb.p, WGC_REGION_CLIENT, kGreen);
            AssertFilled(ib2.p, kGreen, 12);
            Image ia2(WGC_Session_Capture(wa.p, nullptr));
            AssertStatus(WGC_STATUS_WINDOW_CLOSED, WGC_Image_GetStatus(ia2.p));
        }

        TEST_METHOD(SameWindow_TwoSessions)
        {
            TestWindow tw(320, 240, kRed);
            Window w1(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Window w2(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w1.p));
            AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w2.p));
            CaptureUntilCenter(w1.p, WGC_REGION_CLIENT, kRed);
            CaptureUntilCenter(w2.p, WGC_REGION_CLIENT, kRed);
            WGC_Session_Release(w1.p);
            w1.p = nullptr;
            tw.SetColor(kBlue);
            Image img = CaptureUntilCenter(w2.p, WGC_REGION_CLIENT, kBlue);
            AssertFilled(img.p, kBlue, 12);
        }

        TEST_METHOD(Timeout_IsRespected)
        {
            TestWindow tw(320, 240, kRed);
            Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            Sleep(200);
            for (DWORD timeout : {50ul, 300ul})
            {
                auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, timeout);
                auto start = std::chrono::steady_clock::now();
                Image img(WGC_Session_Capture(w.p, &opt));
                const double ms = ElapsedMs(start);
                AssertStatus(WGC_STATUS_TIMEOUT, WGC_Image_GetStatus(img.p));
                wchar_t msg[96];
                swprintf_s(msg, L"timeout %lu ms -> %.1f ms", timeout, ms);
                Logger::WriteMessage(msg);
                Assert::IsTrue(ms >= timeout - 5 && ms < timeout + 250, msg);
            }
        }

        // 最初のフレームが届く前でも timeoutMs を超えて待たない。最初のフレームは作成から数 ms 以上かかるので、
        // 作成直後に 1ms だけ待てば、ほとんどの場合は間に合わず NO_FRAME になる (たまたま間に合うこともあるので繰り返す)
        TEST_METHOD(Timeout_IsRespectedBeforeFirstFrame)
        {
            TestWindow tw(320, 240, kRed);
            auto opt = Options(WGC_REGION_CLIENT, 0, 1);
            int noFrame = 0;
            for (int i = 0; i < 20; ++i)
            {
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
                Image img(WGC_Session_Capture(w.p, &opt));
                const DWORD status = WGC_Image_GetStatus(img.p);
                Assert::IsTrue(status == WGC_STATUS_OK || status == WGC_STATUS_NO_FRAME);
                if (status == WGC_STATUS_NO_FRAME)
                    ++noFrame;
            }
            Logger::WriteMessage((L"NO_FRAME " + std::to_wstring(noFrame) + L" / 20").c_str());
            Assert::IsTrue(noFrame > 0);
        }

        TEST_METHOD(CreateRelease_Repeated)
        {
            TestWindow tw(320, 240, kRed);
            for (int i = 0; i < 20; ++i)
            {
                Window w(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
                AssertStatus(WGC_STATUS_OK, WGC_Session_GetStatus(w.p));
                if (i % 5 == 0)
                    CaptureUntilCenter(w.p, WGC_REGION_CLIENT, kRed);
            }
            Window last(WGC_Session_CreateForWindow(tw.Handle(), nullptr));
            Image img = CaptureUntilCenter(last.p, WGC_REGION_CLIENT, kRed);
            AssertFilled(img.p, kRed, 12);
        }
    };

    namespace
    {
        // 都度方式: WGC_Session を作成 → 1 回キャプチャ → すぐ解放。画像だけを返す
        double g_lastCreateMs, g_lastCaptureMs, g_lastReleaseMs; // 直近の CaptureOnce の内訳

        Image CaptureOnce(HWND hwnd, const WGC_CaptureOptions* opt, const WGC_SessionOptions* sopt = nullptr, double* elapsedMs = nullptr)
        {
            auto start = std::chrono::steady_clock::now();
            WGC_Session* w = WGC_Session_CreateForWindow(hwnd, sopt);
            g_lastCreateMs = ElapsedMs(start);
            Image img(WGC_Session_Capture(w, opt));
            g_lastCaptureMs = ElapsedMs(start) - g_lastCreateMs;
            WGC_Session_Release(w);
            g_lastReleaseMs = ElapsedMs(start) - g_lastCreateMs - g_lastCaptureMs;
            if (elapsedMs)
                *elapsedMs = ElapsedMs(start);
            return img;
        }

        DWORD CountThreads()
        {
            DWORD count = 0;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return 0;
            THREADENTRY32 te{sizeof(te)};
            for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
                if (te.th32OwnerProcessID == GetCurrentProcessId())
                    ++count;
            CloseHandle(snap);
            return count;
        }

        DWORD CountHandles()
        {
            DWORD count = 0;
            GetProcessHandleCount(GetCurrentProcess(), &count);
            return count;
        }
    }

    // WGC_Session を保持せず、キャプチャのたびに作成・解放する使い方 (遅いが管理が要らない)
    TEST_CLASS(OneShotTests)
    {
    public:
        // 毎回の最初の Capture で、その時点の内容が取れる (再試行なし)
        TEST_METHOD(OneShot_Repeated_ReturnsCurrentContent)
        {
            TestWindow tw(400, 300, kRed);
            const COLORREF colors[] = {kRed, kGreen, kBlue};
            auto opt = Options(WGC_REGION_CLIENT);
            std::vector<double> times, createTimes;
            for (int i = 0; i < 12; ++i)
            {
                const COLORREF color = colors[i % 3];
                tw.SetColor(color);
                double ms = 0;
                Image img = CaptureOnce(tw.Handle(), &opt, nullptr, &ms);
                times.push_back(ms);
                if (i > 0)
                    createTimes.push_back(g_lastCreateMs);
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                SIZE cs = tw.PhysicalClientSize();
                Assert::AreEqual(static_cast<unsigned long>(cs.cx), static_cast<unsigned long>(WGC_Image_GetWidth(img.p)));
                Assert::AreEqual(static_cast<unsigned long>(cs.cy), static_cast<unsigned long>(WGC_Image_GetHeight(img.p)));
                wchar_t label[128];
                swprintf_s(label, L"iteration %d: create %.1f, capture %.1f, release %.1f ms", i, g_lastCreateMs, g_lastCaptureMs, g_lastReleaseMs);
                Logger::WriteMessage(label);
                AssertFilled(img.p, color, 12);
            }
            std::sort(createTimes.begin(), createTimes.end());
            wchar_t createMsg[96];
            swprintf_s(createMsg, L"create (2nd and later): median %.1f ms", createTimes[createTimes.size() / 2]);
            Logger::WriteMessage(createMsg);
            // D3D デバイスはプロセス内で共有されるので、2 回目以降の Create は速い (共有しないと 80ms 程度)
            Assert::IsTrue(createTimes[createTimes.size() / 2] < 60.0, createMsg);

            std::sort(times.begin(), times.end());
            wchar_t msg[128];
            swprintf_s(msg, L"one-shot create+capture+release: median %.1f ms, min %.1f ms, max %.1f ms", times[times.size() / 2], times.front(), times.back());
            Logger::WriteMessage(msg);
            Assert::IsTrue(times[times.size() / 2] < 500.0, msg);
        }

        // 画像は WGC_Session の解放後も使え、すべての形式・領域で取得できる
        TEST_METHOD(OneShot_AllFormatsAndRegions)
        {
            TestWindow tw(321, 241, kBlue);
            const auto hdr = WindowFlags(WGC_SESSION_HDR);
            struct Case
            {
                DWORD format;
                const WGC_SessionOptions* sopt;
                UINT bpp;
            };
            const Case cases[] = {
                {WGC_FORMAT_BGRA8, nullptr, 4}, {WGC_FORMAT_RGBA8, nullptr, 4}, {WGC_FORMAT_BGR24, nullptr, 3},
                {WGC_FORMAT_BGRA8, &hdr, 4},    {WGC_FORMAT_RGBA16F, &hdr, 8},
            };
            for (DWORD region : {WGC_REGION_WINDOW, WGC_REGION_CLIENT})
            {
                for (const Case& c : cases)
                {
                    auto opt = Options(region);
                    opt.format = c.format;
                    Image img = CaptureOnce(tw.Handle(), &opt, c.sopt);
                    AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
                    AssertStatus(c.format, WGC_Image_GetFormat(img.p));
                    const DWORD width = WGC_Image_GetWidth(img.p);
                    const DWORD height = WGC_Image_GetHeight(img.p);
                    std::vector<uint8_t> buf(static_cast<size_t>(width) * c.bpp * height);
                    AssertStatus(WGC_STATUS_OK, WGC_Image_CopyTo(img.p, buf.data(), width * c.bpp, static_cast<DWORD>(buf.size())));
                    if (region == WGC_REGION_CLIENT && c.format != WGC_FORMAT_RGBA16F)
                    {
                        Rgb p = ReadPixel(buf.data(), width * c.bpp, c.format, width / 2, height / 2);
                        Assert::IsTrue(RgbNear(p, kBlue, c.sopt ? 4.0f : 2.0f), ToText(p).c_str());
                    }
                }
            }
        }

        // 繰り返してもスレッド・ハンドルが増え続けない (後始末スレッドの終了漏れ・リークがない)
        TEST_METHOD(OneShot_NoResourceGrowth)
        {
            TestWindow tw(320, 240, kGreen);
            auto opt = Options(WGC_REGION_CLIENT);
            for (int i = 0; i < 3; ++i) // 初回の初期化分を除くための空回し
                CaptureOnce(tw.Handle(), &opt);
            Sleep(300);
            const DWORD threads0 = CountThreads();
            const DWORD handles0 = CountHandles();

            for (int i = 0; i < 40; ++i)
            {
                Image img = CaptureOnce(tw.Handle(), &opt);
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            }

            // 後始末スレッドやスレッドプールが落ち着くのを待ってから比べる
            DWORD threads1 = 0, handles1 = 0;
            for (int i = 0; i < 20; ++i)
            {
                Sleep(100);
                threads1 = CountThreads();
                handles1 = CountHandles();
                if (threads1 <= threads0 + 2 && handles1 <= handles0 + 30)
                    break;
            }
            wchar_t msg[160];
            swprintf_s(msg, L"threads %lu -> %lu, handles %lu -> %lu (40 iterations)", threads0, threads1, handles0, handles1);
            Logger::WriteMessage(msg);
            Assert::IsTrue(threads1 <= threads0 + 2, msg);
            Assert::IsTrue(handles1 <= handles0 + 30, msg);
        }

        // 複数スレッドがそれぞれ都度方式でキャプチャしても動く
        TEST_METHOD(OneShot_ConcurrentThreads)
        {
            TestWindow a(320, 240, kRed);
            TestWindow b(300, 200, kBlue);
            std::atomic<int> bad{0};
            std::mutex logMutex;
            std::vector<std::wstring> failures;
            std::vector<std::thread> threads;
            for (int t = 0; t < 4; ++t)
            {
                threads.emplace_back([&, t] {
                    const TestWindow& tw = (t % 2) ? b : a;
                    const COLORREF color = (t % 2) ? kBlue : kRed;
                    auto opt = Options(WGC_REGION_CLIENT);
                    for (int i = 0; i < 5; ++i)
                    {
                        Image img = CaptureOnce(tw.Handle(), &opt);
                        if (WGC_Image_GetStatus(img.p) != WGC_STATUS_OK ||
                            !PixelIs(img.p, WGC_Image_GetWidth(img.p) / 2, WGC_Image_GetHeight(img.p) / 2, color))
                        {
                            ++bad;
                            std::lock_guard lock(logMutex);
                            std::wstring m = L"thread " + std::to_wstring(t) + L" #" + std::to_wstring(i) + L": status=" +
                                             std::to_wstring(WGC_Image_GetStatus(img.p)) + L" hr=" + std::to_wstring(static_cast<long>(WGC_Image_GetHResult(img.p)));
                            if (WGC_Image_GetStatus(img.p) == WGC_STATUS_OK)
                                m += L" " + Describe(img.p, WGC_Image_GetWidth(img.p) / 2, WGC_Image_GetHeight(img.p) / 2);
                            failures.push_back(m);
                        }
                    }
                });
            }
            for (auto& th : threads)
                th.join();
            for (auto& f : failures)
                Logger::WriteMessage(f.c_str());
            Assert::AreEqual(0, bad.load(), failures.empty() ? L"" : failures[0].c_str());
        }

        // 都度方式でも、閉じた・最小化・無効なウィンドウは適切なステータスになる
        TEST_METHOD(OneShot_ErrorStatuses)
        {
            auto opt = Options(WGC_REGION_CLIENT, 0, 300);
            {
                TestWindow tw(320, 240, kRed);
                ShowWindow(tw.Handle(), SW_MINIMIZE);
                Image img = CaptureOnce(tw.Handle(), &opt);
                const DWORD status = WGC_Image_GetStatus(img.p);
                ShowWindow(tw.Handle(), SW_RESTORE);
                AssertStatus(WGC_STATUS_MINIMIZED, status);
            }
            HWND closed;
            {
                TestWindow tw(320, 240, kRed);
                closed = tw.Handle();
            }
            Image img = CaptureOnce(closed, &opt);
            AssertStatus(WGC_STATUS_INVALID_WINDOW, WGC_Image_GetStatus(img.p));
        }
    };

    // D3D デバイスを共有している状態で、複数ウィンドウ・異なる大きさ・形式の画像を任意の順で解放しても問題ない
    TEST_CLASS(SharedDeviceTests)
    {
    public:
        TEST_METHOD(ManyWindows_ImagesReleasedInAnyOrder)
        {
            TestWindow a(320, 240, kRed);
            TestWindow b(500, 200, kGreen);
            TestWindow c(250, 330, kBlue);
            const auto hdr = WindowFlags(WGC_SESSION_HDR);
            Window wa(WGC_Session_CreateForWindow(a.Handle(), nullptr));
            Window wb(WGC_Session_CreateForWindow(b.Handle(), &hdr));
            Window wc(WGC_Session_CreateForWindow(c.Handle(), nullptr));
            CaptureUntilCenter(wa.p, WGC_REGION_CLIENT, kRed);
            WaitForColor(wb.p, kGreen, 4);
            CaptureUntilCenter(wc.p, WGC_REGION_CLIENT, kBlue);

            std::vector<Image> images;
            for (int i = 0; i < 4; ++i)
            {
                images.emplace_back(WGC_Session_Capture(wa.p, nullptr));
                auto opt = Options(WGC_REGION_CLIENT);
                opt.format = (i % 2) ? WGC_FORMAT_RGBA16F : WGC_FORMAT_BGR24;
                images.emplace_back(WGC_Session_Capture(wb.p, &opt));
                images.emplace_back(WGC_Session_Capture(wc.p, nullptr));
            }
            for (auto& img : images)
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));

            // ウィンドウを先に解放し、画像は飛び飛びの順で解放する
            WGC_Session_Release(wb.p);
            wb.p = nullptr;
            for (size_t i = 0; i < images.size(); i += 2)
                images[i] = Image(nullptr);
            WGC_Session_Release(wa.p);
            wa.p = nullptr;
            for (size_t i = 1; i < images.size(); i += 2)
            {
                CenterPixel(images[i].p); // 作成元のウィンドウ解放後も読み出せる
                images[i] = Image(nullptr);
            }

            // 残ったウィンドウと、新しく作ったウィンドウは引き続き使える
            c.SetColor(kRed);
            Image ic = CaptureUntilCenter(wc.p, WGC_REGION_CLIENT, kRed);
            AssertFilled(ic.p, kRed, 12);
            Window wa2(WGC_Session_CreateForWindow(a.Handle(), nullptr));
            Image ia = CaptureUntilCenter(wa2.p, WGC_REGION_CLIENT, kRed);
            AssertFilled(ia.p, kRed, 12);
        }

        // 1 つのウィンドウで新しいフレームを待っている間も、別のウィンドウのキャプチャは止まらない
        TEST_METHOD(WaitingOnOneWindow_DoesNotBlockAnother)
        {
            TestWindow a(320, 240, kRed);
            TestWindow b(320, 240, kBlue);
            Window wa(WGC_Session_CreateForWindow(a.Handle(), nullptr));
            Window wb(WGC_Session_CreateForWindow(b.Handle(), nullptr));
            CaptureUntilCenter(wa.p, WGC_REGION_CLIENT, kRed);
            CaptureUntilCenter(wb.p, WGC_REGION_CLIENT, kBlue);
            Sleep(200);

            std::thread waiter([&] {
                auto opt = Options(WGC_REGION_CLIENT, WGC_CAPTURE_WAIT_NEW_FRAME, 1000);
                Image img(WGC_Session_Capture(wa.p, &opt)); // 静止しているのでタイムアウトまで待つ
            });
            Sleep(50);
            auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 10; ++i)
            {
                Image img(WGC_Session_Capture(wb.p, nullptr));
                AssertStatus(WGC_STATUS_OK, WGC_Image_GetStatus(img.p));
            }
            const double ms = ElapsedMs(start);
            waiter.join();
            wchar_t msg[64];
            swprintf_s(msg, L"10 captures while waiting: %.1f ms", ms);
            Logger::WriteMessage(msg);
            Assert::IsTrue(ms < 500.0, msg);
        }
    };
}
