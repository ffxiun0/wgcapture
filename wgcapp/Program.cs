using System;
using System.Windows.Forms;

namespace wgcapp
{
    internal static class Program
    {
        [STAThread]
        private static void Main()
        {
#if NET6_0_OR_GREATER
            ApplicationConfiguration.Initialize();
#else
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
#endif
            Application.Run(new MainForm());
        }
    }
}
