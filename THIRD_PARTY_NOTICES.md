# Third-party notices

## PCAN-Basic for Windows x64

`Vendor/PCANBasic.dll` is PCAN-Basic 4.7.1.818 for Windows x64.

Copyright (c) 2023 PEAK-System Technik GmbH. All rights remain with
PEAK-System Technik GmbH. This binary is not covered by the MIT License of AOG
CAN Bridge.

PEAK-System support states that the Windows PCAN-Basic DLL may be redistributed
with an application provided that PEAK-System's rights and applicable terms are
retained. Use of the API is intended for original PEAK-System hardware.

- Product and downloads: https://www.peak-system.com/PCAN-Basic.239.0.html
- End-user license agreement: https://www.peak-system.com/quick/eula
- Redistribution guidance: https://forum.peak-system.com/viewtopic.php?t=3077

The included binary is the same version distributed by the upstream
AgIsoVirtualTerminal and AOG-TaskController repositories at the time this
release was prepared:

- https://github.com/Open-Agriculture/AgIsoVirtualTerminal
- https://github.com/AgOpenGPS-Official/AOG-TaskController

PEAK, PCAN, and PCAN-Basic are trademarks or product names of PEAK-System
Technik GmbH. AOG CAN Bridge is not affiliated with or endorsed by PEAK-System.

## InnoMaker USB2CAN Windows SDK (`InnoMakerUsb2CanLib.dll`)

The Windows installer ships `InnoMakerUsb2CanLib.dll`, the x64 Release build of
the InnoMaker USB2CAN C++ SDK from
https://github.com/INNO-MAKER/usb2can (folder `For Windows/C++（Visual Studio）/Lib/ReleaseX64`,
commit `99d6bc8a5f7258fda245648a88de8f541024bcf7`). It is downloaded at build time and
verified by SHA-256; it is not stored in this repository. All rights remain with
INNO-MAKER. This binary is not covered by the MIT License of AOG CAN Bridge.

The INNO-MAKER repository does not state a license. The byte-identical file is
also redistributed by Open-Agriculture as
`hardware_integration/lib/Windows/InnoMakerUsb2CanLib64.dll` in
https://github.com/Open-Agriculture/AgIsoStack-plus-plus. Confirm the terms with
INNO-MAKER before commercial redistribution.

The SDK is built on libusb (https://libusb.info), licensed under the GNU Lesser
General Public License v2.1. libusb source code: https://github.com/libusb/libusb

`InnoMakerNativeBridge.dll` is original code of this project (MIT).

## Microsoft Visual C++ 2015-2022 Redistributable (x64)

When InnoMaker support is selected, the installer runs Microsoft's
`vc_redist.x64.exe` (downloaded from https://aka.ms/vs/17/release/vc_redist.x64.exe
at build time, Microsoft signature verified). It is distributed under the
Microsoft Software License Terms for Visual Studio redistributable code.

## .NET 8 runtime

The broker is published self-contained and includes the Microsoft .NET 8 and
Windows Desktop runtimes (MIT License, https://github.com/dotnet/runtime and
https://github.com/dotnet/winforms).
