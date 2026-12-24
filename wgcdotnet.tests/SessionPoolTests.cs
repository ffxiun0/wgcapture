using System;
using System.Drawing;
using System.Threading;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace wgcdotnet.tests
{
    [TestClass]
    public class SessionPoolTests
    {
        private static readonly TimeSpan Long = TimeSpan.FromMinutes(1);

        [TestMethod]
        public void Capture_ReusesSessionPerWindow()
        {
            using (var a = new TestForm(Color.Red))
            using (var b = new TestForm(Color.Blue))
            using (var pool = new WgcSessionPool(Long))
            {
                Assert.AreEqual(0, pool.Count);
                for (int i = 0; i < 3; i++)
                {
                    pool.Capture(a.Handle).Dispose();
                    Assert.AreEqual(1, pool.Count);
                }
                // 使い回していれば、内容が変わらないので新しいフレームは届かない (作り直していれば最初のフレームが届く)
                Thread.Sleep(300);
                pool.Capture(a.Handle).Dispose();
                Expect.Throws<WgcTimeoutException>(() => pool.Capture(a.Handle, waitNewFrame: true, timeoutMs: 100));
                Assert.AreEqual(1, pool.Count);

                pool.Capture(b.Handle).Dispose();
                Assert.AreEqual(2, pool.Count);
                pool.Purge(); // どちらも使ったばかりなので残る
                Assert.AreEqual(2, pool.Count);
            }
        }

        [TestMethod]
        public void Purge_ReleasesIdleSessions()
        {
            using (var a = new TestForm(Color.Red))
            using (var b = new TestForm(Color.Blue))
            using (var pool = new WgcSessionPool(TimeSpan.FromMilliseconds(500)))
            {
                pool.Capture(a.Handle).Dispose();
                pool.Capture(b.Handle).Dispose();
                Thread.Sleep(600);
                pool.Capture(b.Handle).Dispose(); // b だけ使い続ける
                pool.Purge();
                Assert.AreEqual(1, pool.Count);
                pool.Capture(a.Handle).Dispose(); // 解放された後も、また作られる
                Assert.AreEqual(2, pool.Count);
            }
        }

        [TestMethod]
        public void ClosedWindow_IsRemoved()
        {
            using (var a = new TestForm(Color.Red))
            using (var b = new TestForm(Color.Blue))
            using (var pool = new WgcSessionPool(Long))
            {
                pool.Capture(a.Handle).Dispose();
                pool.Capture(b.Handle).Dispose();

                b.Dispose();
                pool.Purge(); // 時間が過ぎていなくても、無効になったセッションは解放する
                Assert.AreEqual(1, pool.Count);

                a.Dispose();
                Expect.Throws<WgcException>(() => pool.Capture(a.Handle));
                Assert.AreEqual(0, pool.Count);
            }
        }

        [TestMethod]
        public void TemporaryFailure_KeepsSession()
        {
            using (var form = new TestForm(Color.Red))
            using (var pool = new WgcSessionPool(Long))
            {
                pool.Capture(form.Handle).Dispose();
                form.Minimize();
                Expect.Throws<WgcMinimizedException>(() => pool.Capture(form.Handle));
                Assert.AreEqual(1, pool.Count);
                form.Restore();
                pool.Capture(form.Handle).Dispose();
                Assert.AreEqual(1, pool.Count);
            }
        }

        [TestMethod]
        public void Dispose_ReleasesAllAndRejectsCapture()
        {
            using (var form = new TestForm(Color.Red))
            {
                var pool = new WgcSessionPool(Long);
                pool.Capture(form.Handle).Dispose();
                pool.Dispose();
                Assert.AreEqual(0, pool.Count);
                Expect.Throws<ObjectDisposedException>(() => pool.Capture(form.Handle));
                pool.Dispose(); // 2 回呼んでもよい
            }
        }
    }
}
