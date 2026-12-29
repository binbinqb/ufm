// SimulatedEcu.cs: isolated demonstration ECU; not evidence of a real flash write.
// Author: binbina <qingbinjia@qq.com>

using System.Buffers.Binary;

namespace UfmBoot;

public sealed class SimulatedEcu
{
    private byte state;
    private byte nextSequence = 1;
    private byte[] image = [];
    private int accepted;
    public bool GateOpen { get; set; } = true;
    public bool AppValid { get; private set; }
    public bool RunningApp { get; set; }

    public IReadOnlyList<byte[]> Request(byte[] pdu)
    {
        byte sid = pdu[0];
        if (pdu.AsSpan().SequenceEqual(new byte[] { 0x22, 0xF1, 0x89 }))
        {
            byte role = BootStatus.BootRole;
            if (RunningApp)
                role = BootStatus.AppRole;
            return [[0x62, 0xF1, 0x89, role, 1, 0, 0]];
        }
        if (!RunningApp && pdu.AsSpan().SequenceEqual(new byte[] { 0x22, 0xF1, 0xA0 }))
            return [[0x62, 0xF1, 0xA0, Convert.ToByte(GateOpen), Convert.ToByte(AppValid), state]];
        if (RunningApp)
            return [[0x7F, sid, 0x11]];
        if (!GateOpen)
            return [[0x7F, sid, 0x22]];

        switch (sid)
        {
            case 0x10:
                if (pdu.Length != 2 || pdu[1] != 2 || state is 2 or 3 or 4)
                    return [[0x7F, sid, 0x22]];
                state = 1;
                return [[0x50, 0x02, 0, 0x32, 0x01, 0xF4]];
            case 0x34:
                if (state != 1 || pdu.Length != 11 || pdu[1] != 0 || pdu[2] != 0x44)
                    return [[0x7F, sid, 0x22]];
                uint address = BinaryPrimitives.ReadUInt32BigEndian(pdu.AsSpan(3));
                uint length = BinaryPrimitives.ReadUInt32BigEndian(pdu.AsSpan(7));
                if (address != FirmwareImage.AppStart || length < 16 ||
                    length > FirmwareImage.AppLimit - FirmwareImage.AppStart || length % 8 != 0)
                    return [[0x7F, sid, 0x31]];
                image = new byte[length];
                AppValid = false;
                accepted = 0;
                nextSequence = 1;
                state = 3;
                return [[0x7F, sid, 0x78], [0x74, 0x20, 0x01, 0x02]];
            case 0x36:
                if (state != 3 || pdu.Length is < 10 or > 258 || (pdu.Length - 2) % 8 != 0 ||
                    pdu.Length - 2 > image.Length - accepted)
                    return [[0x7F, sid, 0x24]];
                if (pdu[1] != nextSequence)
                    return [[0x7F, sid, 0x73]];
                pdu.AsSpan(2).CopyTo(image.AsSpan(accepted));
                accepted += pdu.Length - 2;
                nextSequence = unchecked((byte)(nextSequence + 1));
                return [[0x76, pdu[1]]];
            case 0x37:
                if (state != 3 || pdu.Length != 5 || accepted != image.Length)
                    return [[0x7F, sid, 0x24]];
                if (BinaryPrimitives.ReadUInt32BigEndian(pdu.AsSpan(1)) != Crc32.Compute(image))
                {
                    state = 6;
                    return [[0x7F, sid, 0x78], [0x7F, sid, 0x72]];
                }
                state = 5;
                AppValid = true;
                return [[0x7F, sid, 0x78], [0x77]];
            default:
                return [[0x7F, sid, 0x11]];
        }
    }
}
