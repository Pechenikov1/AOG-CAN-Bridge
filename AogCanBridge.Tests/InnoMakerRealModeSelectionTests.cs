using System;
using System.Runtime.InteropServices;
using AogCanBridge;
using Xunit;

namespace AogCanBridge.Tests;

[Collection("InnoMaker native singleton")]
public sealed class InnoMakerRealModeSelectionTests
{
    [Fact]
    public void ImStats_Size_Is_40_Bytes()
    {
        Assert.Equal(40, Marshal.SizeOf<ImStats>());
    }

    [Fact]
    public void Default_Backend_Uses_Physical_Adapter_Not_Mock()
    {
        string? saved = Environment.GetEnvironmentVariable(InnoMakerBackend.DevicePathVariable);
        try
        {
            Environment.SetEnvironmentVariable(InnoMakerBackend.DevicePathVariable, null);
            using var backend = new InnoMakerBackend();
            Assert.False(backend.IsMock);
        }
        finally
        {
            Environment.SetEnvironmentVariable(InnoMakerBackend.DevicePathVariable, saved);
        }
    }

    [Fact]
    public void Mock_Can_Still_Be_Selected_Explicitly()
    {
        string? saved = Environment.GetEnvironmentVariable(InnoMakerBackend.DevicePathVariable);
        try
        {
            Environment.SetEnvironmentVariable(InnoMakerBackend.DevicePathVariable, "mock");
            using var backend = new InnoMakerBackend();
            Assert.True(backend.IsMock);
        }
        finally
        {
            Environment.SetEnvironmentVariable(InnoMakerBackend.DevicePathVariable, saved);
        }
    }

    [Fact]
    public void Mock_Only_Build_Refuses_Real_Adapter_With_Clear_Error()
    {
        if (Native.IM_HasSdk() != 0)
            return; // SDK build: opening would touch real hardware.

        using var backend = new InnoMakerBackend("0", 250000);
        Assert.Equal(InnoMakerBackend.ErrorNativeMissing,
            backend.Initialize(PcanBasic.PcanUsbBus1, PcanBasic.Baud250K));
        Assert.Contains("mock only", backend.GetErrorText(InnoMakerBackend.ErrorNativeMissing));
    }

    [Fact]
    public void Mock_Stats_Count_Received_And_Submitted_Frames()
    {
        using var backend = new InnoMakerBackend("mock", 250000);
        Assert.Equal(PcanBasic.ErrorOk,
            backend.Initialize(PcanBasic.PcanUsbBus1, PcanBasic.Baud250K));

        var injected = new ImCanFrame { Id = 0x18EAFFFE, Dlc = 3, Flags = 0x01, Data = new byte[8] };
        Assert.Equal(0, Native.IM_InjectRx(ref injected));
        var message = new PcanBasic.CanMessage { Id = 0x100, Length = 1, Data = new byte[8] };
        Assert.Equal(PcanBasic.ErrorOk, backend.Write(PcanBasic.PcanUsbBus1, ref message));

        ImStats stats = default;
        DateTime deadline = DateTime.UtcNow.AddSeconds(2);
        while (DateTime.UtcNow < deadline)
        {
            Assert.True(backend.TryGetStats(out stats));
            if (stats.RxFrames == 1)
                break;
            System.Threading.Thread.Sleep(10);
        }

        Assert.Equal(1u, stats.RxFrames);
        Assert.Equal(1u, stats.TxSubmitted);
        Assert.Contains("MOCK", backend.GetDiagnostics());
    }
}
