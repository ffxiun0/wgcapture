using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace wgcdotnet
{
    /// <summary>wgcapture.dll の P/Invoke 定義 (wgcapture.h に対応)</summary>
    internal static class NativeMethods
    {
        private const string Dll = "wgcapture.dll";

        public const uint WGC_SESSION_SHOW_BORDER = 0x1;
        public const uint WGC_SESSION_CAPTURE_CURSOR = 0x2;
        public const uint WGC_SESSION_HDR = 0x4;
        public const uint WGC_CAPTURE_WAIT_NEW_FRAME = 0x1;

        [StructLayout(LayoutKind.Sequential)]
        public struct WGC_SessionOptions
        {
            public uint size;
            public uint flags;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct WGC_CaptureOptions
        {
            public uint size;
            public uint region;
            public uint format;
            public uint flags;
            public uint timeoutMs;
        }

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_GetVersion();

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        public static extern bool WGC_IsSupported();

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_WarmUp();

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern WgcSessionHandle WGC_Session_CreateForWindow(IntPtr hwnd, ref WGC_SessionOptions options);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern void WGC_Session_Release(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Session_GetStatus(WgcSessionHandle session);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern int WGC_Session_GetHResult(WgcSessionHandle session);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern WgcImageHandle WGC_Session_Capture(WgcSessionHandle session, ref WGC_CaptureOptions options);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern void WGC_Image_Release(IntPtr image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Image_GetStatus(WgcImageHandle image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern int WGC_Image_GetHResult(WgcImageHandle image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Image_GetFormat(WgcImageHandle image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Image_GetWidth(WgcImageHandle image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Image_GetHeight(WgcImageHandle image);

        [DllImport(Dll, CallingConvention = CallingConvention.StdCall, ExactSpelling = true)]
        public static extern uint WGC_Image_CopyTo(WgcImageHandle image, IntPtr dst, uint dstStride, uint dstSize);
    }

    /// <summary>WGC_Session* (解放時に WGC_Session_Release)</summary>
    internal sealed class WgcSessionHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        private WgcSessionHandle() : base(true) { }

        protected override bool ReleaseHandle()
        {
            NativeMethods.WGC_Session_Release(handle);
            return true;
        }
    }

    /// <summary>WGC_Image* (解放時に WGC_Image_Release)</summary>
    internal sealed class WgcImageHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        private WgcImageHandle() : base(true) { }

        protected override bool ReleaseHandle()
        {
            NativeMethods.WGC_Image_Release(handle);
            return true;
        }
    }
}
