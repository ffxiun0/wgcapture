using wgcdotnet;

namespace wgcapp
{
    /// <summary>ステータスの日本語表示</summary>
    internal static class StatusText
    {
        public static string ToText(WgcStatus status)
        {
            switch (status)
            {
                case WgcStatus.Ok: return "成功";
                case WgcStatus.InvalidArgument: return "引数が不正";
                case WgcStatus.NotSupported: return "この環境では利用できない";
                case WgcStatus.InvalidWindow: return "キャプチャできないウィンドウ";
                case WgcStatus.WindowClosed: return "ウィンドウが閉じられた";
                case WgcStatus.Minimized: return "ウィンドウが最小化されている";
                case WgcStatus.NoFrame: return "フレームが届かない";
                case WgcStatus.Timeout: return "新しいフレームが届かない (タイムアウト)";
                case WgcStatus.EmptyRegion: return "キャプチャ領域が空";
                case WgcStatus.BufferTooSmall: return "バッファが小さい";
                case WgcStatus.OutOfMemory: return "メモリ不足";
                case WgcStatus.DeviceLost: return "GPU デバイスが失われた";
                case WgcStatus.Error: return "エラー";
                default: return "不明なステータス";
            }
        }

        public static string Describe(WgcException ex)
        {
            string text = ToText(ex.Status) + " (" + (uint)ex.Status + ")";
            if (ex.NativeHResult != 0)
                text += string.Format(" HRESULT=0x{0:X8}", ex.NativeHResult);
            return text;
        }
    }
}
