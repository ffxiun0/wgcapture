using System;

namespace wgcdotnet
{
    /// <summary>wgcapture.dll の呼び出しの失敗。原因は <see cref="Status"/> で判別する</summary>
    public class WgcException : Exception
    {
        /// <summary>失敗の原因</summary>
        public WgcStatus Status { get; }

        /// <summary>
        /// wgcapture.dll が返した HRESULT (原因の調査用。なければ 0)。
        /// <see cref="Exception.HResult"/> は、0 のとき .NET の既定値になる
        /// </summary>
        public int NativeHResult { get; }

        /// <summary>status と hresult (なければ 0) を持つ例外を作成する</summary>
        public WgcException(WgcStatus status, int hresult = 0)
            : base(hresult != 0 ? $"wgcapture error: {status} (0x{hresult:X8})" : $"wgcapture error: {status}")
        {
            Status = status;
            NativeHResult = hresult;
            if (hresult != 0)
                HResult = hresult;
        }

        /// <summary>status に対応する型の例外を作成する</summary>
        public static WgcException Create(WgcStatus status, int hresult = 0)
        {
            switch (status)
            {
                case WgcStatus.Timeout:
                case WgcStatus.NoFrame:
                    return new WgcTimeoutException(status, hresult);
                case WgcStatus.Minimized:
                    return new WgcMinimizedException(status, hresult);
                default:
                    return new WgcException(status, hresult);
            }
        }
    }

    /// <summary>時間内にフレームが届かなかった (<see cref="WgcStatus.Timeout"/>、<see cref="WgcStatus.NoFrame"/>)</summary>
    public sealed class WgcTimeoutException : WgcException
    {
        /// <summary>status と hresult (なければ 0) を持つ例外を作成する</summary>
        public WgcTimeoutException(WgcStatus status, int hresult = 0) : base(status, hresult) { }
    }

    /// <summary>ウィンドウが最小化されている (<see cref="WgcStatus.Minimized"/>)</summary>
    public sealed class WgcMinimizedException : WgcException
    {
        /// <summary>status と hresult (なければ 0) を持つ例外を作成する</summary>
        public WgcMinimizedException(WgcStatus status, int hresult = 0) : base(status, hresult) { }
    }
}
