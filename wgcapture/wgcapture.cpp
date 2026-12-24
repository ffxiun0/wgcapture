#include "pch.h"
#include "wgcapture.h"
#include "capture_source.h"

using wgcapture::CaptureSource;

namespace
{
    constexpr DWORD kDefaultTimeoutMs = 1000;
    constexpr DWORD kKnownSessionFlags = WGC_SESSION_SHOW_BORDER | WGC_SESSION_CAPTURE_CURSOR | WGC_SESSION_HDR;
    constexpr DWORD kKnownCaptureFlags = WGC_CAPTURE_WAIT_NEW_FRAME;

    // メモリ不足でオブジェクトを確保できないときに返す静的オブジェクト (Release では解放しない)
    WGC_Session g_oomSession{nullptr, WGC_STATUS_OUT_OF_MEMORY, E_OUTOFMEMORY};
    WGC_Image g_oomImage;
    struct OomImageInit
    {
        OomImageInit() { g_oomImage.SetError(WGC_STATUS_OUT_OF_MEMORY, E_OUTOFMEMORY); }
    } g_oomImageInit;

    // 呼び出し元スレッドが COM 未初期化でも WinRT を使えるよう、プロセスに暗黙の MTA を用意する
    void EnsureMta()
    {
        static std::once_flag once;
        std::call_once(once, [] {
            CO_MTA_USAGE_COOKIE cookie{};
            (void)CoIncrementMTAUsage(&cookie); // 解放せずプロセス終了まで保持する
        });
    }

    // WinRT の呼び出しを、暗黙の MTA に属する一時スレッドで実行して完了を待つ。
    // 呼び出し元が STA で入力同期呼び出し (他スレッド・他プロセスからの SendMessage) を処理中だと、
    // COM の外部呼び出しが RPC_E_CANTCALLOUT_ININPUTSYNCCALL で失敗するため、呼び出し元スレッドでは行わない。
    // f が投げた例外は呼び出し元で再送出する
    template <class F>
    void RunOnMtaThread(F&& f)
    {
        EnsureMta();
        std::exception_ptr error;
        std::thread worker([&] {
            try
            {
                f();
            }
            catch (...)
            {
                error = std::current_exception();
            }
        });
        worker.join();
        if (error)
            std::rethrow_exception(error);
    }

    DWORD StatusFromException()
    {
        try
        {
            throw;
        }
        catch (const winrt::hresult_error& e)
        {
            return wgcapture::StatusFromHResult(e.code());
        }
        catch (const std::bad_alloc&)
        {
            return WGC_STATUS_OUT_OF_MEMORY;
        }
        catch (...)
        {
            return WGC_STATUS_ERROR;
        }
    }

    HRESULT HResultFromException()
    {
        try
        {
            throw;
        }
        catch (const winrt::hresult_error& e)
        {
            return e.code();
        }
        catch (const std::bad_alloc&)
        {
            return E_OUTOFMEMORY;
        }
        catch (...)
        {
            return E_FAIL;
        }
    }
}

namespace wgcapture
{
    DWORD StatusFromHResult(HRESULT hr)
    {
        switch (hr)
        {
        case S_OK:
            return WGC_STATUS_OK;
        case E_OUTOFMEMORY:
            return WGC_STATUS_OUT_OF_MEMORY;
        case E_INVALIDARG:
            return WGC_STATUS_INVALID_ARGUMENT;
        case DXGI_ERROR_DEVICE_REMOVED:
        case DXGI_ERROR_DEVICE_RESET:
        case DXGI_ERROR_DEVICE_HUNG:
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
            return WGC_STATUS_DEVICE_LOST;
        case HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE):
            return WGC_STATUS_INVALID_WINDOW;
        default:
            return WGC_STATUS_ERROR;
        }
    }
}

extern "C" DWORD WGC_CALL WGC_GetVersion(void)
{
    return WGC_API_VERSION;
}

extern "C" BOOL WGC_CALL WGC_IsSupported(void)
{
    try
    {
        bool supported = false;
        RunOnMtaThread([&] { supported = CaptureSource::IsSupported(); });
        return supported ? TRUE : FALSE;
    }
    catch (...)
    {
        return FALSE;
    }
}

extern "C" DWORD WGC_CALL WGC_WarmUp(void)
{
    try
    {
        DWORD status = WGC_STATUS_OK;
        RunOnMtaThread([&] {
            if (!CaptureSource::WarmUp())
                status = WGC_STATUS_NOT_SUPPORTED;
        });
        return status;
    }
    catch (...)
    {
        return StatusFromException();
    }
}

// ---------------------------------------------------------------- WGC_Session

extern "C" WGC_Session* WGC_CALL WGC_Session_CreateForWindow(HWND hwnd, const WGC_SessionOptions* options)
{
    auto session = new (std::nothrow) WGC_Session();
    if (!session)
        return &g_oomSession;

    auto fail = [&](DWORD status, HRESULT hr) {
        session->createStatus = status;
        session->createHResult = hr;
        return session;
    };

    try
    {
        wgcapture::SourceOptions so;
        if (options)
        {
            if (options->size < sizeof(WGC_SessionOptions) || (options->flags & ~kKnownSessionFlags) != 0)
                return fail(WGC_STATUS_INVALID_ARGUMENT, E_INVALIDARG);
            so.showBorder = (options->flags & WGC_SESSION_SHOW_BORDER) != 0;
            so.captureCursor = (options->flags & WGC_SESSION_CAPTURE_CURSOR) != 0;
            so.hdr = (options->flags & WGC_SESSION_HDR) != 0;
        }
        if (!hwnd || !IsWindow(hwnd))
            return fail(WGC_STATUS_INVALID_WINDOW, HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE));

        DWORD status = WGC_STATUS_OK;
        HRESULT hr = S_OK;
        RunOnMtaThread([&] {
            CaptureSource::KeepServiceWarm();
            if (!CaptureSource::IsSupported())
            {
                status = WGC_STATUS_NOT_SUPPORTED;
                hr = E_NOTIMPL;
                return;
            }
            session->source = CaptureSource::Create(hwnd, so, status, hr);
        });
        if (!session->source)
            return fail(status, hr);
    }
    catch (...)
    {
        return fail(StatusFromException(), HResultFromException());
    }
    return session;
}

extern "C" void WGC_CALL WGC_Session_Release(WGC_Session* session)
{
    if (!session || session == &g_oomSession)
        return;
    try
    {
        if (session->source)
            session->source->Close();
    }
    catch (...)
    {
    }
    delete session;
}

extern "C" DWORD WGC_CALL WGC_Session_GetStatus(WGC_Session* session)
{
    if (!session)
        return WGC_STATUS_INVALID_ARGUMENT;
    if (session->createStatus != WGC_STATUS_OK || !session->source)
        return session->createStatus;
    try
    {
        return session->source->Status();
    }
    catch (...)
    {
        return StatusFromException();
    }
}

extern "C" HRESULT WGC_CALL WGC_Session_GetHResult(WGC_Session* session)
{
    if (!session)
        return E_INVALIDARG;
    if (session->createStatus != WGC_STATUS_OK || !session->source)
        return session->createHResult;
    try
    {
        return session->source->LastHResult();
    }
    catch (...)
    {
        return HResultFromException();
    }
}

extern "C" WGC_Image* WGC_CALL WGC_Session_Capture(WGC_Session* session, const WGC_CaptureOptions* options)
{
    auto image = new (std::nothrow) WGC_Image();
    if (!image)
        return &g_oomImage;

    try
    {
        if (!session)
        {
            image->SetError(WGC_STATUS_INVALID_ARGUMENT, E_INVALIDARG);
            return image;
        }
        if (session->createStatus != WGC_STATUS_OK || !session->source)
        {
            image->SetError(session->createStatus, session->createHResult);
            return image;
        }

        wgcapture::CaptureRequest req;
        req.timeoutMs = kDefaultTimeoutMs;
        if (options)
        {
            if (options->size < sizeof(WGC_CaptureOptions) ||
                options->region > WGC_REGION_CLIENT ||
                options->format > WGC_FORMAT_RGBA16F ||
                (options->flags & ~kKnownCaptureFlags) != 0)
            {
                image->SetError(WGC_STATUS_INVALID_ARGUMENT, E_INVALIDARG);
                return image;
            }
            req.region = options->region;
            req.format = options->format == WGC_FORMAT_DEFAULT ? WGC_FORMAT_BGRA8 : options->format;
            req.waitNewFrame = (options->flags & WGC_CAPTURE_WAIT_NEW_FRAME) != 0;
            if (options->timeoutMs != 0)
                req.timeoutMs = options->timeoutMs;
        }
        session->source->Capture(req, *image);
    }
    catch (...)
    {
        // 例外は Map 前にしか起きないので image はデータを持っていない
        image->SetError(StatusFromException(), HResultFromException());
    }
    return image;
}

// ---------------------------------------------------------------- WGC_Image

extern "C" void WGC_CALL WGC_Image_Release(WGC_Image* image)
{
    if (!image || image == &g_oomImage)
        return;
    std::shared_ptr<CaptureSource> source = image->source.lock();
    delete image; // Unmap してステージングをプールへ戻す
    if (source)
    {
        try
        {
            source->OnImageReleased(); // 次の Capture に備えた先読み
        }
        catch (...)
        {
        }
    }
}

extern "C" DWORD WGC_CALL WGC_Image_GetStatus(WGC_Image* image)
{
    return image ? image->status : WGC_STATUS_INVALID_ARGUMENT;
}

extern "C" HRESULT WGC_CALL WGC_Image_GetHResult(WGC_Image* image)
{
    return image ? image->hresult : E_INVALIDARG;
}

extern "C" DWORD WGC_CALL WGC_Image_GetFormat(WGC_Image* image)
{
    return image ? image->format : 0;
}

extern "C" DWORD WGC_CALL WGC_Image_GetWidth(WGC_Image* image)
{
    return image ? image->width : 0;
}

extern "C" DWORD WGC_CALL WGC_Image_GetHeight(WGC_Image* image)
{
    return image ? image->height : 0;
}

extern "C" DWORD WGC_CALL WGC_Image_CopyTo(WGC_Image* image, void* dst, DWORD dstStride, DWORD dstSize)
{
    if (!image || !dst)
        return WGC_STATUS_INVALID_ARGUMENT;
    if (image->status != WGC_STATUS_OK || !image->sourceData)
        return image->status != WGC_STATUS_OK ? image->status : WGC_STATUS_ERROR;

    const uint64_t rowBytes = static_cast<uint64_t>(image->width) * wgcapture::BytesPerPixel(image->format);
    if (rowBytes == 0 || dstStride < rowBytes)
        return WGC_STATUS_INVALID_ARGUMENT;
    const uint64_t required = static_cast<uint64_t>(dstStride) * (image->height - 1) + rowBytes;
    if (dstSize < required)
        return WGC_STATUS_BUFFER_TOO_SMALL;

    try
    {
        // dst へ直接変換する (中間バッファなし)。画像は Capture 後に変化しないのでロックは不要
        if (!wgcapture::ConvertPixels(image->Source(), image->format, static_cast<uint8_t*>(dst), dstStride))
            return WGC_STATUS_ERROR;
    }
    catch (...)
    {
        return StatusFromException();
    }
    return WGC_STATUS_OK;
}
