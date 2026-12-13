using System;
using System.IO;
using System.Text;

namespace wgcapp
{
    /// <summary>
    /// RGBA16F (scRGB リニア、乗算済みアルファ) の画像を OpenEXR (シングルパート、スキャンライン、非圧縮) で保存する。
    /// OpenEXR のファイル形式仕様に沿って自前で書き出す。チャンネルはすべて HALF で、値は変換せずそのまま書く
    /// (EXR もリニアで乗算済みアルファを前提とするため)
    /// </summary>
    internal static class ExrWriter
    {
        private const int Magic = 20000630;       // 76 2f 31 01
        private const int Version = 2;            // バージョン 2、フラグなし (シングルパート、スキャンライン)
        private const int PixelTypeHalf = 1;
        private const byte NoCompression = 0;
        private const byte IncreasingY = 0;

        // ファイル内のチャンネルは名前順に並べる決まり。値は RGBA16F の 1 ピクセル内での位置 (half 単位)
        private static readonly string[] ChannelNames = { "A", "B", "G", "R" };
        private static readonly int[] ChannelOffsets = { 3, 2, 1, 0 };

        /// <param name="src">RGBA16F の画素 (1 ピクセル 8 バイト、リトルエンディアン)</param>
        /// <param name="srcStride">src の 1 行のバイト数</param>
        public static void Save(string path, byte[] src, int srcStride, int width, int height)
        {
            if (width <= 0 || height <= 0)
                throw new ArgumentOutOfRangeException(nameof(width));
            if (srcStride < width * 8 || src.Length < (long)srcStride * (height - 1) + width * 8)
                throw new ArgumentException("画素データが足りません", nameof(src));

            using (var stream = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None))
            using (var w = new BinaryWriter(stream, Encoding.ASCII)) // BinaryWriter は常にリトルエンディアン
            {
                w.Write(Magic);
                w.Write(Version);
                WriteHeader(w, width, height);

                // オフセット表: 各スキャンライン (非圧縮では 1 行 = 1 ブロック) のファイル先頭からの位置
                int lineBytes = width * 2 * ChannelNames.Length;
                long blockSize = 4 + 4 + lineBytes; // y 座標 + データサイズ + 画素
                long firstBlock = stream.Position + 8L * height;
                for (int y = 0; y < height; y++)
                    w.Write((ulong)(firstBlock + blockSize * y));

                // 各行: y、データサイズ、チャンネルごとに 1 行分の half を並べたもの
                var line = new byte[lineBytes];
                for (int y = 0; y < height; y++)
                {
                    int rowStart = y * srcStride;
                    int d = 0;
                    for (int c = 0; c < ChannelNames.Length; c++)
                    {
                        int s = rowStart + ChannelOffsets[c] * 2;
                        for (int x = 0; x < width; x++, s += 8, d += 2)
                        {
                            line[d] = src[s];
                            line[d + 1] = src[s + 1];
                        }
                    }
                    w.Write(y);
                    w.Write(lineBytes);
                    w.Write(line);
                }
            }
        }

        private static void WriteHeader(BinaryWriter w, int width, int height)
        {
            // channels (chlist): 名前\0、型 (int)、pLinear (byte)、予約 3 バイト、xSampling、ySampling。最後に \0
            int chlistSize = 1;
            foreach (var name in ChannelNames)
                chlistSize += name.Length + 1 + 16;
            WriteAttributeHeader(w, "channels", "chlist", chlistSize);
            foreach (var name in ChannelNames)
            {
                WriteString(w, name);
                w.Write(PixelTypeHalf);
                w.Write((byte)0);
                w.Write(new byte[3]);
                w.Write(1);
                w.Write(1);
            }
            w.Write((byte)0);

            WriteAttributeHeader(w, "compression", "compression", 1);
            w.Write(NoCompression);

            WriteAttributeHeader(w, "dataWindow", "box2i", 16);
            WriteBox(w, width, height);
            WriteAttributeHeader(w, "displayWindow", "box2i", 16);
            WriteBox(w, width, height);

            WriteAttributeHeader(w, "lineOrder", "lineOrder", 1);
            w.Write(IncreasingY);

            WriteAttributeHeader(w, "pixelAspectRatio", "float", 4);
            w.Write(1.0f);

            WriteAttributeHeader(w, "screenWindowCenter", "v2f", 8);
            w.Write(0.0f);
            w.Write(0.0f);

            WriteAttributeHeader(w, "screenWindowWidth", "float", 4);
            w.Write(1.0f);

            // scRGB の原色と白色点 (Rec.709 / sRGB と同じ、D65)。EXR の既定値と同じだが明示しておく
            WriteAttributeHeader(w, "chromaticities", "chromaticities", 32);
            w.Write(0.6400f); w.Write(0.3300f);   // 赤
            w.Write(0.3000f); w.Write(0.6000f);   // 緑
            w.Write(0.1500f); w.Write(0.0600f);   // 青
            w.Write(0.3127f); w.Write(0.3290f);   // 白

            // RGB (1,1,1) の輝度 (cd/m²)。scRGB では 1.0 = 80 nit
            WriteAttributeHeader(w, "whiteLuminance", "float", 4);
            w.Write(80.0f);

            w.Write((byte)0); // ヘッダーの終わり
        }

        private static void WriteAttributeHeader(BinaryWriter w, string name, string type, int size)
        {
            WriteString(w, name);
            WriteString(w, type);
            w.Write(size);
        }

        private static void WriteBox(BinaryWriter w, int width, int height)
        {
            w.Write(0);
            w.Write(0);
            w.Write(width - 1);
            w.Write(height - 1);
        }

        private static void WriteString(BinaryWriter w, string s)
        {
            w.Write(Encoding.ASCII.GetBytes(s));
            w.Write((byte)0);
        }
    }
}
