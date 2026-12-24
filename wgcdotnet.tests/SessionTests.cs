using System;
using System.Drawing;
using System.Runtime.InteropServices;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace wgcdotnet.tests
{
    [TestClass]
    public class WgcTests
    {
        [TestMethod]
        public void Version_And_IsSupported()
        {
            Assert.IsTrue(Wgc.GetVersion() >= 0x00000004u);
            Assert.IsTrue(Wgc.IsSupported());
        }

        [TestMethod]
        public void WarmUpAsync_ReturnsOk()
        {
            Assert.AreEqual(WgcStatus.Ok, Wgc.WarmUpAsync().Result);
        }

        [TestMethod]
        public void Exception_TypeMatchesStatus()
        {
            Assert.IsInstanceOfType(WgcException.Create(WgcStatus.Timeout), typeof(WgcTimeoutException));
            Assert.IsInstanceOfType(WgcException.Create(WgcStatus.NoFrame), typeof(WgcTimeoutException));
            Assert.IsInstanceOfType(WgcException.Create(WgcStatus.Minimized), typeof(WgcMinimizedException));

            const int E_INVALIDARG = unchecked((int)0x80070057);
            var e = WgcException.Create(WgcStatus.InvalidWindow, E_INVALIDARG);
            Assert.AreEqual(typeof(WgcException), e.GetType());
            Assert.AreEqual(WgcStatus.InvalidWindow, e.Status);
            Assert.AreEqual(E_INVALIDARG, e.NativeHResult);
            Assert.AreEqual(E_INVALIDARG, e.HResult);
            Assert.AreEqual(0, WgcException.Create(WgcStatus.BufferTooSmall).NativeHResult);
        }
    }

    [TestClass]
    public class SessionTests
    {
        private static readonly Color Target = Color.FromArgb(20, 200, 60);

        [TestMethod]
        public void InvalidWindow_Throws()
        {
            var e = Expect.Throws<WgcException>(() => new WgcSession(IntPtr.Zero));
            Assert.AreEqual(WgcStatus.InvalidWindow, e.Status);
        }

        [TestMethod]
        public void Capture_AllFormats_MatchColor()
        {
            using (var form = new TestForm(Target))
            using (var session = new WgcSession(form.Handle))
            {
                Assert.AreEqual(WgcStatus.Ok, session.Status);
                CheckFormat(session, WgcFormat.Default, WgcFormat.Bgra8, 4);
                CheckFormat(session, WgcFormat.Bgra8, WgcFormat.Bgra8, 4);
                CheckFormat(session, WgcFormat.Rgba8, WgcFormat.Rgba8, 4);
                CheckFormat(session, WgcFormat.Bgr24, WgcFormat.Bgr24, 3);
                // 16bit 浮動小数点は HDR のセッションだけ
                var e = Expect.Throws<WgcException>(() => session.Capture(WgcRegion.Client, WgcFormat.Rgba16F));
                Assert.AreEqual(WgcStatus.InvalidArgument, e.Status);
                Assert.AreEqual(WgcStatus.Ok, session.Status);
            }
            using (var form = new TestForm(Target))
            using (var session = new WgcSession(form.Handle, WgcSessionFlags.Hdr))
            {
                Assert.AreEqual(WgcSessionFlags.Hdr, session.Flags);
                using (var image = session.Capture(WgcRegion.Client, WgcFormat.Rgba16F))
                {
                    Assert.AreEqual(WgcFormat.Rgba16F, image.Format);
                    Assert.AreEqual(image.Width * 8, image.MinStride);
                }
            }
        }

        private static void CheckFormat(WgcSession session, WgcFormat requested, WgcFormat actual, int bytesPerPixel)
        {
            using (var image = session.Capture(WgcRegion.Client, requested))
            {
                Assert.AreEqual(actual, image.Format);
                Assert.AreEqual(image.Width * bytesPerPixel, image.MinStride);
                // 行間隔に余白があっても、画素が正しい位置に入り、余白には書き込まれない
                int stride = image.MinStride + 12;
                var data = new byte[stride * image.Height];
                for (int i = 0; i < data.Length; i++)
                    data[i] = 0xCD;
                image.CopyTo(data, stride);
                int p = image.Height / 2 * stride + image.Width / 2 * bytesPerPixel;
                bool rgb = actual == WgcFormat.Rgba8;
                Assert.AreEqual(Target.R, data[p + (rgb ? 0 : 2)], 2.0);
                Assert.AreEqual(Target.G, data[p + 1], 2.0);
                Assert.AreEqual(Target.B, data[p + (rgb ? 2 : 0)], 2.0);
                for (int y = 0; y < image.Height; y++)
                    for (int x = image.MinStride; x < stride; x++)
                        Assert.AreEqual(0xCD, data[y * stride + x]);
            }
        }

        [TestMethod]
        public void CopyTo_ChecksArguments()
        {
            using (var form = new TestForm(Target))
            using (var session = new WgcSession(form.Handle))
            using (var image = session.Capture(WgcRegion.Client))
            {
                var data = new byte[image.MinStride * image.Height];
                Expect.Throws<ArgumentNullException>(() => image.CopyTo(null, image.MinStride));
                Expect.Throws<ArgumentOutOfRangeException>(() => image.CopyTo(data, -1));
                Expect.Throws<ArgumentOutOfRangeException>(() => image.CopyTo(new IntPtr(1), image.MinStride, -1));
                var small = Expect.Throws<WgcException>(() => image.CopyTo(new byte[data.Length - 1], image.MinStride));
                Assert.AreEqual(WgcStatus.BufferTooSmall, small.Status);
                var narrow = Expect.Throws<WgcException>(() => image.CopyTo(data, image.MinStride - 1));
                Assert.AreEqual(WgcStatus.InvalidArgument, narrow.Status);
                image.CopyTo(data, image.MinStride);
            }
        }

        [TestMethod]
        public void Image_IsUsableAfterSessionDisposed()
        {
            using (var form = new TestForm(Target))
            {
                WgcImage image;
                using (var session = new WgcSession(form.Handle))
                    image = session.Capture(WgcRegion.Client);
                using (image)
                    image.CopyTo(new byte[image.MinStride * image.Height], image.MinStride);
            }
        }

        [TestMethod]
        public void WaitNewFrame_OnStaticWindow_ThrowsTimeout()
        {
            using (var form = new TestForm(Target))
            using (var session = new WgcSession(form.Handle))
            {
                session.Capture().Dispose();
                System.Threading.Thread.Sleep(300); // 表示直後の再描画が終わるまで待つ
                var e = Expect.Throws<WgcTimeoutException>(() => session.Capture(waitNewFrame: true, timeoutMs: 100));
                Assert.AreEqual(WgcStatus.Timeout, e.Status);
                // 時間切れでもセッションはそのまま使える
                Assert.AreEqual(WgcStatus.Ok, session.Status);
                session.Capture().Dispose();
            }
        }

        [TestMethod]
        public void MinimizedAndClosed_ThrowMatchingExceptions()
        {
            using (var form = new TestForm(Target))
            using (var session = new WgcSession(form.Handle))
            {
                form.Minimize();
                Expect.Throws<WgcMinimizedException>(() => session.Capture());
                Assert.AreEqual(WgcStatus.Ok, session.Status);
                form.Restore();
                session.Capture().Dispose();

                form.Dispose();
                var e = Expect.Throws<WgcException>(() => session.Capture());
                Assert.AreEqual(WgcStatus.WindowClosed, e.Status);
                Assert.AreEqual(WgcStatus.WindowClosed, session.Status);
            }
        }
    }
}
