#include "usbd_uvc_uac.h"
#include <string.h>
#include "usbd.h"

// ================= 複合裝置規格參數 =================
// 影像 (UVC 1.1 Bulk): 640x480 @ 15fps MJPEG -> EP1 IN (0x81)
// 音訊 (UAC 1.0 ISOC): 48kHz / 16-bit / Mono PCM -> EP3 IN (0x83)
#define COMP_VID               0x0BDAU  // Realtek
#define COMP_PID               0x8739U  // AMB82-MINI Composite Webcam & 48kHz Mic (Gain Control)

#define UVC_BULK_IN_EP         0x81U    // EP1 Bulk IN (NPTX FIFO)
#define UVC_FS_MPS             64U
#define UVC_HS_MPS             512U
#define UVC_PAYLOAD_MAX        62U      // 2-byte UVC header + 60-byte JPEG (<= 64B FS MPS，FIFO PIO 單封包直傳免 ZLP)
#define UVC_FRAME_W            640U
#define UVC_FRAME_H            480U
#define UVC_FRAME_INTERVAL     666666UL // 15 fps (100ns 單位: 10,000,000 / 15)
#define UVC_MAX_FRAME_SIZE     65536UL

#define UAC_SAMPLE_RATE        48000U
#define UAC_CHANNELS           1U
#define UAC_BYTES_PER_SAMPLE   2U
#define UAC_PACKET_BYTES       (UAC_SAMPLE_RATE / 1000U * UAC_CHANNELS * UAC_BYTES_PER_SAMPLE) // 96 bytes/ms
#define UAC_ISOC_IN_EP         0x83U    // EP3 ISOC IN (PTX FIFO)
#define UAC_ISOC_MPS           128U
#define UAC_RING_SIZE          16384U
#define UAC_RING_MASK          (UAC_RING_SIZE - 1U)

#define COMP_CFG_DESC_LEN      251U

// UAC Feature Unit (Entity 5): 0 dB ~ +40 dB (1/256 dB 單位)
#define UAC_FU_ID              0x05U
#define UAC_FU_MUTE_CONTROL    0x01U
#define UAC_FU_VOLUME_CONTROL  0x02U
#define UAC_VOL_MIN_Q8         ((int16_t)0x0000)  //   0 dB
#define UAC_VOL_MAX_Q8         ((int16_t)0x2800)  // +40 dB (40 * 256)
#define UAC_VOL_RES_Q8         ((int16_t)0x0100)  //   1 dB (256)
#define UAC_VOL_DEF_Q8         ((int16_t)0x1E00)  // +30 dB (30 * 256)

// UVC Class Requests
#define UVC_SET_CUR            0x01U
#define UVC_GET_CUR            0x81U
#define UVC_GET_MIN            0x82U
#define UVC_GET_MAX            0x83U
#define UVC_GET_RES            0x84U
#define UVC_GET_LEN            0x85U
#define UVC_GET_INFO           0x86U
#define UVC_GET_DEF            0x87U

#define UVC_VS_PROBE_CONTROL   0x01U
#define UVC_VS_COMMIT_CONTROL  0x02U
// ====================================================

static usb_dev_t *g_compDev = NULL;

// --- UAC 狀態 ---
static volatile uint32_t g_uacRingHead = 0;
static volatile uint32_t g_uacRingTail = 0;
static uint8_t g_uacRingBuf[UAC_RING_SIZE];
static volatile uint8_t g_uacStreaming = 0;
static volatile uint8_t g_uacTestTone = 0;
static volatile uint8_t g_uacMute = 0;
static volatile int16_t g_uacVolQ8 = UAC_VOL_DEF_Q8;
static volatile uint8_t g_uacGainDirty = 0;
static volatile uint32_t g_uacTxPackets = 0;
static volatile uint32_t g_uacUnderruns = 0;
static volatile uint32_t g_uacMicBytes = 0;
static volatile uint32_t g_uacSofMiss = 0;
static uint32_t g_uacTonePhase = 0;
static uint8_t g_uacTxBuf[128] __attribute__((aligned(32)));

// 48 kHz 取樣下的 1 kHz 測試正弦波（每週期 48 個樣本）
static const int16_t kSine1kHz[48] = {
    0, 2139, 4240, 6270, 8192, 9974, 11585, 12998,
    14189, 15137, 15826, 16244, 16384, 16244, 15826, 15137,
    14189, 12998, 11585, 9974, 8192, 6270, 4240, 2139,
    0, -2139, -4240, -6270, -8192, -9974, -11585, -12998,
    -14189, -15137, -15826, -16244, -16384, -16244, -15826, -15137,
    -14189, -12998, -11585, -9974, -8192, -6270, -4240, -2139
};

// --- UVC 狀態 ---
static volatile uint8_t g_uvcStreaming = 0;
static volatile uint8_t g_uvcFrameBusy = 0;
static volatile uint8_t g_ep0Pending = 0; // 1=UVC Probe, 2=UVC Commit, 3=UAC Mute, 4=UAC Volume
static volatile uint32_t g_uvcFramesSent = 0;
static volatile uint32_t g_uvcTxPackets = 0;
static uint8_t g_uvcFid = 0;

static const uint8_t *g_uvcFramePtr = NULL;
static uint32_t g_uvcFrameLen = 0;
static uint32_t g_uvcFrameOff = 0;
static uint8_t g_uvcTxBuf[512] __attribute__((aligned(32)));

// UVC 1.1 Probe/Commit 結構（26 bytes）
static uint8_t g_uvcProbeCommit[26] __attribute__((aligned(32))) = {
    0x01, 0x00,                                     // bmHint = dwFrameInterval
    0x01,                                           // bFormatIndex = 1 (MJPEG)
    0x01,                                           // bFrameIndex = 1 (640x480)
    (uint8_t)(UVC_FRAME_INTERVAL & 0xFF),
    (uint8_t)((UVC_FRAME_INTERVAL >> 8) & 0xFF),
    (uint8_t)((UVC_FRAME_INTERVAL >> 16) & 0xFF),
    (uint8_t)((UVC_FRAME_INTERVAL >> 24) & 0xFF),   // dwFrameInterval = 666666 (15fps)
    0x00, 0x00,                                     // wKeyFrameRate
    0x00, 0x00,                                     // wPFrameRate
    0x00, 0x00,                                     // wCompQuality
    0x00, 0x00,                                     // wCompWindowSize
    0x00, 0x00,                                     // wDelay
    (uint8_t)(UVC_MAX_FRAME_SIZE & 0xFF),
    (uint8_t)((UVC_MAX_FRAME_SIZE >> 8) & 0xFF),
    (uint8_t)((UVC_MAX_FRAME_SIZE >> 16) & 0xFF),
    (uint8_t)((UVC_MAX_FRAME_SIZE >> 24) & 0xFF),   // dwMaxVideoFrameSize = 65536
    (uint8_t)(UVC_PAYLOAD_MAX & 0xFF),
    (uint8_t)((UVC_PAYLOAD_MAX >> 8) & 0xFF),
    0x00, 0x00                                      // dwMaxPayloadTransferSize = 510
};

// ================= UAC Ring Buffer =================
static inline uint32_t uacRingAvailable(void) {
    return (g_uacRingHead - g_uacRingTail) & UAC_RING_MASK;
}

static inline void uacRingClear(void) {
    g_uacRingTail = g_uacRingHead;
}

void usbd_uac_ring_write(const uint8_t *data, uint32_t len) {
    g_uacMicBytes += len;
    if (!g_uacStreaming) return;

    uint32_t head = g_uacRingHead;
    uint32_t tail = g_uacRingTail;
    uint32_t used = (head - tail) & UAC_RING_MASK;
    uint32_t freeSpace = (UAC_RING_SIZE - 1U) - used;

    if (len > freeSpace) {
        g_uacRingTail = (tail + (len - freeSpace)) & UAC_RING_MASK;
    }

    for (uint32_t i = 0; i < len; i++) {
        g_uacRingBuf[head] = data[i];
        head = (head + 1U) & UAC_RING_MASK;
    }
    g_uacRingHead = head;
}

static void uacFillNextPacket(uint8_t *dst, uint32_t len) {
    if (g_uacTestTone) {
        int16_t *samples = (int16_t *)dst;
        uint32_t count = len / 2U;
        for (uint32_t i = 0; i < count; i++) {
            samples[i] = kSine1kHz[g_uacTonePhase];
            g_uacTonePhase = (g_uacTonePhase + 1U) % 48U;
        }
        return;
    }

    uint32_t avail = uacRingAvailable();
    if (avail >= len) {
        uint32_t tail = g_uacRingTail;
        for (uint32_t i = 0; i < len; i++) {
            dst[i] = g_uacRingBuf[tail];
            tail = (tail + 1U) & UAC_RING_MASK;
        }
        g_uacRingTail = tail;
    } else {
        memset(dst, 0, len);
        g_uacUnderruns++;
    }
}

// ================= UVC Bulk 封包發送 =================
static void uvcSendNextChunk(usb_dev_t *dev) {
    if (!g_uvcStreaming || !g_uvcFrameBusy || !g_uvcFramePtr || !dev) {
        g_uvcFrameBusy = 0;
        return;
    }

    uint32_t rem = g_uvcFrameLen - g_uvcFrameOff;
    if (rem == 0) {
        g_uvcFrameBusy = 0;
        g_uvcFramesSent++;
        return;
    }

    uint32_t maxData = UVC_PAYLOAD_MAX - 2U; // 60 bytes
    uint32_t chunk = (rem > maxData) ? maxData : rem;
    uint8_t isLast = (g_uvcFrameOff + chunk >= g_uvcFrameLen) ? 1U : 0U;

    // 2-byte UVC Payload Header: [bHeaderLength=2, bmHeaderInfo]
    // bit0 = FID, bit1 = EOF, bit7 = EOH (1)
    g_uvcTxBuf[0] = 0x02U;
    g_uvcTxBuf[1] = 0x80U | (g_uvcFid & 0x01U) | (isLast ? 0x02U : 0x00U);
    memcpy(g_uvcTxBuf + 2U, g_uvcFramePtr + g_uvcFrameOff, chunk);
    g_uvcFrameOff += chunk;

    uint16_t pktLen = (uint16_t)(chunk + 2U); // 最大 62 bytes (< 64B MPS，無需 ZLP)
    usbd_ep_transmit(dev, UVC_BULK_IN_EP, g_uvcTxBuf, pktLen);
}

bool usbd_uvc_submit_frame(const uint8_t *jpeg_data, uint32_t jpeg_len) {
    if (!g_uvcStreaming || g_uvcFrameBusy || !g_compDev || !jpeg_data || jpeg_len < 4U) {
        return false;
    }
    if (jpeg_len > UVC_MAX_FRAME_SIZE) {
        return false;
    }
    g_uvcFid ^= 1U;
    g_uvcFramePtr = jpeg_data;
    g_uvcFrameLen = jpeg_len;
    g_uvcFrameOff = 0;
    g_uvcFrameBusy = 1;
    uvcSendNextChunk(g_compDev);
    return true;
}

uint8_t usbd_uvc_is_streaming(void) { return g_uvcStreaming; }
uint8_t usbd_uvc_is_frame_busy(void) { return g_uvcFrameBusy; }
uint8_t usbd_uac_is_streaming(void) { return g_uacStreaming; }
void usbd_uac_set_test_tone(uint8_t enable) { g_uacTestTone = enable ? 1U : 0U; }
uint8_t usbd_uac_get_test_tone(void) { return g_uacTestTone; }

bool usbd_uac_poll_gain_change(uint8_t *out_mute, int16_t *out_vol_db_q8) {
    if (!g_uacGainDirty) return false;
    g_uacGainDirty = 0;
    if (out_mute)      *out_mute      = g_uacMute;
    if (out_vol_db_q8) *out_vol_db_q8 = g_uacVolQ8;
    return true;
}

void usbd_uvc_uac_get_stats(
    uint8_t *usb_status,
    uint32_t *uvc_frames,
    uint32_t *uvc_packets,
    uint32_t *uac_packets,
    uint32_t *uac_mic_bytes,
    uint32_t *uac_underruns
) {
    if (usb_status)    *usb_status    = usbd_get_status();
    if (uvc_frames)    *uvc_frames    = g_uvcFramesSent;
    if (uvc_packets)   *uvc_packets   = g_uvcTxPackets;
    if (uac_packets)   *uac_packets   = g_uacTxPackets;
    if (uac_mic_bytes) *uac_mic_bytes = g_uacMicBytes;
    if (uac_underruns) *uac_underruns = g_uacUnderruns;
}

// ================= USB 複合裝置描述符 (UVC 1.1 + UAC 1.0) =================

static u8 g_compDevDesc[USB_LEN_DEV_DESC] __attribute__((aligned(32))) = {
    USB_LEN_DEV_DESC,
    USB_DESC_TYPE_DEVICE,
    0x00, 0x02,                     // bcdUSB 2.00
    0xEF,                           // bDeviceClass = Miscellaneous (Composite IAD)
    0x02,                           // bDeviceSubClass = Common Class
    0x01,                           // bDeviceProtocol = Interface Association Descriptor
    USB_MAX_EP0_SIZE,
    USB_LOW_BYTE(COMP_VID),
    USB_HIGH_BYTE(COMP_VID),
    USB_LOW_BYTE(COMP_PID),
    USB_HIGH_BYTE(COMP_PID),
    0x00, 0x01,
    USBD_IDX_MFC_STR,
    USBD_IDX_PRODUCT_STR,
    USBD_IDX_SERIAL_STR,
    0x01
};

static u8 g_compDevQualifierDesc[USB_LEN_DEV_QUALIFIER_DESC] __attribute__((aligned(32))) = {
    USB_LEN_DEV_QUALIFIER_DESC,
    USB_DESC_TYPE_DEVICE_QUALIFIER,
    0x00, 0x02,
    0xEF, 0x02, 0x01,
    USB_MAX_EP0_SIZE,
    0x01,
    0x00
};

// Full-Speed Composite Configuration Descriptor (242 bytes)
static u8 g_compFsConfigDesc[COMP_CFG_DESC_LEN] __attribute__((aligned(32))) = {
    // 1. Configuration Descriptor (9)
    0x09, USB_DESC_TYPE_CONFIGURATION,
    USB_LOW_BYTE(COMP_CFG_DESC_LEN), USB_HIGH_BYTE(COMP_CFG_DESC_LEN),
    0x04,       // bNumInterfaces = 4 (IF0=VC, IF1=VS, IF2=AC, IF3=AS)
    0x01,       // bConfigurationValue
    0x00,       // iConfiguration
    0x80,       // bmAttributes (Bus powered)
    0xFA,       // bMaxPower (500 mA)

    // ==================== VIDEO (UVC 1.1 Bulk MJPEG) ====================
    // 2. Video Interface Association Descriptor (8)
    0x08, 0x0B, // bLength=8, bDescriptorType=INTERFACE_ASSOCIATION
    0x00,       // bFirstInterface = 0
    0x02,       // bInterfaceCount = 2 (IF0, IF1)
    0x0E,       // bFunctionClass = VIDEO
    0x03,       // bFunctionSubClass = VIDEO_INTERFACE_COLLECTION
    0x00,       // bFunctionProtocol
    0x00,       // iFunction

    // 3. Interface 0: Video Control (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x00, 0x00, 0x00, 0x0E, 0x01, 0x00, 0x00,

    // 4. CS-VC Interface Header (13) -> wTotalLength = 13 + 18 + 9 = 40 (0x28)
    0x0D, 0x24, 0x01,
    0x10, 0x01,             // bcdUVC = 1.10
    0x28, 0x00,             // wTotalLength = 40
    0xC0, 0xE1, 0xE4, 0x00, // dwClockFrequency = 15,000,000 Hz
    0x01,                   // bInCollection = 1
    0x01,                   // baInterfaceNr(1) = 1

    // 5. CS-VC Input Terminal: Camera (18)
    0x12, 0x24, 0x02,
    0x01,                   // bTerminalID = 1
    0x01, 0x02,             // wTerminalType = ITT_CAMERA (0x0201)
    0x00,                   // bAssocTerminal
    0x00,                   // iTerminal
    0x00, 0x00,             // wObjectiveFocalLengthMin
    0x00, 0x00,             // wObjectiveFocalLengthMax
    0x00, 0x00,             // wOcularFocalLength
    0x03,                   // bControlSize = 3
    0x00, 0x00, 0x00,       // bmControls = 0

    // 6. CS-VC Output Terminal: USB Streaming (9)
    0x09, 0x24, 0x03,
    0x02,                   // bTerminalID = 2
    0x01, 0x01,             // wTerminalType = TT_STREAMING (0x0101)
    0x00,                   // bAssocTerminal
    0x01,                   // bSourceID = 1
    0x00,                   // iTerminal

    // 7. Interface 1: Video Streaming Bulk (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x01, 0x00, 0x01, 0x0E, 0x02, 0x00, 0x00,

    // 8. CS-VS Input Header (14) -> wTotalLength = 14 + 11 + 30 + 6 = 61 (0x3D)
    0x0E, 0x24, 0x01,
    0x01,                   // bNumFormats = 1
    0x3D, 0x00,             // wTotalLength = 61
    UVC_BULK_IN_EP,         // bEndpointAddress = 0x81
    0x00,                   // bmInfo
    0x02,                   // bTerminalLink = 2 (Output Terminal)
    0x00,                   // bStillCaptureMethod
    0x00,                   // bTriggerSupport
    0x00,                   // bTriggerUsage
    0x01,                   // bControlSize = 1
    0x00,                   // bmaControls(1) = 0

    // 9. CS-VS Format MJPEG (11)
    0x0B, 0x24, 0x06,       // VS_FORMAT_MJPEG
    0x01,                   // bFormatIndex = 1
    0x01,                   // bNumFrameDescriptors = 1
    0x01,                   // bmFlags = FixedSizeSamples
    0x01,                   // bDefaultFrameIndex = 1
    0x00, 0x00, 0x00, 0x00, // bAspectRatioX/Y, bmInterlaceFlags, bCopyProtect

    // 10. CS-VS Frame MJPEG: 640x480 @ 15fps (30)
    0x1E, 0x24, 0x07,       // VS_FRAME_MJPEG
    0x01,                   // bFrameIndex = 1
    0x00,                   // bmCapabilities
    USB_LOW_BYTE(UVC_FRAME_W), USB_HIGH_BYTE(UVC_FRAME_W), // wWidth = 640
    USB_LOW_BYTE(UVC_FRAME_H), USB_HIGH_BYTE(UVC_FRAME_H), // wHeight = 480
    0x00, 0x00, 0x10, 0x00, // dwMinBitRate = 1 Mbps
    0x00, 0x00, 0x60, 0x00, // dwMaxBitRate = 6 Mbps
    (u8)(UVC_MAX_FRAME_SIZE & 0xFF),
    (u8)((UVC_MAX_FRAME_SIZE >> 8) & 0xFF),
    (u8)((UVC_MAX_FRAME_SIZE >> 16) & 0xFF),
    (u8)((UVC_MAX_FRAME_SIZE >> 24) & 0xFF), // dwMaxVideoFrameBufferSize = 65536
    (u8)(UVC_FRAME_INTERVAL & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 8) & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 16) & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 24) & 0xFF), // dwDefaultFrameInterval = 666666
    0x01,                   // bFrameIntervalType = 1 discrete
    (u8)(UVC_FRAME_INTERVAL & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 8) & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 16) & 0xFF),
    (u8)((UVC_FRAME_INTERVAL >> 24) & 0xFF), // dwFrameInterval(1) = 666666

    // 11. CS-VS Color Matching (6)
    0x06, 0x24, 0x0D, 0x01, 0x01, 0x04,

    // 12. Standard Bulk IN Endpoint for UVC (7) [offset 136]
    0x07, USB_DESC_TYPE_ENDPOINT,
    UVC_BULK_IN_EP,         // 0x81
    0x02,                   // Bulk
    USB_LOW_BYTE(UVC_FS_MPS), USB_HIGH_BYTE(UVC_FS_MPS), // 64 bytes (FS)
    0x00,

    // ==================== AUDIO (UAC 1.0 ISOC PCM) ====================
    // 13. Audio Interface Association Descriptor (8)
    0x08, 0x0B,
    0x02,       // bFirstInterface = 2
    0x02,       // bInterfaceCount = 2 (IF2, IF3)
    0x01,       // bFunctionClass = AUDIO
    0x00,       // bFunctionSubClass
    0x00,       // bFunctionProtocol
    0x00,       // iFunction

    // 14. Interface 2: Audio Control (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x02, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00,

    // 15. CS-AC Interface Header (9) -> wTotalLength = 9 + 12 + 9 + 9 = 39 (0x27)
    0x09, 0x24, 0x01,
    0x00, 0x01, // bcdADC = 1.00
    0x27, 0x00, // wTotalLength = 39
    0x01,       // bInCollection = 1
    0x03,       // baInterfaceNr(1) = 3 (Interface 3!)

    // 16. CS-AC Input Terminal: Microphone (12)
    0x0C, 0x24, 0x02,
    0x03,       // bTerminalID = 3
    0x01, 0x02, // Microphone (0x0201)
    0x00,
    UAC_CHANNELS,
    0x00, 0x00,
    0x00, 0x00,

    // 17. CS-AC Feature Unit: Mute + Volume Gain Control (9)
    0x09, 0x24, 0x06,
    UAC_FU_ID,  // bUnitID = 5
    0x03,       // bSourceID = 3 (from Input Terminal 3)
    0x01,       // bControlSize = 1 byte
    0x03,       // bmaControls(0) Master: bit0=Mute, bit1=Volume
    0x00,       // bmaControls(1) Ch1
    0x00,       // iFeature

    // 18. CS-AC Output Terminal: USB Streaming (9)
    0x09, 0x24, 0x03,
    0x04,       // bTerminalID = 4
    0x01, 0x01, // USB Streaming (0x0101)
    0x00,
    UAC_FU_ID,  // bSourceID = 5 (from Feature Unit 5)
    0x00,

    // 18. Interface 3, Alt 0: Audio Streaming Idle (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x03, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00,

    // 19. Interface 3, Alt 1: Audio Streaming Active (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x03, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00,

    // 20. CS-AS General (7)
    0x07, 0x24, 0x01,
    0x04,       // bTerminalLink = 4
    0x01,       // bDelay
    0x01, 0x00, // PCM

    // 21. CS-AS Format Type I (11)
    0x0B, 0x24, 0x02,
    0x01,
    UAC_CHANNELS,
    UAC_BYTES_PER_SAMPLE,
    16,
    0x01,
    (u8)(UAC_SAMPLE_RATE & 0xFFU),
    (u8)((UAC_SAMPLE_RATE >> 8) & 0xFFU),
    (u8)((UAC_SAMPLE_RATE >> 16) & 0xFFU),

    // 22. Standard Audio ISOC IN Endpoint (9) [offset 226]
    0x09, USB_DESC_TYPE_ENDPOINT,
    UAC_ISOC_IN_EP, // 0x83
    0x05,           // Isochronous, Asynchronous
    USB_LOW_BYTE(UAC_ISOC_MPS), USB_HIGH_BYTE(UAC_ISOC_MPS),
    0x01,           // bInterval = 1 (FS: 1 ms)
    0x00,
    0x00,

    // 23. CS-EP General (7)
    0x07, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00
};

static u8 g_compHsConfigDesc[COMP_CFG_DESC_LEN] __attribute__((aligned(32)));

static u8 g_compLangIdDesc[4] __attribute__((aligned(32))) = {
    0x04, USB_DESC_TYPE_STRING, 0x09, 0x04
};

static u8 g_compMfcStrDesc[16] __attribute__((aligned(32))) = {
    16, USB_DESC_TYPE_STRING,
    'R', 0, 'e', 0, 'a', 0, 'l', 0, 't', 0, 'e', 0, 'k', 0
};

static u8 g_compProdStrDesc[48] __attribute__((aligned(32))) = {
    48, USB_DESC_TYPE_STRING,
    'A', 0, 'M', 0, 'B', 0, '8', 0, '2', 0, '-', 0, 'M', 0, 'I', 0, 'N', 0, 'I', 0,
    ' ', 0, 'W', 0, 'e', 0, 'b', 0, 'c', 0, 'a', 0, 'm', 0, ' ', 0, '&', 0, ' ', 0,
    'M', 0, 'i', 0, 'c', 0
};

static u8 g_compSnStrDesc[20] __attribute__((aligned(32))) = {
    20, USB_DESC_TYPE_STRING,
    'E', 0, 'D', 0, 'G', 0, 'E', 0, 'B', 0, 'O', 0, 'T', 0, '0', 0, '2', 0
};

// ================= USBD Class Driver 回呼實作 =================

static u8 *compGetDescriptor(usb_setup_req_t *req, usb_speed_type_t speed, u16 *len) {
    u8 descType = (u8)((req->wValue >> 8) & 0xFFU);
    u8 descIdx  = (u8)(req->wValue & 0xFFU);

    switch (descType) {
        case USB_DESC_TYPE_DEVICE:
            *len = sizeof(g_compDevDesc);
            return g_compDevDesc;

        case USB_DESC_TYPE_CONFIGURATION:
            *len = COMP_CFG_DESC_LEN;
            if (speed == USB_SPEED_HIGH) {
                g_compHsConfigDesc[1] = USB_DESC_TYPE_CONFIGURATION;
                return g_compHsConfigDesc;
            }
            g_compFsConfigDesc[1] = USB_DESC_TYPE_CONFIGURATION;
            return g_compFsConfigDesc;

        case USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION:
            *len = COMP_CFG_DESC_LEN;
            if (speed == USB_SPEED_HIGH) {
                g_compFsConfigDesc[1] = USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION;
                return g_compFsConfigDesc;
            }
            g_compHsConfigDesc[1] = USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION;
            return g_compHsConfigDesc;

        case USB_DESC_TYPE_DEVICE_QUALIFIER:
            *len = sizeof(g_compDevQualifierDesc);
            return g_compDevQualifierDesc;

        case USB_DESC_TYPE_STRING:
            switch (descIdx) {
                case USBD_IDX_LANGID_STR:  *len = sizeof(g_compLangIdDesc); return g_compLangIdDesc;
                case USBD_IDX_MFC_STR:     *len = sizeof(g_compMfcStrDesc); return g_compMfcStrDesc;
                case USBD_IDX_PRODUCT_STR: *len = sizeof(g_compProdStrDesc); return g_compProdStrDesc;
                default:                   *len = sizeof(g_compSnStrDesc); return g_compSnStrDesc;
            }

        default:
            *len = 0;
            return NULL;
    }
}

static u8 compSetConfig(usb_dev_t *dev, u8 config) {
    (void)config;
    g_compDev = dev;
    g_uvcStreaming = 0;
    g_uvcFrameBusy = 0;
    g_uacStreaming = 0;
    uacRingClear();
    usbd_ep_init(dev, UVC_BULK_IN_EP, USB_CH_EP_TYPE_BULK,
                 (dev->dev_speed == USB_SPEED_HIGH) ? UVC_HS_MPS : UVC_FS_MPS);
    return 0;
}

static u8 compClearConfig(usb_dev_t *dev, u8 config) {
    (void)config;
    g_uvcStreaming = 0;
    g_uvcFrameBusy = 0;
    g_uacStreaming = 0;
    usbd_ep_deinit(dev, UVC_BULK_IN_EP);
    usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
    return 0;
}

static u8 compSetAlt(usb_dev_t *dev, u8 interface, u8 alt) {
    g_compDev = dev;
    // Interface 3 = UAC Audio Streaming
    if (interface == 3U) {
        if (alt == 1U) {
            uacRingClear();
            g_uacSofMiss = 0;
            g_uacStreaming = 1;
            usbd_ep_init(dev, UAC_ISOC_IN_EP, USB_CH_EP_TYPE_ISOC, UAC_ISOC_MPS);
            uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
            usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
        } else {
            g_uacStreaming = 0;
            usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
        }
    }
    return 0;
}

static u8 compClearFeature(usb_dev_t *dev, usb_setup_req_t *req) {
    (void)dev;
    // macOS UVCAssistant 在 VS_COMMIT_CONTROL 後會先送 CLEAR_FEATURE(ENDPOINT_HALT) 重置 DATA0，
    // 絕對不可在此關閉 g_uvcStreaming！僅重置目前幀狀態讓下一幀乾淨重送。
    if ((req->bmRequestType & USB_REQ_RECIPIENT_MASK) == USB_REQ_RECIPIENT_ENDPOINT &&
        (req->wIndex & 0xFFU) == UVC_BULK_IN_EP) {
        g_uvcFrameBusy = 0;
    }
    return 0;
}

static u8 compSetup(usb_dev_t *dev, usb_setup_req_t *req) {
    g_compDev = dev;
    u8 reqType = req->bmRequestType & USB_REQ_TYPE_MASK;
    u8 intf    = (u8)(req->wIndex & 0xFFU);
    u8 cs      = (u8)((req->wValue >> 8) & 0xFFU);

    if (reqType == USB_REQ_TYPE_STANDARD) {
        if (req->bRequest == USB_REQ_GET_INTERFACE) {
            dev->ctrl_buf[0] = (intf == 3U) ? g_uacStreaming : 0U;
            usbd_ep0_transmit(dev, dev->ctrl_buf, 1U);
            return 0;
        }
        if (req->bRequest == USB_REQ_SET_INTERFACE) {
            compSetAlt(dev, intf, (u8)(req->wValue & 0xFFU));
            return 0;
        }
        return 0;
    }

    if (reqType == USB_REQ_TYPE_CLASS) {
        u8 entityId = (u8)((req->wIndex >> 8) & 0xFFU);

        // UAC Audio Control (Interface 2, Feature Unit 5) Mute / Volume 控制
        if (intf == 2U && entityId == UAC_FU_ID) {
            if (cs == UAC_FU_MUTE_CONTROL) {
                if (req->bRequest == UVC_SET_CUR) {
                    g_ep0Pending = 3U;
                    usbd_ep0_receive(dev, dev->ctrl_buf, 1U);
                    return 0;
                }
                if (req->bRequest == UVC_GET_CUR) {
                    dev->ctrl_buf[0] = g_uacMute;
                    usbd_ep0_transmit(dev, dev->ctrl_buf, 1U);
                    return 0;
                }
            } else if (cs == UAC_FU_VOLUME_CONTROL) {
                if (req->bRequest == UVC_SET_CUR) {
                    g_ep0Pending = 4U;
                    usbd_ep0_receive(dev, dev->ctrl_buf, 2U);
                    return 0;
                }
                int16_t val = g_uacVolQ8;
                if (req->bRequest == UVC_GET_MIN)      val = UAC_VOL_MIN_Q8;
                else if (req->bRequest == UVC_GET_MAX) val = UAC_VOL_MAX_Q8;
                else if (req->bRequest == UVC_GET_RES) val = UAC_VOL_RES_Q8;
                dev->ctrl_buf[0] = (u8)(val & 0xFF);
                dev->ctrl_buf[1] = (u8)((val >> 8) & 0xFF);
                usbd_ep0_transmit(dev, dev->ctrl_buf, 2U);
                return 0;
            }
        }

        // UVC Video Streaming (Interface 1) Probe / Commit 控制
        if (intf == 1U && (cs == UVC_VS_PROBE_CONTROL || cs == UVC_VS_COMMIT_CONTROL)) {
            if (req->bRequest == UVC_SET_CUR) {
                g_ep0Pending = cs;
                u16 len = req->wLength > 64U ? 64U : req->wLength;
                usbd_ep0_receive(dev, dev->ctrl_buf, len);
                return 0;
            }
            if (req->bRequest == UVC_GET_CUR || req->bRequest == UVC_GET_MIN ||
                req->bRequest == UVC_GET_MAX || req->bRequest == UVC_GET_DEF) {
                u16 len = req->wLength > sizeof(g_uvcProbeCommit) ? sizeof(g_uvcProbeCommit) : req->wLength;
                memcpy(dev->ctrl_buf, g_uvcProbeCommit, len);
                usbd_ep0_transmit(dev, dev->ctrl_buf, len);
                return 0;
            }
            if (req->bRequest == UVC_GET_LEN) {
                dev->ctrl_buf[0] = sizeof(g_uvcProbeCommit);
                dev->ctrl_buf[1] = 0x00U;
                usbd_ep0_transmit(dev, dev->ctrl_buf, 2U);
                return 0;
            }
            if (req->bRequest == UVC_GET_INFO) {
                dev->ctrl_buf[0] = 0x03U; // 支援 GET 與 SET
                usbd_ep0_transmit(dev, dev->ctrl_buf, 1U);
                return 0;
            }
        }

        // 其他 UVC/UAC Class 控制請求安全回應 0
        if (req->bmRequestType & USB_D2H) {
            u16 len = req->wLength > 64U ? 64U : req->wLength;
            memset(dev->ctrl_buf, 0, len);
            usbd_ep0_transmit(dev, dev->ctrl_buf, len);
        } else if (req->wLength > 0U) {
            u16 len = req->wLength > 64U ? 64U : req->wLength;
            usbd_ep0_receive(dev, dev->ctrl_buf, len);
        }
        return 0;
    }

    return 0;
}

static u8 compEp0DataOut(usb_dev_t *dev) {
    if (g_ep0Pending == UVC_VS_COMMIT_CONTROL) {
        // 主機完成 VS_COMMIT_CONTROL -> 啟動 Bulk UVC 影像串流！
        g_uvcFrameBusy = 0;
        g_uvcStreaming = 1;
    } else if (g_ep0Pending == 3U && dev) {
        // 主機設定 UAC Mute
        g_uacMute = dev->ctrl_buf[0] ? 1U : 0U;
        g_uacGainDirty = 1;
    } else if (g_ep0Pending == 4U && dev) {
        // 主機設定 UAC Volume (1/256 dB, 0 ~ +40 dB)
        int16_t v = (int16_t)((uint16_t)dev->ctrl_buf[0] | ((uint16_t)dev->ctrl_buf[1] << 8));
        if (v < UAC_VOL_MIN_Q8) v = UAC_VOL_MIN_Q8;
        if (v > UAC_VOL_MAX_Q8) v = UAC_VOL_MAX_Q8;
        g_uacVolQ8 = v;
        g_uacGainDirty = 1;
    }
    g_ep0Pending = 0;
    return 0;
}

static u8 compEpDataIn(usb_dev_t *dev, u8 ep_num) {
    u8 ep = ep_num & 0x7FU;
    if (ep == (UVC_BULK_IN_EP & 0x7FU)) {
        g_uvcTxPackets++;
        if (g_uvcStreaming && g_uvcFrameBusy) {
            uvcSendNextChunk(dev);
        }
    } else if (ep == (UAC_ISOC_IN_EP & 0x7FU)) {
        if (g_uacStreaming) {
            g_uacSofMiss = 0;
            g_uacTxPackets++;
            uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
            usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
        }
    }
    return 0;
}

static u8 compSof(usb_dev_t *dev) {
    if (g_uacStreaming) {
        g_uacSofMiss++;
        if (g_uacSofMiss >= 3U) {
            g_uacSofMiss = 0;
            uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
            usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
        }
    }
    return 0;
}

static u8 compSuspend(usb_dev_t *dev) {
    (void)dev;
    g_uvcStreaming = 0;
    g_uvcFrameBusy = 0;
    g_uacStreaming = 0;
    return 0;
}

static usbd_class_driver_t g_compDriver = {
    .get_descriptor       = compGetDescriptor,
    .set_config           = compSetConfig,
    .clear_config         = compClearConfig,
    .setup                = compSetup,
    .get_class_descriptor = NULL,
    .clear_feature        = compClearFeature,
    .sof                  = compSof,
    .suspend              = compSuspend,
    .resume               = NULL,
    .set_alt              = compSetAlt,
    .ep0_data_in          = NULL,
    .ep0_data_out         = compEp0DataOut,
    .ep_data_in           = compEpDataIn,
    .ep_data_out          = NULL
};

bool usbd_uvc_uac_begin(void) {
    // 製作 HS Config Descriptor（UVC Bulk MPS=512、UAC ISOC bInterval=4）
    memcpy(g_compHsConfigDesc, g_compFsConfigDesc, COMP_CFG_DESC_LEN);
    // UVC Bulk Endpoint 位於 offset 136，wMaxPacketSize 在 offset 140..141
    g_compHsConfigDesc[140] = USB_LOW_BYTE(UVC_HS_MPS);
    g_compHsConfigDesc[141] = USB_HIGH_BYTE(UVC_HS_MPS);
    // UAC ISOC Endpoint 位於 offset 235，bInterval 在 offset 241
    g_compHsConfigDesc[241] = 0x04U;

    usbd_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.max_ep_num     = 4U;
    cfg.rx_fifo_size   = 512U;
    cfg.nptx_fifo_size = 256U;
    cfg.ptx_fifo_size  = 256U;
    // Full-Speed 12 Mbps：UAC ISOC 每幀 1 ms 絕對穩定，同時可跑 640x480@15fps MJPEG Bulk 影像
    cfg.speed          = USB_SPEED_HIGH_IN_FULL;
    cfg.dma_enable     = 0U;
    cfg.self_powered   = 0U;
    cfg.isr_priority   = 4U;

    if (usbd_init(&cfg) != 0) {
        return false;
    }
    if (usbd_register_class(&g_compDriver) != 0) {
        usbd_deinit();
        return false;
    }
    return true;
}
