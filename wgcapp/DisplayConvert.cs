using System;

namespace wgcapp
{
    /// <summary>
    /// GDI+ で直接扱えない形式 (RGBA8 / RGBA16F) を、表示用に BGRA (Format32bppArgb) へ変換する。
    /// DLL が返すデータの中身を確認するためのもので、速度は重視しない
    /// </summary>
    internal static class DisplayConvert
    {
        // 半精度の値 (65536 通り) → sRGB 8bit。scRGB の 1.0 を白とし、0〜1 に切り詰める
        private static byte[] halfToSrgb;
        private static byte[] halfToAlpha;

        public static void Rgba8ToBgra(byte[] src, int srcStride, IntPtr dst, int dstStride, int width, int height)
        {
            var row = new byte[width * 4];
            for (int y = 0; y < height; y++)
            {
                int s = y * srcStride;
                for (int x = 0; x < width; x++, s += 4)
                {
                    int d = x * 4;
                    row[d + 0] = src[s + 2];
                    row[d + 1] = src[s + 1];
                    row[d + 2] = src[s + 0];
                    row[d + 3] = src[s + 3];
                }
                System.Runtime.InteropServices.Marshal.Copy(row, 0, dst + y * dstStride, row.Length);
            }
        }

        public static void Rgba16fToBgra(byte[] src, int srcStride, IntPtr dst, int dstStride, int width, int height)
        {
            EnsureTables();
            var row = new byte[width * 4];
            for (int y = 0; y < height; y++)
            {
                int s = y * srcStride;
                for (int x = 0; x < width; x++, s += 8)
                {
                    int d = x * 4;
                    row[d + 0] = halfToSrgb[BitConverter.ToUInt16(src, s + 4)];
                    row[d + 1] = halfToSrgb[BitConverter.ToUInt16(src, s + 2)];
                    row[d + 2] = halfToSrgb[BitConverter.ToUInt16(src, s + 0)];
                    row[d + 3] = halfToAlpha[BitConverter.ToUInt16(src, s + 6)];
                }
                System.Runtime.InteropServices.Marshal.Copy(row, 0, dst + y * dstStride, row.Length);
            }
        }

        /// <summary>RGBA16F の 1 ピクセル (R,G,B,A) を float で読む</summary>
        public static float[] ReadHalfPixel(byte[] src, int offset)
        {
            return new[]
            {
                HalfToFloat(BitConverter.ToUInt16(src, offset)),
                HalfToFloat(BitConverter.ToUInt16(src, offset + 2)),
                HalfToFloat(BitConverter.ToUInt16(src, offset + 4)),
                HalfToFloat(BitConverter.ToUInt16(src, offset + 6)),
            };
        }

        private static void EnsureTables()
        {
            if (halfToSrgb != null)
                return;
            var color = new byte[65536];
            var alpha = new byte[65536];
            for (int i = 0; i < 65536; i++)
            {
                float v = HalfToFloat((ushort)i);
                if (float.IsNaN(v))
                    v = 0;
                float c = Math.Min(Math.Max(v, 0f), 1f);
                float srgb = c <= 0.0031308f ? c * 12.92f : 1.055f * (float)Math.Pow(c, 1 / 2.4) - 0.055f;
                color[i] = (byte)(srgb * 255f + 0.5f);
                alpha[i] = (byte)(Math.Min(Math.Max(v, 0f), 1f) * 255f + 0.5f);
            }
            halfToAlpha = alpha;
            halfToSrgb = color;
        }

        private static float HalfToFloat(ushort h)
        {
            int exp = (h >> 10) & 0x1F;
            int mant = h & 0x3FF;
            float v;
            if (exp == 0)
                v = mant * (float)Math.Pow(2, -24);
            else if (exp == 31)
                v = mant != 0 ? float.NaN : float.PositiveInfinity;
            else
                v = (mant | 0x400) * (float)Math.Pow(2, exp - 25);
            return (h & 0x8000) != 0 ? -v : v;
        }
    }
}
