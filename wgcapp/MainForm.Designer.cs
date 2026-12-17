namespace wgcapp
{
    partial class MainForm
    {
        private System.ComponentModel.IContainer components = null;

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                if (components != null)
                    components.Dispose();
                ReleaseCaptureResources();
            }
            base.Dispose(disposing);
        }

        #region Windows Form Designer generated code

        private void InitializeComponent()
        {
            this.components = new System.ComponentModel.Container();
            this.toolPanel = new System.Windows.Forms.FlowLayoutPanel();
            this.targetLabel = new System.Windows.Forms.Label();
            this.windowCombo = new System.Windows.Forms.ComboBox();
            this.regionLabel = new System.Windows.Forms.Label();
            this.regionCombo = new System.Windows.Forms.ComboBox();
            this.formatLabel = new System.Windows.Forms.Label();
            this.formatCombo = new System.Windows.Forms.ComboBox();
            this.waitNewFrameCheck = new System.Windows.Forms.CheckBox();
            this.borderCheck = new System.Windows.Forms.CheckBox();
            this.cursorCheck = new System.Windows.Forms.CheckBox();
            this.hdrCheck = new System.Windows.Forms.CheckBox();
            this.idleTimeoutLabel = new System.Windows.Forms.Label();
            this.idleTimeoutBox = new System.Windows.Forms.NumericUpDown();
            this.fitCheck = new System.Windows.Forms.CheckBox();
            this.captureButton = new System.Windows.Forms.Button();
            this.saveButton = new System.Windows.Forms.Button();
            this.previewPanel = new System.Windows.Forms.Panel();
            this.previewBox = new System.Windows.Forms.PictureBox();
            this.statusStrip = new System.Windows.Forms.StatusStrip();
            this.statusLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.sizeLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.dataTimeLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.displayTimeLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.sessionCountLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.purgeTimer = new System.Windows.Forms.Timer(this.components);
            this.toolPanel.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.idleTimeoutBox)).BeginInit();
            this.previewPanel.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.previewBox)).BeginInit();
            this.statusStrip.SuspendLayout();
            this.SuspendLayout();
            //
            // toolPanel
            //
            this.toolPanel.AutoSize = true;
            this.toolPanel.Controls.Add(this.targetLabel);
            this.toolPanel.Controls.Add(this.windowCombo);
            this.toolPanel.Controls.Add(this.regionLabel);
            this.toolPanel.Controls.Add(this.regionCombo);
            this.toolPanel.Controls.Add(this.formatLabel);
            this.toolPanel.Controls.Add(this.formatCombo);
            this.toolPanel.Controls.Add(this.waitNewFrameCheck);
            this.toolPanel.Controls.Add(this.borderCheck);
            this.toolPanel.Controls.Add(this.cursorCheck);
            this.toolPanel.Controls.Add(this.hdrCheck);
            this.toolPanel.Controls.Add(this.idleTimeoutLabel);
            this.toolPanel.Controls.Add(this.idleTimeoutBox);
            this.toolPanel.Controls.Add(this.fitCheck);
            this.toolPanel.Controls.Add(this.captureButton);
            this.toolPanel.Controls.Add(this.saveButton);
            this.toolPanel.Dock = System.Windows.Forms.DockStyle.Top;
            this.toolPanel.Location = new System.Drawing.Point(0, 0);
            this.toolPanel.Name = "toolPanel";
            this.toolPanel.Padding = new System.Windows.Forms.Padding(4);
            this.toolPanel.Size = new System.Drawing.Size(984, 62);
            this.toolPanel.TabIndex = 0;
            //
            // targetLabel
            //
            this.targetLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.targetLabel.AutoSize = true;
            this.targetLabel.Name = "targetLabel";
            this.targetLabel.TabIndex = 0;
            this.targetLabel.Text = "対象ウィンドウ:";
            //
            // windowCombo
            //
            this.windowCombo.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.windowCombo.DropDownWidth = 600;
            this.windowCombo.Name = "windowCombo";
            this.windowCombo.Size = new System.Drawing.Size(360, 20);
            this.windowCombo.TabIndex = 1;
            this.windowCombo.DropDown += new System.EventHandler(this.windowCombo_DropDown);
            this.windowCombo.SelectionChangeCommitted += new System.EventHandler(this.windowCombo_SelectionChangeCommitted);
            //
            // regionLabel
            //
            this.regionLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.regionLabel.AutoSize = true;
            this.regionLabel.Name = "regionLabel";
            this.regionLabel.TabIndex = 2;
            this.regionLabel.Text = "領域:";
            //
            // regionCombo
            //
            this.regionCombo.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.regionCombo.Items.AddRange(new object[] {
            "ウィンドウ全体",
            "クライアント領域"});
            this.regionCombo.Name = "regionCombo";
            this.regionCombo.Size = new System.Drawing.Size(120, 20);
            this.regionCombo.TabIndex = 3;
            //
            // formatLabel
            //
            this.formatLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.formatLabel.AutoSize = true;
            this.formatLabel.Name = "formatLabel";
            this.formatLabel.TabIndex = 4;
            this.formatLabel.Text = "形式:";
            //
            // formatCombo
            //
            this.formatCombo.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.formatCombo.Items.AddRange(new object[] {
            "BGRA8",
            "RGBA8",
            "BGR24",
            "RGBA16F"});
            this.formatCombo.Name = "formatCombo";
            this.formatCombo.Size = new System.Drawing.Size(80, 20);
            this.formatCombo.TabIndex = 5;
            //
            // waitNewFrameCheck
            //
            this.waitNewFrameCheck.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.waitNewFrameCheck.AutoSize = true;
            this.waitNewFrameCheck.Name = "waitNewFrameCheck";
            this.waitNewFrameCheck.TabIndex = 6;
            this.waitNewFrameCheck.Text = "新しいフレームを待つ";
            this.waitNewFrameCheck.UseVisualStyleBackColor = true;
            //
            // borderCheck
            //
            this.borderCheck.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.borderCheck.AutoSize = true;
            this.borderCheck.Name = "borderCheck";
            this.borderCheck.TabIndex = 7;
            this.borderCheck.Text = "枠を表示";
            this.borderCheck.UseVisualStyleBackColor = true;
            this.borderCheck.CheckedChanged += new System.EventHandler(this.sessionOption_Changed);
            //
            // cursorCheck
            //
            this.cursorCheck.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.cursorCheck.AutoSize = true;
            this.cursorCheck.Name = "cursorCheck";
            this.cursorCheck.TabIndex = 8;
            this.cursorCheck.Text = "カーソルを含める";
            this.cursorCheck.UseVisualStyleBackColor = true;
            this.cursorCheck.CheckedChanged += new System.EventHandler(this.sessionOption_Changed);
            //
            // hdrCheck
            //
            this.hdrCheck.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.hdrCheck.AutoSize = true;
            this.hdrCheck.Name = "hdrCheck";
            this.hdrCheck.TabIndex = 9;
            this.hdrCheck.Text = "HDR (FP16) で受け取る";
            this.hdrCheck.UseVisualStyleBackColor = true;
            this.hdrCheck.CheckedChanged += new System.EventHandler(this.sessionOption_Changed);
            //
            // idleTimeoutLabel
            //
            this.idleTimeoutLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.idleTimeoutLabel.AutoSize = true;
            this.idleTimeoutLabel.Name = "idleTimeoutLabel";
            this.idleTimeoutLabel.TabIndex = 10;
            this.idleTimeoutLabel.Text = "セッションのタイムアウト (秒):";
            //
            // idleTimeoutBox
            //
            this.idleTimeoutBox.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.idleTimeoutBox.Maximum = new decimal(new int[] {
            3600,
            0,
            0,
            0});
            this.idleTimeoutBox.Minimum = new decimal(new int[] {
            1,
            0,
            0,
            0});
            this.idleTimeoutBox.Name = "idleTimeoutBox";
            this.idleTimeoutBox.Size = new System.Drawing.Size(60, 19);
            this.idleTimeoutBox.TabIndex = 11;
            this.idleTimeoutBox.Value = new decimal(new int[] {
            10,
            0,
            0,
            0});
            this.idleTimeoutBox.ValueChanged += new System.EventHandler(this.sessionOption_Changed);
            //
            // fitCheck
            //
            this.fitCheck.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.fitCheck.AutoSize = true;
            this.fitCheck.Name = "fitCheck";
            this.fitCheck.TabIndex = 12;
            this.fitCheck.Text = "プレビューを領域に合わせる";
            this.fitCheck.UseVisualStyleBackColor = true;
            this.fitCheck.CheckedChanged += new System.EventHandler(this.fitCheck_CheckedChanged);
            //
            // captureButton
            //
            this.captureButton.AutoSize = true;
            this.captureButton.Name = "captureButton";
            this.captureButton.Size = new System.Drawing.Size(90, 26);
            this.captureButton.TabIndex = 13;
            this.captureButton.Text = "キャプチャ";
            this.captureButton.UseVisualStyleBackColor = true;
            this.captureButton.Click += new System.EventHandler(this.captureButton_Click);
            //
            // saveButton
            //
            this.saveButton.AutoSize = true;
            this.saveButton.Enabled = false;
            this.saveButton.Name = "saveButton";
            this.saveButton.Size = new System.Drawing.Size(90, 26);
            this.saveButton.TabIndex = 14;
            this.saveButton.Text = "保存...";
            this.saveButton.UseVisualStyleBackColor = true;
            this.saveButton.Click += new System.EventHandler(this.saveButton_Click);
            //
            // previewPanel
            //
            this.previewPanel.AutoScroll = true;
            this.previewPanel.BackColor = System.Drawing.Color.DimGray;
            this.previewPanel.Controls.Add(this.previewBox);
            this.previewPanel.Dock = System.Windows.Forms.DockStyle.Fill;
            this.previewPanel.Name = "previewPanel";
            this.previewPanel.TabIndex = 1;
            //
            // previewBox
            //
            this.previewBox.Location = new System.Drawing.Point(0, 0);
            this.previewBox.Name = "previewBox";
            this.previewBox.Size = new System.Drawing.Size(100, 100);
            this.previewBox.SizeMode = System.Windows.Forms.PictureBoxSizeMode.AutoSize;
            this.previewBox.TabIndex = 0;
            this.previewBox.TabStop = false;
            //
            // statusStrip
            //
            this.statusStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.statusLabel,
            this.sizeLabel,
            this.dataTimeLabel,
            this.displayTimeLabel,
            this.sessionCountLabel});
            this.statusStrip.Name = "statusStrip";
            this.statusStrip.TabIndex = 2;
            //
            // statusLabel
            //
            this.statusLabel.Name = "statusLabel";
            this.statusLabel.Spring = true;
            this.statusLabel.TextAlign = System.Drawing.ContentAlignment.MiddleLeft;
            //
            // sizeLabel
            //
            this.sizeLabel.BorderSides = System.Windows.Forms.ToolStripStatusLabelBorderSides.Left;
            this.sizeLabel.Name = "sizeLabel";
            //
            // dataTimeLabel
            //
            this.dataTimeLabel.BorderSides = System.Windows.Forms.ToolStripStatusLabelBorderSides.Left;
            this.dataTimeLabel.Name = "dataTimeLabel";
            //
            // displayTimeLabel
            //
            this.displayTimeLabel.BorderSides = System.Windows.Forms.ToolStripStatusLabelBorderSides.Left;
            this.displayTimeLabel.Name = "displayTimeLabel";
            //
            // sessionCountLabel
            //
            this.sessionCountLabel.BorderSides = System.Windows.Forms.ToolStripStatusLabelBorderSides.Left;
            this.sessionCountLabel.Name = "sessionCountLabel";
            //
            // purgeTimer
            //
            this.purgeTimer.Enabled = true;
            this.purgeTimer.Interval = 500;
            this.purgeTimer.Tick += new System.EventHandler(this.purgeTimer_Tick);
            //
            // MainForm
            //
            this.AutoScaleDimensions = new System.Drawing.SizeF(6F, 12F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Font;
            this.ClientSize = new System.Drawing.Size(984, 661);
            this.Controls.Add(this.previewPanel);
            this.Controls.Add(this.statusStrip);
            this.Controls.Add(this.toolPanel);
            this.Name = "MainForm";
            this.Text = "wgcapp";
            this.Load += new System.EventHandler(this.MainForm_Load);
            this.toolPanel.ResumeLayout(false);
            this.toolPanel.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.idleTimeoutBox)).EndInit();
            this.previewPanel.ResumeLayout(false);
            this.previewPanel.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.previewBox)).EndInit();
            this.statusStrip.ResumeLayout(false);
            this.statusStrip.PerformLayout();
            this.ResumeLayout(false);
            this.PerformLayout();
        }

        #endregion

        private System.Windows.Forms.FlowLayoutPanel toolPanel;
        private System.Windows.Forms.Label targetLabel;
        private System.Windows.Forms.ComboBox windowCombo;
        private System.Windows.Forms.Label regionLabel;
        private System.Windows.Forms.ComboBox regionCombo;
        private System.Windows.Forms.Label formatLabel;
        private System.Windows.Forms.ComboBox formatCombo;
        private System.Windows.Forms.CheckBox waitNewFrameCheck;
        private System.Windows.Forms.CheckBox borderCheck;
        private System.Windows.Forms.CheckBox cursorCheck;
        private System.Windows.Forms.CheckBox hdrCheck;
        private System.Windows.Forms.Label idleTimeoutLabel;
        private System.Windows.Forms.NumericUpDown idleTimeoutBox;
        private System.Windows.Forms.CheckBox fitCheck;
        private System.Windows.Forms.Button captureButton;
        private System.Windows.Forms.Button saveButton;
        private System.Windows.Forms.Panel previewPanel;
        private System.Windows.Forms.PictureBox previewBox;
        private System.Windows.Forms.StatusStrip statusStrip;
        private System.Windows.Forms.ToolStripStatusLabel statusLabel;
        private System.Windows.Forms.ToolStripStatusLabel sizeLabel;
        private System.Windows.Forms.ToolStripStatusLabel dataTimeLabel;
        private System.Windows.Forms.ToolStripStatusLabel displayTimeLabel;
        private System.Windows.Forms.ToolStripStatusLabel sessionCountLabel;
        private System.Windows.Forms.Timer purgeTimer;
    }
}
