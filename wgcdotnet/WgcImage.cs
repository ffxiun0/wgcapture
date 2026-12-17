using System;
using System.Runtime.InteropServices;

namespace wgcdotnet
{
    /// <summary>キャプチャした画像 (WGC_Image のラッパー)</summary>
    public sealed class WgcImage : IDisposable
    {
        private readonly WgcImageHandle handle;

        internal WgcImage(WgcImageHandle handle)
        {
            this.handle = handle;
        }

        /// <summary>ピクセル形式</summary>
        public WgcFormat Format => (WgcFormat)NativeMethods.WGC_Image_GetFormat(handle);

        /// <summary>幅 (ピクセル)</summary>
        public int Width => (int)NativeMethods.WGC_Image_GetWidth(handle);

        /// <summary>高さ (ピクセル)</summary>
        public int Height => (int)NativeMethods.WGC_Image_GetHeight(handle);

        /// <summary>行間隔を詰めたときの 1 行のバイト数 (Width × 1 ピクセルのバイト数)</summary>
        public int MinStride => Width * Format.BytesPerPixel();

        /// <summary>dst (行間隔 dstStride バイト、全体 dstSize バイト) へピクセルデータをコピーする</summary>
        /// <exception cref="WgcException">コピーに失敗した (行間隔やバッファが小さいなど)</exception>
        public void CopyTo(IntPtr dst, int dstStride, int dstSize)
        {
            if (dstStride < 0)
                throw new ArgumentOutOfRangeException(nameof(dstStride));
            if (dstSize < 0)
                throw new ArgumentOutOfRangeException(nameof(dstSize));
            var status = (WgcStatus)NativeMethods.WGC_Image_CopyTo(handle, dst, (uint)dstStride, (uint)dstSize);
            if (status != WgcStatus.Ok)
                throw WgcException.Create(status);
        }

        /// <summary>dst (行間隔 dstStride バイト) へピクセルデータをコピーする</summary>
        /// <exception cref="WgcException">コピーに失敗した (行間隔やバッファが小さいなど)</exception>
        public void CopyTo(byte[] dst, int dstStride)
        {
            if (dst == null)
                throw new ArgumentNullException(nameof(dst));
            var pin = GCHandle.Alloc(dst, GCHandleType.Pinned);
            try
            {
                CopyTo(pin.AddrOfPinnedObject(), dstStride, dst.Length);
            }
            finally
            {
                pin.Free();
            }
        }

        /// <summary>画像を解放する</summary>
        public void Dispose() => handle.Dispose();
    }
}
