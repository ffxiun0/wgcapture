using System;
using System.Threading.Tasks;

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

        /// <summary>
        /// 最初の <see cref="WgcSession"/> 作成で行う初期化 (D3D デバイスの作成など、100ms 以上かかることがある) を、
        /// スレッドプールで先に済ませる。キャプチャは行わない。アプリの起動時に 1 回呼ぶとよい。
        /// 完了を待つ必要はなく、失敗しても最初の作成が遅くなるだけで動作には影響しない
        /// </summary>
        /// <returns>初期化の結果。失敗しても <see cref="WgcException"/> にはならない</returns>
        public static Task<WgcStatus> WarmUpAsync() => Task.Run(() => (WgcStatus)NativeMethods.WGC_WarmUp());
    }
}
