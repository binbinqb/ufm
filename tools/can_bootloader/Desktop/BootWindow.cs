// BootWindow.cs: operator confirmation → one worker owns CAN → result.
// Author: binbina <qingbinjia@qq.com>

using System.Diagnostics;
using UfmBoot;

namespace UfmBoot.Desktop;

internal sealed class BootWindow : Form
{
    private readonly ComboBox transport = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 143 };
    private readonly ComboBox bitrate = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 78 };
    private readonly NumericUpDown channel = new() { Minimum = 0, Maximum = 255, Width = 62 };
    private readonly CheckBox benchConfirmed = new() { Text = "已确认独立 EVB 台架", AutoSize = true };
    private readonly TextBox imagePath = new() { ReadOnly = true, Dock = DockStyle.Fill };
    private readonly Button browse = new() { Text = "选择 APP…", AutoSize = true };
    private readonly Button query = new() { Text = "读取 ECU 状态", AutoSize = true };
    private readonly Button write = new() { Text = "模拟刷写", AutoSize = true };
    private readonly Button resetSimulation = new() { Text = "重置模拟 ECU", AutoSize = true };
    private readonly Button cancel = new() { Text = "停止等待", AutoSize = true };
    private readonly Label status = new() { Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft };
    private readonly ProgressBar progress = new() { Dock = DockStyle.Fill, Maximum = 100 };
    private readonly RichTextBox log = new() { Dock = DockStyle.Fill, ReadOnly = true, DetectUrls = false };
    private CancellationTokenSource? operation;
    private BootStatus? lastRealStatus;
    private SimulatedEcu simulatedEcu = new();
    private bool closeAfterOperation;

    public BootWindow()
    {
        Text = "UFM | CVM0146 CAN Boot V1";
        StartPosition = FormStartPosition.CenterScreen;
        MinimumSize = new Size(760, 450);
        ClientSize = new Size(880, 560);
        AutoScaleMode = AutoScaleMode.Dpi;

        transport.Items.AddRange(["模拟（默认，无硬件）", "Kvaser（真实台架）"]);
        transport.SelectedIndex = 0;
        bitrate.Items.AddRange(["125", "250", "500", "1000"]);
        bitrate.SelectedIndex = 2;

        var layout = new TableLayoutPanel
        {
            Dock = DockStyle.Fill, Padding = new Padding(14), ColumnCount = 1, RowCount = 6
        };
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 38));
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 24));
        layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100));

        layout.Controls.Add(Row(Caption("连接"), transport, Caption("索引："), channel, Caption("kbps："), bitrate,
            benchConfirmed), 0, 0);
        var fileRow = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 3 };
        fileRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        fileRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        fileRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        fileRow.Controls.Add(Caption("APP 固件"));
        fileRow.Controls.Add(imagePath);
        fileRow.Controls.Add(browse);
        layout.Controls.Add(fileRow, 0, 1);
        layout.Controls.Add(status, 0, 2);
        layout.Controls.Add(Row(query, write, cancel, resetSimulation), 0, 3);
        layout.Controls.Add(progress, 0, 4);
        layout.Controls.Add(log, 0, 5);
        Controls.Add(layout);

        transport.SelectedIndexChanged += (_, _) =>
        {
            lastRealStatus = null;
            benchConfirmed.Checked = false;
            SetButtons();
        };
        benchConfirmed.CheckedChanged += (_, _) => InvalidateStatus();
        channel.ValueChanged += (_, _) => InvalidateStatus();
        bitrate.SelectedIndexChanged += (_, _) => InvalidateStatus();
        browse.Click += (_, _) => PickImage();
        query.Click += async (_, _) => await RunOperation(false);
        write.Click += async (_, _) => await RunOperation(true);
        resetSimulation.Click += (_, _) =>
        {
            simulatedEcu = new SimulatedEcu();
            progress.Value = 0;
            WriteLog("模拟 ECU 已恢复至初始状态；未访问硬件。");
        };
        cancel.Click += (_, _) => RequestCancellation();
        FormClosing += OnFormClosing;
        SetButtons();
        WriteLog("默认使用模拟 ECU。不会打开驱动或发送总线帧。");
    }

    /// <summary>Exercise the visible enable rules without opening a CAN link or image file.</summary>
    internal int CheckOfflineUi()
    {
        if (IsReal || !query.Enabled || write.Enabled)
            return 1;

        imagePath.Text = "offline-smoke.bin";
        transport.SelectedIndex = 1;
        benchConfirmed.Checked = true;
        if (write.Enabled)
            return 2;

        lastRealStatus = new BootStatus(BootStatus.BootRole, new Version(1, 0, 0), false, false, 0);
        SetButtons();
        if (write.Enabled)
            return 3;

        lastRealStatus = new BootStatus(BootStatus.BootRole, new Version(1, 0, 0), true, true, 0);
        SetButtons();
        if (!write.Enabled)
            return 4;

        channel.Value++;
        if (write.Enabled)
            return 5;

        return 0;
    }

    private bool IsReal => transport.SelectedIndex == 1;

    private static Label Caption(string text) => new()
    {
        Text = text, AutoSize = true, Margin = new Padding(4, 7, 4, 2)
    };

    private static FlowLayoutPanel Row(params Control[] controls)
    {
        var row = new FlowLayoutPanel { Dock = DockStyle.Top, AutoSize = true, WrapContents = true };
        row.Controls.AddRange(controls);
        return row;
    }

    private void SetButtons()
    {
        bool idle = operation is null;
        bool real = IsReal;
        transport.Enabled = idle;
        browse.Enabled = idle;
        channel.Enabled = idle && real;
        bitrate.Enabled = idle && real;
        benchConfirmed.Enabled = idle && real;
        resetSimulation.Enabled = idle && !real;
        cancel.Enabled = !idle;
        query.Enabled = idle && (!real || benchConfirmed.Checked);
        write.Enabled = query.Enabled && imagePath.TextLength != 0 && (!real || CanProgram(lastRealStatus));
        if (real)
        {
            write.Text = "擦除并刷写 APP…";
            if (lastRealStatus is null)
                status.Text = "真实台架：先读取 ECU 身份与升级许可。禁止连接实车。";
            else if (!CanProgram(lastRealStatus))
                status.Text = "真实台架：ECU 未授权升级，仅可查询。";
            else
                status.Text = "真实台架：已查询到兼容 Boot 和升级许可；每次擦除前仍会复核。";
            status.ForeColor = Color.Firebrick;
        }
        else
        {
            write.Text = "模拟刷写";
            status.Text = "模拟模式：本程序不加载 Kvaser，也不会接触任何台架。";
            status.ForeColor = ForeColor;
        }
    }

    private void InvalidateStatus()
    {
        lastRealStatus = null;
        SetButtons();
    }

    private static bool CanProgram(BootStatus? status)
    {
        if (status is null || status.Role != BootStatus.BootRole || status.Version.Major != 1)
            return false;
        return status.Gate == true && status.State is 0 or 1 or 5 or 6;
    }

    private void PickImage()
    {
        using var picker = new OpenFileDialog
        {
            Title = "选择 CVM0146 V1 APP，不可选择 Boot 固件",
            Filter = "APP 固件 (*.hex;*.bin)|*.hex;*.bin",
            CheckFileExists = true
        };
        if (picker.ShowDialog(this) != DialogResult.OK)
            return;
        imagePath.Text = picker.FileName;
        SetButtons();
    }

    private async Task RunOperation(bool programming)
    {
        if (operation is not null)
            return;

        bool real = IsReal;
        if (real && !benchConfirmed.Checked)
            return;
        if (real && programming && !CanProgram(lastRealStatus))
            return;
        int selectedChannel = (int)channel.Value;
        int bitRate = int.Parse((string)bitrate.SelectedItem!, System.Globalization.CultureInfo.InvariantCulture);
        FirmwareImage? image = null;
        if (programming)
        {
            try
            {
                image = FirmwareImage.Open(imagePath.Text);
                WriteLog($"APP：{image.Bytes.Length} B（补齐后），CRC32={image.Checksum:X8}；BIN 固定加载在 0x00010000。");
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                WriteLog("固件未通过离线检查，未连接 ECU：" + ex.Message);
                return;
            }

            if (real && MessageBox.Show(this,
                $"仅限独立 CVM0146 EVB。\n\nKvaser 通道索引 {selectedChannel} / {bitRate} kbps\n" +
                $"APP 文件：{Path.GetFileName(imagePath.Text)}\n" +
                $"APP 地址 0x00010000，{image.Bytes.Length} B，CRC32 {image.Checksum:X8}\n\n" +
                "旧 APP 将被擦除。本方案没有 A/B 或回滚。确认物理维护门已打开、电源稳定且已备份，才选择“是”。",
                "确认擦除并刷写", MessageBoxButtons.YesNo, MessageBoxIcon.Warning,
                MessageBoxDefaultButton.Button2) != DialogResult.Yes)
                return;
        }

        using var source = new CancellationTokenSource();
        lastRealStatus = null; // Only a completed explicit query arms the next user operation.
        operation = source;
        SetButtons();
        progress.Value = 0;
        bool updateStarted = false;
        var lastUpdate = Stopwatch.StartNew();
        var report = new Progress<BootProgress>(item =>
        {
            progress.Value = Math.Clamp(item.AcceptedBytes * 100 / item.TotalBytes, 0, 100);
            if (item.AcceptedBytes == 0 || item.AcceptedBytes == item.TotalBytes ||
                lastUpdate.ElapsedMilliseconds >= 650)
            {
                WriteLog($"{item.AcceptedBytes}/{item.TotalBytes} B  {item.Message}");
                lastUpdate.Restart();
            }
        });

        try
        {
            if (real)
                WriteLog($"Kvaser：索引 {selectedChannel}，{bitRate} kbps。");
            else
                WriteLog("使用模拟 ECU。");
            BootStatus? result = await Task.Run(() =>
            {
                source.Token.ThrowIfCancellationRequested();
                ICanLink connection;
                if (real)
                    connection = new KvaserCanLink(selectedChannel, bitRate);
                else
                    connection = new SimulationLink(simulatedEcu.Request);

                using (connection)
                {
                    var client = new BootClient(connection);
                    if (image is null)
                        return client.Query(source.Token);
                    client.Download(image, item =>
                    {
                        updateStarted = true;
                        ((IProgress<BootProgress>)report).Report(item);
                    }, source.Token);
                    return null;
                }
            });
            if (result is not null)
            {
                if (real)
                    lastRealStatus = result;
                WriteLog(Describe(result));
            }
            else if (real)
                WriteLog("刷写完成。松开维护键，手动复位，再读取 ECU 状态确认 APP 身份。");
            else
                WriteLog("模拟刷写成功；没有任何实板验证。");
        }
        catch (OperationCanceledException)
        {
            WriteLog("已停止发送请求；未重试。");
            if (updateStarted)
                WriteLog("擦除或写入可能已在 ECU 继续；不要直接切电，先独立查询状态并按维护流程处理。");
        }
        catch (Exception ex)
        {
            WriteLog("操作失败：" + ex.Message);
            if (updateStarted)
                WriteLog("不自动重试或回滚。保持供电，重新查询 ECU 状态后再决定是否恢复。");
        }
        finally
        {
            operation = null;
            SetButtons();
            if (closeAfterOperation)
                Close();
        }
    }

    private static string Describe(BootStatus result)
    {
        if (result.Role == BootStatus.AppRole)
            return $"ECU：APP V{result.Version}。此模式只读，不能写入。";
        string state = result.State switch
        {
            0 => "空闲", 1 => "就绪", 2 => "擦除中", 3 => "传输中",
            4 => "校验中", 5 => "已完成", 6 => "失败", _ => "未知"
        };
        string gate = "不许可（构建禁写或维护门未开）";
        if (result.Gate == true)
            gate = "已许可";
        string image = "APP 未确认有效";
        if (result.AppValid == true)
            image = "APP 已确认有效";
        return $"ECU：BOOT V{result.Version}；升级 {gate}；{image}；状态：{state}。";
    }

    private void WriteLog(string text)
    {
        if (log.TextLength > 100000)
            log.Clear();
        log.AppendText($"[{DateTime.Now:HH:mm:ss}] {text}{Environment.NewLine}");
        log.ScrollToCaret();
    }

    private void RequestCancellation()
    {
        operation?.Cancel();
        cancel.Enabled = false;
    }

    private void OnFormClosing(object? sender, FormClosingEventArgs e)
    {
        if (operation is null)
            return;
        e.Cancel = true;
        closeAfterOperation = true;
        RequestCancellation();
    }
}
