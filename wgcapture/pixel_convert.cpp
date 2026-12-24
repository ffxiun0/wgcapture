#include "pch.h"
#include "pixel_convert.h"

#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace wgcapture
{
    namespace
    {
        // IEEE 754 半精度 → 単精度
        float HalfToFloat(uint16_t h)
        {
            const uint32_t exp = (h >> 10) & 0x1Fu;
            const uint32_t mant = h & 0x3FFu;
            float v;
            if (exp == 0)
                v = static_cast<float>(mant) * (1.0f / 16777216.0f); // 非正規化数 (2^-24 単位)
            else // 指数のバイアスを 15 から 127 に直す。31 は無限大・NaN
                v = std::bit_cast<float>((exp == 31 ? 255u : exp + 112u) << 23 | mant << 13);
            return h & 0x8000u ? -v : v;
        }

        uint8_t ToByte(float v)
        {
            if (!(v > 0.0f)) // NaN もここで 0
                return 0;
            if (v >= 1.0f)
                return 255;
            return static_cast<uint8_t>(v * 255.0f + 0.5f);
        }

        float LinearToSrgb(float v)
        {
            return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
        }

        constexpr uint16_t kHalfOne = 0x3C00;      // 半精度の 1.0
        constexpr uint16_t kHalfInfinity = 0x7C00; // これより大きい正の値は NaN

        // 半精度の値 (65536 通り) → 8bit の変換表
        struct HalfTable
        {
            static constexpr uint32_t kGammaSteps = 16384;

            float scale = 0.0f;
            std::array<uint8_t, 65536> color{}; // scale で割って sRGB ガンマ (不透明な画素用)
            std::array<uint8_t, 65536> alpha{}; // そのまま 0〜1
            std::array<float, kGammaSteps + 1> gamma{}; // リニアの 0〜1 を kGammaSteps 等分した値 → sRGB ガンマ (半透明の画素用)

            // 半透明の画素の色を変換する。フレームの色は乗算済みアルファなので、アルファで割って元の色に戻してからガンマをかけ、
            // もう一度アルファをかける (乗算済みのままガンマをかけると色がアルファを超え、合成したときに明るくなる)
            // inverse は 1 / (scale * a)
            uint8_t Translucent(uint16_t half, float a, float inverse) const
            {
                if (half == 0 || half > kHalfInfinity) // 0、負の値、NaN
                    return 0;
                const float v = std::min(HalfToFloat(half) * inverse, 1.0f);
                return static_cast<uint8_t>(gamma[static_cast<uint32_t>(v * kGammaSteps + 0.5f)] * a * 255.0f + 0.5f);
            }
        };

        // 直近に使った変換表を使い回す (SDR 白レベルが変わったときだけ作り直す)
        std::shared_ptr<const HalfTable> GetHalfTable(float scale)
        {
            static std::mutex mutex;
            static std::shared_ptr<const HalfTable> cached;
            std::lock_guard lock(mutex);
            if (cached && cached->scale == scale)
                return cached;
            auto t = std::make_shared<HalfTable>();
            t->scale = scale;
            const float inv = 1.0f / scale;
            for (uint32_t i = 0; i < 65536; ++i)
            {
                const float v = HalfToFloat(static_cast<uint16_t>(i));
                t->color[i] = ToByte(std::isnan(v) ? 0.0f : LinearToSrgb(std::clamp(v * inv, 0.0f, 1.0f)));
                t->alpha[i] = ToByte(v);
            }
            for (uint32_t i = 0; i <= HalfTable::kGammaSteps; ++i)
                t->gamma[i] = std::min(LinearToSrgb(static_cast<float>(i) / HalfTable::kGammaSteps), 1.0f);
            cached = t;
            return cached;
        }

        // 1 行ずつ変換する。Pixel は (src, dst) を受け取り 1 ピクセル変換する関数
        template <UINT SrcBpp, UINT DstBpp, class Pixel>
        void ConvertRows(const PixelSource& src, uint8_t* dst, size_t dstStride, Pixel pixel)
        {
            for (UINT y = 0; y < src.height; ++y)
            {
                const uint8_t* s = src.data + static_cast<size_t>(y) * src.pitch;
                uint8_t* d = dst + static_cast<size_t>(y) * dstStride;
                for (UINT x = 0; x < src.width; ++x, s += SrcBpp, d += DstBpp)
                    pixel(s, d);
            }
        }

        uint16_t Load16(const uint8_t* p)
        {
            uint16_t v;
            std::memcpy(&v, p, 2);
            return v;
        }

        void Store32(uint8_t* p, uint32_t v)
        {
            std::memcpy(p, &v, 4);
        }

        // RGBA16F → 8bit を 1 ピクセル変換する。R / G / B は出力の 1 ピクセル内での位置。DstBpp が 4 なら 4 バイト目にアルファを入れる
        template <UINT DstBpp, UINT R, UINT G, UINT B>
        void ConvertHalfPixel(const uint8_t* s, uint8_t* d, const HalfTable& table)
        {
            const uint16_t a = Load16(s + 6);
            if (a >= kHalfOne && a <= kHalfInfinity) // 不透明
            {
                d[R] = table.color[Load16(s + 0)];
                d[G] = table.color[Load16(s + 2)];
                d[B] = table.color[Load16(s + 4)];
            }
            else if (a > 0 && a < kHalfOne)
            {
                const float alpha = HalfToFloat(a);
                const float inverse = 1.0f / (table.scale * alpha);
                d[R] = table.Translucent(Load16(s + 0), alpha, inverse);
                d[G] = table.Translucent(Load16(s + 2), alpha, inverse);
                d[B] = table.Translucent(Load16(s + 4), alpha, inverse);
            }
            else // 透明 (負の値や NaN も)
            {
                d[R] = d[G] = d[B] = 0;
            }
            if constexpr (DstBpp == 4)
                d[3] = table.alpha[a];
        }

        // RGBA16F → 8bit。ほとんどの画素は不透明なので、kBlock 画素ごとにまとめて調べ、
        // すべて不透明 (アルファがちょうど 1.0) なら画素ごとの分岐をせずに変換する
        template <UINT DstBpp, UINT R, UINT G, UINT B>
        void ConvertHalfRows(const PixelSource& src, uint8_t* dst, size_t dstStride, const HalfTable& table)
        {
            constexpr UINT kBlock = 8;
            const uint8_t* c = table.color.data();
            const auto color = [c](const uint8_t* s) {
                return static_cast<uint32_t>(c[Load16(s + 0)]) << (R * 8) |
                       static_cast<uint32_t>(c[Load16(s + 2)]) << (G * 8) |
                       static_cast<uint32_t>(c[Load16(s + 4)]) << (B * 8);
            };
            for (UINT y = 0; y < src.height; ++y)
            {
                const uint8_t* s = src.data + static_cast<size_t>(y) * src.pitch;
                uint8_t* d = dst + static_cast<size_t>(y) * dstStride;
                UINT x = 0;
                for (; src.width - x >= kBlock; x += kBlock, s += kBlock * 8, d += kBlock * DstBpp)
                {
                    uint32_t notOpaque = 0;
                    for (UINT i = 0; i < kBlock; ++i)
                        notOpaque |= Load16(s + i * 8 + 6) ^ kHalfOne;
                    if (notOpaque)
                    {
                        for (UINT i = 0; i < kBlock; ++i)
                            ConvertHalfPixel<DstBpp, R, G, B>(s + i * 8, d + i * DstBpp, table);
                    }
                    else if constexpr (DstBpp == 4)
                    {
                        for (UINT i = 0; i < kBlock; ++i)
                            Store32(d + i * 4, color(s + i * 8) | 0xFF000000u);
                    }
                    else
                    {
                        // 4 バイトずつ書き、余分な 1 バイトは次の画素で上書きする。最後の画素だけは、ブロックの外に書かないよう 3 バイトにする
                        for (UINT i = 0; i < kBlock - 1; ++i)
                            Store32(d + i * 3, color(s + i * 8));
                        const uint32_t last = color(s + (kBlock - 1) * 8);
                        std::memcpy(d + (kBlock - 1) * 3, &last, 3);
                    }
                }
                for (; x < src.width; ++x, s += 8, d += DstBpp)
                    ConvertHalfPixel<DstBpp, R, G, B>(s, d, table);
            }
        }
    }

    UINT BytesPerPixel(DWORD format)
    {
        switch (format)
        {
        case WGC_FORMAT_BGRA8:
        case WGC_FORMAT_RGBA8:
            return 4;
        case WGC_FORMAT_BGR24:
            return 3;
        case WGC_FORMAT_RGBA16F:
            return 8;
        default:
            return 0;
        }
    }

    bool CanConvert(DWORD srcFormat, DWORD dstFormat)
    {
        if (BytesPerPixel(dstFormat) == 0)
            return false;
        if (srcFormat == dstFormat)
            return true;
        if (srcFormat == WGC_FORMAT_BGRA8)
            return dstFormat != WGC_FORMAT_RGBA16F;
        return srcFormat == WGC_FORMAT_RGBA16F;
    }

    bool ConvertPixels(const PixelSource& src, DWORD dstFormat, uint8_t* dst, size_t dstStride)
    {
        if (!CanConvert(src.format, dstFormat))
            return false;

        if (src.format == dstFormat)
        {
            const size_t rowBytes = static_cast<size_t>(src.width) * BytesPerPixel(dstFormat);
            // 行末に余白があるときは行ごとにコピーする (dst が大きな画像の一部のとき、余白は隣の画素なので書き込まない)
            if (dstStride == src.pitch && dstStride == rowBytes)
            {
                std::memcpy(dst, src.data, rowBytes * src.height);
            }
            else
            {
                for (UINT y = 0; y < src.height; ++y)
                    std::memcpy(dst + y * dstStride, src.data + static_cast<size_t>(y) * src.pitch, rowBytes);
            }
            return true;
        }

        if (src.format == WGC_FORMAT_BGRA8)
        {
            if (dstFormat == WGC_FORMAT_RGBA8)
            {
                ConvertRows<4, 4>(src, dst, dstStride, [](const uint8_t* s, uint8_t* d) {
                    d[0] = s[2];
                    d[1] = s[1];
                    d[2] = s[0];
                    d[3] = s[3];
                });
            }
            else // BGR24
            {
                ConvertRows<4, 3>(src, dst, dstStride, [](const uint8_t* s, uint8_t* d) {
                    d[0] = s[0];
                    d[1] = s[1];
                    d[2] = s[2];
                });
            }
            return true;
        }

        // RGBA16F → 8bit
        auto table = GetHalfTable(src.sdrWhiteScale > 0.0f ? src.sdrWhiteScale : 1.0f);
        switch (dstFormat)
        {
        case WGC_FORMAT_BGRA8:
            ConvertHalfRows<4, 2, 1, 0>(src, dst, dstStride, *table);
            break;
        case WGC_FORMAT_RGBA8:
            ConvertHalfRows<4, 0, 1, 2>(src, dst, dstStride, *table);
            break;
        case WGC_FORMAT_BGR24:
            ConvertHalfRows<3, 2, 1, 0>(src, dst, dstStride, *table);
            break;
        default:
            return false;
        }
        return true;
    }

    float GetSdrWhiteScale(HWND hwnd)
    {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
            return 1.0f;

        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
            return 1.0f;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
            return 1.0f;

        for (UINT32 i = 0; i < pathCount; ++i)
        {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            source.header.size = sizeof(source);
            source.header.adapterId = paths[i].sourceInfo.adapterId;
            source.header.id = paths[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, mi.szDevice) != 0)
                continue;

            DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
            white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
            white.header.size = sizeof(white);
            white.header.adapterId = paths[i].targetInfo.adapterId;
            white.header.id = paths[i].targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS && white.SDRWhiteLevel > 0)
                return static_cast<float>(white.SDRWhiteLevel) / 1000.0f; // 1000 = 80 nit
            break;
        }
        return 1.0f;
    }
}
