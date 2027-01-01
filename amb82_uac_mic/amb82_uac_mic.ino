/*
 * Realtek AMB82-MINI - 自製 USB Audio Class 1.0 (UAC 1.0) USB 麥克風
 *
 * 功能特色：
 * 1. 直接透過 Realtek 底層 usbd_register_class() 實作標準 UAC 1.0 裝置（免驅動，支援 macOS / Windows / Linux）
 * 2. 音訊規格：48 kHz / 16-bit / 單聲道 PCM（ISOC IN EP 0x83，每 1 ms 傳送 96 bytes）
 * 3. 音源：AMB82-MINI 板載類比麥克風（USE_AUDIO_AMIC）透過自訂 MMF2 Sink 寫入 Ring Buffer
 * 4. 增益控制：支援 UAC Feature Unit（macOS / Windows 輸入音量滑桿）＋ 序列埠熱鍵 [0/1/2/3][+/-][m]
 * 5. 內建 1 kHz 測試音切換（序列埠按 [t]），方便驗證 USB 音訊通路
 *
 * 接線方式：
 * - Micro USB 1 (Log/Upload)：燒錄與序列埠監控（115200 baud）
 * - Micro USB 2 (USB OTG/Pwr)：接電腦，電腦會辨識為「AMB82-MINI UAC Mic」USB 麥克風
 */

#include <Arduino.h>
#include "StreamIO.h"
#include "AudioStream.h"
#include "mmf2_module.h"
#include "usbd_uac_mic.h"

#ifndef LED_B
#define LED_B 23
#endif
#ifndef LED_G
#define LED_G 24
#endif

// ================= 自訂 MMF2 PCM Sink 模組 =================
static void *uacSinkCreate(void *parent) {
    (void)parent;
    return (void *)1; // 非 NULL 代表建立成功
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

AudioSetting configA(48000, 1, USE_AUDIO_AMIC);
Audio audio;
UacPcmSink uacSink;
StreamIO audioStreamer(1, 1);

unsigned long lastStatMs = 0;

uint8_t curAMicBoost = MIC_30DB;
uint8_t curAdcGain = 85;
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

void applyHostUacGain(uint8_t mute, int16_t volQ8) {
    int db = volQ8 / 256;
    if (db < 0) db = 0;
    if (db > 40) db = 40;

    uint8_t boost = MIC_0DB;
    uint8_t adc = 100;
    if (db <= 10) {
        boost = MIC_0DB;
        adc = (uint8_t)(40 + db * 6);
    } else if (db <= 22) {
        boost = MIC_20DB;
        adc = (uint8_t)(52 + (db - 10) * 4);
    } else if (db <= 32) {
        boost = MIC_30DB;
        adc = (uint8_t)(50 + (db - 22) * 5);
    } else {
        boost = MIC_40DB;
        adc = (uint8_t)(60 + (db - 32) * 5);
    }
    Serial.print("[USB主機調整音量] ");
    Serial.print(db);
    Serial.println(" dB");
    applyMicGain(boost, adc, mute);
}

void printHelp() {
    Serial.println("=========================================");
    Serial.println("  AMB82-MINI USB Audio (UAC 1.0) 麥克風");
    Serial.println("=========================================");
    Serial.println("  USB 裝置名稱 : AMB82-MINI UAC Mic");
    Serial.println("  音訊格式     : 48 kHz / 16-bit / Mono PCM");
    Serial.println("  請將右側 [Micro USB 2 (OTG)] 接到電腦！");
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

    Serial.println("[UAC] 啟動板載類比麥克風 (48kHz / 16-bit / Mono)...");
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

    Serial.println("[UAC] 初始化 USB Device (UAC 1.0, EP 0x83 ISOC IN)...");
    if (!usbd_uac_mic_begin()) {
        Serial.println("[錯誤] usbd_init / usbd_register_class 失敗！");
        return;
    }

    printHelp();
}

void loop() {
    uint8_t streaming = usbd_uac_is_streaming();
    // 只有電腦端開啟麥克風收音（且未靜音）時亮起綠燈；平時藍燈與綠燈皆熄滅
    digitalWrite(LED_G, (streaming && !curMicMuted) ? HIGH : LOW);

    uint8_t hostMute = 0;
    int16_t hostVolQ8 = 0;
    if (usbd_uac_poll_gain_change(&hostMute, &hostVolQ8)) {
        applyHostUacGain(hostMute, hostVolQ8);
    }

    unsigned long now = millis();
    if (now - lastStatMs >= 3000) {
        lastStatMs = now;
        uint32_t txPkts = 0, micBytes = 0, underruns = 0;
        uint8_t usbSt = 0;
        uint32_t descC = 0, setupC = 0, cfgC = 0, altC = 0;
        usbd_uac_get_stats(&txPkts, &micBytes, &underruns);
        usbd_uac_get_debug(&usbSt, &descC, &setupC, &cfgC, &altC);
        Serial.print("[UAC] 狀態=");
        Serial.print(streaming ? "串流中(錄音中)" : "待機");
        Serial.print(" | USB=");
        Serial.print(usbSt);
        Serial.print(" (desc=");
        Serial.print(descC);
        Serial.print(" cfg=");
        Serial.print(cfgC);
        Serial.print(" alt=");
        Serial.print(altC);
        Serial.print(" setup=");
        Serial.print(setupC);
        Serial.print(") | 音源=");
        Serial.print(usbd_uac_get_test_tone() ? "1kHz測試音" : "板載麥克風");
        Serial.print(" | USB封包=");
        Serial.print(txPkts);
        Serial.print(" | 麥克風位元組=");
        Serial.print(micBytes);
        Serial.print(" | 欠載=");
        Serial.println(underruns);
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

    delay(10);
}
