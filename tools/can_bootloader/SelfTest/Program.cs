// Program.cs: offline C# protocol and image acceptance checks, no CANlib reference.
// Author: binbina <qingbinjia@qq.com>

using System.Buffers.Binary;
using System.Diagnostics;
using UfmBoot;

if (args.Length == 2 && args[0] == "--image")
{
    FirmwareImage app = FirmwareImage.Open(args[1]);
    var ecu = new SimulatedEcu();
    using var link = new SimulationLink(ecu.Request, separationMs: 0);
    new BootClient(link).Download(app, null, default);
    True(ecu.AppValid);
    Console.WriteLine($"PASS APP offline download: size={app.Bytes.Length} CRC32={app.Checksum:X8}");
    return;
}
if (args.Length != 0)
    throw new ArgumentException("Use no arguments for self-tests, or --image path for one offline image test.");

int passed = 0;
Run("CRC32 golden, BIN pad and bounds", () =>
{
    Equal(0xCBF43926U, Crc32.Compute("123456789"u8));
    FirmwareImage image = Image(0x403);
    Equal(0x408, image.Bytes.Length);
    Equal((byte)0xFF, image.Bytes[^1]);
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(new byte[8]));
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(
        new byte[FirmwareImage.AppLimit - FirmwareImage.AppStart + 1]));
});
Run("wrong APP vectors rejected before any CAN request", () =>
{
    byte[] data = AppBytes(0x405);
    BinaryPrimitives.WriteUInt32LittleEndian(data, 0x2000F004);
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(data));
    BinaryPrimitives.WriteUInt32LittleEndian(data, 0x2000F000);
    BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(4), 0x0401);
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(data));
    BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(4), 0x10400);
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(data));
    BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(4), 0x10405);
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(data));
    BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(4), 0x10401);
    data[0x400] = 0xFF;
    data[0x401] = 0xFF;
    Throws<InvalidDataException>(() => FirmwareImage.FromBinary(data));
});
Run("HEX linear and segment addressing, sparse fill, entry and EOF", () =>
{
    string records = Hex(0, 0, AppBytes(0x502)[..8]) + Hex(0, 0x400, [0, 0xBF]) + Hex(0, 0x501, [0x12]);
    string eof = Hex(1, 0, []);
    var linear = Parse(Hex(4, 0, [0, 1]) + records + Hex(5, 0, [0, 1, 4, 1]) + eof);
    var segment = Parse(Hex(2, 0, [0x10, 0]) + records + eof);
    True(linear.Bytes.SequenceEqual(segment.Bytes));
    Equal(0x508, linear.Bytes.Length);
    Equal((byte)0xFF, linear.Bytes[0x100]);
    Equal((byte)0x12, linear.Bytes[0x501]);
});
Run("HEX checksum, missing EOF, overlap, high address and entry hole", () =>
{
    string baseRecord = Hex(4, 0, [0, 1]);
    string vector = Hex(0, 0, AppBytes(0x404)[..8]);
    string code = Hex(0, 0x400, [0, 0xBF]);
    string eof = Hex(1, 0, []);
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + code + ":0000000100"));
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + code));
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + code + code + eof));
    Throws<InvalidDataException>(() => Parse(Hex(4, 0, [0xFF, 0xFF]) + vector + eof));
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + Hex(0, 0x401, [0xBF]) + eof));
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + code + eof + code));
    Throws<InvalidDataException>(() => Parse(baseRecord + vector + code +
        Hex(4, 0, [0, 0x0E]) + Hex(0, 0xF7FF, [0x56, 0x78]) + eof));
});
Run("multi-block ISO-TP with pending, BS=3 and STmin=1", () =>
{
    var ecu = new SimulatedEcu();
    var ids = new List<byte>();
    using var link = new SimulationLink(pdu =>
    {
        ids.Add(pdu[0]);
        return ecu.Request(pdu);
    });
    var entries = new List<BootProgress>();
    var client = new BootClient(link);
    client.Download(Image(0x40B), entries.Add, default);
    True(ecu.AppValid);
    Equal(1, ids.Count(id => id == 0x34));
    Equal(1, ids.Count(id => id == 0x37));
    True(ids.Count(id => id == 0x36) > 4);
    True(link.FlowControlFramesSent > 12);
    True(link.ConsecutiveFramesReceived > 35);
    Equal((byte)5, client.Query(default).State!.Value);
    Equal(0x410, entries[^1].AcceptedBytes);
});
Run("transfer sequence wraps FF→00→01", () =>
{
    var ecu = new SimulatedEcu();
    var sequences = new List<byte>();
    using var link = new SimulationLink(pdu =>
    {
        if (pdu[0] == 0x36)
            sequences.Add(pdu[1]);
        return ecu.Request(pdu);
    }, separationMs: 0);
    new BootClient(link).Download(Image(0x10200), null, default);
    True(ecu.AppValid);
    True(sequences.Skip(254).Take(3).SequenceEqual(new byte[] { 0xFF, 0, 1 }));
});
Run("maintenance gate and APP role forbid erase", () =>
{
    foreach (bool app in new[] { false, true })
    {
        var ecu = new SimulatedEcu { RunningApp = app, GateOpen = false };
        var ids = new List<byte>();
        using var link = new SimulationLink(pdu =>
        {
            ids.Add(pdu[0]);
            return ecu.Request(pdu);
        });
        var client = new BootClient(link);
        Throws<InvalidDataException>(() => client.Download(Image(), null, default));
        True(!ids.Contains((byte)0x34) && !ids.Contains((byte)0x10));
    }
});
Run("bad sequence acknowledgement never retries or submits CRC", () =>
{
    var ecu = new SimulatedEcu();
    int transfers = 0;
    using var link = new SimulationLink(pdu =>
    {
        if (pdu[0] == 0x36)
        {
            transfers++;
            return [[0x76, 0xFF]];
        }
        if (pdu[0] == 0x37)
            throw new Exception("Unexpected commit.");
        return ecu.Request(pdu);
    }, separationMs: 0);
    var client = new BootClient(link);
    Throws<InvalidDataException>(() => client.Download(Image(), null, default));
    Throws<InvalidOperationException>(() => client.Query(default));
    Equal(1, transfers);
});
Run("pending without terminal reply times out and never resends erase", () =>
{
    var ecu = new SimulatedEcu();
    int erases = 0;
    using var link = new SimulationLink(pdu =>
    {
        if (pdu[0] == 0x34)
        {
            erases++;
            return [[0x7F, 0x34, 0x78]];
        }
        return ecu.Request(pdu);
    }, separationMs: 0);
    var client = new BootClient(link, new BootTiming(100, 50, 180, 100));
    Throws<TimeoutException>(() => client.Download(Image(), null, default));
    Equal(1, erases);
});
Run("continuous pending replies respect overall deadline", () =>
{
    var ecu = new SimulatedEcu();
    using var baseline = new SimulationLink(ecu.Request, separationMs: 0);
    using var link = new HookLink(baseline, frame =>
    {
        if (frame?.Data is [3, 0x7F, 0x34, 0x78, ..])
        {
            Thread.Sleep(8);
            return frame;
        }
        if (frame?.Data is [4, 0x74, ..])
            return new CanFrame(IsoTpClient.ResponseId, [3, 0x7F, 0x34, 0x78]);
        if (frame is null)
            return new CanFrame(IsoTpClient.ResponseId, [3, 0x7F, 0x34, 0x78]);
        return frame;
    });
    var watch = Stopwatch.StartNew();
    Throws<TimeoutException>(() => new BootClient(link, new BootTiming(100, 120, 115, 100))
        .Download(Image(), null, default));
    True(watch.ElapsedMilliseconds < 1000);
});
Run("malformed SF fails and unrelated traffic is ignored", () =>
{
    var ecu = new SimulatedEcu();
    using var baseline = new SimulationLink(ecu.Request);
    using var link = new HookLink(baseline, frame =>
    {
        if (frame is not null)
            return new CanFrame(frame.Id, [0x07, 0x62]);
        return null;
    }, addNoise: true);
    Throws<InvalidDataException>(() => new BootClient(link).Query(default));
});
Run("bad STmin/FC status are rejected before sending CF", () =>
{
    foreach (byte[] fault in new byte[][] { [0x30, 3, 0x80], [0x32, 0, 0], [0x33, 0, 0] })
    {
        var ecu = new SimulatedEcu();
        using var baseline = new SimulationLink(ecu.Request);
        using var link = new HookLink(baseline, frame =>
        {
            if (frame?.Data is [0x30, ..])
                return new CanFrame(frame.Id, fault);
            return frame;
        });
        Throws<IOException>(() => new BootClient(link).Download(Image(), null, default));
        Equal(0, baseline.ConsecutiveFramesReceived);
    }
});
Run("malformed multi-frame response sequence fails", () =>
{
    using var baseline = new SimulationLink(_ => [[0x62, 0xF1, 0x89, 0xB0, 1, 0, 0, 0, 0]]);
    using var link = new HookLink(baseline, frame =>
    {
        if (frame?.Data is [0x21, ..])
            frame.Data[0] = 0x22;
        return frame;
    });
    Throws<InvalidDataException>(() => new BootClient(link).Query(default));
});
Run("CRC rejection and invalid terminal exit are not successful", () =>
{
    foreach (bool malformed in new[] { false, true })
    {
        var ecu = new SimulatedEcu();
        using var link = new SimulationLink(pdu =>
        {
            if (pdu[0] == 0x37)
            {
                if (malformed)
                    return [[0x77, 0]];
                pdu[^1] ^= 1;
            }
            return ecu.Request(pdu);
        }, separationMs: 0);
        Throws<IOException>(() => new BootClient(link).Download(Image(), null, default));
        True(!ecu.AppValid);
    }
});
Run("cancellation after first accepted block stops without retry", () =>
{
    var ecu = new SimulatedEcu();
    int transfers = 0;
    using var stop = new CancellationTokenSource();
    using var link = new SimulationLink(pdu =>
    {
        if (pdu[0] == 0x36)
            transfers++;
        if (pdu[0] == 0x37)
            throw new Exception("Unexpected commit.");
        return ecu.Request(pdu);
    }, separationMs: 0);
    Throws<OperationCanceledException>(() => new BootClient(link).Download(Image(), item =>
    {
        if (item.AcceptedBytes != 0)
            stop.Cancel();
    }, stop.Token));
    Equal(1, transfers);
    True(!ecu.AppValid);
});
Console.WriteLine($"{passed} offline tests passed; hardware not accessed.");

void Run(string name, Action test)
{
    test();
    passed++;
    Console.WriteLine("PASS " + name);
}

static void Equal<T>(T expected, T actual) where T : notnull
{
    if (!EqualityComparer<T>.Default.Equals(expected, actual))
        throw new Exception($"Expected {expected}, got {actual}");
}

static void True(bool value)
{
    if (!value)
        throw new Exception("Assertion failed.");
}

static void Throws<T>(Action action) where T : Exception
{
    try
    {
        action();
    }
    catch (Exception ex) when (ex is T || (typeof(T) == typeof(IOException) && ex is InvalidDataException))
    {
        return;
    }
    throw new Exception("Expected " + typeof(T).Name);
}

static FirmwareImage Parse(string records) => FirmwareImage.FromHex(new StringReader(records));
static FirmwareImage Image(int length = 0x412) => FirmwareImage.FromBinary(AppBytes(length));

static byte[] AppBytes(int length)
{
    var bytes = new byte[length];
    BinaryPrimitives.WriteUInt32LittleEndian(bytes, 0x2000F000);
    BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), 0x10401);
    bytes[0x401] = 0xBF;
    return bytes;
}

static string Hex(byte type, ushort address, byte[] data)
{
    var bytes = new byte[data.Length + 5];
    bytes[0] = (byte)data.Length;
    bytes[1] = (byte)(address >> 8);
    bytes[2] = (byte)address;
    bytes[3] = type;
    data.CopyTo(bytes, 4);
    bytes[^1] = unchecked((byte)-bytes.Sum(value => value));
    return ":" + Convert.ToHexString(bytes) + "\n";
}

sealed class HookLink(ICanLink inner, Func<CanFrame?, CanFrame?> map, bool addNoise = false) : ICanLink
{
    private bool afterSend;
    private bool noiseSent;

    public void Send(CanFrame frame, CancellationToken cancellation)
    {
        afterSend = true;
        inner.Send(frame, cancellation);
    }

    public CanFrame? Receive(int waitMs, CancellationToken cancellation)
    {
        if (afterSend && addNoise && !noiseSent)
        {
            noiseSent = true;
            return new CanFrame(0x432, [0xFF]);
        }
        CanFrame? frame = inner.Receive(waitMs, cancellation);
        if (!afterSend)
            return frame;
        return map(frame);
    }

    public void Dispose() => inner.Dispose();
}
