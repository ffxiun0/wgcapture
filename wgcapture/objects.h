#pragma once

// 公開ハンドル (WGC_Session / WGC_Image) の実体

#include "wgcapture.h"
#include "gpu_device.h"
#include "pixel_convert.h"

namespace wgcapture
{
    class CaptureSource;
}

struct WGC_Session
{
    // 作成に失敗した場合 source は空で、createStatus / createHResult に理由が入る
    std::shared_ptr<wgcapture::CaptureSource> source;
    DWORD createStatus = WGC_STATUS_OK;
    HRESULT createHResult = S_OK;
};

struct WGC_Image
{
    DWORD status = WGC_STATUS_OK;
    HRESULT hresult = S_OK;
    DWORD format = 0;  // 呼び出し元が要求した形式
    UINT width = 0;
    UINT height = 0;

    // 読み出したフレーム。staging を Map したメモリを指す。解放時に Unmap してプールへ戻す
    // Capture で設定した後は変更しない (CopyTo はロックなしで同時に呼べる)
    DWORD sourceFormat = 0; // WGC_FORMAT_BGRA8 または WGC_FORMAT_RGBA16F
    const uint8_t* sourceData = nullptr;
    UINT sourcePitch = 0;
    float sdrWhiteScale = 1.0f;
    std::shared_ptr<wgcapture::GpuDevice> device;
    winrt::com_ptr<ID3D11Texture2D> staging;
    // 作成元。解放後に次の先読みを始めてもらうために使う (WGC_Session 解放後は空になる)
    std::weak_ptr<wgcapture::CaptureSource> source;

    WGC_Image() = default;
    WGC_Image(const WGC_Image&) = delete;
    WGC_Image& operator=(const WGC_Image&) = delete;

    ~WGC_Image()
    {
        if (staging && device)
        {
            std::lock_guard lock(device->Mutex());
            device->Context()->Unmap(staging.get(), 0);
            device->ReturnStaging(std::move(staging));
        }
    }

    void SetError(DWORD s, HRESULT hr)
    {
        status = s;
        hresult = hr;
    }

    wgcapture::PixelSource Source() const
    {
        wgcapture::PixelSource s;
        s.format = sourceFormat;
        s.data = sourceData;
        s.pitch = sourcePitch;
        s.width = width;
        s.height = height;
        s.sdrWhiteScale = sdrWhiteScale;
        return s;
    }
};

namespace wgcapture
{
    // HRESULT からステータスコードへの変換
    DWORD StatusFromHResult(HRESULT hr);
}
