## InnoMaker USB2CAN-C work

Development is in progress on `feature/innomaker-usb2can`. The InnoMaker backend sits behind the existing broker; the PCAN-compatible client proxy and UDP protocol are unchanged. The official SDK is a C++ class API, so `InnoMakerNativeBridge.dll` wraps it in a small C ABI.

### Fix: VT and TC did not reach the physical ISOBUS

Symptom: VT and Task Controller saw each other through the broker, but nothing reached the CAN bus.

Causes and fixes:

1. **The broker opened the mock adapter.** `new InnoMakerBackend()` fell back to `"mock"` unless `INNOMAKER_DEVICE_PATH` was set. The default is now the first physical adapter (`"0"`); `mock` must be requested explicitly. The bridge window shows `(MOCK)` in orange if it is ever used.
2. **TX echoes were forwarded as received frames.** Frames were sent with `echo_id = 0xFFFFFFFF`, the value the firmware uses for frames received from the bus, so the echo of every transmitted frame came back as RX and was broadcast to VT/TC (including the sender). Each frame now uses an echo ID 0..9 from a TX slot; echoes free the slot and are never forwarded.
3. **No TX flow control.** The firmware has 10 TX contexts. `IM_Send` now waits up to 200 ms for a free slot; slots whose echo is missing for 1 s are reclaimed and counted as `lost`.
4. **Send blocked behind receive.** `IM_Receive` held the same mutex as `IM_Send` during the blocking USB read (up to 100 ms per frame on a quiet bus, enough to break TP/ETP timing). Send and receive now run concurrently; a shared/exclusive lock only protects open/close.
5. **Open sequence.** It now matches the vendor sample and AgIsoStack++: `setup → scan → urbResetDevice → closeInnoMakerDevice → urbSetupDevice` (`urbSetupDevice` opens the device itself).
6. **CAN error frames** (`can_id & 0x20000000`) are counted instead of being forwarded as data frames.
7. A mock-only DLL (built without `INNOMAKER_SDK_ROOT`) now compiles and reports a clear error when a real adapter is requested.

### Runtime

- `AogCanBridge.exe`, `InnoMakerNativeBridge.dll` (built with `-DINNOMAKER_SDK_ROOT=...`) and `InnoMakerUsb2CanLib.dll` (x64) in the same folder.
- The adapter must use the WinUSB driver from the InnoMaker package. Close the InnoMaker tool before starting the broker.
- Optional: `INNOMAKER_DEVICE_PATH=1` selects the second adapter; `INNOMAKER_DEVICE_PATH=mock` selects the mock.

### Diagnostics line in the bridge window

`USB2CAN  echo A/B  fail C  lost D  err E (0xID)`

- `echo A/B`: TX echoes received / frames submitted over USB. A should follow B closely.
- `lost`: echoes that never arrived. Growing `lost` usually means no other node ACKs the frames (adapter alone on the bus, wrong bit rate, CAN_H/CAN_L swapped) or bus-off.
- `err`: CAN error frames from the adapter; the hex value is the last error class (SocketCAN `CAN_ERR_*` bits, e.g. `0x...40` = bus-off).
- `USB!`: the USB receive keeps failing (adapter unplugged).

### Status

- Mock tests: build and pass.
- Physical USB2CAN-C communication and a simultaneous VT + TC session on a real ISOBUS: **require bench verification**. Do not use the prototype for safety-critical control or connect it to machinery before bench validation.
