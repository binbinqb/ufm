// FirmwareImage.cs: validated APP bytes and CRC for the CVM0146 EVB profile.
// Author: binbina <qingbinjia@qq.com>

using System.Buffers.Binary;
using System.Globalization;

namespace UfmBoot;

public sealed class FirmwareImage
{
    public const uint AppStart = 0x00010000U;
    public const uint AppLimit = 0x000EF800U;
    public const int Alignment = 8;
    private const uint InitialStack = 0x2000F000U;
    private const uint CodeStart = 0x00010400U;
    private const int Capacity = (int)(AppLimit - AppStart);
    private const long FileLimit = 16L * 1024L * 1024L;
    private readonly byte[] data;

    private FirmwareImage(byte[] data) => this.data = data;

    public ReadOnlySpan<byte> Bytes => data;
    public uint Checksum => Crc32.Compute(data);

    public static FirmwareImage Open(string path)
    {
        using var file = File.OpenRead(path);
        if (file.Length > FileLimit)
            throw new InvalidDataException("固件文件超过 16 MiB。");

        string extension = Path.GetExtension(path).ToUpperInvariant();
        if (extension == ".BIN")
        {
            if (file.Length < 16 || file.Length > Capacity)
                throw new InvalidDataException("BIN 大小不在 APP 容量范围内。");
            var bytes = new byte[checked((int)file.Length)];
            file.ReadExactly(bytes);
            return FromBinary(bytes);
        }
        if (extension == ".HEX")
        {
            using var reader = new StreamReader(file);
            return FromHex(reader);
        }
        throw new InvalidDataException("仅接受 APP 的 Intel HEX 或 BIN 文件。");
    }

    public static FirmwareImage FromBinary(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length < 16 || bytes.Length > Capacity)
            throw new InvalidDataException("BIN 大小不在 APP 容量范围内。");
        CheckVectors(bytes, bytes.Length);
        var aligned = new byte[AlignedLength(bytes.Length)];
        aligned.AsSpan().Fill(0xFF);
        bytes.CopyTo(aligned);
        return new FirmwareImage(aligned);
    }

    public static FirmwareImage FromHex(TextReader reader)
    {
        // HEX addresses select destination bytes. Never silently discard
        // out-of-range records, overlaps or missing vector bytes.
        var data = new byte[Capacity];
        var written = new bool[Capacity];
        Array.Fill(data, (byte)0xFF);

        uint addressBase = 0;
        bool eof = false;
        int high = 0;
        int lineNumber = 0;
        string? line;
        while ((line = reader.ReadLine()) != null)
        {
            lineNumber++;
            line = line.Trim();
            if (line.Length == 0)
                continue;
            if (eof)
                throw HexError(lineNumber, "EOF 后仍有记录。");

            byte[] record = ReadRecord(line, lineNumber);
            int count = record[0];
            uint address = (uint)((record[1] << 8) | record[2]);
            switch (record[3])
            {
                case 0:
                    ulong first = (ulong)addressBase + address;
                    if (count == 0 || address + count > 0x10000 ||
                        first < AppStart || first + (uint)count > AppLimit)
                        throw HexError(lineNumber, "数据超出 APP 区域。");
                    int offset = (int)(first - AppStart);
                    for (int i = 0; i < count; i++)
                    {
                        if (written[offset + i])
                            throw HexError(lineNumber, "数据地址重叠。");
                        written[offset + i] = true;
                        data[offset + i] = record[4 + i];
                    }
                    high = Math.Max(high, offset + count);
                    break;
                case 1:
                    RequireRecord(count, address, 0, lineNumber);
                    eof = true;
                    break;
                case 2:
                case 4:
                    RequireRecord(count, address, 2, lineNumber);
                    int shift = 4;
                    if (record[3] == 4)
                        shift = 16;
                    addressBase = (uint)((record[4] << 8) | record[5]) << shift;
                    break;
                case 3:
                case 5:
                    // Entry point records are not flashed; the MCU uses its vector table.
                    RequireRecord(count, address, 4, lineNumber);
                    break;
                default:
                    throw HexError(lineNumber, "不支持的记录类型。");
            }
        }
        if (!eof)
            throw new InvalidDataException("Intel HEX 缺少 EOF。");
        for (int i = 0; i < Alignment; i++)
        {
            if (!written[i])
                throw new InvalidDataException("HEX 未完整包含 APP 的前 8 字节向量。");
        }
        int entry = CheckVectors(data, high);
        if (!written[entry] || !written[entry + 1])
            throw new InvalidDataException("HEX 未提供 Reset_Handler 的首个 Thumb 半字。");
        return new FirmwareImage(data[..AlignedLength(high)]);
    }

    private static byte[] ReadRecord(string line, int lineNumber)
    {
        if (line.Length < 11 || line.Length > 521 || line[0] != ':' || (line.Length & 1) == 0)
            throw HexError(lineNumber, "记录格式错误。");

        var record = new byte[(line.Length - 1) / 2];
        int sum = 0;
        for (int i = 0; i < record.Length; i++)
        {
            if (!byte.TryParse(line.AsSpan(1 + 2 * i, 2), NumberStyles.AllowHexSpecifier,
                    CultureInfo.InvariantCulture, out record[i]))
                throw HexError(lineNumber, "存在非法十六进制字符。");
            sum += record[i];
        }
        if ((sum & 0xFF) != 0 || record.Length != record[0] + 5)
            throw HexError(lineNumber, "记录长度或校验和错误。");
        return record;
    }

    private static void RequireRecord(int count, uint address, int expected, int lineNumber)
    {
        if (count != expected || address != 0)
            throw HexError(lineNumber, "控制记录的地址或长度错误。");
    }

    private static int CheckVectors(ReadOnlySpan<byte> bytes, int originalLength)
    {
        uint msp = BinaryPrimitives.ReadUInt32LittleEndian(bytes);
        uint vector = BinaryPrimitives.ReadUInt32LittleEndian(bytes[4..]);
        uint entry = vector & ~1U;
        // This is the EVB APP scatter contract, not a generic Cortex-M rule.
        // Check against original bytes rather than allowing alignment padding to pass.
        if (msp != InitialStack || (vector & 1U) == 0 || entry < CodeStart ||
            (ulong)entry + 2U > AppStart + (uint)originalLength)
            throw new InvalidDataException("APP 向量不符合 EVB 链接地址或栈配置；不会请求擦除。");

        int offset = (int)(entry - AppStart);
        if (bytes[offset] == 0xFF && bytes[offset + 1] == 0xFF)
            throw new InvalidDataException("APP 的 Reset_Handler 入口为空；不会请求擦除。");
        return offset;
    }

    private static int AlignedLength(int length) => (length + Alignment - 1) & ~(Alignment - 1);

    private static InvalidDataException HexError(int line, string message) =>
        new($"Intel HEX 第 {line} 行：{message}");
}

public static class Crc32
{
    public static uint Compute(ReadOnlySpan<byte> bytes)
    {
        uint state = uint.MaxValue;
        foreach (byte value in bytes)
        {
            state ^= value;
            for (int bit = 0; bit < 8; bit++)
            {
                uint low = state & 1U;
                state >>= 1;
                if (low != 0)
                    state ^= 0xEDB88320U;
            }
        }
        return ~state;
    }
}
