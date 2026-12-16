using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;

namespace wgcdotnet
{
    /// <summary>
    /// ウィンドウごとの <see cref="WgcSession"/> を保持して使い回す。失敗は <see cref="WgcException"/> で通知する。
    /// スレッドセーフではない。すべて同じスレッドから呼ぶこと
    /// </summary>
    public sealed class WgcSessionPool : IDisposable
    {
        private sealed class Entry
        {
            public WgcSession Session;
            public long LastUsed; // clock のミリ秒
        }

        private readonly Dictionary<IntPtr, Entry> pool = new Dictionary<IntPtr, Entry>();
        private readonly Stopwatch clock = Stopwatch.StartNew();
        private readonly WgcSessionFlags flags;
        private readonly long idleTimeoutMs;
        private bool disposed;

        /// <summary>プールを作成する</summary>
        /// <param name="idleTimeout">最後に使ってからこの時間が過ぎたセッションを <see cref="Purge"/> で解放する</param>
        /// <param name="flags">セッション作成時のオプション</param>
        public WgcSessionPool(TimeSpan idleTimeout, WgcSessionFlags flags = WgcSessionFlags.None)
        {
            idleTimeoutMs = (long)idleTimeout.TotalMilliseconds;
            this.flags = flags;
        }

        /// <summary>保持しているセッションの数</summary>
        public int Count => pool.Count;

        /// <summary>
        /// hwnd のウィンドウの最新のフレームを取得する。有効なセッションがなければ作成する。
        /// 成功した画像だけを返す。返した画像は Dispose すること
        /// </summary>
        /// <param name="hwnd">対象のウィンドウ</param>
        /// <param name="region">キャプチャ領域</param>
        /// <param name="format">ピクセル形式</param>
        /// <param name="waitNewFrame">前回の Capture 以降の新しいフレームを待つ</param>
        /// <param name="timeoutMs">フレームを待つ最大時間 (ミリ秒)。途中でセッションを作り直した場合は、作り直した後にあらためて待つ</param>
        /// <exception cref="WgcTimeoutException">時間内にフレームが届かなかった</exception>
        /// <exception cref="WgcMinimizedException">ウィンドウが最小化されている</exception>
        /// <exception cref="WgcException">その他の失敗</exception>
        public WgcImage Capture(IntPtr hwnd, WgcRegion region = WgcRegion.Window, WgcFormat format = WgcFormat.Default,
            bool waitNewFrame = false, uint timeoutMs = 1000)
        {
            while (true)
            {
                var session = GetSession(hwnd, out bool reused);
                var image = session.Capture(region, format, waitNewFrame, timeoutMs);
                var status = image.Status;
                if (status == WgcStatus.Ok)
                    return image;

                var hresult = image.HResult;
                image.Dispose();

                // 最小化などの一時的な失敗ではセッションを残す
                if (session.Status != WgcStatus.Ok)
                {
                    Remove(hwnd);
                    // 使い回したセッションが無効になっていたときは、作り直して再試行する
                    // (新規作成したセッションでは再試行しないので、ループは最大 2 回)
                    if (reused)
                        continue;
                }
                throw WgcException.Create(status, hresult);
            }
        }

        /// <summary>一定時間使われていないセッションと、無効になったセッションを解放する。タイマーなどから定期的に呼ぶ</summary>
        public void Purge()
        {
            var now = clock.ElapsedMilliseconds;
            var targets = pool
                .Where(p => now - p.Value.LastUsed >= idleTimeoutMs || p.Value.Session.Status != WgcStatus.Ok)
                .Select(p => p.Key)
                .ToList();
            foreach (var hwnd in targets)
                Remove(hwnd);
        }

        /// <summary>すべてのセッションを終了する</summary>
        public void Dispose()
        {
            disposed = true;
            foreach (var entry in pool.Values)
                entry.Session.Dispose();
            pool.Clear();
        }

        private WgcSession GetSession(IntPtr hwnd, out bool reused)
        {
            if (disposed)
                throw new ObjectDisposedException(nameof(WgcSessionPool));

            if (pool.TryGetValue(hwnd, out var entry))
            {
                if (entry.Session.Status == WgcStatus.Ok)
                {
                    entry.LastUsed = clock.ElapsedMilliseconds;
                    reused = true;
                    return entry.Session;
                }
                Remove(hwnd);
            }

            reused = false;
            var session = new WgcSession(hwnd, flags);
            var status = session.Status;
            if (status != WgcStatus.Ok)
            {
                var hresult = session.HResult;
                session.Dispose();
                throw WgcException.Create(status, hresult);
            }
            pool.Add(hwnd, new Entry { Session = session, LastUsed = clock.ElapsedMilliseconds });
            return session;
        }

        private void Remove(IntPtr hwnd)
        {
            if (pool.TryGetValue(hwnd, out var entry))
            {
                pool.Remove(hwnd);
                entry.Session.Dispose();
            }
        }
    }
}
