// C ABI wrapper around the InnoMaker USB2CAN Windows SDK (gs_usb protocol).
//
// Real-adapter behaviour follows the vendor sample and the AgIsoStack++
// InnoMakerUSB2CANWindowsPlugin:
//   * open:    setup -> scan -> urbResetDevice -> closeInnoMakerDevice -> urbSetupDevice
//   * send:    every frame carries an echo_id 0..9 taken from a TX slot; the
//              firmware returns the frame with the same echo_id, which frees the slot
//   * receive: echo_id == 0xFFFFFFFF is a frame from the bus; any other echo_id is
//              a TX echo and is never forwarded; error frames are counted, not forwarded
//   * send and receive run concurrently (no shared I/O lock)
//
// Build without INNOMAKER_SDK_ROOT (no IM_HAVE_SDK) to get a mock-only DLL for tests.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "InnoMakerNativeBridge.h"

#ifdef IM_HAVE_SDK
#include "InnoMakerUsb2CanLib.h"
#endif

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    enum class Mode
    {
        Closed,
        Mock,
        Real
    };

    // The vendor SDK and firmware use 10 TX URBs / echo contexts.
    constexpr int kTxSlotCount = 10;

#ifdef IM_HAVE_SDK
    // gs_usb / SocketCAN identifier flags.
    constexpr uint32_t kRxEchoId = 0xFFFFFFFFu;
    constexpr uint32_t kCanEffFlag = 0x80000000u;
    constexpr uint32_t kCanRtrFlag = 0x40000000u;
    constexpr uint32_t kCanErrFlag = 0x20000000u;
    constexpr uint32_t kCanEffMask = 0x1FFFFFFFu;
    constexpr uint32_t kCanSffMask = 0x000007FFu;

    // How long IM_Send waits for a free slot before reporting IM_ERR_BUSY.
    constexpr auto kTxSlotWait = std::chrono::milliseconds(200);
    // A slot whose echo has not arrived after this time is reclaimed
    // (no ACK on the bus, bus-off, lost USB packet).
    constexpr auto kTxSlotStale = std::chrono::milliseconds(1000);
    constexpr unsigned int kUsbSendTimeoutMs = 100;
    // Repeated immediate USB receive failures usually mean the adapter was unplugged.
    constexpr uint32_t kMaxFastRxFailures = 50;

#pragma pack(push, 1)
    struct HostFrame
    {
        uint32_t echo_id;
        uint32_t can_id;
        uint8_t can_dlc;
        uint8_t channel;
        uint8_t flags;
        uint8_t reserved;
        uint8_t data[8];
        uint32_t timestamp_us;
    };
#pragma pack(pop)
    static_assert(sizeof(HostFrame) == 24, "gs_usb host frame must be 24 bytes");
#endif // IM_HAVE_SDK

    // Exclusive for open/close, shared for send/receive.
    std::shared_mutex g_lifetime;
    std::atomic<Mode> g_mode{ Mode::Closed };
    thread_local std::string g_lastError;

    // Mock mode.
    std::mutex g_mockMutex;
    std::condition_variable g_mockChanged;
    std::deque<IM_CAN_FRAME> g_mockQueue;

    // TX slots (real mode).
    std::mutex g_slotMutex;
    std::condition_variable g_slotFreed;
    bool g_slotBusy[kTxSlotCount]{};
#ifdef IM_HAVE_SDK
    Clock::time_point g_slotSince[kTxSlotCount]{};
#endif

    // Statistics.
    std::atomic<uint32_t> g_rxFrames{ 0 };
    std::atomic<uint32_t> g_txSubmitted{ 0 };
    std::atomic<uint32_t> g_txEchoed{ 0 };
    std::atomic<uint32_t> g_txFailed{ 0 };
    std::atomic<uint32_t> g_txReclaimed{ 0 };
    std::atomic<uint32_t> g_errorFrames{ 0 };
    std::atomic<uint32_t> g_lastErrorId{ 0 };
    std::atomic<uint32_t> g_badEchoes{ 0 };
    std::atomic<uint32_t> g_usbRxFailures{ 0 };

#ifdef IM_HAVE_SDK
    std::unique_ptr<InnoMakerUsb2CanLib> g_sdk;
    InnoMakerUsb2CanLib::InnoMakerDevice* g_device = nullptr;
    std::mutex g_usbTxMutex;
#endif

    void SetError(const std::string& message)
    {
        g_lastError = message;
    }

    void ResetStatistics()
    {
        g_rxFrames = 0;
        g_txSubmitted = 0;
        g_txEchoed = 0;
        g_txFailed = 0;
        g_txReclaimed = 0;
        g_errorFrames = 0;
        g_lastErrorId = 0;
        g_badEchoes = 0;
        g_usbRxFailures = 0;
    }

    void ReleaseAllSlots()
    {
        {
            std::lock_guard<std::mutex> lock(g_slotMutex);
            for (bool& busy : g_slotBusy)
                busy = false;
        }
        g_slotFreed.notify_all();
    }

    uint32_t CountSlotsInFlight()
    {
        std::lock_guard<std::mutex> lock(g_slotMutex);
        uint32_t count = 0;
        for (bool busy : g_slotBusy)
            count += busy ? 1u : 0u;
        return count;
    }

#ifdef IM_HAVE_SDK
    // Returns a slot index, or -1 if none became free within kTxSlotWait.
    int AcquireSlot()
    {
        std::unique_lock<std::mutex> lock(g_slotMutex);
        const Clock::time_point deadline = Clock::now() + kTxSlotWait;
        for (;;)
        {
            const Clock::time_point now = Clock::now();
            for (int slot = 0; slot < kTxSlotCount; ++slot)
            {
                if (g_slotBusy[slot] && now - g_slotSince[slot] > kTxSlotStale)
                {
                    g_slotBusy[slot] = false;
                    ++g_txReclaimed;
                }
            }
            for (int slot = 0; slot < kTxSlotCount; ++slot)
            {
                if (!g_slotBusy[slot])
                {
                    g_slotBusy[slot] = true;
                    g_slotSince[slot] = now;
                    return slot;
                }
            }
            if (now >= deadline)
                return -1;
            g_slotFreed.wait_until(lock, deadline);
        }
    }

    void ReleaseSlot(int slot)
    {
        {
            std::lock_guard<std::mutex> lock(g_slotMutex);
            g_slotBusy[slot] = false;
        }
        g_slotFreed.notify_one();
    }

    // Called for every TX echo returned by the adapter.
    void CompleteEcho(uint32_t echoId)
    {
        bool known = false;
        if (echoId < static_cast<uint32_t>(kTxSlotCount))
        {
            std::lock_guard<std::mutex> lock(g_slotMutex);
            known = g_slotBusy[echoId];
            g_slotBusy[echoId] = false;
        }
        if (known)
        {
            ++g_txEchoed;
            g_slotFreed.notify_one();
        }
        else
        {
            ++g_badEchoes;
        }
    }

    int ParseDeviceIndex(const char* devicePath)
    {
        for (const char* cursor = devicePath; *cursor != '\0'; ++cursor)
        {
            if (std::isdigit(static_cast<unsigned char>(*cursor)))
                return std::atoi(cursor);
        }
        return 0;
    }

    bool BitTimingFor(uint32_t baudrate, InnoMakerUsb2CanLib::Innomaker_device_bittming& timing)
    {
        // 48 MHz CAN clock, 16 time quanta per bit, sample point 87.5 %.
        // Same values as the vendor tool and AgIsoStack++.
        timing.prop_seg = 6;
        timing.phase_seg1 = 7;
        timing.phase_seg2 = 2;
        timing.sjw = 1;
        switch (baudrate)
        {
        case 125000: timing.brp = 24; return true;
        case 250000: timing.brp = 12; return true;
        case 500000: timing.brp = 6; return true;
        default: return false;
        }
    }

    void CloseRealLocked()
    {
        if (g_sdk && g_device != nullptr)
        {
            g_sdk->urbResetDevice(g_device);
            g_sdk->closeInnoMakerDevice(g_device);
        }
        if (g_sdk)
            g_sdk->setdown();
        g_device = nullptr;
        g_sdk.reset();
    }

    int OpenRealLocked(int deviceIndex, uint32_t baudrate)
    {
        InnoMakerUsb2CanLib::Innomaker_device_bittming timing{};
        if (!BitTimingFor(baudrate, timing))
        {
            SetError("Unsupported baud rate " + std::to_string(baudrate) + ".");
            return IM_ERR_PARAM;
        }

        g_sdk.reset(new InnoMakerUsb2CanLib());
        if (!g_sdk->setup())
        {
            g_sdk.reset();
            SetError("InnoMaker SDK setup() failed (libusb could not be initialised).");
            return IM_ERR_OPEN;
        }
        if (!g_sdk->scanInnoMakerDevice())
        {
            CloseRealLocked();
            SetError("InnoMaker SDK could not scan for USB2CAN adapters.");
            return IM_ERR_OPEN;
        }

        const int count = g_sdk->getInnoMakerDeviceCount();
        if (deviceIndex < 0 || deviceIndex >= count)
        {
            CloseRealLocked();
            SetError("InnoMaker USB2CAN adapter #" + std::to_string(deviceIndex) +
                " not found (" + std::to_string(count) + " adapter(s) detected). "
                "Check the USB cable and that the WinUSB driver is installed.");
            return IM_ERR_OPEN;
        }

        g_device = g_sdk->getInnoMakerDevice(deviceIndex);
        if (g_device == nullptr)
        {
            CloseRealLocked();
            SetError("InnoMaker SDK returned no device for the selected index.");
            return IM_ERR_OPEN;
        }

        // urbSetupDevice opens the device itself; start from a closed, reset state.
        g_sdk->urbResetDevice(g_device);
        g_sdk->closeInnoMakerDevice(g_device);

        if (!g_sdk->urbSetupDevice(g_device,
                InnoMakerUsb2CanLib::UsbCanMode::UsbCanModeNormal, timing) ||
            !g_device->isOpen)
        {
            if (g_device->isOpen)
                g_sdk->closeInnoMakerDevice(g_device);
            g_device = nullptr;
            CloseRealLocked();
            SetError("The USB2CAN adapter was found but could not be opened or configured. "
                "Close the InnoMaker tool and any VT/TC running in direct mode, then replug the adapter.");
            return IM_ERR_OPEN;
        }
        return IM_OK;
    }

    int SendReal(const IM_CAN_FRAME& frame)
    {
        const int slot = AcquireSlot();
        if (slot < 0)
        {
            ++g_txFailed;
            SetError("All USB2CAN TX slots are waiting for an echo (no ACK on the bus or bus-off?).");
            return IM_ERR_BUSY;
        }

        HostFrame hostFrame{};
        hostFrame.echo_id = static_cast<uint32_t>(slot);
        const bool extended = (frame.flags & IM_FLAG_EXTENDED) != 0;
        hostFrame.can_id = frame.id & (extended ? kCanEffMask : kCanSffMask);
        if (extended)
            hostFrame.can_id |= kCanEffFlag;
        if (frame.flags & IM_FLAG_RTR)
            hostFrame.can_id |= kCanRtrFlag;
        hostFrame.can_dlc = frame.dlc;
        std::memcpy(hostFrame.data, frame.data, frame.dlc);

        bool sent;
        {
            std::lock_guard<std::mutex> lock(g_usbTxMutex);
            sent = g_sdk->sendInnoMakerDeviceBuf(g_device,
                reinterpret_cast<BYTE*>(&hostFrame), sizeof(hostFrame), kUsbSendTimeoutMs);
        }
        if (!sent)
        {
            ReleaseSlot(slot);
            ++g_txFailed;
            SetError("USB send to the USB2CAN adapter failed.");
            return IM_ERR_IO;
        }
        ++g_txSubmitted;
        SetError("");
        return IM_OK;
    }

    int ReceiveReal(IM_CAN_FRAME& frame, int timeoutMs)
    {
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeoutMs < 1 ? 1 : timeoutMs);
        for (;;)
        {
            const Clock::time_point start = Clock::now();
            if (start >= deadline)
            {
                SetError("Receive timed out.");
                return IM_ERR_TIMEOUT;
            }
            // Never pass 0: libusb treats a zero timeout as "wait forever".
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - start).count();
            const unsigned int usbTimeout = static_cast<unsigned int>(remaining < 1 ? 1 : remaining);

            HostFrame hostFrame{};
            if (!g_sdk->recvInnoMakerDeviceBuf(g_device,
                    reinterpret_cast<BYTE*>(&hostFrame), sizeof(hostFrame), usbTimeout))
            {
                // A timeout takes the whole interval; an immediate failure is an I/O error.
                const auto elapsed = Clock::now() - start;
                if (usbTimeout >= 10 && elapsed < std::chrono::milliseconds(2))
                {
                    if (++g_usbRxFailures >= kMaxFastRxFailures)
                    {
                        SetError("USB receive from the USB2CAN adapter keeps failing (adapter unplugged?).");
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        return IM_ERR_IO;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                SetError("Receive timed out.");
                return IM_ERR_TIMEOUT;
            }
            g_usbRxFailures = 0;

            if (hostFrame.echo_id != kRxEchoId)
            {
                CompleteEcho(hostFrame.echo_id);
                continue;
            }
            if (hostFrame.can_id & kCanErrFlag)
            {
                ++g_errorFrames;
                g_lastErrorId = hostFrame.can_id;
                continue;
            }

            const bool extended = (hostFrame.can_id & kCanEffFlag) != 0;
            frame.id = hostFrame.can_id & (extended ? kCanEffMask : kCanSffMask);
            frame.flags = 0;
            if (extended)
                frame.flags |= IM_FLAG_EXTENDED;
            if (hostFrame.can_id & kCanRtrFlag)
                frame.flags |= IM_FLAG_RTR;
            frame.dlc = hostFrame.can_dlc > 8 ? 8 : hostFrame.can_dlc;
            std::memset(frame.data, 0, sizeof(frame.data));
            std::memcpy(frame.data, hostFrame.data, frame.dlc);
            ++g_rxFrames;
            SetError("");
            return IM_OK;
        }
    }
#endif // IM_HAVE_SDK

    void CloseLocked()
    {
#ifdef IM_HAVE_SDK
        if (g_mode == Mode::Real)
            CloseRealLocked();
#endif
        g_mode = Mode::Closed;
        {
            std::lock_guard<std::mutex> lock(g_mockMutex);
            g_mockQueue.clear();
        }
        g_mockChanged.notify_all();
        ReleaseAllSlots();
    }
}

extern "C" IM_API int IM_Open(const char* devicePath, uint32_t baudrate)
{
    try
    {
        if (devicePath == nullptr || baudrate == 0)
        {
            SetError("Invalid device path or baud rate.");
            return IM_ERR_PARAM;
        }

        std::unique_lock<std::shared_mutex> lifetime(g_lifetime);
        CloseLocked();
        ResetStatistics();

        if (std::strcmp(devicePath, "mock") == 0)
        {
            g_mode = Mode::Mock;
            SetError("");
            return IM_OK;
        }

#ifdef IM_HAVE_SDK
        const int rc = OpenRealLocked(ParseDeviceIndex(devicePath), baudrate);
        if (rc != IM_OK)
            return rc;
        g_mode = Mode::Real;
        SetError("");
        return IM_OK;
#else
        SetError("InnoMakerNativeBridge.dll was built without the InnoMaker SDK (mock only). "
            "Rebuild it with -DINNOMAKER_SDK_ROOT=<path to the SDK>.");
        return IM_ERR_OPEN;
#endif
    }
    catch (...)
    {
        SetError("Unexpected exception in IM_Open.");
        return IM_ERR_IO;
    }
}

extern "C" IM_API int IM_Send(const IM_CAN_FRAME* frame)
{
    try
    {
        if (frame == nullptr || frame->dlc > sizeof(frame->data))
        {
            SetError("Invalid CAN frame.");
            return IM_ERR_PARAM;
        }

        std::shared_lock<std::shared_mutex> lifetime(g_lifetime);
        const Mode mode = g_mode;
#ifdef IM_HAVE_SDK
        if (mode == Mode::Real)
            return SendReal(*frame);
#endif
        if (mode != Mode::Mock)
        {
            SetError("Adapter is not open.");
            return IM_ERR_OPEN;
        }

        IM_CAN_FRAME echo = *frame;
        echo.flags = static_cast<uint8_t>(echo.flags | IM_FLAG_TX_ECHO);
        {
            std::lock_guard<std::mutex> lock(g_mockMutex);
            g_mockQueue.push_back(echo);
        }
        g_mockChanged.notify_one();
        ++g_txSubmitted;
        SetError("");
        return IM_OK;
    }
    catch (...)
    {
        SetError("Unexpected exception in IM_Send.");
        return IM_ERR_IO;
    }
}

extern "C" IM_API int IM_Receive(IM_CAN_FRAME* frame, int timeoutMs)
{
    try
    {
        if (frame == nullptr || timeoutMs < 0)
        {
            SetError("Invalid receive arguments.");
            return IM_ERR_PARAM;
        }

        std::shared_lock<std::shared_mutex> lifetime(g_lifetime);
        const Mode mode = g_mode;
#ifdef IM_HAVE_SDK
        if (mode == Mode::Real)
            return ReceiveReal(*frame, timeoutMs);
#endif
        if (mode != Mode::Mock)
        {
            SetError("Adapter is not open.");
            return IM_ERR_OPEN;
        }

        std::unique_lock<std::mutex> lock(g_mockMutex);
        const bool available = g_mockChanged.wait_for(lock,
            std::chrono::milliseconds(timeoutMs),
            [] { return !g_mockQueue.empty() || g_mode != Mode::Mock; });
        if (!available)
        {
            SetError("Receive timed out.");
            return IM_ERR_TIMEOUT;
        }
        if (g_mockQueue.empty())
        {
            SetError("Adapter was closed while waiting for a frame.");
            return IM_ERR_OPEN;
        }

        *frame = g_mockQueue.front();
        g_mockQueue.pop_front();
        if ((frame->flags & IM_FLAG_TX_ECHO) == 0)
            ++g_rxFrames;
        SetError("");
        return IM_OK;
    }
    catch (...)
    {
        SetError("Unexpected exception in IM_Receive.");
        return IM_ERR_IO;
    }
}

extern "C" IM_API void IM_Close(void)
{
    try
    {
        std::unique_lock<std::shared_mutex> lifetime(g_lifetime);
        CloseLocked();
        SetError("");
    }
    catch (...)
    {
        g_mode = Mode::Closed;
        SetError("Unexpected exception in IM_Close.");
    }
}

extern "C" IM_API const char* IM_LastError(void)
{
    return g_lastError.c_str();
}

extern "C" IM_API int IM_InjectRx(const IM_CAN_FRAME* frame)
{
    try
    {
        if (frame == nullptr || frame->dlc > sizeof(frame->data))
        {
            SetError("Invalid injected CAN frame.");
            return IM_ERR_PARAM;
        }

        std::shared_lock<std::shared_mutex> lifetime(g_lifetime);
        if (g_mode != Mode::Mock)
        {
            SetError("RX injection is only available in open mock mode.");
            return IM_ERR_PARAM;
        }
        IM_CAN_FRAME received = *frame;
        received.flags = static_cast<uint8_t>(received.flags & ~IM_FLAG_TX_ECHO);
        {
            std::lock_guard<std::mutex> lock(g_mockMutex);
            g_mockQueue.push_back(received);
        }
        g_mockChanged.notify_one();
        SetError("");
        return IM_OK;
    }
    catch (...)
    {
        SetError("Unexpected exception in IM_InjectRx.");
        return IM_ERR_IO;
    }
}

extern "C" IM_API int IM_GetStats(IM_STATS* stats)
{
    if (stats == nullptr)
        return IM_ERR_PARAM;
    try
    {
        stats->rxFrames = g_rxFrames;
        stats->txSubmitted = g_txSubmitted;
        stats->txEchoed = g_txEchoed;
        stats->txFailed = g_txFailed;
        stats->txReclaimed = g_txReclaimed;
        stats->txInFlight = CountSlotsInFlight();
        stats->errorFrames = g_errorFrames;
        stats->lastErrorId = g_lastErrorId;
        stats->badEchoes = g_badEchoes;
        stats->usbRxFailures = g_usbRxFailures;
        return IM_OK;
    }
    catch (...)
    {
        return IM_ERR_IO;
    }
}

extern "C" IM_API int IM_HasSdk(void)
{
#ifdef IM_HAVE_SDK
    return 1;
#else
    return 0;
#endif
}
