# Installation

## Requirements

- Windows x64 (Windows 10 or newer).
- AgIsoVirtualTerminal and AOG-TaskController installed in separate folders.
- One CAN adapter: PEAK PCAN-USB (with PEAK's Windows driver) or InnoMaker
  USB2CAN-C (no driver needed on Windows 8/10/11).
- PowerShell 5.1 or newer.

No separate .NET installation is needed: the broker is installed
self-contained.

The release includes the same official x64 PCAN-Basic 4.7.1 library distributed
by the upstream AgIsoVirtualTerminal and AOG-TaskController projects. It remains
copyrighted by PEAK-System and is subject to PEAK-System's terms. See
`THIRD_PARTY_NOTICES.md`.

## Recommended: Windows installer

Download `AogCanBridge-Setup-<version>.exe` from the
[latest release](https://github.com/MatNav1/AOG-CAN-Bridge/releases/latest)
and run it as Administrator. It installs the broker to
`C:\Program Files\AOG CAN Bridge`, and — if the "Patch AgOpenGPS Virtual
Terminal / Task Controller now" task is left checked — patches both apps in
their standard locations (`C:\Program Files\AgISOVirtualTerminal\bin` and
`C:\Program Files\AOG-TaskController\bin`). Re-run the same installer after
updating either app to re-patch it. Uninstalling restores each app's original
`PCANBasic.dll`.

The patch step is not silent: a console window briefly runs it, and a
message box then shows the result (and exit code) for each app — including
"skipped" if VT or TC wasn't found at its standard location. Note what it
says if patching didn't take effect.

If VT or Task Controller is installed somewhere else, or you want more
control over the patch step, use the manual PowerShell installation below
instead.

### InnoMaker USB2CAN-C

Leave the "InnoMaker USB2CAN-C adapter support" task checked. The installer then
puts `InnoMakerNativeBridge.dll` and `InnoMakerUsb2CanLib.dll` next to
`AogCanBridge.exe` and installs or updates the Microsoft Visual C++ 2015-2022
x64 runtime that both DLLs need. In the broker window select
**InnoMaker USB2CAN-C** as the adapter before pressing Start. Close the InnoMaker
tool first: only one program can open the adapter.

### Building the installer

```powershell
.\installer\Build-InstallerInputs.ps1 -Version 1.2.3 -Compile
```

Requires the .NET 8 SDK, CMake 3.20+, Visual Studio 2022 with the C++ workload
and Inno Setup 6. The script downloads the pinned InnoMaker SDK files (SHA-256
verified) and `vc_redist.x64.exe`. Add `-SkipInnoMaker` for a PCAN-only
installer.

## Manual PowerShell installation

Extract the release ZIP. Open PowerShell in the extracted folder and run:

```powershell
.\Install-Bridge.ps1
```

With no arguments this patches whichever of VT and Task Controller it finds
at their standard install locations, and installs the broker next to the
script. To target non-standard locations instead:

```powershell
.\Install-Bridge.ps1 `
  -VirtualTerminalDirectory 'C:\path\to\VT' `
  -TaskControllerDirectory 'C:\path\to\TaskController'
```

A target that isn't found is skipped with a warning rather than aborting the
whole run, so it's safe to re-run after installing VT or Task Controller
later.

To use another official x64 release, add
`-OfficialPcanBasicDll 'C:\path\to\official\PCANBasic.dll'`.

The installer:

1. verifies that the selected library identifies itself as PEAK-System
   `PCANBasic.dll`;
2. copies the official DLL next to `Broker\AogCanBridge.exe`;
3. preserves the direct library by renaming it to `zPCANBasic.dll` next to VT
   and Task Controller;
4. installs the small bridge proxy as `PCANBasic.dll` next to both applications.

The installer does not modify the application executables or the Windows
driver. VT and Task Controller do **not** need to be closed first — the swap
is done by renaming files rather than overwriting them in place, which
Windows allows even while a DLL is loaded. Restart either application
afterward so it picks up the change.

Every run (manual or via the Windows installer's "patch now" task) writes a
full log to `Install-Bridge.log` next to the script — inside `{app}` when run
by the installer. Check it if a target you expected to be patched wasn't.

## Starting the applications

1. Start `Broker\AogCanBridge.exe`.
2. Select the adapter (PEAK PCAN and its channel, or InnoMaker USB2CAN-C) and
   start the bridge.
3. Start AgIsoVirtualTerminal.
4. Start AOG-TaskController.

All applications must use Classic CAN at 250 kbit/s.

The broker window shows each client's status as "not found", "unpatched",
"patched", or "patched, connected" — a quick way to tell whether VT or Task
Controller still needs patching. This checks the identity of the active
`PCANBasic.dll` itself (not just whether a `zPCANBasic.dll` backup exists),
so it correctly reads "unpatched" again if VT or Task Controller was
reinstalled or updated and silently restored its own original library.

## Restore direct PCAN operation

```powershell
.\Restore-DirectPcan.ps1
```

VT and Task Controller do not need to be closed first, for the same reason as
above. This defaults to the standard VT/TC install locations and skips
whichever one isn't found or wasn't patched. To target non-standard
locations, pass `-VirtualTerminalDirectory` and/or `-TaskControllerDirectory`
as above.

This renames each preserved `zPCANBasic.dll` back to `PCANBasic.dll`. Patching
again later re-creates the backup from scratch.

This also logs to `Restore-DirectPcan.log` next to the script.

## Manual layout

After installation, the relevant files should look like this:

```text
Broker/
  AogCanBridge.exe
  PCANBasic.dll   official PEAK library
VT/
  AgISOVirtualTerminal.exe
  PCANBasic.dll   AOG CAN Bridge proxy (small file)
  zPCANBasic.dll  official PEAK library (renamed aside)
TaskController/
  AOG-TaskController.exe
  PCANBasic.dll   AOG CAN Bridge proxy (small file)
  zPCANBasic.dll  official PEAK library (renamed aside)
```
