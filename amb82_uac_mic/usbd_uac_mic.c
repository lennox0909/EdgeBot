#include "usbd_uac_mic.h"
#include <string.h>
#include "usbd.h"

// ================= UAC 1.0 規格參數 =================
// 48 kHz / 16-bit / Mono PCM -> 每 1 ms 傳送 48 samples * 2 bytes = 96 bytes
#define UAC_SAMPLE_RATE        48000U
#define UAC_CHANNELS           1U
#define UAC_BYTES_PER_SAMPLE   2U
#define UAC_PACKET_BYTES       (UAC_SAMPLE_RATE / 1000U * UAC_CHANNELS * UAC_BYTES_PER_SAMPLE)  // 96 bytes
#define UAC_ISOC_IN_EP         0x83U   // Realtek AmebaPro2 Periodical TX (ISOC IN) = EP3
#define UAC_ISOC_MPS           128U

#define UAC_VID                0x0BDAU // Realtek
#define UAC_PID                0x873AU // AMB82-MINI 48kHz UAC Microphone (Gain Control)

#define UAC_CFG_DESC_LEN       109U
#define UAC_RING_SIZE          16384U  // 2 的次方，約 170 ms 緩衝（48kHz 16-bit Mono）
#define UAC_RING_MASK          (UAC_RING_SIZE - 1U)

// UAC Feature Unit (Entity 5): 0 dB ~ +40 dB (1/256 dB 單位)
#define UAC_FU_ID              0x05U
#define UAC_FU_MUTE_CONTROL    0x01U
#define UAC_FU_VOLUME_CONTROL  0x02U
#define UAC_SET_CUR            0x01U
#define UAC_GET_CUR            0x81U
#define UAC_GET_MIN            0x82U
#define UAC_GET_MAX            0x83U
#define UAC_GET_RES            0x84U
#define UAC_VOL_MIN_Q8         ((int16_t)0x0000)  //   0 dB
#define UAC_VOL_MAX_Q8         ((int16_t)0x2800)  // +40 dB (40 * 256)
#define UAC_VOL_RES_Q8         ((int16_t)0x0100)  //   1 dB (256)
#define UAC_VOL_DEF_Q8         ((int16_t)0x1E00)  // +30 dB (30 * 256)
// ====================================================

static volatile uint32_t g_uacRingHead = 0;
static volatile uint32_t g_uacRingTail = 0;
static uint8_t g_uacRingBuf[UAC_RING_SIZE];

static volatile uint8_t g_uacStreaming = 0;
static volatile uint8_t g_uacTestTone = 0;
static volatile uint8_t g_uacMute = 0;
static volatile int16_t g_uacVolQ8 = UAC_VOL_DEF_Q8;
static volatile uint8_t g_uacGainDirty = 0;
static volatile uint8_t g_uacEp0Pending = 0; // 3 = Mute, 4 = Volume
static volatile uint32_t g_uacTxPackets = 0;
static volatile uint32_t g_uacUnderruns = 0;
static volatile uint32_t g_uacMicBytes = 0;
static volatile uint32_t g_uacDescCalls = 0;
static volatile uint32_t g_uacSetupCalls = 0;
static volatile uint32_t g_uacSetCfgCalls = 0;
static volatile uint32_t g_uacSetAltCalls = 0;
static volatile uint32_t g_uacSofMiss = 0;
static uint32_t g_uacTonePhase = 0;
static usb_dev_t *g_uacDev = NULL;

// 32-byte DMA cacheline 對齊之傳送緩衝區
static uint8_t g_uacTxBuf[128] __attribute__((aligned(32)));

// 48 kHz 取樣下的 1 kHz 測試正弦波查表（每週期 48 個樣本）
static const int16_t kSine1kHz[48] = {
    0, 2139, 4240, 6270, 8192, 9974, 11585, 12998,
    14189, 15137, 15826, 16244, 16384, 16244, 15826, 15137,
    14189, 12998, 11585, 9974, 8192, 6270, 4240, 2139,
    0, -2139, -4240, -6270, -8192, -9974, -11585, -12998,
    -14189, -15137, -15826, -16244, -16384, -16244, -15826, -15137,
    -14189, -12998, -11585, -9974, -8192, -6270, -4240, -2139
};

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
        // 單生產者不可修改 tail（由 USB ISR 擁有），緩衝滿時僅寫入剩餘空間避免競爭
        len = freeSpace;
    }

    for (uint32_t i = 0; i < len; i++) {
        g_uacRingBuf[head] = data[i];
        head = (head + 1U) & UAC_RING_MASK;
    }
    g_uacRingHead = head;
}

uint8_t usbd_uac_is_streaming(void) {
    return g_uacStreaming;
}

void usbd_uac_set_test_tone(uint8_t enable) {
    g_uacTestTone = enable ? 1U : 0U;
}

uint8_t usbd_uac_get_test_tone(void) {
    return g_uacTestTone;
}

bool usbd_uac_poll_gain_change(uint8_t *out_mute, int16_t *out_vol_db_q8) {
    if (!g_uacGainDirty) return false;
    g_uacGainDirty = 0;
    if (out_mute)      *out_mute      = g_uacMute;
    if (out_vol_db_q8) *out_vol_db_q8 = g_uacVolQ8;
    return true;
}

void usbd_uac_get_stats(uint32_t *tx_packets, uint32_t *mic_bytes, uint32_t *underruns) {
    if (tx_packets) *tx_packets = g_uacTxPackets;
    if (mic_bytes)  *mic_bytes  = g_uacMicBytes;
    if (underruns)  *underruns  = g_uacUnderruns;
}

void usbd_uac_get_debug(uint8_t *usb_status, uint32_t *desc_calls, uint32_t *setup_calls, uint32_t *set_cfg_calls, uint32_t *set_alt_calls) {
    if (usb_status)    *usb_status    = usbd_get_status();
    if (desc_calls)    *desc_calls    = g_uacDescCalls;
    if (setup_calls)   *setup_calls   = g_uacSetupCalls;
    if (set_cfg_calls) *set_cfg_calls = g_uacSetCfgCalls;
    if (set_alt_calls) *set_alt_calls = g_uacSetAltCalls;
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

// ================= USB 描述符（UAC 1.0 標準） =================

static u8 g_uacDevDesc[USB_LEN_DEV_DESC] __attribute__((aligned(32))) = {
    USB_LEN_DEV_DESC,
    USB_DESC_TYPE_DEVICE,
    0x00, 0x02,
    0x00,
    0x00,
    0x00,
    USB_MAX_EP0_SIZE,
    USB_LOW_BYTE(UAC_VID),
    USB_HIGH_BYTE(UAC_VID),
    USB_LOW_BYTE(UAC_PID),
    USB_HIGH_BYTE(UAC_PID),
    0x00, 0x01,
    USBD_IDX_MFC_STR,
    USBD_IDX_PRODUCT_STR,
    USBD_IDX_SERIAL_STR,
    0x01
};

static u8 g_uacDevQualifierDesc[USB_LEN_DEV_QUALIFIER_DESC] __attribute__((aligned(32))) = {
    USB_LEN_DEV_QUALIFIER_DESC,
    USB_DESC_TYPE_DEVICE_QUALIFIER,
    0x00, 0x02,
    0x00,
    0x00,
    0x00,
    USB_MAX_EP0_SIZE,
    0x01,
    0x00
};

static u8 g_uacHsConfigDesc[UAC_CFG_DESC_LEN] __attribute__((aligned(32))) = {
    // Configuration Descriptor (9)
    0x09, USB_DESC_TYPE_CONFIGURATION,
    USB_LOW_BYTE(UAC_CFG_DESC_LEN), USB_HIGH_BYTE(UAC_CFG_DESC_LEN),
    0x02, 0x01, 0x00, 0x80, 0xFA,

    // Interface 0: Standard Audio Control Interface (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00,

    // Class-Specific AC Interface Header Descriptor (9) -> wTotalLength = 39 (0x27)
    0x09, 0x24, 0x01,
    0x00, 0x01,
    0x27, 0x00,
    0x01, 0x01,

    // Input Terminal Descriptor: Microphone (12)
    0x0C, 0x24, 0x02,
    0x01,
    0x01, 0x02,
    0x00,
    UAC_CHANNELS,
    0x00, 0x00,
    0x00, 0x00,

    // Feature Unit Descriptor: Mute + Volume Gain Control (9)
    0x09, 0x24, 0x06,
    UAC_FU_ID,  // bUnitID = 5
    0x01,       // bSourceID = 1 (from Input Terminal 1)
    0x01,       // bControlSize = 1 byte
    0x03,       // bmaControls(0) Master: bit0=Mute, bit1=Volume
    0x00,       // bmaControls(1) Ch1
    0x00,       // iFeature

    // Output Terminal Descriptor: USB Streaming (9)
    0x09, 0x24, 0x03,
    0x02,
    0x01, 0x01,
    0x00,
    UAC_FU_ID,  // bSourceID = 5 (from Feature Unit 5)
    0x00,

    // Interface 1, Alt 0: Audio Streaming Idle (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x01, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00,

    // Interface 1, Alt 1: Audio Streaming Active (9)
    0x09, USB_DESC_TYPE_INTERFACE,
    0x01, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00,

    // Class-Specific AS General Descriptor (7)
    0x07, 0x24, 0x01,
    0x02,
    0x01,
    0x01, 0x00,

    // Class-Specific AS Format Type I Descriptor (11)
    0x0B, 0x24, 0x02,
    0x01,
    UAC_CHANNELS,
    UAC_BYTES_PER_SAMPLE,
    16,
    0x01,
    (u8)(UAC_SAMPLE_RATE & 0xFFU),
    (u8)((UAC_SAMPLE_RATE >> 8) & 0xFFU),
    (u8)((UAC_SAMPLE_RATE >> 16) & 0xFFU),

    // Standard Audio Endpoint Descriptor (9)
    0x09, USB_DESC_TYPE_ENDPOINT,
    UAC_ISOC_IN_EP,
    0x05,
    USB_LOW_BYTE(UAC_ISOC_MPS), USB_HIGH_BYTE(UAC_ISOC_MPS),
    0x04,
    0x00,
    0x00,

    // Class-Specific Audio Endpoint Descriptor (7)
    0x07, 0x25, 0x01,
    0x00,
    0x00,
    0x00, 0x00
};

static u8 g_uacFsConfigDesc[UAC_CFG_DESC_LEN] __attribute__((aligned(32)));

static u8 g_uacLangIdDesc[4] __attribute__((aligned(32))) = {
    0x04, USB_DESC_TYPE_STRING, 0x09, 0x04
};

static u8 g_uacMfcStrDesc[16] __attribute__((aligned(32))) = {
    16, USB_DESC_TYPE_STRING,
    'R', 0, 'e', 0, 'a', 0, 'l', 0, 't', 0, 'e', 0, 'k', 0
};

static u8 g_uacProdStrDesc[38] __attribute__((aligned(32))) = {
    38, USB_DESC_TYPE_STRING,
    'A', 0, 'M', 0, 'B', 0, '8', 0, '2', 0, '-', 0, 'M', 0, 'I', 0, 'N', 0, 'I', 0,
    ' ', 0, 'U', 0, 'A', 0, 'C', 0, ' ', 0, 'M', 0, 'i', 0, 'c', 0
};

static u8 g_uacSnStrDesc[20] __attribute__((aligned(32))) = {
    20, USB_DESC_TYPE_STRING,
    'E', 0, 'D', 0, 'G', 0, 'E', 0, 'B', 0, 'O', 0, 'T', 0, '0', 0, '1', 0
};

// ================= USBD Class Driver 回呼實作 =================

static u8 *uacGetDescriptor(usb_setup_req_t *req, usb_speed_type_t speed, u16 *len) {
    g_uacDescCalls++;
    u8 descType = (u8)((req->wValue >> 8) & 0xFFU);
    u8 descIdx  = (u8)(req->wValue & 0xFFU);

    switch (descType) {
        case USB_DESC_TYPE_DEVICE:
            *len = sizeof(g_uacDevDesc);
            return g_uacDevDesc;

        case USB_DESC_TYPE_CONFIGURATION:
            *len = UAC_CFG_DESC_LEN;
            if (speed == USB_SPEED_HIGH) {
                g_uacHsConfigDesc[1] = USB_DESC_TYPE_CONFIGURATION;
                return g_uacHsConfigDesc;
            }
            g_uacFsConfigDesc[1] = USB_DESC_TYPE_CONFIGURATION;
            return g_uacFsConfigDesc;

        case USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION:
            *len = UAC_CFG_DESC_LEN;
            if (speed == USB_SPEED_HIGH) {
                g_uacFsConfigDesc[1] = USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION;
                return g_uacFsConfigDesc;
            }
            g_uacHsConfigDesc[1] = USB_DESC_TYPE_OTHER_SPEED_CONFIGURATION;
            return g_uacHsConfigDesc;

        case USB_DESC_TYPE_DEVICE_QUALIFIER:
            *len = sizeof(g_uacDevQualifierDesc);
            return g_uacDevQualifierDesc;

        case USB_DESC_TYPE_STRING:
            switch (descIdx) {
                case USBD_IDX_LANGID_STR:
                    *len = sizeof(g_uacLangIdDesc);
                    return g_uacLangIdDesc;
                case USBD_IDX_MFC_STR:
                    *len = sizeof(g_uacMfcStrDesc);
                    return g_uacMfcStrDesc;
                case USBD_IDX_PRODUCT_STR:
                    *len = sizeof(g_uacProdStrDesc);
                    return g_uacProdStrDesc;
                case USBD_IDX_SERIAL_STR:
                default:
                    *len = sizeof(g_uacSnStrDesc);
                    return g_uacSnStrDesc;
            }

        default:
            *len = 0;
            return NULL;
    }
}

static u8 uacSetConfig(usb_dev_t *dev, u8 config) {
    (void)config;
    g_uacSetCfgCalls++;
    g_uacDev = dev;
    g_uacStreaming = 0;
    uacRingClear();
    return 0;
}

static u8 uacClearConfig(usb_dev_t *dev, u8 config) {
    (void)config;
    g_uacStreaming = 0;
    usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
    return 0;
}

static u8 uacSetAlt(usb_dev_t *dev, u8 interface, u8 alt) {
    g_uacSetAltCalls++;
    g_uacDev = dev;
    if (interface == 1U) {
        if (alt == 1U) {
            g_uacStreaming = 0;
            usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
            uacRingClear();
            g_uacSofMiss = 0;
            usbd_ep_init(dev, UAC_ISOC_IN_EP, USB_CH_EP_TYPE_ISOC, UAC_ISOC_MPS);
            g_uacStreaming = 1;
            uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
            usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
        } else {
            g_uacStreaming = 0;
            g_uacSofMiss = 0;
            usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
        }
    }
    return 0;
}

static u8 uacSetup(usb_dev_t *dev, usb_setup_req_t *req) {
    g_uacSetupCalls++;
    if ((req->bmRequestType & USB_REQ_TYPE_MASK) == USB_REQ_TYPE_STANDARD) {
        if (req->bRequest == USB_REQ_GET_INTERFACE) {
            dev->ctrl_buf[0] = (req->wIndex == 1U) ? g_uacStreaming : 0U;
            usbd_ep0_transmit(dev, dev->ctrl_buf, 1U);
            return 0;
        }
        if (req->bRequest == USB_REQ_SET_INTERFACE) {
            uacSetAlt(dev, (u8)(req->wIndex & 0xFFU), (u8)(req->wValue & 0xFFU));
            return 0;
        }
    }

    if ((req->bmRequestType & USB_REQ_TYPE_MASK) == USB_REQ_TYPE_CLASS) {
        u8 intf     = (u8)(req->wIndex & 0xFFU);
        u8 entityId = (u8)((req->wIndex >> 8) & 0xFFU);
        u8 cs       = (u8)((req->wValue >> 8) & 0xFFU);

        // UAC Audio Control (Interface 0, Feature Unit 5) Mute / Volume 控制
        if (intf == 0U && entityId == UAC_FU_ID) {
            if (cs == UAC_FU_MUTE_CONTROL) {
                if (req->bRequest == UAC_SET_CUR) {
                    g_uacEp0Pending = 3U;
                    usbd_ep0_receive(dev, dev->ctrl_buf, 1U);
                    return 0;
                }
                if (req->bRequest == UAC_GET_CUR) {
                    dev->ctrl_buf[0] = g_uacMute;
                    usbd_ep0_transmit(dev, dev->ctrl_buf, 1U);
                    return 0;
                }
            } else if (cs == UAC_FU_VOLUME_CONTROL) {
                if (req->bRequest == UAC_SET_CUR) {
                    g_uacEp0Pending = 4U;
                    usbd_ep0_receive(dev, dev->ctrl_buf, 2U);
                    return 0;
                }
                int16_t val = g_uacVolQ8;
                if (req->bRequest == UAC_GET_MIN)      val = UAC_VOL_MIN_Q8;
                else if (req->bRequest == UAC_GET_MAX) val = UAC_VOL_MAX_Q8;
                else if (req->bRequest == UAC_GET_RES) val = UAC_VOL_RES_Q8;
                dev->ctrl_buf[0] = (u8)(val & 0xFF);
                dev->ctrl_buf[1] = (u8)((val >> 8) & 0xFF);
                usbd_ep0_transmit(dev, dev->ctrl_buf, 2U);
                return 0;
            }
        }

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

static u8 uacEp0DataOut(usb_dev_t *dev) {
    if (g_uacEp0Pending == 3U && dev) {
        g_uacMute = dev->ctrl_buf[0] ? 1U : 0U;
        g_uacGainDirty = 1;
    } else if (g_uacEp0Pending == 4U && dev) {
        int16_t v = (int16_t)((uint16_t)dev->ctrl_buf[0] | ((uint16_t)dev->ctrl_buf[1] << 8));
        if (v < UAC_VOL_MIN_Q8) v = UAC_VOL_MIN_Q8;
        if (v > UAC_VOL_MAX_Q8) v = UAC_VOL_MAX_Q8;
        g_uacVolQ8 = v;
        g_uacGainDirty = 1;
    }
    g_uacEp0Pending = 0;
    return 0;
}

static u8 uacEpDataIn(usb_dev_t *dev, u8 ep_num) {
    if ((ep_num & 0x7FU) == (UAC_ISOC_IN_EP & 0x7FU) && g_uacStreaming) {
        g_uacSofMiss = 0;
        g_uacTxPackets++;
        uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
        usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
    }
    return 0;
}

static u8 uacSof(usb_dev_t *dev) {
    if (g_uacStreaming) {
        g_uacSofMiss++;
        // 若超過 2 個 SOF 沒觸發 ep_data_in，先重置 EP3 清除卡住的 FIFO 再補發
        if (g_uacSofMiss >= 3U) {
            g_uacSofMiss = 0;
            usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
            usbd_ep_init(dev, UAC_ISOC_IN_EP, USB_CH_EP_TYPE_ISOC, UAC_ISOC_MPS);
            uacFillNextPacket(g_uacTxBuf, UAC_PACKET_BYTES);
            usbd_ep_transmit(dev, UAC_ISOC_IN_EP, g_uacTxBuf, UAC_PACKET_BYTES);
        }
    }
    return 0;
}

static u8 uacSuspend(usb_dev_t *dev) {
    g_uacStreaming = 0;
    g_uacSofMiss = 0;
    g_uacEp0Pending = 0;
    if (dev) {
        usbd_ep_deinit(dev, UAC_ISOC_IN_EP);
    }
    return 0;
}

static u8 uacResume(usb_dev_t *dev) {
    g_uacDev = dev;
    g_uacSofMiss = 0;
    g_uacEp0Pending = 0;
    return 0;
}

static usbd_class_driver_t g_uacDriver = {
    .get_descriptor       = uacGetDescriptor,
    .set_config           = uacSetConfig,
    .clear_config         = uacClearConfig,
    .setup                = uacSetup,
    .get_class_descriptor = NULL,
    .clear_feature        = NULL,
    .sof                  = uacSof,
    .suspend              = uacSuspend,
    .resume               = uacResume,
    .set_alt              = uacSetAlt,
    .ep0_data_in          = NULL,
    .ep0_data_out         = uacEp0DataOut,
    .ep_data_in           = uacEpDataIn,
    .ep_data_out          = NULL
};

bool usbd_uac_mic_begin(void) {
    memcpy(g_uacFsConfigDesc, g_uacHsConfigDesc, UAC_CFG_DESC_LEN);
    // Standard Audio Endpoint Descriptor 位於 offset 93，其 bInterval 在 offset 99
    g_uacFsConfigDesc[99] = 0x01U;

    usbd_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.max_ep_num     = 4U;
    cfg.rx_fifo_size   = 512U;
    cfg.nptx_fifo_size = 256U;
    cfg.ptx_fifo_size  = 256U;
    // UAC 1.0 使用 Full-Speed（每幀剛好 1 ms、bInterval=1），避免 High-Speed 125us 微幀 ISOC 漏發
    cfg.speed          = USB_SPEED_HIGH_IN_FULL;
    cfg.dma_enable     = 0U;   // RTL8735B USBD_DMA_ENABLE = 0U（FIFO PIO 模式）
    cfg.self_powered   = 0U;
    cfg.isr_priority   = 4U;

    if (usbd_init(&cfg) != 0) {
        return false;
    }
    if (usbd_register_class(&g_uacDriver) != 0) {
        usbd_deinit();
        return false;
    }
    return true;
}
