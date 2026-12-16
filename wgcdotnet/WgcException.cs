using System;

namespace wgcdotnet
{
    /// <summary>キャプチャの失敗 (<see cref="WgcSessionPool"/> が投げる)。詳細は <see cref="Status"/> で判別する</summary>
    public class WgcException : Exception
    {
        /// <summary>失敗の原因</summary>
        public WgcStatus Status { get; }

        /// <summary>status と hresult (なければ 0) を持つ例外を作成する</summary>
        public WgcException(WgcStatus status, int hresult = 0)
            : base($"Capture failed: {status} (0x{hresult:X8})")
        {
            Status = status;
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
