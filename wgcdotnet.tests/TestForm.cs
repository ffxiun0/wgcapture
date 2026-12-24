using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

namespace wgcdotnet.tests
{
    /// <summary>テスト用のキャプチャ対象。専用スレッドで単色のウィンドウを表示する</summary>
    internal sealed class TestForm : IDisposable
    {
        // アクティブ状態が変わると枠が描き直されて新しいフレームが届くので、表示したときも、他のウィンドウが閉じたときもアクティブにしない
        private sealed class InactiveForm : Form
        {
            private const int WS_EX_NOACTIVATE = 0x08000000;

            protected override bool ShowWithoutActivation => true;

            protected override CreateParams CreateParams
            {
                get
                {
                    var p = base.CreateParams;
                    p.ExStyle |= WS_EX_NOACTIVATE;
                    return p;
                }
            }
        }

        private readonly Thread thread;
        private Form form;

        public TestForm(Color color)
        {
            using (var ready = new ManualResetEvent(false))
            {
                thread = new Thread(() =>
                {
                    form = new InactiveForm
                    {
                        Text = "wgcdotnet test target",
                        StartPosition = FormStartPosition.Manual,
                        Location = new Point(100, 100),
                        ClientSize = new Size(320, 240),
                        BackColor = color,
                    };
                    form.Shown += (s, e) => ready.Set();
                    Application.Run(form);
                });
                thread.SetApartmentState(ApartmentState.STA);
                thread.IsBackground = true;
                thread.Start();
                if (!ready.WaitOne(10000))
                    throw new TimeoutException("テスト用ウィンドウが表示されない");
            }
            Handle = (IntPtr)form.Invoke(new Func<IntPtr>(() => form.Handle));
            // 表示直後のウィンドウは DWM がまだ合成しておらず、最初のフレームが空になることがあるので、合成を待つ
            DwmFlush();
            DwmFlush();
        }

        public IntPtr Handle { get; }

        public void Minimize() => form.Invoke(new Action(() => form.WindowState = FormWindowState.Minimized));

        public void Restore()
        {
            form.Invoke(new Action(() => form.WindowState = FormWindowState.Normal));
            DwmFlush();
            DwmFlush();
        }

        /// <summary>ウィンドウを閉じる (閉じ終わるまで待つ)</summary>
        public void Dispose()
        {
            if (!thread.IsAlive)
                return;
            form.BeginInvoke(new Action(() => form.Close()));
            thread.Join();
        }

        [DllImport("dwmapi.dll")]
        private static extern int DwmFlush();
    }
}
