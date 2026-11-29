/*
 * ABI CONTRACT — layout is critical. The C# side uses
 * [StructLayout(LayoutKind.Sequential, Pack=1)] and Marshal.SizeOf == 14
 * for IM_CAN_FRAME, and [StructLayout(LayoutKind.Sequential)] with
 * Marshal.SizeOf == 40 for IM_STATS.
 */
#ifndef INNOMAKER_NATIVE_BRIDGE_H
#define INNOMAKER_NATIVE_BRIDGE_H

#include <stdint.h>

#ifdef _WIN32
#define IM_API __declspec(dllexport)
#else
#define IM_API
#endif

#pragma pack(push, 1)
typedef struct IM_CAN_FRAME
{
    uint32_t id;
    uint8_t dlc;
    uint8_t flags;
    uint8_t data[8];
} IM_CAN_FRAME;
#pragma pack(pop)

/* Diagnostic counters of the open adapter. All fields are 32-bit, no padding. */
typedef struct IM_STATS
{
    uint32_t rxFrames;      /* bus frames delivered to the broker              */
    uint32_t txSubmitted;   /* frames accepted by the USB OUT endpoint         */
    uint32_t txEchoed;      /* TX echoes returned by the adapter firmware      */
    uint32_t txFailed;      /* USB send failures and frames refused as busy    */
    uint32_t txReclaimed;   /* TX slots freed after the echo did not arrive    */
    uint32_t txInFlight;    /* TX slots currently waiting for their echo       */
    uint32_t errorFrames;   /* CAN error frames reported by the adapter        */
    uint32_t lastErrorId;   /* can_id of the last error frame (CAN_ERR_* bits) */
    uint32_t badEchoes;     /* echoes with an unknown echo_id                  */
    uint32_t usbRxFailures; /* consecutive immediate USB receive failures      */
} IM_STATS;

#if defined(__cplusplus)
static_assert(sizeof(IM_CAN_FRAME) == 14, "IM_CAN_FRAME ABI must be exactly 14 bytes");
static_assert(sizeof(IM_STATS) == 40, "IM_STATS ABI must be exactly 40 bytes");
#else
_Static_assert(sizeof(IM_CAN_FRAME) == 14, "IM_CAN_FRAME ABI must be exactly 14 bytes");
_Static_assert(sizeof(IM_STATS) == 40, "IM_STATS ABI must be exactly 40 bytes");
#endif

enum
{
    IM_FLAG_EXTENDED = 0x01,
    IM_FLAG_RTR = 0x02,
    IM_FLAG_TX_ECHO = 0x04 /* mock mode only; real TX echoes are consumed natively */
};

enum
{
    IM_OK = 0,
    IM_ERR_OPEN = -1,
    IM_ERR_PARAM = -2,
    IM_ERR_IO = -3,
    IM_ERR_TIMEOUT = -4,
    IM_ERR_BUSY = -5 /* all TX slots are waiting for their echo */
};

#ifdef __cplusplus
extern "C" {
#endif

/*
 * devicePath: "mock" selects the in-process mock used by the tests.
 * Any other value selects a physical adapter; the first decimal number in
 * the string is the zero-based device index ("0", "usb1", "" -> 0).
 */
IM_API int IM_Open(const char* devicePath, uint32_t baudrate);
IM_API int IM_Send(const IM_CAN_FRAME* frame);
/* Returns only frames received from the bus. TX echoes and error frames are
 * consumed internally (except in mock mode, where echoes carry IM_FLAG_TX_ECHO). */
IM_API int IM_Receive(IM_CAN_FRAME* frame, int timeoutMs);
IM_API void IM_Close(void);
IM_API const char* IM_LastError(void);
IM_API int IM_InjectRx(const IM_CAN_FRAME* frame);
IM_API int IM_GetStats(IM_STATS* stats);
/* 1 if the DLL was built against the InnoMaker SDK, 0 for a mock-only build. */
IM_API int IM_HasSdk(void);

#ifdef __cplusplus
}
#endif

#endif /* INNOMAKER_NATIVE_BRIDGE_H */
