using System;

namespace wgcdotnet
{
    /// <summary>ステータスコード (WGC_STATUS_*)</summary>
    public enum WgcStatus : uint
    {
        /// <summary>成功</summary>
        Ok = 0,
        /// <summary>引数が不正</summary>
        InvalidArgument = 1,
        /// <summary>この環境では利用できない</summary>
        NotSupported = 2,
        /// <summary>キャプチャできないウィンドウ</summary>
        InvalidWindow = 3,
        /// <summary>ウィンドウが閉じられた</summary>
        WindowClosed = 4,
        /// <summary>ウィンドウが最小化されている</summary>
        Minimized = 5,
        /// <summary>フレームが届かない</summary>
        NoFrame = 6,
        /// <summary>新しいフレームが届かない (タイムアウト)</summary>
        Timeout = 7,
        /// <summary>キャプチャ領域が空</summary>
        EmptyRegion = 8,
        /// <summary>バッファが小さい</summary>
        BufferTooSmall = 9,
        /// <summary>メモリ不足</summary>
        OutOfMemory = 10,
        /// <summary>GPU デバイスが失われた</summary>
        DeviceLost = 11,
        /// <summary>エラー</summary>
        Error = 12,
    }

    /// <summary>ピクセル形式 (WGC_FORMAT_*)</summary>
    public enum WgcFormat : uint
    {
        /// <summary>既定 (BGRA8)</summary>
        Default = 0,
        /// <summary>B,G,R,A 各 8bit</summary>
        Bgra8 = 1,
        /// <summary>R,G,B,A 各 8bit</summary>
        Rgba8 = 2,
        /// <summary>B,G,R 各 8bit</summary>
        Bgr24 = 3,
        /// <summary>R,G,B,A 各 16bit 浮動小数点 (scRGB)。<see cref="WgcSessionFlags.Hdr"/> のときだけ有効</summary>
        Rgba16F = 4,
    }

    /// <summary>キャプチャ領域 (WGC_REGION_*)</summary>
    public enum WgcRegion : uint
    {
        /// <summary>ウィンドウ全体</summary>
        Window = 0,
        /// <summary>クライアント領域</summary>
        Client = 1,
    }

    /// <summary>セッション作成時のオプション (WGC_SESSION_*)</summary>
    [Flags]
    public enum WgcSessionFlags : uint
    {
        /// <summary>なし</summary>
        None = 0,
        /// <summary>キャプチャ中の黄色い枠を表示する</summary>
        ShowBorder = NativeMethods.WGC_SESSION_SHOW_BORDER,
        /// <summary>マウスカーソルを含める</summary>
        CaptureCursor = NativeMethods.WGC_SESSION_CAPTURE_CURSOR,
        /// <summary>HDR (FP16) で受け取る</summary>
        Hdr = NativeMethods.WGC_SESSION_HDR,
    }

    /// <summary>ピクセル形式に関する補助</summary>
    public static class WgcFormatExtensions
    {
        /// <summary>1 ピクセルあたりのバイト数</summary>
        public static int BytesPerPixel(this WgcFormat format)
        {
            switch (format)
            {
                case WgcFormat.Bgr24: return 3;
                case WgcFormat.Rgba16F: return 8;
                default: return 4;
            }
        }
    }
}
