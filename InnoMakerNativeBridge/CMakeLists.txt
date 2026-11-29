cmake_minimum_required(VERSION 3.20)
project(InnoMakerNativeBridge CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(INNOMAKER_SDK_ROOT "" CACHE PATH
    "Path to the InnoMaker USB2CAN C++ SDK (folder containing Lib/x64 and Lib/ReleaseX64)")

add_library(InnoMakerNativeBridge SHARED InnoMakerNativeBridge.cpp)

if(MSVC)
    # _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR: VS 2022 17.10+ std::mutex otherwise crashes
    # when an older MSVCP140.dll is loaded (e.g. an outdated system-wide VC++ runtime).
    target_compile_definitions(InnoMakerNativeBridge PRIVATE
        _CRT_SECURE_NO_WARNINGS NOMINMAX _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
endif()

if(INNOMAKER_SDK_ROOT STREQUAL "")
    message(WARNING "INNOMAKER_SDK_ROOT not set - building in mock-only mode (no real adapter support)")
else()
    # The vendor ships two x64 builds of the SDK:
    #   Lib/x64        - DEBUG build (MSVCP140D/ucrtbased, needs Visual Studio on the PC)
    #   Lib/ReleaseX64 - RELEASE build (MSVCP140/ucrtbase, VC++ redistributable)
    # The SDK header allocates its std::vector inline in OUR module, so the CRT/STL
    # configuration of this DLL must match the SDK build exactly.
    set(INNOMAKER_SDK_DEBUG_DIR "${INNOMAKER_SDK_ROOT}/Lib/x64")
    set(INNOMAKER_SDK_RELEASE_DIR "${INNOMAKER_SDK_ROOT}/Lib/ReleaseX64")

    if(NOT EXISTS "${INNOMAKER_SDK_RELEASE_DIR}/InnoMakerUsb2CanLib.lib")
        message(FATAL_ERROR
            "${INNOMAKER_SDK_RELEASE_DIR}/InnoMakerUsb2CanLib.lib not found. Copy the complete "
            "'For Windows/C++（Visual Studio）/Lib' folder of INNO-MAKER/usb2can into INNOMAKER_SDK_ROOT.")
    endif()
    if(NOT EXISTS "${INNOMAKER_SDK_DEBUG_DIR}/InnoMakerUsb2CanLib.lib")
        message(WARNING "${INNOMAKER_SDK_DEBUG_DIR} not found - Debug builds will not link.")
    endif()

    set(INNOMAKER_SDK_DIR
        "$<IF:$<CONFIG:Debug>,${INNOMAKER_SDK_DEBUG_DIR},${INNOMAKER_SDK_RELEASE_DIR}>")

    target_compile_definitions(InnoMakerNativeBridge PRIVATE IM_HAVE_SDK=1)
    # The headers in both folders are identical.
    target_include_directories(InnoMakerNativeBridge PRIVATE "${INNOMAKER_SDK_RELEASE_DIR}")
    target_link_libraries(InnoMakerNativeBridge PRIVATE
        "${INNOMAKER_SDK_DIR}/InnoMakerUsb2CanLib.lib")
    add_custom_command(TARGET InnoMakerNativeBridge POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${INNOMAKER_SDK_DIR}/InnoMakerUsb2CanLib.dll"
            "$<TARGET_FILE_DIR:InnoMakerNativeBridge>")
endif()

# Configure (Release is what goes to the tractor PC):
# cmake -S InnoMakerNativeBridge -B InnoMakerNativeBridge/build -G "Visual Studio 17 2022" -A x64 -DINNOMAKER_SDK_ROOT="C:/path/to/usb2can/For Windows/C++（Visual Studio）"
# cmake --build InnoMakerNativeBridge/build --config Release
# Runtime: copy InnoMakerNativeBridge.dll and InnoMakerUsb2CanLib.dll (Release) next to AogCanBridge.exe;
# the PC needs the Microsoft VC++ 2015-2022 x64 redistributable.
