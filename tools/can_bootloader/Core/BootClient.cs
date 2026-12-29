// BootClient.cs: V1 EVB query and single-slot update sequence.
// Author: binbina <qingbinjia@qq.com>

using System.Buffers.Binary;

namespace UfmBoot;

public sealed record BootStatus(byte Role, Version Version, bool? Gate, bool? AppValid, byte? State)
{
    public const byte BootRole = 0xB0;
    public const byte AppRole = 0xA0;
}

public sealed record BootTiming(int FirstMs = 2000, int PendingMs = 5500, int OverallMs = 120000, int FrameMs = 1000);
public sealed record BootProgress(int AcceptedBytes, int TotalBytes, string Message);

public sealed class BootClient
{
    private readonly IsoTpClient transport;
    private readonly BootTiming timing;
    private bool started;
    private bool failed;

    public BootClient(ICanLink link, BootTiming? timing = null)
    {
        this.timing = timing ?? new BootTiming();
        if (this.timing.FirstMs <= 0 || this.timing.PendingMs <= 0 || this.timing.OverallMs <= 0)
            throw new ArgumentOutOfRangeException(nameof(timing));
        transport = new IsoTpClient(link, this.timing.FrameMs);
    }

    public BootStatus Query(CancellationToken cancellation)
    {
        EnsureStarted(cancellation);
        byte[] id = Request([0x22, 0xF1, 0x89], false, cancellation);
        if (id.Length != 7 || id[1] != 0xF1 || id[2] != 0x89 ||
            (id[3] != BootStatus.BootRole && id[3] != BootStatus.AppRole))
            throw Reject("ECU 身份响应不符合 UFM Boot V1。");

        var version = new Version(id[4], id[5], id[6]);
        if (id[3] == BootStatus.AppRole)
            return new BootStatus(id[3], version, null, null, null);
        byte[] response = Request([0x22, 0xF1, 0xA0], false, cancellation);
        if (response.Length != 6 || response[1] != 0xF1 || response[2] != 0xA0 ||
            response[3] > 1 || response[4] > 1 || response[5] > 6)
            throw Reject("ECU 的许可、APP 有效位或状态响应非法。");
        return new BootStatus(id[3], version, response[3] != 0, response[4] != 0, response[5]);
    }

    public void Download(FirmwareImage image, Action<BootProgress>? progress, CancellationToken cancellation)
    {
        int total = image.Bytes.Length;
        BootStatus status = Query(cancellation);
        if (status.Role != BootStatus.BootRole || status.Version.Major != 1)
            throw Reject("目标未运行兼容的 Boot V1，请按 EVB 维护方式重启。");
        if (status.Gate != true)
            throw Reject("ECU 未授权升级（构建禁写或物理维护门未开）；未请求擦除。");
        if (status.State is 2 or 3 or 4)
            throw Reject("ECU 有未结束的作业；未请求擦除。请先按维护流程复位并复查状态。");

        byte[] session = Request([0x10, 0x02], false, cancellation);
        if (!session.AsSpan().SequenceEqual(new byte[] { 0x50, 0x02, 0, 0x32, 0x01, 0xF4 }))
            throw Reject("编程会话应答与 V1 合同不符；未请求擦除。");

        // 0x34 is the point of destructive intent. Only called by the GUI after consent.
        progress?.Invoke(new BootProgress(0, total, "请求擦除 APP 区并等待 ECU 确认。"));
        byte[] download = [0x34, 0, 0x44, 0, 0, 0, 0, 0, 0, 0, 0];
        BinaryPrimitives.WriteUInt32BigEndian(download.AsSpan(3), FirmwareImage.AppStart);
        BinaryPrimitives.WriteUInt32BigEndian(download.AsSpan(7), (uint)total);
        byte[] ready = Request(download, true, cancellation);
        if (!ready.AsSpan().SequenceEqual(new byte[] { 0x74, 0x20, 0x01, 0x02 }))
            throw Reject("下载长度协商与 V1 合同不符；停止，不重试。");

        byte sequence = 1;
        int sent = 0;
        while (sent < total)
        {
            int count = Math.Min(total - sent, 256);
            var block = new byte[2 + count];
            block[0] = 0x36;
            block[1] = sequence;
            image.Bytes.Slice(sent, count).CopyTo(block.AsSpan(2));
            byte[] confirmed = Request(block, true, cancellation);
            if (confirmed.Length != 2 || confirmed[1] != sequence)
                throw Reject("ECU 的数据块序号应答错误；停止，不重发。");

            sent += count;
            sequence = unchecked((byte)(sequence + 1));
            progress?.Invoke(new BootProgress(sent, total, "数据块已获 ECU 确认。"));
        }

        progress?.Invoke(new BootProgress(total, total, "等待 ECU 校验并持久提交 APP。"));
        byte[] exit = [0x37, 0, 0, 0, 0];
        BinaryPrimitives.WriteUInt32BigEndian(exit.AsSpan(1), image.Checksum);
        byte[] committed = Request(exit, true, cancellation);
        if (committed.Length != 1)
            throw Reject("提交响应格式不符；停止，不重发。");

        progress?.Invoke(new BootProgress(total, total, "ECU 已确认持久提交。松开维护键后人工复位。"));
    }

    private void EnsureStarted(CancellationToken cancellation)
    {
        if (failed)
            throw new InvalidOperationException("连接上的上一操作失败；必须重新建立连接并查询状态。");
        if (started)
            return;
        transport.Drain(cancellation);
        started = true;
    }

    private byte[] Request(byte[] pdu, bool acceptPending, CancellationToken cancellation)
    {
        try
        {
            if (failed)
                throw new InvalidOperationException("当前事务已失败；不会再发送请求。");
            var overall = new Deadline(timing.OverallMs);
            transport.Send(pdu, overall, cancellation);
            int wait = timing.FirstMs;
            while (true)
            {
                byte[] response = transport.Receive(wait, overall, cancellation);
                if (response[0] == (pdu[0] + 0x40))
                    return response;
                if (response.Length != 3 || response[0] != 0x7F || response[1] != pdu[0])
                    throw new InvalidDataException($"SID 0x{pdu[0]:X2} 收到不匹配的响应；停止，不重试。");
                if (response[2] != 0x78 || !acceptPending)
                    throw new IOException($"ECU 拒绝 SID 0x{pdu[0]:X2}，NRC 0x{response[2]:X2}。");
                wait = timing.PendingMs;
            }
        }
        catch
        {
            failed = true;
            throw;
        }
    }

    private InvalidDataException Reject(string message)
    {
        failed = true;
        return new InvalidDataException(message);
    }
}
