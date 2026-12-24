#include "pch.h"
#include "pixel_convert.h"

#include <array>
#include <cmath>
#include <limits>

namespace wgcapture
{
    namespace
    {
        // IEEE 754 半精度 → 単精度
        float HalfToFloat(uint16_t h)
        {
            const uint32_t sign = (h >> 15) & 1u;
            const uint32_t exp = (h >> 10) & 0x1Fu;
            const uint32_t mant = h & 0x3FFu;
            float v;
            if (exp == 0)
                v = std::ldexp(static_cast<float>(mant), -24); // 非正規化数
            else if (exp == 31)
                v = mant ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
            else
                v = std::ldexp(static_cast<float>(mant | 0x400u), static_cast<int>(exp) - 25);
            return sign ? -v : v;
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

        // 半精度の値 (65536 通り) → 8bit の変換表
        struct HalfTable
        {
            float scale = 0.0f;
            std::array<uint8_t, 65536> color{}; // scale で割って sRGB ガンマ
            std::array<uint8_t, 65536> alpha{}; // そのまま 0〜1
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
        const uint8_t* c = table->color.data();
        const uint8_t* a = table->alpha.data();
        switch (dstFormat)
        {
        case WGC_FORMAT_BGRA8:
            ConvertRows<8, 4>(src, dst, dstStride, [=](const uint8_t* s, uint8_t* d) {
                d[0] = c[Load16(s + 4)];
                d[1] = c[Load16(s + 2)];
                d[2] = c[Load16(s + 0)];
                d[3] = a[Load16(s + 6)];
            });
            break;
        case WGC_FORMAT_RGBA8:
            ConvertRows<8, 4>(src, dst, dstStride, [=](const uint8_t* s, uint8_t* d) {
                d[0] = c[Load16(s + 0)];
                d[1] = c[Load16(s + 2)];
                d[2] = c[Load16(s + 4)];
                d[3] = a[Load16(s + 6)];
            });
            break;
        case WGC_FORMAT_BGR24:
            ConvertRows<8, 3>(src, dst, dstStride, [=](const uint8_t* s, uint8_t* d) {
                d[0] = c[Load16(s + 4)];
                d[1] = c[Load16(s + 2)];
                d[2] = c[Load16(s + 0)];
            });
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
