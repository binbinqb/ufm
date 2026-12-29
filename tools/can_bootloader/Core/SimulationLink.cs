// SimulationLink.cs: in-memory ISO-TP peer; never accesses a CAN adapter.
// Author: binbina <qingbinjia@qq.com>

namespace UfmBoot;

public sealed class SimulationLink(Func<byte[], IReadOnlyList<byte[]>> handler, byte separationMs = 1) : ICanLink
{
    private const int ReceiveBlockSize = 3;
    private readonly Queue<CanFrame> queue = new();
    private byte[]? request;
    private byte[]? longResponse;
    private int offset;
    private int sequence;
    private int receivedInBlock;
    public int FlowControlFramesSent { get; private set; }
    public int ConsecutiveFramesReceived { get; private set; }

    public void Send(CanFrame frame, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        if (frame.Id != IsoTpClient.RequestId || frame.Data.Length != 8)
            throw new InvalidDataException("Simulation expected a padded physical CAN frame.");

        byte[] bytes = frame.Data;
        int type = bytes[0] >> 4;
        switch (type)
        {
            case 0:
                int length = bytes[0] & 0x0F;
                if (length < 1 || length > 7 || request is not null)
                    throw new InvalidDataException("Unexpected simulated SF.");
                Dispatch(bytes.AsSpan(1, length).ToArray());
                break;
            case 1:
                if (request is not null)
                    throw new InvalidDataException("Previous simulated request is incomplete.");
                length = ((bytes[0] & 0x0F) << 8) | bytes[1];
                if (length <= 7 || length > 258)
                    throw new InvalidDataException("Invalid simulated FF payload size.");
                request = new byte[length];
                bytes.AsSpan(2, 6).CopyTo(request);
                offset = 6;
                sequence = 1;
                receivedInBlock = 0;
                QueueFlowControl();
                break;
            case 2:
                if (request is null || (bytes[0] & 0x0F) != sequence)
                    throw new InvalidDataException("Unexpected simulated CF or sequence.");
                int count = Math.Min(7, request.Length - offset);
                bytes.AsSpan(1, count).CopyTo(request.AsSpan(offset, count));
                offset += count;
                sequence = (sequence + 1) & 0x0F;
                ConsecutiveFramesReceived++;
                receivedInBlock++;
                if (offset == request.Length)
                {
                    byte[] complete = request;
                    request = null;
                    Dispatch(complete);
                }
                else if (receivedInBlock == ReceiveBlockSize)
                {
                    receivedInBlock = 0;
                    QueueFlowControl();
                }
                break;
            case 3:
                if (bytes[0] != 0x30 || bytes[1] != 0 || longResponse is null)
                    throw new InvalidDataException("Unexpected simulated response FC.");
                QueueConsecutiveResponse(longResponse);
                longResponse = null;
                break;
            default:
                throw new InvalidDataException("Unknown simulated PCI type.");
        }
    }

    public CanFrame? Receive(int waitMs, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        if (queue.TryDequeue(out CanFrame? frame))
            return frame;
        if (waitMs > 0)
            cancellation.WaitHandle.WaitOne(waitMs);
        cancellation.ThrowIfCancellationRequested();
        return null;
    }

    public void Dispose()
    {
        queue.Clear();
        request = null;
        longResponse = null;
    }

    private void QueueFlowControl()
    {
        FlowControlFramesSent++;
        queue.Enqueue(new CanFrame(IsoTpClient.ResponseId, [0x30, ReceiveBlockSize, separationMs, 0, 0, 0, 0, 0]));
    }

    private void Dispatch(byte[] pdu)
    {
        foreach (byte[] response in handler(pdu))
        {
            if (response.Length is < 1 or > 258 || longResponse is not null)
                throw new InvalidDataException("Simulation returned an unsupported PDU sequence.");
            var frame = new byte[8];
            if (response.Length <= 7)
            {
                frame[0] = (byte)response.Length;
                response.CopyTo(frame, 1);
            }
            else
            {
                frame[0] = (byte)(0x10 | (response.Length >> 8));
                frame[1] = (byte)response.Length;
                response.AsSpan(0, 6).CopyTo(frame.AsSpan(2));
                longResponse = response;
            }
            queue.Enqueue(new CanFrame(IsoTpClient.ResponseId, frame));
        }
    }

    private void QueueConsecutiveResponse(byte[] bytes)
    {
        int position = 6;
        int sn = 1;
        while (position < bytes.Length)
        {
            var frame = new byte[8];
            int count = Math.Min(7, bytes.Length - position);
            frame[0] = (byte)(0x20 | sn);
            bytes.AsSpan(position, count).CopyTo(frame.AsSpan(1));
            queue.Enqueue(new CanFrame(IsoTpClient.ResponseId, frame));
            position += count;
            sn = (sn + 1) & 0x0F;
        }
    }
}
