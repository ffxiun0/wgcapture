using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Windows.Forms;
using wgcdotnet;

namespace wgcapp
{
    public partial class MainForm : Form
    {
        // フレームを待つ最大時間 (最初のフレーム、または「新しいフレームを待つ」指定時)
        private const uint CaptureTimeoutMs = 1000;

        // 選択中のウィンドウに対するキャプチャセッション。選択を変えるか終了するまで保持する
        private WgcSession wgcSession;
        private WindowItem currentItem;

        // プレビューに表示中のビットマップ。サイズが同じなら使い回す
        private Bitmap bitmap;
        // bitmap の画像をキャプチャした時刻 (Capture が戻った時点)。保存時の既定ファイル名に使う
        private DateTime bitmapCapturedAt;
        // bitmap が RGBA16F のキャプチャなら true。そのとき rawBuffer に元の画素 (EXR 保存用) が残っている
        private bool bitmapHasHdr;
        private int hdrStride;

        public MainForm()
        {
            InitializeComponent();
        }

        private void MainForm_Load(object sender, EventArgs e)
        {
            regionCombo.SelectedIndex = 0;
            formatCombo.SelectedIndex = 0;
            try
            {
                uint version = Wgc.GetVersion();
                bool supported = Wgc.IsSupported();
                Text = string.Format("wgcapp - wgcapture API {0}.{1} ({2})",
                    version >> 16, version & 0xFFFF, Environment.Is64BitProcess ? "x64" : "x86");
                statusLabel.Text = supported ? "対象ウィンドウを選択してください" : "この環境では Windows Graphics Capture を利用できません";
            }
            catch (Exception ex)
            {
                statusLabel.Text = "wgcapture.dll の読み込みに失敗: " + ex.Message;
                captureButton.Enabled = false;
            }
            RefreshWindowList();
        }

        // ---- ウィンドウ選択 ----

        private void windowCombo_DropDown(object sender, EventArgs e)
        {
            RefreshWindowList();
        }

        private void RefreshWindowList()
        {
            var selected = windowCombo.SelectedItem as WindowItem;
            windowCombo.BeginUpdate();
            try
            {
                windowCombo.Items.Clear();
                foreach (var item in WindowList.Enumerate(Handle))
                {
                    windowCombo.Items.Add(item);
                    if (selected != null && item.Handle == selected.Handle)
                        windowCombo.SelectedItem = item;
                }
            }
            finally
            {
                windowCombo.EndUpdate();
            }
        }

        private void windowCombo_SelectionChangeCommitted(object sender, EventArgs e)
        {
            var item = windowCombo.SelectedItem as WindowItem;
            if (item != null && (currentItem == null || item.Handle != currentItem.Handle))
                OpenWindow(item);
        }

        private void windowOption_CheckedChanged(object sender, EventArgs e)
        {
            // 枠・カーソル・HDR はセッション作成時のオプションなので作り直す
            if (currentItem != null)
                OpenWindow(currentItem);
        }

        private void OpenWindow(WindowItem item)
        {
            CloseWindow();
            currentItem = item;
            var sw = Stopwatch.StartNew();
            var flags = (borderCheck.Checked ? WgcSessionFlags.ShowBorder : WgcSessionFlags.None) |
                        (cursorCheck.Checked ? WgcSessionFlags.CaptureCursor : WgcSessionFlags.None) |
                        (hdrCheck.Checked ? WgcSessionFlags.Hdr : WgcSessionFlags.None);
            wgcSession = new WgcSession(item.Handle, flags);
            double ms = sw.Elapsed.TotalMilliseconds;
            WgcStatus status = wgcSession.Status;
            if (status == WgcStatus.Ok)
                statusLabel.Text = string.Format("キャプチャ開始: {0} (準備 {1:F1} ms)", item.Title, ms);
            else
                statusLabel.Text = "キャプチャ開始に失敗: " + StatusText.Describe(status, wgcSession.HResult);
        }

        private void CloseWindow()
        {
            if (wgcSession != null)
            {
                wgcSession.Dispose();
                wgcSession = null;
            }
            currentItem = null;
        }

        private void ReleaseCaptureResources()
        {
            CloseWindow();
            if (bitmap != null)
            {
                previewBox.Image = null;
                bitmap.Dispose();
                bitmap = null;
            }
        }

        // ---- キャプチャ ----

        // RGBA8 / RGBA16F を受け取るバッファ (GDI+ で直接扱えないため一度ここへコピーする)。大きさが足りれば使い回す
        private byte[] rawBuffer;

        private static readonly WgcFormat[] Formats =
        {
            WgcFormat.Bgra8, WgcFormat.Rgba8, WgcFormat.Bgr24, WgcFormat.Rgba16F,
        };

        private void captureButton_Click(object sender, EventArgs e)
        {
            if (wgcSession == null)
            {
                statusLabel.Text = "対象ウィンドウを選択してください";
                return;
            }

            WgcRegion region = regionCombo.SelectedIndex == 1 ? WgcRegion.Client : WgcRegion.Window;
            WgcFormat format = Formats[Math.Max(formatCombo.SelectedIndex, 0)];
            bool waitNew = waitNewFrameCheck.Checked;
            // BGRA8 / BGR24 は GDI+ の形式と同じなので Bitmap へ直接コピーする。それ以外は表示用に変換する
            bool direct = format == WgcFormat.Bgra8 || format == WgcFormat.Bgr24;
            PixelFormat pixelFormat = format == WgcFormat.Bgr24 ? PixelFormat.Format24bppRgb : PixelFormat.Format32bppArgb;

            // 計測区間
            //   データ取得: ボタン処理開始 → Capture → CopyTo 完了 (アプリのメモリにバイト列が届くまで)
            //   表示完了  : ボタン処理開始 → (表示用変換) → プレビューの再描画完了
            var sw = Stopwatch.StartNew();
            double captureMs, dataMs, convertMs = 0;
            string pixelInfo = "";
            Bitmap oldBitmap = null;
            using (var image = wgcSession.Capture(region, format, waitNew, CaptureTimeoutMs))
            {
                captureMs = sw.Elapsed.TotalMilliseconds;
                DateTime capturedAt = DateTime.Now;
                WgcStatus status = image.Status;
                if (status != WgcStatus.Ok)
                {
                    statusLabel.Text = "キャプチャ失敗: " + StatusText.Describe(status, image.HResult);
                    if (format == WgcFormat.Rgba16F && !hdrCheck.Checked)
                        statusLabel.Text += " (RGBA16F は「HDR (FP16) で受け取る」が必要)";
                    dataTimeLabel.Text = string.Format("データ取得 - (Capture {0:F2} ms)", captureMs);
                    displayTimeLabel.Text = "表示 -";
                    return;
                }

                int width = image.Width;
                int height = image.Height;
                if (bitmap == null || bitmap.Width != width || bitmap.Height != height || bitmap.PixelFormat != pixelFormat)
                {
                    oldBitmap = bitmap;
                    bitmap = new Bitmap(width, height, pixelFormat);
                }

                WgcStatus copyStatus;
                if (direct)
                {
                    var data = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, pixelFormat);
                    try
                    {
                        copyStatus = image.CopyTo(data.Scan0, data.Stride, data.Stride * height);
                    }
                    finally
                    {
                        bitmap.UnlockBits(data);
                    }
                    dataMs = sw.Elapsed.TotalMilliseconds;
                }
                else
                {
                    int rawStride = width * format.BytesPerPixel();
                    int rawSize = rawStride * height;
                    if (rawBuffer == null || rawBuffer.Length < rawSize)
                        rawBuffer = new byte[rawSize];
                    copyStatus = image.CopyTo(rawBuffer, rawStride);
                    dataMs = sw.Elapsed.TotalMilliseconds;

                    if (copyStatus == WgcStatus.Ok)
                    {
                        var data = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, pixelFormat);
                        try
                        {
                            if (format == WgcFormat.Rgba8)
                                DisplayConvert.Rgba8ToBgra(rawBuffer, rawStride, data.Scan0, data.Stride, width, height);
                            else
                                DisplayConvert.Rgba16fToBgra(rawBuffer, rawStride, data.Scan0, data.Stride, width, height);
                        }
                        finally
                        {
                            bitmap.UnlockBits(data);
                        }
                        convertMs = sw.Elapsed.TotalMilliseconds - dataMs;

                        if (format == WgcFormat.Rgba16F)
                        {
                            // 中心ピクセルの値 (scRGB、1.0 = 80 nit) を表示する
                            var p = DisplayConvert.ReadHalfPixel(rawBuffer, (height / 2) * rawStride + (width / 2) * 8);
                            pixelInfo = string.Format(" 中心 RGBA=({0:F3}, {1:F3}, {2:F3}, {3:F2})", p[0], p[1], p[2], p[3]);
                        }
                    }
                }

                if (copyStatus != WgcStatus.Ok)
                {
                    saveButton.Enabled = false; // ビットマップの中身が不完全なため
                    bitmapHasHdr = false;
                    statusLabel.Text = "コピー失敗: " + StatusText.Describe(copyStatus, 0);
                    if (oldBitmap != null)
                    {
                        previewBox.Image = bitmap;
                        oldBitmap.Dispose();
                    }
                    return;
                }
                sizeLabel.Text = string.Format("{0} x {1}", width, height);
                bitmapCapturedAt = capturedAt;
                bitmapHasHdr = format == WgcFormat.Rgba16F;
                hdrStride = width * format.BytesPerPixel();
            }

            previewBox.Image = bitmap;
            previewBox.Refresh(); // 同期的に再描画させて表示完了までを計る
            double displayMs = sw.Elapsed.TotalMilliseconds;
            if (oldBitmap != null)
                oldBitmap.Dispose();

            dataTimeLabel.Text = string.Format("データ取得 {0:F2} ms (Capture {1:F2} + CopyTo {2:F2})", dataMs, captureMs, dataMs - captureMs);
            displayTimeLabel.Text = direct
                ? string.Format("表示完了 {0:F2} ms", displayMs)
                : string.Format("表示完了 {0:F2} ms (表示用変換 {1:F2})", displayMs, convertMs);
            statusLabel.Text = string.Format("キャプチャ成功 ({0}): {1}{2}", formatCombo.Text, currentItem != null ? currentItem.Title : "", pixelInfo);
            saveButton.Enabled = true;
        }

        // ---- 保存 ----

        // プレビューに表示中の画像を保存する。
        // PNG: 32bpp (BGRA8 / RGBA8 / RGBA16F) はアルファ付き (ウィンドウの角の透明部分も残る)、BGR24 は不透明になる。
        //      RGBA16F は表示用変換後 (scRGB の 1.0 を白として切り詰めた sRGB 8bit) の画像を保存する
        // EXR: RGBA16F のときだけ選べる。受け取った値 (scRGB リニア、乗算済みアルファ) をそのまま非圧縮で保存する
        private void saveButton_Click(object sender, EventArgs e)
        {
            if (bitmap == null)
                return;
            using (var dialog = new SaveFileDialog())
            {
                dialog.Filter = bitmapHasHdr
                    ? "PNG 画像 (*.png)|*.png|OpenEXR 画像 (*.exr)|*.exr"
                    : "PNG 画像 (*.png)|*.png";
                dialog.DefaultExt = "png";
                dialog.FileName = "capture_" + bitmapCapturedAt.ToString("yyyyMMdd_HHmmss_ff");
                if (dialog.ShowDialog(this) != DialogResult.OK)
                    return;
                try
                {
                    // 種類の選択より、入力された拡張子を優先する
                    string ext = System.IO.Path.GetExtension(dialog.FileName);
                    bool exr = bitmapHasHdr && (ext.Equals(".exr", StringComparison.OrdinalIgnoreCase) ||
                                                (!ext.Equals(".png", StringComparison.OrdinalIgnoreCase) && dialog.FilterIndex == 2));
                    if (exr)
                        ExrWriter.Save(dialog.FileName, rawBuffer, hdrStride, bitmap.Width, bitmap.Height);
                    else
                        SavePng(bitmap, dialog.FileName);
                    statusLabel.Text = "保存しました: " + dialog.FileName;
                }
                catch (Exception ex)
                {
                    statusLabel.Text = "保存に失敗: " + ex.Message;
                }
            }
        }

        // キャプチャの色は乗算済みアルファ (角のアンチエイリアス部分は色もアルファ倍されている)。
        // 同じメモリを Format32bppPArgb として見せて保存し、PNG 用のストレートアルファへ GDI+ に戻させる
        private static void SavePng(Bitmap source, string path)
        {
            if (source.PixelFormat != PixelFormat.Format32bppArgb)
            {
                source.Save(path, ImageFormat.Png);
                return;
            }
            var rect = new Rectangle(0, 0, source.Width, source.Height);
            var data = source.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            try
            {
                using (var premultiplied = new Bitmap(data.Width, data.Height, data.Stride, PixelFormat.Format32bppPArgb, data.Scan0))
                    premultiplied.Save(path, ImageFormat.Png);
            }
            finally
            {
                source.UnlockBits(data);
            }
        }

        // ---- プレビュー ----

        private void fitCheck_CheckedChanged(object sender, EventArgs e)
        {
            if (fitCheck.Checked)
            {
                previewBox.SizeMode = PictureBoxSizeMode.Zoom;
                previewBox.Dock = DockStyle.Fill;
            }
            else
            {
                previewBox.Dock = DockStyle.None;
                previewBox.SizeMode = PictureBoxSizeMode.AutoSize;
                previewBox.Location = Point.Empty;
            }
        }
    }
}
