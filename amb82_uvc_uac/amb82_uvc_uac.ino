/*
 * Realtek AMB82-MINI - 單線複合 USB 視訊攝影機 ＋ 麥克風 (UVC 1.1 + UAC 1.0)
 *
 * 功能特色：
 * 1. 透過右側單一條 Micro USB 2 (OTG) 線，同時讓電腦辨識為：
 *    - USB 視訊攝影機（UVC 1.1 Bulk MJPEG，640x480 @ 15fps，EP1 IN 0x81）
 *    - USB 麥克風（UAC 1.0 ISOC PCM，16 kHz / 16-bit / Mono，EP3 IN 0x83）
 * 2. 免驅動程式，支援 macOS QuickTime / Photo Booth / Zoom / OBS、Windows 與 Linux
 * 3. 影像與音訊分走獨立硬體 TX FIFO（NPTX / PTX），互不搶佔
 * 4. 序列埠指令 (115200 baud)：[t] 切換 1 kHz 測試音 / 板載麥克風  [s] 狀態說明
 */

#include <Arduino.h>
#include "StreamIO.h"
#include "VideoStream.h"
#include "AudioStream.h"
#include "mmf2_module.h"
#include "usbd_uvc_uac.h"

#ifndef LED_B
#define LED_B 23
#endif
#ifndef LED_G
#define LED_G 24
#endif

// ================= 自訂 MMF2 PCM Sink 模組 =================
static void *uacSinkCreate(void *parent) {
    (void)parent;
    return (void *)1;
}
static void *uacSinkDestroy(void *p) {
    (void)p;
    return NULL;
}
static int uacSinkControl(void *p, int cmd, int arg) {
    (void)p; (void)cmd; (void)arg;
    return 0;
}
static int uacSinkHandle(void *p, void *input, void *output) {
    (void)p; (void)output;
    mm_queue_item_t *inItem = (mm_queue_item_t *)input;
    if (inItem && inItem->data_addr && inItem->size > 0) {
        usbd_uac_ring_write((const uint8_t *)inItem->data_addr, inItem->size);
    }
    return 0;
}

static mm_module_t g_uacSinkModule = {
    .create        = uacSinkCreate,
    .destroy       = uacSinkDestroy,
    .control       = uacSinkControl,
    .handle        = uacSinkHandle,
    .new_item      = NULL,
    .del_item      = NULL,
    .rsz_item      = NULL,
    .vrelease_item = NULL,
    .output_type   = MM_TYPE_NONE,
    .module_type   = MM_TYPE_ASINK,
    .name          = "UAC_PCM_SINK"
};

class UacPcmSink : public MMFModule {
public:
    bool begin() {
        _p_mmf_context = mm_module_open(&g_uacSinkModule);
        return (_p_mmf_context != NULL);
    }
};
// =========================================================

// 640x480 @ 15fps MJPEG（snapshot=1 允許 Camera.getImage 取得單張 JPEG）
VideoSetting configV(VIDEO_VGA, 15, VIDEO_JPEG, 1);
AudioSetting configA(48000, 1, USE_AUDIO_AMIC);
Audio audio;
UacPcmSink uacSink;
StreamIO audioStreamer(1, 1);

// 靜態 JPEG 緩衝區（64KB，避開 heap 碎片）
static uint8_t g_jpegBuf[65536];
static uint32_t g_imgAddr = 0;
static uint32_t g_imgLen = 0;

unsigned long lastFrameMs = 0;
unsigned long lastStatMs = 0;

uint8_t curAMicBoost = MIC_30DB;
uint8_t curAdcGain = 85;   // 0 ~ 100
uint8_t curMicMuted = 0;

const char *boostLabel(uint8_t b) {
    switch (b) {
        case MIC_0DB:  return "+0 dB";
        case MIC_20DB: return "+20 dB";
        case MIC_40DB: return "+40 dB";
        default:       return "+30 dB";
    }
}

void applyMicGain(uint8_t boost, uint8_t adcGain, uint8_t muted) {
    curAMicBoost = boost;
    curAdcGain = adcGain > 100 ? 100 : adcGain;
    curMicMuted = muted ? 1 : 0;
    audio.setAMicBoost(curAMicBoost);
    audio.setMicGain(curAdcGain);
    audio.muteMic(curMicMuted);
    Serial.print("[Gain] 類比增益=");
    Serial.print(boostLabel(curAMicBoost));
    Serial.print(" | 數位增益=");
    Serial.print(curAdcGain);
    Serial.print("% | 靜音=");
    Serial.println(curMicMuted ? "是" : "否");
}

// 將電腦端 UAC 音量滑桿 (0 ~ +40 dB, Q8) 映射至硬體類比增益 + 數位微調
void applyHostUacGain(uint8_t mute, int16_t volQ8) {
    int db = volQ8 / 256;
    if (db < 0) db = 0;
    if (db > 40) db = 40;

    uint8_t boost = MIC_0DB;
    uint8_t adc = 100;
    if (db <= 10) {
        boost = MIC_0DB;
        adc = (uint8_t)(40 + db * 6);        // 40% ~ 100%
    } else if (db <= 22) {
        boost = MIC_20DB;
        adc = (uint8_t)(52 + (db - 10) * 4); // 52% ~ 100%
    } else if (db <= 32) {
        boost = MIC_30DB;
        adc = (uint8_t)(50 + (db - 22) * 5); // 50% ~ 100%
    } else {
        boost = MIC_40DB;
        adc = (uint8_t)(60 + (db - 32) * 5); // 60% ~ 100%
    }
    Serial.print("[USB主機調整音量] ");
    Serial.print(db);
    Serial.println(" dB");
    applyMicGain(boost, adc, mute);
}

void printHelp() {
    Serial.println("=========================================");
    Serial.println("  AMB82-MINI 複合 USB 視訊＋麥克風");
    Serial.println("=========================================");
    Serial.println("  USB 裝置名稱 : AMB82-MINI Webcam & Mic");
    Serial.println("  影像 (UVC)   : 640x480 @ 15fps MJPEG (Bulk EP1)");
    Serial.println("  音訊 (UAC)   : 48kHz / 16-bit / Mono (ISOC EP3)");
    Serial.println("  增益控制     : 支援 macOS 系統輸入音量滑桿直接調整！");
    Serial.println("  序列埠指令   : [0/1/2/3] 類比增益 +0/+20/+30/+40 dB");
    Serial.println("                 [+ / -]   數位增益 ±10%  [m] 靜音");
    Serial.println("                 [t] 切換 1kHz 測試音      [s] 狀態");
    Serial.println("=========================================");
}

void setup() {
    Serial.begin(115200);
    delay(1500);

    pinMode(LED_B, OUTPUT);
    pinMode(LED_G, OUTPUT);
    digitalWrite(LED_B, LOW);
    digitalWrite(LED_G, LOW);

    Serial.println("[系統] 初始化攝影機 (640x480 MJPEG @ 15fps)...");
    configV.setJpegQuality(3); // 單張 JPEG 約 10~20 KB，確保在 64KB 內且 Full-Speed 流暢傳輸
    Camera.configVideoChannel(0, configV);
    Camera.videoInit();
    Camera.channelBegin(0);

    Serial.println("[系統] 初始化板載類比麥克風 (48kHz / 16-bit / Mono)...");
    audio.configAudio(configA);
    audio.setAMicBoost(curAMicBoost);
    audio.begin();
    audio.setMicGain(curAdcGain);

    if (!uacSink.begin()) {
        Serial.println("[錯誤] UAC PCM Sink 初始化失敗！");
        return;
    }

    audioStreamer.registerInput(audio);
    audioStreamer.registerOutput(uacSink);
    if (audioStreamer.begin() != 0) {
        Serial.println("[錯誤] Audio StreamIO 啟動失敗！");
        return;
    }

    Serial.println("[系統] 啟動複合 USB 裝置 (UVC 1.1 Bulk + UAC 1.0 ISOC)...");
    if (!usbd_uvc_uac_begin()) {
        Serial.println("[錯誤] usbd_uvc_uac_begin 失敗！");
        return;
    }

    digitalWrite(LED_B, HIGH);
    printHelp();
}

void loop() {
    uint8_t uvcOn = usbd_uvc_is_streaming();
    uint8_t uacOn = usbd_uac_is_streaming();
    digitalWrite(LED_G, (uvcOn || uacOn) ? HIGH : LOW);

    // 套用電腦端系統音量滑桿／靜音調整
    uint8_t hostMute = 0;
    int16_t hostVolQ8 = 0;
    if (usbd_uac_poll_gain_change(&hostMute, &hostVolQ8)) {
        applyHostUacGain(hostMute, hostVolQ8);
    }

    // 當電腦開啟攝影機且前一幀已傳送完畢，擷取下一張 JPEG 並送出
    unsigned long now = millis();
    if (uvcOn && !usbd_uvc_is_frame_busy() && (now - lastFrameMs >= 60)) {
        Camera.getImage(0, &g_imgAddr, &g_imgLen);
        if (g_imgAddr != 0 && g_imgLen > 4 && g_imgLen <= sizeof(g_jpegBuf)) {
            memcpy(g_jpegBuf, (const void *)g_imgAddr, g_imgLen);
            if (usbd_uvc_submit_frame(g_jpegBuf, g_imgLen)) {
                lastFrameMs = now;
            }
        }
    }

    if (now - lastStatMs >= 3000) {
        lastStatMs = now;
        uint8_t usbSt = 0;
        uint32_t vFrames = 0, vPkts = 0, aPkts = 0, aBytes = 0, aUnd = 0;
        usbd_uvc_uac_get_stats(&usbSt, &vFrames, &vPkts, &aPkts, &aBytes, &aUnd);
        Serial.print("[UVC+UAC] USB=");
        Serial.print(usbSt);
        Serial.print(" | 影像=");
        Serial.print(uvcOn ? "串流中" : "待機");
        Serial.print(" (幀=");
        Serial.print(vFrames);
        Serial.print(" 封包=");
        Serial.print(vPkts);
        Serial.print(" jpeg=");
        Serial.print(g_imgLen);
        Serial.print(" busy=");
        Serial.print(usbd_uvc_is_frame_busy());
        Serial.print(") | 音訊=");
        Serial.print(uacOn ? "錄音中" : "待機");
        Serial.print(" (封包=");
        Serial.print(aPkts);
        Serial.print(" 欠載=");
        Serial.print(aUnd);
        Serial.println(")");
    }

    if (Serial.available() > 0) {
        char cmd = Serial.read();
        if (cmd == 't' || cmd == 'T') {
            uint8_t nextTone = usbd_uac_get_test_tone() ? 0U : 1U;
            usbd_uac_set_test_tone(nextTone);
            Serial.print("[UAC] 已切換音源為：");
            Serial.println(nextTone ? "1 kHz 測試音" : "板載類比麥克風");
        } else if (cmd == '0') {
            applyMicGain(MIC_0DB, curAdcGain, curMicMuted);
        } else if (cmd == '1') {
            applyMicGain(MIC_20DB, curAdcGain, curMicMuted);
        } else if (cmd == '2') {
            applyMicGain(MIC_30DB, curAdcGain, curMicMuted);
        } else if (cmd == '3') {
            applyMicGain(MIC_40DB, curAdcGain, curMicMuted);
        } else if (cmd == '+' || cmd == '=') {
            applyMicGain(curAMicBoost, curAdcGain + 10 > 100 ? 100 : curAdcGain + 10, curMicMuted);
        } else if (cmd == '-' || cmd == '_') {
            applyMicGain(curAMicBoost, curAdcGain >= 10 ? curAdcGain - 10 : 0, curMicMuted);
        } else if (cmd == 'm' || cmd == 'M') {
            applyMicGain(curAMicBoost, curAdcGain, !curMicMuted);
        } else if (cmd == 's' || cmd == 'S') {
            printHelp();
        }
    }

    delay(2);
}
