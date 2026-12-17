using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace wgcapp
{
    /// <summary>ドロップダウンに表示するウィンドウ</summary>
    internal sealed class WindowItem
    {
        public WindowItem(IntPtr handle, string title, string processName)
        {
            Handle = handle;
            Title = title;
            ProcessName = processName;
        }

        public IntPtr Handle { get; }
        public string Title { get; }
        public string ProcessName { get; }

        public override string ToString() => string.Format("{0}  [{1}]", Title, ProcessName);
    }

    /// <summary>キャプチャ対象になりうるトップレベルウィンドウの一覧をタイトル順で取得する</summary>
    internal static class WindowList
    {
        public static List<WindowItem> Enumerate(IntPtr exclude)
        {
            var result = new List<WindowItem>();
            var processNames = new Dictionary<uint, string>();
            EnumWindows((hwnd, _) =>
            {
                if (hwnd == exclude || !IsCandidate(hwnd))
                    return true;
                string title = GetTitle(hwnd);
                if (title.Length == 0)
                    return true;
                GetWindowThreadProcessId(hwnd, out uint pid);
                if (!processNames.TryGetValue(pid, out string name))
                {
                    name = GetProcessName(pid);
                    processNames[pid] = name;
                }
                result.Add(new WindowItem(hwnd, title, name));
                return true;
            }, IntPtr.Zero);
            result.Sort(Compare);
            return result;
        }

        // タイトル、プロセス名の順に比較する。どちらも同じなら、開くたびに順序が変わらないようハンドルで決める
        private static int Compare(WindowItem x, WindowItem y)
        {
            int c = StringComparer.CurrentCultureIgnoreCase.Compare(x.Title, y.Title);
            if (c == 0)
                c = StringComparer.CurrentCultureIgnoreCase.Compare(x.ProcessName, y.ProcessName);
            if (c == 0)
                c = x.Handle.ToInt64().CompareTo(y.Handle.ToInt64());
            return c;
        }

        // 表示中で、ツールウィンドウでなく、DWM によって隠されて (クローク) いないもの
        private static bool IsCandidate(IntPtr hwnd)
        {
            if (!IsWindowVisible(hwnd))
                return false;
            long exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE).ToInt64();
            if ((exStyle & WS_EX_TOOLWINDOW) != 0 && (exStyle & WS_EX_APPWINDOW) == 0)
                return false;
            if (DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, out int cloaked, sizeof(int)) == 0 && cloaked != 0)
                return false;
            return true;
        }

        private static string GetTitle(IntPtr hwnd)
        {
            int length = GetWindowTextLength(hwnd);
            if (length <= 0)
                return string.Empty;
            var sb = new StringBuilder(length + 1);
            GetWindowText(hwnd, sb, sb.Capacity);
            return sb.ToString();
        }

        private static string GetProcessName(uint pid)
        {
            try
            {
                using (var p = Process.GetProcessById((int)pid))
                    return p.ProcessName;
            }
            catch (Exception)
            {
                return "pid " + pid;
            }
        }

        // ---- Win32 ----
        private const int GWL_EXSTYLE = -20;
        private const long WS_EX_TOOLWINDOW = 0x00000080;
        private const long WS_EX_APPWINDOW = 0x00040000;
        private const int DWMWA_CLOAKED = 14;

        private delegate bool EnumWindowsProc(IntPtr hwnd, IntPtr lParam);

        [DllImport("user32.dll")]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool EnumWindows(EnumWindowsProc callback, IntPtr lParam);

        [DllImport("user32.dll")]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool IsWindowVisible(IntPtr hwnd);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern int GetWindowTextLength(IntPtr hwnd);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int maxCount);

        [DllImport("user32.dll")]
        private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint processId);

        // x86 の user32 には GetWindowLongPtrW が無いので GetWindowLongW を使う
        [DllImport("user32.dll", EntryPoint = "GetWindowLongW")]
        private static extern int GetWindowLong32(IntPtr hwnd, int index);

        [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
        private static extern IntPtr GetWindowLongPtr64(IntPtr hwnd, int index);

        private static IntPtr GetWindowLongPtr(IntPtr hwnd, int index)
        {
            return IntPtr.Size == 8 ? GetWindowLongPtr64(hwnd, index) : new IntPtr(GetWindowLong32(hwnd, index));
        }

        [DllImport("dwmapi.dll")]
        private static extern int DwmGetWindowAttribute(IntPtr hwnd, int attribute, out int value, int size);
    }
}
