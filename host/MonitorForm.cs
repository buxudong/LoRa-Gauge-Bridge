using System;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.IO.Ports;
using System.Windows.Forms;

namespace LoRaGaugeHost
{
    internal sealed class MonitorForm : Form
    {
        private static readonly Color Ink = Color.FromArgb(22, 38, 56);
        private static readonly Color Muted = Color.FromArgb(81, 98, 118);
        private static readonly Color Accent = Color.FromArgb(0, 99, 105);
        private static readonly Color Alert = Color.FromArgb(158, 69, 25);
        private static readonly DateTimeOffset UnixEpoch = new DateTimeOffset(1970, 1, 1, 0, 0, 0, TimeSpan.Zero);
        private const decimal AnalogFullScale = 5000m;
        private const decimal VoltageFullScale = 3.3m;
        private const decimal LevelFullScale = 5m;

        private readonly ComboBox ports = new ComboBox { Name = "ports", DropDownStyle = ComboBoxStyle.DropDownList, Width = 96 };
        private readonly Button refresh = new Button { Text = "刷新端口", AutoSize = true };
        private readonly Button connect = new Button { Name = "connect", Text = "连接", AutoSize = true };
        private readonly Label connectionStatus = new Label { Name = "connectionStatus", AutoSize = true };
        private readonly Label sequence = CreateValueLabel("sequence");
        private readonly Label timestamp = CreateValueLabel("timestamp");
        private readonly Label elapsed = CreateValueLabel("elapsed");
        private readonly Label counters = new Label { Name = "counters", AutoSize = true };
        private readonly DataGridView samples = new DataGridView { Name = "samples" };
        private readonly Timer receiveTimer = new Timer { Interval = 80 };
        private readonly byte[] receiveBuffer = new byte[4096];

        private SerialPort serial;
        private ReportParser parser;
        private long validFrames;

        public MonitorForm()
        {
            Text = "LoRa 网关采集监视";
            AutoScaleMode = AutoScaleMode.Dpi;
            Font = new Font("Microsoft YaHei UI", 10);
            ForeColor = Ink;
            BackColor = Color.FromArgb(244, 247, 250);
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(980, 660);
            MinimumSize = new Size(800, 430);

            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, Padding = new Padding(24, 18, 24, 14), ColumnCount = 1, RowCount = 5 };
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            Controls.Add(layout);

            var heading = new Label { Text = Text, Font = new Font(Font.FontFamily, 20, FontStyle.Bold), AutoSize = true, Margin = new Padding(0, 0, 0, 10) };
            layout.Controls.Add(heading, 0, 0);
            layout.Controls.Add(CreateConnectionBar(), 0, 1);
            layout.Controls.Add(CreateRoundPanel(), 0, 2);
            ConfigureGrid();
            layout.Controls.Add(samples, 0, 3);
            counters.ForeColor = Muted;
            counters.Margin = new Padding(0, 9, 0, 0);
            layout.Controls.Add(counters, 0, 4);

            refresh.Click += delegate { RefreshPorts(); };
            connect.Click += delegate { ToggleConnection(); };
            ports.SelectedIndexChanged += delegate
            {
                if (serial == null)
                    UpdatePortSelection();
            };
            receiveTimer.Tick += delegate { Receive(); };
            RefreshPorts();
            ClearReport();
        }

        private FlowLayoutPanel CreateConnectionBar()
        {
            var bar = new FlowLayoutPanel { AutoSize = true, Dock = DockStyle.Fill, WrapContents = true, Margin = new Padding(0, 0, 0, 10) };
            bar.Controls.Add(new Label { Text = "串口", AutoSize = true, Margin = new Padding(0, 8, 6, 0) });
            bar.Controls.Add(ports);
            bar.Controls.Add(refresh);
            bar.Controls.Add(connect);
            bar.Controls.Add(new Label { Text = "115200 · 8N1", ForeColor = Muted, AutoSize = true, Margin = new Padding(10, 8, 8, 0) });
            connectionStatus.Margin = new Padding(8, 8, 0, 0);
            connectionStatus.MaximumSize = new Size(300, 0);
            bar.Controls.Add(connectionStatus);
            return bar;
        }

        private TableLayoutPanel CreateRoundPanel()
        {
            var panel = new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, BackColor = Color.White, Padding = new Padding(12, 6, 12, 6), Margin = new Padding(0, 0, 0, 12), ColumnCount = 3, RowCount = 2 };
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 23));
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 54));
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 23));
            string[] labels = { "轮询序号", "网关时间戳", "本轮耗时" };
            Label[] values = { sequence, timestamp, elapsed };
            for (int i = 0; i < labels.Length; i++)
            {
                panel.Controls.Add(new Label { Text = labels[i], AutoSize = true, ForeColor = Muted }, i, 0);
                panel.Controls.Add(values[i], i, 1);
            }
            return panel;
        }

        private static Label CreateValueLabel(string name)
        {
            return new Label { Name = name, AutoSize = true, Font = new Font("Microsoft YaHei UI", 12, FontStyle.Bold) };
        }

        private void ConfigureGrid()
        {
            samples.Dock = DockStyle.Fill;
            samples.Margin = Padding.Empty;
            samples.BackgroundColor = Color.White;
            samples.GridColor = Color.FromArgb(226, 233, 239);
            samples.BorderStyle = BorderStyle.None;
            samples.CellBorderStyle = DataGridViewCellBorderStyle.SingleHorizontal;
            samples.ReadOnly = true;
            samples.AllowUserToAddRows = false;
            samples.AllowUserToDeleteRows = false;
            samples.AllowUserToResizeRows = false;
            samples.RowHeadersVisible = false;
            samples.MultiSelect = false;
            samples.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
            samples.EnableHeadersVisualStyles = false;
            samples.ColumnHeadersDefaultCellStyle.BackColor = Color.FromArgb(27, 48, 70);
            samples.ColumnHeadersDefaultCellStyle.ForeColor = Color.White;
            samples.ColumnHeadersDefaultCellStyle.Alignment = DataGridViewContentAlignment.MiddleCenter;
            samples.ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize;
            samples.AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill;
            samples.DefaultCellStyle.Alignment = DataGridViewContentAlignment.MiddleCenter;
            samples.AlternatingRowsDefaultCellStyle.BackColor = Color.FromArgb(247, 250, 252);
            samples.AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.AllCells;
            samples.DefaultCellStyle.Padding = new Padding(0, 2, 0, 2);
            string[] headers = { "节点地址", "本轮状态",
                "AI1 原值", "AI1 电压 (V)", "AI1 液位 (m)",
                "AI2 原值", "AI2 电压 (V)", "AI2 液位 (m)", "DI1", "DI2" };
            for (int i = 0; i < headers.Length; i++)
            {
                samples.Columns.Add(new DataGridViewTextBoxColumn
                {
                    Name = headers[i], HeaderText = headers[i], FillWeight = i == 1 ? 115 : 100,
                    SortMode = DataGridViewColumnSortMode.NotSortable
                });
            }
            for (int i = 0; i < ReportParser.NodeCount; i++)
                samples.Rows.Add(new object[] { i + 1 });
        }

        private void RefreshPorts()
        {
            string selected = ports.SelectedItem as string;
            string[] names = SerialPort.GetPortNames();
            Array.Sort(names, StringComparer.OrdinalIgnoreCase);
            ports.Items.Clear();
            ports.Items.AddRange(names);
            int index = Array.IndexOf(names, selected);
            ports.SelectedIndex = index >= 0 ? index : (names.Length == 1 ? 0 : -1);
            UpdatePortSelection();
        }

        private void UpdatePortSelection()
        {
            connect.Enabled = ports.SelectedIndex >= 0;
            string status = ports.Items.Count == 0 ? "未检测到串口"
                : connect.Enabled ? "未连接" : "请选择串口";
            SetConnectionStatus(status, Muted);
        }

        private void ToggleConnection()
        {
            if (serial != null)
            {
                Disconnect("已断开", Muted);
                return;
            }

            string name = ports.SelectedItem as string;
            if (name == null)
                return;

            var candidate = new SerialPort(name, 115200, Parity.None, 8, StopBits.One);
            candidate.Handshake = Handshake.None;
            candidate.ReadTimeout = 60;
            try
            {
                candidate.Open();
                candidate.DiscardInBuffer();
            }
            catch (Exception error)
            {
                DisposePort(candidate);
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidOperationException))
                    throw;
                SetConnectionStatus("打开 " + name + " 失败：" + error.Message, Alert);
                return;
            }

            serial = candidate;
            parser = new ReportParser();
            validFrames = 0;
            ClearReport();
            ports.Enabled = false;
            refresh.Enabled = false;
            connect.Text = "断开";
            SetConnectionStatus("已连接 " + name + " · 等待上报", Accent);
            receiveTimer.Start();
        }

        private void Receive()
        {
            if (serial == null)
                return;

            try
            {
                int available = Math.Min(serial.BytesToRead, receiveBuffer.Length);
                if (available == 0)
                    return;
                int count = serial.Read(receiveBuffer, 0, available);
                parser.Feed(receiveBuffer, count, ShowReport);
                UpdateCounters();
            }
            catch (TimeoutException)
            {
                // The next timer tick can read any subsequent bytes.
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidOperationException))
                    throw;
                Disconnect("串口已断开：" + error.Message, Alert);
            }
        }

        private void ShowReport(GatewayReport report)
        {
            if (++validFrames == 1)
                SetConnectionStatus("已连接 " + serial.PortName, Accent);
            sequence.Text = report.Sequence.ToString();
            timestamp.Text = report.UnixSeconds == 0
                ? "未校时（0）"
                : UnixEpoch.AddSeconds(report.UnixSeconds).ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss zzz");
            elapsed.Text = (report.ElapsedTenths / 10m).ToString("0.0") + " 秒";

            for (int i = 0; i < report.Nodes.Length; i++)
            {
                NodeSample node = report.Nodes[i];
                DataGridViewRow row = samples.Rows[i];
                row.Cells[1].Style.ForeColor = node.Missing ? Alert : Accent;
                row.SetValues(i + 1, node.Missing ? "本轮缺失" : "有效",
                    node.Missing ? "FF" : node.Ai1.ToString(),
                    FormatAnalog(node.Ai1, VoltageFullScale), FormatAnalog(node.Ai1, LevelFullScale),
                    node.Missing ? "FF" : node.Ai2.ToString(),
                    FormatAnalog(node.Ai2, VoltageFullScale), FormatAnalog(node.Ai2, LevelFullScale),
                    node.Missing ? "FF" : FormatDi(node.Di1), node.Missing ? "FF" : FormatDi(node.Di2));
            }
            samples.ClearSelection();
        }

        private static string FormatAnalog(ushort raw, decimal fullScale)
        {
            if (raw > AnalogFullScale)
                return "—";

            return (raw * fullScale / AnalogFullScale).ToString("0.000", CultureInfo.InvariantCulture);
        }

        private static string FormatDi(byte value)
        {
            switch (value)
            {
                case 0: return "低（0）";
                case 1: return "高（1）";
                default: return "0x" + value.ToString("X2");
            }
        }

        private void ClearReport()
        {
            sequence.Text = timestamp.Text = elapsed.Text = "—";
            for (int i = 0; i < samples.Rows.Count; i++)
            {
                samples.Rows[i].Cells[1].Style.ForeColor = Muted;
                samples.Rows[i].SetValues(i + 1, "等待上报", "—", "—", "—", "—", "—", "—", "—", "—");
            }
            samples.ClearSelection();
            UpdateCounters();
        }

        private void UpdateCounters()
        {
            counters.Text = string.Format("有效帧  {0}     校验失败  {1}", validFrames, parser == null ? 0 : parser.InvalidFrames);
        }

        private void SetConnectionStatus(string text, Color color)
        {
            connectionStatus.Text = text;
            connectionStatus.ForeColor = color;
        }

        private void Disconnect(string message, Color color)
        {
            ClosePort();
            ports.Enabled = true;
            refresh.Enabled = true;
            connect.Text = "连接";
            SetConnectionStatus(message, color);
        }

        private void ClosePort()
        {
            receiveTimer.Stop();
            SerialPort closing = serial;
            serial = null;
            if (closing != null)
                DisposePort(closing);
        }

        private static void DisposePort(SerialPort port)
        {
            try
            {
                port.Dispose();
            }
            catch (IOException)
            {
                // An unplugged port is already unavailable.
            }
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                ClosePort();
                receiveTimer.Dispose();
            }
            base.Dispose(disposing);
        }
    }
}
