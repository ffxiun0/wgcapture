using System;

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
}
