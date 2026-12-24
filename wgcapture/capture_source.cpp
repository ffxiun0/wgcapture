#include "pch.h"
#include "capture_source.h"

namespace wfm = winrt::Windows::Foundation::Metadata;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;

namespace wgcapture
{
    namespace
    {
        constexpr wgd::DirectXPixelFormat kSdrPoolFormat = wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized;
        constexpr wgd::DirectXPixelFormat kHdrPoolFormat = wgd::DirectXPixelFormat::R16G16B16A16Float;
        constexpr DXGI_FORMAT kSdrTextureFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
        constexpr DXGI_FORMAT kHdrTextureFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        constexpr int32_t kPoolBuffers = 2;
        // 最後の Capture からこの時間は、フレーム到着時にも先読みのコピーを行う (使われないフレームのコピーで GPU を使い続けないよう期限を設ける)
        constexpr auto kStageAfterCapture = std::chrono::milliseconds(1000);
        // セッションを作り直した後、最初のフレームを待つ最短時間
        constexpr auto kRestartFrameWait = std::chrono::milliseconds(1000);
        // 届いたフレームの大きさが今のウィンドウと違うときに、次のフレームを待つ時間 (60Hz で 3 フレーム分)
        constexpr auto kResizeFrameWait = std::chrono::milliseconds(50);

        bool SameBox(const D3D11_BOX& a, const D3D11_BOX& b)
        {
            return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
        }

        bool IsDeviceLostHResult(HRESULT hr)
        {
            return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
                   hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
        }

        bool HasSessionProperty(const wchar_t* name)
        {
            try
            {
                return wfm::ApiInformation::IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession", name);
            }
            catch (...)
            {
                return false;
            }
        }

        winrt::com_ptr<ID3D11Texture2D> SurfaceToTexture(const winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface& surface)
        {
            auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            winrt::com_ptr<ID3D11Texture2D> tex;
            winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(tex.put())));
            return tex;
        }

        // フレームプールの初期サイズ。
        // プールより大きくなったウィンドウのフレームは切り詰められて届き、プールを Recreate しても内容が変わるまで次のフレームは来ない。
        // その場合はセッションごと作り直す (RestartIfNeeded) が、通常のリサイズでは不要になるように仮想画面全体以上の大きさで確保しておく。
        // 仮想画面がテクスチャの上限 maxSize より大きい環境 (横に並べた複数の 4K モニターなど) では上限までにする
        winrt::Windows::Graphics::SizeInt32 InitialPoolSize(winrt::Windows::Graphics::SizeInt32 itemSize, int32_t maxSize)
        {
            DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            const int screenW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            const int screenH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            if (old)
                SetThreadDpiAwarenessContext(old);
            return {std::max(itemSize.Width, std::min(screenW, maxSize)), std::max(itemSize.Height, std::min(screenH, maxSize))};
        }

        // 内容がプールより大きくなったときの新しいプールサイズ (再発を減らすため、上限 maxSize の範囲で余裕を持たせる)
        winrt::Windows::Graphics::SizeInt32 GrowPoolSize(winrt::Windows::Graphics::SizeInt32 pool, winrt::Windows::Graphics::SizeInt32 content,
                                                         int32_t maxSize)
        {
            auto grow = [maxSize](int32_t current, int32_t needed) {
                return needed <= current ? current : std::max(needed, std::min(needed + needed / 4, maxSize));
            };
            return {grow(pool.Width, content.Width), grow(pool.Height, content.Height)};
        }

        // ---- セッションの後始末 ----
        // 対象ウィンドウが破棄された直後に GraphicsCaptureSession::Close を呼ぶと、キャプチャサービスへの
        // プロセス間呼び出しが戻らず固まることがある (テストで確認)。呼び出し元 (UI スレッドなど) を
        // 巻き込まないよう、後始末は専用の MTA スレッドで行い、呼び出し元は一定時間だけ待つ。
        constexpr DWORD kTeardownWaitMs = 1000;

        struct Teardown
        {
            wgc::GraphicsCaptureSession session{nullptr};
            wgc::Direct3D11CaptureFramePool pool{nullptr};
            wgc::GraphicsCaptureItem item{nullptr};
            HANDLE done = nullptr;
            HMODULE module = nullptr;

            void Run() noexcept
            {
                try
                {
                    if (session)
                        session.Close();
                }
                catch (...)
                {
                }
                try
                {
                    if (pool)
                        pool.Close();
                }
                catch (...)
                {
                }
                session = nullptr;
                pool = nullptr;
                item = nullptr;
            }
        };

        bool IsAgile(const winrt::Windows::Foundation::IInspectable& obj)
        {
            return !obj || obj.try_as<::IAgileObject>() != nullptr;
        }

        DWORD WINAPI TeardownThread(void* param)
        {
            auto t = static_cast<Teardown*>(param);
            HMODULE module = t->module;
            HANDLE done = t->done;
            const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            t->Run();
            delete t;
            if (SUCCEEDED(init))
                CoUninitialize();
            SetEvent(done);
            CloseHandle(done);
            // スレッドが残っている間に DLL がアンロードされないよう、参照を持ったまま終了する
            FreeLibraryAndExitThread(module, 0);
        }

        void TeardownWinRT(wgc::GraphicsCaptureSession session, wgc::Direct3D11CaptureFramePool pool, wgc::GraphicsCaptureItem item)
        {
            if (!session && !pool && !item)
                return;

            auto t = std::make_unique<Teardown>();
            t->session = std::move(session);
            t->pool = std::move(pool);
            t->item = std::move(item);

            // アジャイルでないオブジェクトは他スレッドから触れないので、この場で処理する
            if (!IsAgile(t->session) || !IsAgile(t->pool) || !IsAgile(t->item))
            {
                t->Run();
                return;
            }

            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            HANDLE waitHandle = nullptr;
            HMODULE module = nullptr;
            if (done && DuplicateHandle(GetCurrentProcess(), done, GetCurrentProcess(), &waitHandle, SYNCHRONIZE, FALSE, 0) &&
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&TeardownThread), &module))
            {
                t->done = done;
                t->module = module;
                Teardown* raw = t.get();
                if (HANDLE th = CreateThread(nullptr, 0, TeardownThread, raw, 0, nullptr))
                {
                    t.release(); // スレッドが解放する
                    CloseHandle(th);
                    WaitForSingleObject(waitHandle, kTeardownWaitMs);
                    CloseHandle(waitHandle);
                    return;
                }
                FreeLibrary(module);
                t->done = nullptr;
            }
            // スレッドを作れなかった場合はこの場で処理する
            if (waitHandle)
                CloseHandle(waitHandle);
            if (done)
                CloseHandle(done);
            t->Run();
        }

        // クライアント領域の、キャプチャフレーム (= DWM 拡張フレーム境界) 内での位置と大きさ、フレーム全体の大きさ (物理ピクセル)。
        // 呼び出し元プロセスが DPI 非対応でも物理座標を得るため、スレッド DPI コンテキストを一時的に PMv2 にする
        HRESULT GetClientArea(HWND hwnd, POINT& offset, SIZE& size, SIZE& frameSize)
        {
            DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            RECT frame{};
            RECT client{};
            HRESULT hr = DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame));
            if (SUCCEEDED(hr) && !GetClientRect(hwnd, &client))
                hr = HRESULT_FROM_WIN32(GetLastError());
            size = {client.right - client.left, client.bottom - client.top};
            if (SUCCEEDED(hr))
            {
                // 右から左のレイアウト (WS_EX_LAYOUTRTL) ではクライアント座標の原点が右端になる。
                // 矩形 (2 点) として変換すれば、その場合も left が画面上の左端になる
                SetLastError(ERROR_SUCCESS); // 移動量 0 と失敗はどちらも戻り値 0 なので、エラーコードで区別する
                if (MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&client), 2) == 0 && GetLastError() != ERROR_SUCCESS)
                    hr = HRESULT_FROM_WIN32(GetLastError());
            }
            if (old)
                SetThreadDpiAwarenessContext(old);
            if (FAILED(hr))
                return hr;
            offset = {client.left - frame.left, client.top - frame.top};
            frameSize = {frame.right - frame.left, frame.bottom - frame.top};
            return S_OK;
        }

        // ウィンドウ矩形の左上から DWM 拡張フレーム境界の左上までの距離 (= 見えない枠の幅、物理ピクセル)。
        // 通常は左右下に枠があり上は 0、最大化中は上下左右とも枠の幅 (150% で 11px) になる
        bool GetInvisibleBorder(HWND hwnd, POINT& border)
        {
            DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            RECT frame{};
            RECT window{};
            const bool ok = SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) &&
                            GetWindowRect(hwnd, &window);
            if (old)
                SetThreadDpiAwarenessContext(old);
            if (!ok)
                return false;
            border = {frame.left - window.left, frame.top - window.top};
            return true;
        }

        bool SamePoint(POINT a, POINT b)
        {
            return a.x == b.x && a.y == b.y;
        }
    }

    void CaptureSource::KeepServiceWarm()
    {
        // プロセス終了まで保持する (終了時のローダーロック中に WinRT オブジェクトを解放しないよう、意図的に破棄しない)。
        // DLL を FreeLibrary した後に呼び戻されないよう、Closed などのイベントは登録しない。
        // 代わりにプライマリモニターが変わったら作り直す
        struct Keeper
        {
            std::mutex mutex;
            HMONITOR monitor = nullptr;
            wgc::GraphicsCaptureItem item{nullptr};
        };
        static auto* keeper = new Keeper();
        const HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        std::lock_guard lock(keeper->mutex);
        if (keeper->item && keeper->monitor == primary)
            return;
        try
        {
            auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            wgc::GraphicsCaptureItem item{nullptr};
            if (SUCCEEDED(interop->CreateForMonitor(primary, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item))))
            {
                keeper->item = std::move(item);
                keeper->monitor = primary;
            }
        }
        catch (...)
        {
            // 保持できなくても動作には影響しない (遅くなるだけ)
        }
    }

    bool CaptureSource::IsSupported()
    {
        // 0: 未確認、1: 対応、2: 非対応
        static std::atomic<int> cached{0};
        int v = cached.load();
        if (v == 0)
        {
            // GraphicsCaptureSession::IsSupported は 1803 からあるが、ウィンドウのキャプチャに使う IGraphicsCaptureItemInterop::CreateForWindow は
            // 1903 (UniversalApiContract 8.0) 以降にしかないので、OS のバージョンも確かめる
            const bool hasInterop = wfm::ApiInformation::IsApiContractPresent(L"Windows.Foundation.UniversalApiContract", 8);
            v = hasInterop && wgc::GraphicsCaptureSession::IsSupported() ? 1 : 2;
            cached.store(v);
        }
        return v == 1;
    }

    bool CaptureSource::WarmUp()
    {
        KeepServiceWarm();
        if (!IsSupported())
            return false;
        GpuDevice::Shared();
        return true;
    }

    CaptureSource::CaptureSource(HWND hwnd, bool hdr)
        : hwnd_(hwnd),
          hdr_(hdr),
          poolFormat_(hdr ? kHdrPoolFormat : kSdrPoolFormat),
          textureFormat_(hdr ? kHdrTextureFormat : kSdrTextureFormat)
    {
    }

    std::shared_ptr<CaptureSource> CaptureSource::Create(HWND hwnd, const SourceOptions& options, DWORD& status, HRESULT& hr)
    {
        status = WGC_STATUS_OK;
        hr = S_OK;
        std::shared_ptr<CaptureSource> s(new CaptureSource(hwnd, options.hdr));

        // GPU デバイス
        try
        {
            s->device_ = GpuDevice::Shared();
        }
        catch (const winrt::hresult_error& e)
        {
            hr = e.code();
            status = StatusFromHResult(hr);
            return nullptr;
        }

        s->options_ = options;
        if (!s->Start(status, hr))
            return nullptr;
        return s;
    }

    bool CaptureSource::Start(DWORD& status, HRESULT& hr)
    {
        // 開始時点の見えない枠の幅を覚えておく (OS はセッション中この幅でフレームを切り出し続ける。RestartIfNeeded を参照)
        POINT border{};
        const bool hasBorder = GetInvisibleBorder(hwnd_, border);

        // キャプチャ対象。トップレベルでないウィンドウなどはここで失敗する
        wgc::GraphicsCaptureItem item{nullptr};
        try
        {
            auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            winrt::check_hresult(interop->CreateForWindow(hwnd_, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)));
        }
        catch (const winrt::hresult_error& e)
        {
            hr = e.code();
            status = (hr == E_INVALIDARG) ? WGC_STATUS_INVALID_WINDOW : StatusFromHResult(hr);
            return false;
        }

        uint64_t generation = 0;
        {
            std::lock_guard lock(device_->Mutex());
            generation = ++generation_;
            startBorder_ = border;
            hasStartBorder_ = hasBorder;
        }

        try
        {
            item_ = std::move(item);
            const auto itemSize = item_.Size();
            if (itemSize.Width <= 0 || itemSize.Height <= 0)
            {
                TeardownWinRT(nullptr, nullptr, std::move(item_));
                hr = E_INVALIDARG;
                status = WGC_STATUS_INVALID_WINDOW;
                return false;
            }
            winrt::Windows::Graphics::SizeInt32 poolSize;
            {
                std::lock_guard lock(device_->Mutex());
                if (poolSize_.Width < itemSize.Width || poolSize_.Height < itemSize.Height)
                    poolSize_ = InitialPoolSize(itemSize, device_->MaxTextureSize());
                poolSize = poolSize_;
            }

            // 作り直し前のセッションのフレームを取り込まないよう、世代番号を渡す
            std::weak_ptr<CaptureSource> weak = weak_from_this();
            itemClosed_ = item_.Closed(winrt::auto_revoke, [weak](auto&&, auto&&) {
                if (auto self = weak.lock())
                    self->OnItemClosed();
            });

            pool_ = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(device_->WinRTDevice(), poolFormat_, kPoolBuffers, poolSize);
            frameArrived_ = pool_.FrameArrived(winrt::auto_revoke, [weak, generation](const wgc::Direct3D11CaptureFramePool& pool, auto&&) {
                if (auto self = weak.lock())
                    self->OnFrameArrived(pool, generation);
            });

            session_ = pool_.CreateCaptureSession(item_);
            if (HasSessionProperty(L"IsCursorCaptureEnabled"))
                session_.IsCursorCaptureEnabled(options_.captureCursor);
            if (HasSessionProperty(L"IsBorderRequired"))
            {
                try
                {
                    session_.IsBorderRequired(options_.showBorder);
                }
                catch (...)
                {
                    // 枠の非表示が許可されない環境では既定 (表示) のまま続行する
                }
            }
            session_.StartCapture();
        }
        catch (const winrt::hresult_error& e)
        {
            frameArrived_.revoke();
            itemClosed_.revoke();
            TeardownWinRT(std::move(session_), std::move(pool_), std::move(item_));
            hr = e.code();
            status = StatusFromHResult(hr);
            return false;
        }
        return true;
    }

    DWORD CaptureSource::RestartIfNeeded(HRESULT& hr)
    {
        // OS はセッション開始時の見えない枠の幅でフレームを切り出し続ける。そのため開始後に最大化・復元すると
        // (最大化中だけ上にも枠ができるので) フレームの内容が枠の幅の差だけずれ、ContentSize は正しいまま
        // 片側に枠やタイトルバーが入り、反対側が欠ける。枠の幅が開始時と変わっていたらセッションを作り直す。
        // フレームがプールに収まらず切り詰められたとき (poolTooSmall_) も作り直す。静止したウィンドウでも、新しいセッションなら最初のフレームが届く
        hr = S_OK;
        auto needsRestart = [&] {
            std::lock_guard lock(device_->Mutex());
            if (stopped_ || closed_ || restartFailed_)
                return false;
            return restartPending_ || poolTooSmall_ || FrameMoved();
        };
        if (!needsRestart())
            return WGC_STATUS_OK;

        std::lock_guard closeLock(closeMutex_);
        if (!needsRestart()) // 他のスレッドが作り直した、または Close された
            return WGC_STATUS_OK;

        frameArrived_.revoke();
        itemClosed_.revoke();
        {
            // 処理中だった古いセッションのフレームも捨てるよう、先に世代を進めておく
            std::lock_guard lock(device_->Mutex());
            ++generation_;
            restartPending_ = true;
            poolTooSmall_ = false;
            restartFrame_ = frameCount_; // これ以前のフレームは使わない
            device_->ReturnStaging(std::move(ready_));
        }
        TeardownWinRT(std::move(session_), std::move(pool_), std::move(item_));
        {
            std::lock_guard lock(device_->Mutex());
            restartDeadline_ = std::chrono::steady_clock::now() + kRestartFrameWait;
        }

        // WinRT の呼び出しは暗黙の MTA に属する一時スレッドで行う (呼び出し元が STA で入力同期呼び出し中でも失敗しないように)
        DWORD status = WGC_STATUS_OK;
        bool started = false;
        std::thread worker([&] {
            try
            {
                started = Start(status, hr);
            }
            catch (...)
            {
                status = WGC_STATUS_ERROR;
                hr = E_FAIL;
            }
        });
        worker.join();
        {
            std::lock_guard lock(device_->Mutex());
            if (started)
            {
                restartPending_ = false;
            }
            else
            {
                if (!IsWindow(hwnd_))
                {
                    closed_ = true;
                    status = WGC_STATUS_WINDOW_CLOSED;
                }
                else if (status != WGC_STATUS_INVALID_WINDOW)
                {
                    restartFailed_ = true;
                }
                // INVALID_WINDOW は、非表示の間だけ OS が拒否しているなど一時的なことがあるので、次の Capture でまた試す (restartPending_)
                lastHResult_ = hr;
            }
        }
        frameCv_.notify_all();
        return status;
    }

    bool CaptureSource::FrameMoved() const
    {
        POINT border{};
        return hasStartBorder_ && GetInvisibleBorder(hwnd_, border) && !SamePoint(border, startBorder_);
    }

    CaptureSource::~CaptureSource()
    {
        Close();
    }

    void CaptureSource::Close()
    {
        std::lock_guard closeLock(closeMutex_);
        if (device_)
        {
            std::lock_guard lock(device_->Mutex());
            if (stopped_)
                return;
            stopped_ = true;
        }
        frameCv_.notify_all();

        frameArrived_.revoke();
        itemClosed_.revoke();
        TeardownWinRT(std::move(session_), std::move(pool_), std::move(item_));

        if (device_)
        {
            std::lock_guard lock(device_->Mutex());
            latest_ = nullptr;
            device_->ReturnStaging(std::move(ready_));
        }
    }

    DWORD CaptureSource::Status()
    {
        std::lock_guard lock(device_->Mutex());
        if (CheckDeviceLost())
            return WGC_STATUS_DEVICE_LOST;
        if (closed_ || !IsWindow(hwnd_))
            return WGC_STATUS_WINDOW_CLOSED;
        if (restartFailed_)
            return RestartFailedStatus();
        return WGC_STATUS_OK;
    }

    DWORD CaptureSource::RestartFailedStatus() const
    {
        const DWORD status = StatusFromHResult(lastHResult_);
        return status == WGC_STATUS_OK ? WGC_STATUS_ERROR : status;
    }

    HRESULT CaptureSource::LastHResult()
    {
        std::lock_guard lock(device_->Mutex());
        return lastHResult_;
    }

    void CaptureSource::OnItemClosed()
    {
        {
            std::lock_guard lock(device_->Mutex());
            closed_ = true;
        }
        frameCv_.notify_all();
    }

    void CaptureSource::MarkDeviceLost(HRESULT hr)
    {
        // device_->Mutex() 保持中に呼ぶ
        deviceLost_ = true;
        lastHResult_ = hr;
        frameCv_.notify_all(); // 新しいフレームを待っている Capture を起こす
    }

    bool CaptureSource::CheckDeviceLost()
    {
        // device_->Mutex() 保持中に呼ぶ
        if (!deviceLost_ && device_->IsLost())
            MarkDeviceLost(device_->Device()->GetDeviceRemovedReason());
        return deviceLost_;
    }

    void CaptureSource::OnFrameArrived(const wgc::Direct3D11CaptureFramePool& pool, uint64_t generation)
    {
        // スレッドプールから呼ばれる。例外を外へ出さないこと
        try
        {
            auto frame = pool.TryGetNextFrame();
            if (!frame)
                return;

            auto contentSize = frame.ContentSize();
            auto texture = SurfaceToTexture(frame.Surface());
            D3D11_TEXTURE2D_DESC desc;
            texture->GetDesc(&desc);
            const UINT w = std::min<UINT>(static_cast<UINT>(std::max(contentSize.Width, 0)), desc.Width);
            const UINT h = std::min<UINT>(static_cast<UINT>(std::max(contentSize.Height, 0)), desc.Height);

            // HDR のフレームは、合成された時点の SDR 白レベルで SDR コンテンツが明るくなっている。
            // 静止したウィンドウでは白レベルを変えても新しいフレームが来ないため、Capture 時ではなくフレーム到着時に記録する
            const float whiteScale = hdr_ ? GetSdrWhiteScale(hwnd_) : 1.0f;

            if (w > 0 && h > 0)
            {
                std::lock_guard lock(device_->Mutex());
                if (stopped_ || generation != generation_) // 作り直し前のセッションのフレーム
                    return;
                if (contentSize.Width > static_cast<int32_t>(desc.Width) || contentSize.Height > static_cast<int32_t>(desc.Height))
                {
                    // ウィンドウがプールより大きくなり、右や下が切り詰められている。このフレームは使わず、次の (または待っている) Capture で作り直す
                    poolSize_ = GrowPoolSize(poolSize_, contentSize, device_->MaxTextureSize());
                    poolTooSmall_ = true;
                    frameCv_.notify_all();
                    return;
                }
                poolTooSmall_ = false; // 作り直す前に、収まる大きさに戻った
                if (!latest_ || latestTexWidth_ < w || latestTexHeight_ < h)
                {
                    // 保持用テクスチャは縮めずに必要な分だけ拡大する
                    D3D11_TEXTURE2D_DESC ld{};
                    ld.Width = std::max(w, latestTexWidth_);
                    ld.Height = std::max(h, latestTexHeight_);
                    ld.MipLevels = 1;
                    ld.ArraySize = 1;
                    ld.Format = textureFormat_;
                    ld.SampleDesc.Count = 1;
                    ld.Usage = D3D11_USAGE_DEFAULT;
                    winrt::com_ptr<ID3D11Texture2D> tex;
                    HRESULT hr = device_->Device()->CreateTexture2D(&ld, nullptr, tex.put());
                    if (FAILED(hr))
                    {
                        if (IsDeviceLostHResult(hr) || IsDeviceLostHResult(device_->Device()->GetDeviceRemovedReason()))
                            MarkDeviceLost(hr);
                        else
                            lastHResult_ = hr;
                        return;
                    }
                    latest_ = std::move(tex);
                    latestTexWidth_ = ld.Width;
                    latestTexHeight_ = ld.Height;
                }
                const D3D11_BOX box{0, 0, 0, w, h, 1};
                device_->Context()->CopySubresourceRegion(latest_.get(), 0, 0, 0, 0, texture.get(), 0, &box);
                latestWidth_ = w;
                latestHeight_ = h;
                latestWhiteScale_ = whiteScale;
                ++frameCount_;

                // 最近 Capture された範囲を先読みしておく (範囲が新しいフレームに収まらないときは次の Capture で作り直す)
                if (std::chrono::steady_clock::now() < stageUntil_ && readyBox_.right <= w && readyBox_.bottom <= h)
                {
                    try
                    {
                        StageReady(readyBox_);
                    }
                    catch (...)
                    {
                        device_->ReturnStaging(std::move(ready_)); // 先読みできなくても Capture 時にコピーする
                    }
                }
            }
            frameCv_.notify_all();
            frame.Close();
        }
        catch (const winrt::hresult_error& e)
        {
            std::lock_guard lock(device_->Mutex());
            if (IsDeviceLostHResult(e.code()) || IsDeviceLostHResult(device_->Device()->GetDeviceRemovedReason()))
                MarkDeviceLost(e.code());
            else
                lastHResult_ = e.code();
        }
        catch (...)
        {
        }
    }

    void CaptureSource::Capture(const CaptureRequest& request, WGC_Image& image)
    {
        const DWORD sourceFormat = hdr_ ? WGC_FORMAT_RGBA16F : WGC_FORMAT_BGRA8;
        if (!CanConvert(sourceFormat, request.format))
        {
            image.SetError(WGC_STATUS_INVALID_ARGUMENT, E_INVALIDARG);
            return;
        }
        if (!IsWindow(hwnd_))
        {
            image.SetError(WGC_STATUS_WINDOW_CLOSED, HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE));
            return;
        }
        if (IsIconic(hwnd_))
        {
            image.SetError(WGC_STATUS_MINIMIZED, S_OK);
            return;
        }

        const auto requestedDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(request.timeoutMs);
        std::unique_lock lock(device_->Mutex());
        // これより後のフレームを使う。途中でセッションを作り直しても (他のスレッドが作り直した場合も) 基準は呼び出し時点のまま変えない
        uint64_t requestedBase = request.waitNewFrame ? frameCount_ : 0;
        auto waitDeadline = requestedDeadline;
        bool resizeRetried = false;
        POINT clientOffset{};
        SIZE clientSize{};
        for (;;)
        {
            lock.unlock();
            HRESULT restartHr = S_OK;
            if (const DWORD status = RestartIfNeeded(restartHr); status != WGC_STATUS_OK)
            {
                image.SetError(status, restartHr);
                return;
            }

            lock.lock();
            // セッションを作り直した後は、新しいセッションのフレームだけを使う。
            // 最初のフレームは静止したウィンドウでも届くので、短いタイムアウトが指定されていても作り直しから一定時間は待つ
            const uint64_t base = std::max(requestedBase, restartFrame_);
            auto deadline = waitDeadline;
            if (frameCount_ <= restartFrame_)
                deadline = std::max(deadline, restartDeadline_); // 作り直していなければ restartDeadline_ は過去の時刻
            const bool arrived = frameCv_.wait_until(lock, deadline, [&] {
                return poolTooSmall_ || frameCount_ > base || closed_ || stopped_ || deviceLost_ || restartFailed_;
            });
            if (CheckDeviceLost())
            {
                image.SetError(WGC_STATUS_DEVICE_LOST, lastHResult_);
                return;
            }
            if (closed_ || stopped_)
            {
                image.SetError(WGC_STATUS_WINDOW_CLOSED, S_OK);
                return;
            }
            if (restartFailed_)
            {
                image.SetError(RestartFailedStatus(), lastHResult_);
                return;
            }
            if (!arrived && !(resizeRetried && frameCount_ > restartFrame_)) // 大きさが違うだけなら、保持しているフレームを使う
            {
                image.SetError(frameCount_ <= restartFrame_ ? WGC_STATUS_NO_FRAME : WGC_STATUS_TIMEOUT, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                return;
            }
            if (IsIconic(hwnd_)) // 待っている間に最小化された
            {
                image.SetError(WGC_STATUS_MINIMIZED, S_OK);
                return;
            }
            if (poolTooSmall_ || FrameMoved())
            {
                // 待っている間にウィンドウがプールより大きくなった、または最大化・復元された。作り直してもう一度待つ。
                // 変化が続いていつまでも終わらないことがないよう、全体の時間にも上限を設ける
                if (std::chrono::steady_clock::now() >= requestedDeadline + kRestartFrameWait)
                {
                    image.SetError(WGC_STATUS_NO_FRAME, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                    return;
                }
                continue;
            }
            if (request.region != WGC_REGION_CLIENT)
                break;

            // 待っている間に大きさが変わることがあるので、クライアント領域はフレームが届いてから調べる
            SIZE frameSize{};
            if (HRESULT hr = GetClientArea(hwnd_, clientOffset, clientSize, frameSize); FAILED(hr))
            {
                image.SetError(IsWindow(hwnd_) ? WGC_STATUS_ERROR : WGC_STATUS_WINDOW_CLOSED, hr);
                return;
            }
            const LONG dx = static_cast<LONG>(latestWidth_) - frameSize.cx;
            const LONG dy = static_cast<LONG>(latestHeight_) - frameSize.cy;
            if (request.waitNewFrame && !resizeRetried && (dx != 0 || dy != 0))
            {
                // 大きさが変わる前に作られたフレームが、変わった後に届いた。変わった後のフレームも続けて届くので、もう 1 つだけ待つ
                resizeRetried = true;
                requestedBase = frameCount_;
                waitDeadline = std::min(requestedDeadline, std::chrono::steady_clock::now() + kResizeFrameWait);
                continue;
            }
            // リサイズが続いていると、それでも大きさが違うことがある。クライアント領域の四辺から枠の外側までの幅はリサイズしても
            // 変わらないので、大きさの差だけ補正して、フレームが作られた時点のクライアント領域にする (静止していれば差は 0)
            clientSize.cx += dx;
            clientSize.cy += dy;
            break;
        }

        D3D11_BOX box{0, 0, 0, latestWidth_, latestHeight_, 1};
        if (request.region == WGC_REGION_CLIENT)
        {
            const LONG left = std::clamp<LONG>(clientOffset.x, 0, static_cast<LONG>(latestWidth_));
            const LONG top = std::clamp<LONG>(clientOffset.y, 0, static_cast<LONG>(latestHeight_));
            const LONG right = std::clamp<LONG>(clientOffset.x + clientSize.cx, left, static_cast<LONG>(latestWidth_));
            const LONG bottom = std::clamp<LONG>(clientOffset.y + clientSize.cy, top, static_cast<LONG>(latestHeight_));
            box = {static_cast<UINT>(left), static_cast<UINT>(top), 0, static_cast<UINT>(right), static_cast<UINT>(bottom), 1};
        }
        const UINT width = box.right - box.left;
        const UINT height = box.bottom - box.top;
        if (width == 0 || height == 0)
        {
            image.SetError(WGC_STATUS_EMPTY_REGION, S_OK);
            return;
        }

        // 先読み済みで最新・同じ範囲ならそれを使う (コピーは発行済みなので、終わっていれば Map は待たない)
        if (!ready_ || readyFrame_ != frameCount_ || !SameBox(readyBox_, box))
            StageReady(box);
        auto staging = std::move(ready_);
        const float whiteScale = readyWhiteScale_;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        HRESULT hr = device_->Context()->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr))
        {
            if (IsDeviceLostHResult(hr) || IsDeviceLostHResult(device_->Device()->GetDeviceRemovedReason()))
            {
                MarkDeviceLost(hr);
                image.SetError(WGC_STATUS_DEVICE_LOST, hr);
            }
            else
            {
                device_->ReturnStaging(std::move(staging));
                image.SetError(StatusFromHResult(hr), hr);
            }
            return;
        }

        // ここから先は image の破棄時に Unmap される
        image.device = device_;
        image.staging = std::move(staging);
        image.sourceFormat = sourceFormat;
        image.sourceData = static_cast<const uint8_t*>(mapped.pData);
        image.sourcePitch = mapped.RowPitch;
        image.sdrWhiteScale = whiteScale; // このフレームが合成されたときの SDR 白レベル
        image.width = width;
        image.height = height;
        image.format = request.format;
        image.source = weak_from_this();
        image.SetError(WGC_STATUS_OK, S_OK);

        // この時刻までは、新しいフレームの到着時と画像の解放時に同じ範囲 (readyBox_) を先読みする
        stageUntil_ = std::chrono::steady_clock::now() + kStageAfterCapture;
    }

    void CaptureSource::OnImageReleased()
    {
        std::lock_guard lock(device_->Mutex());
        if (stopped_ || deviceLost_ || !latest_ || std::chrono::steady_clock::now() >= stageUntil_)
            return;
        if (ready_ && readyFrame_ == frameCount_)
            return; // 先読み済み
        if (readyBox_.right > latestWidth_ || readyBox_.bottom > latestHeight_)
            return;
        try
        {
            StageReady(readyBox_);
        }
        catch (...)
        {
            device_->ReturnStaging(std::move(ready_)); // 先読みできなくても Capture 時にコピーする
        }
    }

    void CaptureSource::StageReady(const D3D11_BOX& box)
    {
        const UINT width = box.right - box.left;
        const UINT height = box.bottom - box.top;
        if (ready_)
        {
            D3D11_TEXTURE2D_DESC d;
            ready_->GetDesc(&d);
            if (d.Width != width || d.Height != height)
                device_->ReturnStaging(std::move(ready_));
        }
        if (!ready_)
            ready_ = device_->AcquireStaging(width, height, textureFormat_);
        device_->Context()->CopySubresourceRegion(ready_.get(), 0, 0, 0, 0, latest_.get(), 0, &box);
        device_->Context()->Flush(); // 次の Map までにコピーを進めておく
        readyBox_ = box;
        readyFrame_ = frameCount_;
        readyWhiteScale_ = latestWhiteScale_;
    }
}
