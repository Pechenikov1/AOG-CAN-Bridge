using System;
using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using System.Threading;

namespace AogCanBridge
{
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct ImCanFrame
    {
        public uint Id;
        public byte Dlc;
        public byte Flags;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 8)] public byte[] Data;

        static ImCanFrame()
        {
            if (Marshal.SizeOf<ImCanFrame>() != 14)
                throw new InvalidOperationException("ImCanFrame ABI mismatch");
        }
    }

    /// <summary>Diagnostic counters of the native wrapper (IM_STATS, 40 bytes).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct ImStats
    {
        public uint RxFrames;
        public uint TxSubmitted;
        public uint TxEchoed;
        public uint TxFailed;
        public uint TxReclaimed;
        public uint TxInFlight;
        public uint ErrorFrames;
        public uint LastErrorId;
        public uint BadEchoes;
        public uint UsbRxFailures;
    }

    internal static class Native
    {
        private const string Dll = "InnoMakerNativeBridge.dll";

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        internal static extern int IM_Open(
            [MarshalAs(UnmanagedType.LPStr)] string devicePath, uint baudrate);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int IM_Send(ref ImCanFrame frame);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int IM_Receive(ref ImCanFrame frame, int timeoutMs);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void IM_Close();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr IM_LastError();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int IM_InjectRx(ref ImCanFrame frame);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int IM_GetStats(out ImStats stats);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int IM_HasSdk();
    }

    internal sealed class InnoMakerBackend : ICanBackend, IDisposable
    {
        internal const uint ErrorNotImplemented = 0xE0000001;
        internal const uint ErrorNativeMissing = 0xE0000002;
        internal const uint ErrorTransmitFailed = 0xE0000003;

        /// <summary>Optional override of the adapter: "mock", or a device index such as "1".</summary>
        internal const string DevicePathVariable = "INNOMAKER_DEVICE_PATH";

        private const int ImErrorTimeout = -4;
        private const int ImErrorBusy = -5;
        private const int ReceiveTimeoutMs = 50;

        private readonly ConcurrentQueue<ImCanFrame> _rxQueue = new ConcurrentQueue<ImCanFrame>();
        private readonly string _devicePath;
        private readonly uint _baudrate;
        private Thread? _rxThread;
        private volatile bool _running;
        private bool _opened;
        private volatile string _lastError = string.Empty;

        /// <summary>
        /// Opens the physical adapter (first USB2CAN, or the index given in
        /// INNOMAKER_DEVICE_PATH). The mock is used only when requested explicitly.
        /// </summary>
        public InnoMakerBackend()
            : this(ResolveDefaultDevicePath(), 250000)
        {
        }

        public InnoMakerBackend(string devicePath, uint baudrate)
        {
            _devicePath = devicePath ?? throw new ArgumentNullException(nameof(devicePath));
            _baudrate = baudrate;
        }

        public event Action<ImCanFrame>? FrameReceived;
        public event Action<string>? ErrorOccurred;

        public BackendMode Mode => BackendMode.InnoMakerUsb2Can;

        public bool IsMock => string.Equals(_devicePath, "mock", StringComparison.Ordinal);

        public string LastError => _lastError;

        private static string ResolveDefaultDevicePath()
        {
            string? configured = Environment.GetEnvironmentVariable(DevicePathVariable);
            return string.IsNullOrWhiteSpace(configured) ? "0" : configured.Trim();
        }

        public bool Open()
        {
            if (_opened)
                return true;

            int rc;
            try
            {
                rc = Native.IM_Open(_devicePath, _baudrate);
            }
            catch (DllNotFoundException ex)
            {
                _lastError = "InnoMakerNativeBridge.dll or InnoMakerUsb2CanLib.dll was not found next to " +
                    "AogCanBridge.exe (or a dependency failed to load).\r\n" + ex.Message;
                ErrorOccurred?.Invoke(_lastError);
                return false;
            }
            catch (Exception ex)
            {
                _lastError = ex.Message;
                ErrorOccurred?.Invoke("IM_Open failed: " + ex.Message);
                return false;
            }

            if (rc != 0)
            {
                RaiseError("IM_Open", rc);
                return false;
            }

            _opened = true;
            _running = true;
            _rxThread = new Thread(RxLoop)
            {
                IsBackground = true,
                Name = "InnoMaker-RX",
                Priority = ThreadPriority.AboveNormal
            };
            _rxThread.Start();
            return true;
        }

        public bool Send(uint id, byte[] data, bool extended = false, bool rtr = false)
        {
            if (data == null || data.Length > 8)
            {
                ErrorOccurred?.Invoke("IM_Send failed: invalid data length");
                return false;
            }

            ImCanFrame frame = new ImCanFrame
            {
                Id = id,
                Dlc = (byte)data.Length,
                Flags = (byte)((extended ? 0x01 : 0) | (rtr ? 0x02 : 0)),
                Data = new byte[8]
            };
            Buffer.BlockCopy(data, 0, frame.Data, 0, data.Length);

            try
            {
                // The native side waits up to 200 ms for a free TX slot, which
                // throttles the broker's TX thread to the real bus speed.
                int rc = Native.IM_Send(ref frame);
                if (rc == 0)
                    return true;
                RaiseError(rc == ImErrorBusy ? "IM_Send (busy)" : "IM_Send", rc);
                return false;
            }
            catch (Exception ex)
            {
                _lastError = ex.Message;
                ErrorOccurred?.Invoke("IM_Send failed: " + ex.Message);
                return false;
            }
        }

        private void RxLoop()
        {
            while (_running)
            {
                ImCanFrame frame = new ImCanFrame { Data = new byte[8] };

                int rc;
                try
                {
                    rc = Native.IM_Receive(ref frame, ReceiveTimeoutMs);
                }
                catch (Exception ex)
                {
                    _lastError = ex.Message;
                    ErrorOccurred?.Invoke("IM_Receive failed: " + ex.Message);
                    Thread.Sleep(100);
                    continue;
                }

                if (rc == ImErrorTimeout)
                    continue;

                if (rc != 0)
                {
                    RaiseError("IM_Receive", rc);
                    Thread.Sleep(100);
                    continue;
                }

                // Only the mock returns TX echoes; real echoes are consumed natively.
                if ((frame.Flags & 0x04) != 0)
                    continue;

                _rxQueue.Enqueue(frame);
                FrameReceived?.Invoke(frame);
            }
        }

        public bool TryGetStats(out ImStats stats)
        {
            stats = default;
            if (!_opened)
                return false;
            try
            {
                return Native.IM_GetStats(out stats) == 0;
            }
            catch (Exception)
            {
                return false;
            }
        }

        /// <summary>One-line diagnostic text for the bridge window.</summary>
        public string GetDiagnostics()
        {
            if (IsMock)
                return "USB2CAN: MOCK mode - no physical bus!";
            if (!TryGetStats(out ImStats s))
                return "USB2CAN: " + (string.IsNullOrEmpty(_lastError) ? "closed" : _lastError);

            string text = $"USB2CAN  echo {s.TxEchoed}/{s.TxSubmitted}  fail {s.TxFailed}  " +
                $"lost {s.TxReclaimed}  err {s.ErrorFrames}";
            if (s.ErrorFrames > 0)
                text += $" (0x{s.LastErrorId:X8})";
            if (s.UsbRxFailures > 0)
                text += "  USB!";
            return text;
        }

        public void Close()
        {
            _running = false;
            if (_rxThread != null && _rxThread != Thread.CurrentThread)
                _rxThread.Join(1000);
            _rxThread = null;

            if (_opened)
            {
                _opened = false;
                try
                {
                    Native.IM_Close();
                }
                catch (Exception ex)
                {
                    _lastError = ex.Message;
                    ErrorOccurred?.Invoke("IM_Close failed: " + ex.Message);
                }
            }
        }

        public void Dispose()
        {
            Close();
        }

        private void RaiseError(string op, int rc)
        {
            string msg = string.Empty;
            try
            {
                IntPtr p = Native.IM_LastError();
                if (p != IntPtr.Zero)
                    msg = Marshal.PtrToStringAnsi(p) ?? string.Empty;
            }
            catch (Exception ex)
            {
                msg = ex.Message;
            }

            if (!string.IsNullOrEmpty(msg))
                _lastError = msg;

            ErrorOccurred?.Invoke($"{op} failed rc={rc}: {msg}");
        }

        public uint Initialize(ushort channel, ushort baudrate)
        {
            if (baudrate != PcanBasic.Baud250K)
                return ErrorNotImplemented;

            return Open() ? PcanBasic.ErrorOk : ErrorNativeMissing;
        }

        public uint Uninitialize(ushort channel)
        {
            Close();
            return PcanBasic.ErrorOk;
        }

        public uint Read(ushort channel, out PcanBasic.CanMessage message,
            out PcanBasic.CanTimestamp timestamp)
        {
            timestamp = default(PcanBasic.CanTimestamp);

            if (!_rxQueue.TryDequeue(out ImCanFrame frame))
            {
                message = default(PcanBasic.CanMessage);
                return PcanBasic.ErrorReceiveQueueEmpty;
            }

            message = new PcanBasic.CanMessage
            {
                Id = frame.Id,
                MessageType = (byte)(
                    ((frame.Flags & 0x01) != 0 ? PcanBasic.MessageExtended : 0) |
                    ((frame.Flags & 0x02) != 0 ? PcanBasic.MessageRemote : 0)),
                Length = frame.Dlc,
                Data = frame.Data ?? new byte[8]
            };
            return PcanBasic.ErrorOk;
        }

        public uint Write(ushort channel, ref PcanBasic.CanMessage message)
        {
            if (message.Data == null || message.Length > 8 || message.Data.Length < message.Length)
                return ErrorTransmitFailed;

            byte[] data = new byte[message.Length];
            Buffer.BlockCopy(message.Data, 0, data, 0, message.Length);

            bool ok = Send(message.Id, data,
                (message.MessageType & PcanBasic.MessageExtended) != 0,
                (message.MessageType & PcanBasic.MessageRemote) != 0);
            return ok ? PcanBasic.ErrorOk : ErrorTransmitFailed;
        }

        public string GetErrorText(uint error)
        {
            if (error == ErrorNotImplemented)
                return "InnoMaker USB2CAN-C backend supports only 250 kbit/s.";
            if (error == ErrorNativeMissing || error == ErrorTransmitFailed)
                return string.IsNullOrEmpty(_lastError)
                    ? "InnoMaker native wrapper is missing or failed." : _lastError;
            return "InnoMaker error 0x" + error.ToString("X");
        }
    }
}
