// KvaserCanLink.cs: x64 CANlib boundary for one exclusive Classic CAN channel.
// Author: binbina <qingbinjia@qq.com>

using System.Runtime.InteropServices;
using UfmBoot;

[assembly: DefaultDllImportSearchPaths(DllImportSearchPath.System32)]

namespace UfmBoot.Desktop;

internal sealed class KvaserCanLink : ICanLink
{
    private const int OpenExclusive = 0x0008;
    private const int RequireInitAccess = 0x0080;
    private const int NormalMode = 4;
    private const int NoMessage = -2;
    private const int NativeTimeout = -7;
    private const uint Standard = 0x0002;
    private const uint NonData = 0x0001 | 0x0020 | 0x0040 | 0x0080 | 0x010000;
    private const uint RxOverrun = 0x0600;
    private const uint WriteTimeoutMs = 250;
    private readonly byte[] readBuffer = new byte[64];
    private int handle;

    public KvaserCanLink(int channel, int bitRateKbps)
    {
        // Construction, all calls and disposal run on the same worker thread.
        int rate = bitRateKbps switch
        {
            125 => -4,
            250 => -3,
            500 => -2,
            1000 => -1,
            _ => throw new ArgumentOutOfRangeException(nameof(bitRateKbps))
        };

        Native.canInitializeLibrary();
        handle = Native.canOpenChannel(channel, OpenExclusive | RequireInitAccess);
        Check(handle, "canOpenChannel");
        try
        {
            Check(Native.canSetBusParams(handle, rate, 0, 0, 0, 0, 0), "canSetBusParams");
            Check(Native.canSetBusOutputControl(handle, NormalMode), "canSetBusOutputControl");
            Check(Native.canBusOn(handle), "canBusOn");
        }
        catch
        {
            Native.canClose(handle);
            handle = -1;
            throw;
        }
    }

    public void Send(CanFrame frame, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        ThrowIfClosed();
        if (!frame.IsStandard || !frame.IsData || frame.Id != IsoTpClient.RequestId || frame.Data.Length != 8)
            throw new InvalidDataException("V1 仅允许发送物理请求 ID 的 8 字节标准数据帧。");

        // Return after actual TX, not after software enqueue. This ensures
        // the subsequent ISO-TP separation time is measured from completion.
        Check(Native.canWriteWait(handle, (int)frame.Id, frame.Data, (uint)frame.Data.Length,
            Standard, WriteTimeoutMs), "canWriteWait");
        cancellation.ThrowIfCancellationRequested();
    }

    public CanFrame? Receive(int waitMs, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        ThrowIfClosed();
        int result = Native.canReadWait(handle, out int id, readBuffer, out uint dlc, out uint flags,
            out _, (uint)waitMs);
        cancellation.ThrowIfCancellationRequested();
        if (result is NoMessage or NativeTimeout)
            return null;
        Check(result, "canReadWait");
        if ((flags & RxOverrun) != 0)
            throw new IOException("Kvaser 接收溢出，当前传输结果不再可信。");
        bool isStandard = (flags & Standard) != 0;
        bool isData = (flags & NonData) == 0;
        if (dlc > 8 && isStandard && isData && id == (int)IsoTpClient.ResponseId)
            throw new InvalidDataException("Kvaser 收到非 Classic CAN 诊断响应 DLC。");

        return new CanFrame(unchecked((uint)id), readBuffer[..(int)Math.Min(dlc, 8U)], isStandard, isData);
    }

    public void Dispose()
    {
        if (handle < 0)
            return;
        // In particular, an incomplete write must not remain queued for a late retry.
        Native.canFlushTransmitQueue(handle);
        Native.canBusOff(handle);
        Native.canClose(handle);
        handle = -1;
    }

    private void ThrowIfClosed() => ObjectDisposedException.ThrowIf(handle < 0, this);

    private static void Check(int status, string operation)
    {
        if (status < 0)
            throw new IOException($"Kvaser {operation} 失败（{status}）。请检查设备、独占通道、波特率及 ACK。");
    }

    private static class Native
    {
        private const string Library = "canlib32.dll"; // x64 CANlib still uses this DLL name.

        // CANlib Windows ABI: long and unsigned long are 32-bit under x64.
        [DllImport(Library, ExactSpelling = true)]
        internal static extern void canInitializeLibrary();

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canOpenChannel(int channel, int flags);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canSetBusParams(int handle, int bitrate, uint tseg1, uint tseg2,
            uint sjw, uint sampleCount, uint syncMode);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canSetBusOutputControl(int handle, uint mode);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canBusOn(int handle);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canBusOff(int handle);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canClose(int handle);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canFlushTransmitQueue(int handle);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canWriteWait(int handle, int id, [In] byte[] bytes, uint dlc,
            uint flags, uint timeoutMs);

        [DllImport(Library, ExactSpelling = true)]
        internal static extern int canReadWait(int handle, out int id, [Out] byte[] bytes, out uint dlc,
            out uint flags, out uint time, uint timeoutMs);
    }
}
