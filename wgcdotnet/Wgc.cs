using System;
using System.Runtime.InteropServices;

namespace wgcdotnet
{
    /// <summary>wgcapture.dll 全体に関する関数</summary>
    public static class Wgc
    {
        /// <summary>wgcapture.dll の API バージョン (上位 16bit がメジャー、下位 16bit がマイナー)</summary>
        /// <exception cref="DllNotFoundException">wgcapture.dll が見つからない</exception>
        public static uint GetVersion() => NativeMethods.WGC_GetVersion();

        /// <summary>この環境で Windows Graphics Capture を利用できるか</summary>
        /// <exception cref="DllNotFoundException">wgcapture.dll が見つからない</exception>
        public static bool IsSupported() => NativeMethods.WGC_IsSupported();
    }

    /// <summary>
    /// ウィンドウのキャプチャセッション (WGC_Session のラッパー)。作成時にセッションが始まり、Dispose まで続く。
    /// 作成に失敗しても例外にはならない。<see cref="Status"/> で結果を確認する
    /// </summary>
    public sealed class WgcSession : IDisposable
    {
        private readonly WgcSessionHandle handle;

        /// <summary>hwnd のウィンドウに対するセッションを作成する</summary>
        public WgcSession(IntPtr hwnd, WgcSessionFlags flags = WgcSessionFlags.None)
        {
            var options = new NativeMethods.WGC_SessionOptions
            {
                size = (uint)Marshal.SizeOf(typeof(NativeMethods.WGC_SessionOptions)),
                flags = (uint)flags,
            };
            handle = NativeMethods.WGC_Session_CreateForWindow(hwnd, ref options);
            Flags = flags;
        }

        /// <summary>作成時に指定したオプション</summary>
        public WgcSessionFlags Flags { get; }

        /// <summary>セッションの状態</summary>
        public WgcStatus Status => (WgcStatus)NativeMethods.WGC_Session_GetStatus(handle);

        /// <summary>失敗時の HRESULT (原因の調査用。なければ 0)</summary>
        public int HResult => NativeMethods.WGC_Session_GetHResult(handle);

        /// <summary>
        /// 最新のフレームを取得する。失敗しても例外にはならず、返した <see cref="WgcImage.Status"/> で結果を確認する。
        /// 返した画像は Dispose すること
        /// </summary>
        /// <param name="region">キャプチャ領域</param>
        /// <param name="format">ピクセル形式</param>
        /// <param name="waitNewFrame">前回の Capture 以降の新しいフレームを待つ</param>
        /// <param name="timeoutMs">フレームを待つ最大時間 (ミリ秒)</param>
        public WgcImage Capture(WgcRegion region = WgcRegion.Window, WgcFormat format = WgcFormat.Default,
            bool waitNewFrame = false, uint timeoutMs = 1000)
        {
            var options = new NativeMethods.WGC_CaptureOptions
            {
                size = (uint)Marshal.SizeOf(typeof(NativeMethods.WGC_CaptureOptions)),
                region = (uint)region,
                format = (uint)format,
                flags = waitNewFrame ? NativeMethods.WGC_CAPTURE_WAIT_NEW_FRAME : 0,
                timeoutMs = timeoutMs,
            };
            return new WgcImage(NativeMethods.WGC_Session_Capture(handle, ref options));
        }

        /// <summary>セッションを終了する</summary>
        public void Dispose() => handle.Dispose();
    }

    /// <summary>キャプチャ結果 (WGC_Image のラッパー)</summary>
    public sealed class WgcImage : IDisposable
    {
        private readonly WgcImageHandle handle;

        internal WgcImage(WgcImageHandle handle)
        {
            this.handle = handle;
        }

        /// <summary>キャプチャの結果</summary>
        public WgcStatus Status => (WgcStatus)NativeMethods.WGC_Image_GetStatus(handle);

        /// <summary>失敗時の HRESULT (原因の調査用。なければ 0)</summary>
        public int HResult => NativeMethods.WGC_Image_GetHResult(handle);

        /// <summary>ピクセル形式</summary>
        public WgcFormat Format => (WgcFormat)NativeMethods.WGC_Image_GetFormat(handle);

        /// <summary>幅 (ピクセル)</summary>
        public int Width => (int)NativeMethods.WGC_Image_GetWidth(handle);

        /// <summary>高さ (ピクセル)</summary>
        public int Height => (int)NativeMethods.WGC_Image_GetHeight(handle);

        /// <summary>行間隔を詰めたときの 1 行のバイト数 (Width × 1 ピクセルのバイト数)</summary>
        public int MinStride => Width * Format.BytesPerPixel();

        /// <summary>dst (行間隔 dstStride バイト、全体 dstSize バイト) へピクセルデータをコピーする</summary>
        public WgcStatus CopyTo(IntPtr dst, int dstStride, int dstSize)
        {
            if (dstStride < 0)
                throw new ArgumentOutOfRangeException(nameof(dstStride));
            if (dstSize < 0)
                throw new ArgumentOutOfRangeException(nameof(dstSize));
            return (WgcStatus)NativeMethods.WGC_Image_CopyTo(handle, dst, (uint)dstStride, (uint)dstSize);
        }

        /// <summary>dst (行間隔 dstStride バイト) へピクセルデータをコピーする</summary>
        public WgcStatus CopyTo(byte[] dst, int dstStride)
        {
            if (dst == null)
                throw new ArgumentNullException(nameof(dst));
            var pin = GCHandle.Alloc(dst, GCHandleType.Pinned);
            try
            {
                return CopyTo(pin.AddrOfPinnedObject(), dstStride, dst.Length);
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
