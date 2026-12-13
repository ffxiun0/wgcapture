#pragma once

// ピクセル形式の変換 (CPU)

#include "wgcapture.h"

namespace wgcapture
{
    // 1 ピクセルのバイト数 (未知の形式は 0)
    UINT BytesPerPixel(DWORD format);

    // 変換元 (GPU から読み出したフレーム)
    struct PixelSource
    {
        DWORD format = WGC_FORMAT_BGRA8; // WGC_FORMAT_BGRA8 または WGC_FORMAT_RGBA16F
        const uint8_t* data = nullptr;
        UINT pitch = 0;
        UINT width = 0;
        UINT height = 0;
        float sdrWhiteScale = 1.0f;      // RGBA16F → 8bit 変換時、この値を 1.0 (白) とみなす
    };

    // src を dstFormat に変換して dst (行間隔 dstStride) へ書き込む。
    // 変換できない組み合わせ (BGRA8 → RGBA16F) は false
    bool ConvertPixels(const PixelSource& src, DWORD dstFormat, uint8_t* dst, size_t dstStride);

    // 変換が可能な組み合わせか
    bool CanConvert(DWORD srcFormat, DWORD dstFormat);

    // ウィンドウが表示されているモニターの SDR 白レベル (scRGB での値、80 nit = 1.0)。取得できなければ 1.0
    float GetSdrWhiteScale(HWND hwnd);
}
