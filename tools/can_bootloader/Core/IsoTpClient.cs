// IsoTpClient.cs: one physical V1 ISO-TP transaction on Classic CAN.
// Author: binbina <qingbinjia@qq.com>

using System.Diagnostics;

namespace UfmBoot;

public sealed record CanFrame(uint Id, byte[] Data, bool IsStandard = true, bool IsData = true);

public interface ICanLink : IDisposable
{
    void Send(CanFrame frame, CancellationToken cancellation);
    CanFrame? Receive(int waitMs, CancellationToken cancellation);
}

internal readonly struct Deadline
{
    private readonly Stopwatch elapsed;
    private readonly int durationMs;

    public Deadline(int durationMs)
    {
        this.durationMs = durationMs;
        elapsed = Stopwatch.StartNew();
    }

    public int RemainingMs => (int)Math.Max(0, durationMs - elapsed.ElapsedMilliseconds);

    public void Check(string stage, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        if (RemainingMs == 0)
            throw new TimeoutException($"等待{stage}超时。");
    }
}

public sealed class IsoTpClient
{
    public const uint RequestId = 0x7E0;
    public const uint ResponseId = 0x7E8;
    private const int MaxPayload = 258;
    private const int CanLength = 8;
    private const int MaxFlowWait = 3;

    private readonly ICanLink link;
    private readonly int frameTimeoutMs;

    public IsoTpClient(ICanLink link, int frameTimeoutMs = 1000)
    {
        if (frameTimeoutMs <= 0)
            throw new ArgumentOutOfRangeException(nameof(frameTimeoutMs));
        this.link = link;
        this.frameTimeoutMs = frameTimeoutMs;
    }

    // Clear previous operation traffic once, while idle. Never clear after
    // sending a request; that would race the target's valid reply.
    internal void Drain(CancellationToken cancellation)
    {
        for (int i = 0; i < 256; i++)
        {
            cancellation.ThrowIfCancellationRequested();
            if (link.Receive(0, cancellation) is null)
                return;
        }
        throw new IOException("CAN 接收队列未能清空；请隔离总线后重试。");
    }

    internal void Send(ReadOnlySpan<byte> pdu, Deadline overall, CancellationToken cancellation)
    {
        if (pdu.Length < 1 || pdu.Length > MaxPayload)
            throw new InvalidDataException("ISO-TP 请求长度超出 V1 范围。");

        overall.Check("请求发送", cancellation);
        var frame = new byte[CanLength];
        if (pdu.Length <= 7)
        {
            frame[0] = (byte)pdu.Length;
            pdu.CopyTo(frame.AsSpan(1));
            SendFrame(frame, cancellation);
            return;
        }

        // FF (6 payload bytes) → FC → CF bursts (up to 7 each).
        frame[0] = (byte)(0x10 | (pdu.Length >> 8));
        frame[1] = (byte)pdu.Length;
        pdu[..6].CopyTo(frame.AsSpan(2));
        SendFrame(frame, cancellation);

        int sent = 6;
        int sequence = 1;
        long lastFrame = Stopwatch.GetTimestamp();
        while (sent < pdu.Length)
        {
            var flow = WaitForFlowControl(overall, cancellation);
            int block = 0;
            while (sent < pdu.Length)
            {
                if (flow.BlockSize != 0 && block >= flow.BlockSize)
                    break;

                overall.Check("连续帧发送", cancellation);
                WaitSeparation(lastFrame, flow.SeparationUs, cancellation);
                overall.Check("连续帧发送", cancellation);

                frame = new byte[CanLength];
                int length = Math.Min(7, pdu.Length - sent);
                frame[0] = (byte)(0x20 | sequence);
                pdu.Slice(sent, length).CopyTo(frame.AsSpan(1));
                SendFrame(frame, cancellation);
                lastFrame = Stopwatch.GetTimestamp();
                sent += length;
                sequence = (sequence + 1) & 0x0F;
                block++;
            }
        }
    }

    internal byte[] Receive(int responseTimeoutMs, Deadline overall, CancellationToken cancellation)
    {
        byte[] first = ReceiveFrame(new Deadline(responseTimeoutMs), overall, cancellation);
        int type = first[0] >> 4;
        if (type == 0)
        {
            int len = first[0] & 0x0F;
            if (len < 1 || len > 7 || len >= first.Length)
                throw new InvalidDataException("响应 SF 长度错误。");
            return first.AsSpan(1, len).ToArray();
        }
        if (type != 1 || first.Length != CanLength)
            throw new InvalidDataException("响应不是有效的 ISO-TP SF/FF。");

        int length = ((first[0] & 0x0F) << 8) | first[1];
        if (length <= 7 || length > MaxPayload)
            throw new InvalidDataException("响应 FF 长度超出 V1 范围。");

        var result = new byte[length];
        first.AsSpan(2).CopyTo(result);
        SendFrame([0x30, 0, 0, 0, 0, 0, 0, 0], cancellation);

        int copied = 6;
        int sequence = 1;
        while (copied < length)
        {
            byte[] consecutive = ReceiveFrame(new Deadline(frameTimeoutMs), overall, cancellation);
            int bytes = Math.Min(7, length - copied);
            if (consecutive[0] != (0x20 | sequence) || consecutive.Length < bytes + 1)
                throw new InvalidDataException("响应 CF 序号或长度错误。");
            consecutive.AsSpan(1, bytes).CopyTo(result.AsSpan(copied));
            copied += bytes;
            sequence = (sequence + 1) & 0x0F;
        }
        return result;
    }

    private (int BlockSize, int SeparationUs) WaitForFlowControl(Deadline overall, CancellationToken cancellation)
    {
        for (int wait = 0; wait <= MaxFlowWait; wait++)
        {
            byte[] reply = ReceiveFrame(new Deadline(frameTimeoutMs), overall, cancellation);
            if (reply.Length < 3 || (reply[0] & 0xF0) != 0x30)
                throw new InvalidDataException("等待 FC 时收到非法帧。");

            switch (reply[0] & 0x0F)
            {
                case 0:
                    return (reply[1], DecodeSeparation(reply[2]));
                case 1:
                    break;
                case 2:
                    throw new IOException("ECU 拒绝 ISO-TP 请求：接收缓冲区溢出。");
                default:
                    throw new InvalidDataException("未知 ISO-TP FC 状态。");
            }
        }
        throw new TimeoutException("ISO-TP FC WAIT 次数超过限制。");
    }

    private static int DecodeSeparation(byte value)
    {
        if (value <= 0x7F)
            return value * 1000;
        if (value >= 0xF1 && value <= 0xF9)
            return (value - 0xF0) * 100;
        throw new InvalidDataException("ECU 发出了保留的 ISO-TP STmin。");
    }

    private static void WaitSeparation(long origin, int separationUs, CancellationToken cancellation)
    {
        // A short conservative wait is preferable to sending earlier than STmin.
        TimeSpan separation = TimeSpan.FromMicroseconds(separationUs);
        TimeSpan remaining = separation - Stopwatch.GetElapsedTime(origin);
        while (remaining > TimeSpan.Zero)
        {
            cancellation.WaitHandle.WaitOne((int)Math.Ceiling(remaining.TotalMilliseconds));
            cancellation.ThrowIfCancellationRequested();
            remaining = separation - Stopwatch.GetElapsedTime(origin);
        }
    }

    private byte[] ReceiveFrame(Deadline frame, Deadline overall, CancellationToken cancellation)
    {
        while (true)
        {
            overall.Check("UDS 作业终态", cancellation);
            frame.Check("CAN 响应", cancellation);
            int wait = Math.Min(20, Math.Min(frame.RemainingMs, overall.RemainingMs));
            CanFrame? received = link.Receive(wait, cancellation);
            if (received is null || received.Id != ResponseId)
                continue;
            if (!received.IsStandard || !received.IsData)
                continue;
            if (received.Data.Length < 1 || received.Data.Length > CanLength)
                throw new InvalidDataException("诊断响应 DLC 无效。");
            overall.Check("UDS 作业终态", cancellation);
            frame.Check("CAN 响应", cancellation);
            return received.Data;
        }
    }

    private void SendFrame(byte[] bytes, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        link.Send(new CanFrame(RequestId, bytes), cancellation);
    }
}
