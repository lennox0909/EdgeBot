#ifndef EDGEBOT_CONFIG_STORE_H
#define EDGEBOT_CONFIG_STORE_H

#include <Arduino.h>
#include <FlashMemory.h>

#define CONFIG_MAGIC_V1         0xEB873501UL
#define CONFIG_MAGIC_V2         0xEB873502UL
#define CONFIG_MAGIC_V3         0xEB873503UL
#define CONFIG_FLASH_SIZE       0x1000  // 4KB sector

// 串流模式
#define STREAM_MODE_AV            0  // 影音同步（影像＋聲音）
#define STREAM_MODE_VIDEO_ONLY    1  // 只有影像
#define STREAM_MODE_AUDIO_ONLY    2  // 只有聲音
#define STREAM_MODE_SKELETON_ONLY 3  // 只串流手掌骨架（Channel 3 內部 192x192 RGB 餵 NPU，不傳真實畫面）

// 畫質等級
#define VIDEO_QUAL_1080P_HIGH   0  // 1920x1080 30fps 3 Mbps
#define VIDEO_QUAL_1080P_STD    1  // 1920x1080 30fps 2 Mbps（預設）
#define VIDEO_QUAL_720P_SMOOTH  2  // 1280x720  30fps 1.5 Mbps
#define VIDEO_QUAL_720P_LOW     3  // 1280x720  15fps 1 Mbps
#define VIDEO_QUAL_480P_ECO     4  // 720x480   15fps 512 Kbps

// 音質等級
#define AUDIO_QUAL_16KHZ        0  // 16 kHz（清晰人聲，預設）
#define AUDIO_QUAL_8KHZ         1  // 8 kHz（省頻寬通話品質）

// 麥克風增益
#define MIC_BOOST_12DB          0  // +12 dB
#define MIC_BOOST_24DB          1  // +24 dB（預設）
#define MIC_BOOST_36DB          2  // +36 dB

// 補光燈模式
#define LED_MODE_OFF            0  // 關閉
#define LED_MODE_AUTO           1  // 低亮度自動開啟（預設）
#define LED_MODE_ON             2  // 恆亮

// 補光燈亮度
#define LED_BRIGHT_25           0  // 25%
#define LED_BRIGHT_50           1  // 50%（預設）
#define LED_BRIGHT_75           2  // 75%
#define LED_BRIGHT_100          3  // 100%

// 低亮度靈敏度
#define LED_SENS_HIGH           0  // 高靈敏（稍暗即亮）
#define LED_SENS_MEDIUM         1  // 標準（預設）
#define LED_SENS_LOW            2  // 僅昏暗時開啟

struct StoredWiFiConfigV1 {
    uint32_t magic;
    char ssid[64];
    char pass[64];
    uint32_t checksum;
};

struct DeviceConfigV2 {
    uint32_t magic;
    char ssid[64];
    char pass[64];
    char hostname[32];
    uint8_t streamMode;
    uint8_t videoQuality;
    uint8_t audioQuality;
    uint8_t micBoost;
    uint32_t checksum;
};

struct DeviceConfig {
    uint32_t magic;
    char ssid[64];
    char pass[64];
    char hostname[32];
    uint8_t streamMode;
    uint8_t videoQuality;
    uint8_t audioQuality;
    uint8_t micBoost;
    uint8_t ledMode;
    uint8_t ledBrightness;
    uint8_t ledSensitivity;
    uint8_t gestureEnable;
    uint32_t checksum;
};

static void setDefaultDeviceConfig(DeviceConfig &cfg) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic = CONFIG_MAGIC_V3;
    strncpy(cfg.hostname, "edgebot", sizeof(cfg.hostname) - 1);
    cfg.streamMode = STREAM_MODE_AV;
    cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    cfg.audioQuality = AUDIO_QUAL_16KHZ;
    cfg.micBoost = MIC_BOOST_24DB;
    cfg.ledMode = LED_MODE_AUTO;
    cfg.ledBrightness = LED_BRIGHT_50;
    cfg.ledSensitivity = LED_SENS_MEDIUM;
    cfg.gestureEnable = 1;
}

static uint32_t calcChecksumV1(const StoredWiFiConfigV1 &cfg) {
    uint32_t sum = 0x5A5A5A5AUL ^ cfg.magic;
    for (size_t i = 0; i < sizeof(cfg.ssid); i++) sum = (sum * 31U) + (uint8_t)cfg.ssid[i];
    for (size_t i = 0; i < sizeof(cfg.pass); i++) sum = (sum * 31U) + (uint8_t)cfg.pass[i];
    return sum;
}

static uint32_t calcChecksumV2(const DeviceConfigV2 &cfg) {
    uint32_t sum = 0xA5A5A5A5UL ^ cfg.magic;
    const uint8_t *raw = (const uint8_t *)&cfg;
    size_t len = offsetof(DeviceConfigV2, checksum);
    for (size_t i = 0; i < len; i++) sum = (sum * 31U) + raw[i];
    return sum;
}

static uint32_t calcChecksumV3(const DeviceConfig &cfg) {
    uint32_t sum = 0xC3C3C3C3UL ^ cfg.magic;
    const uint8_t *raw = (const uint8_t *)&cfg;
    size_t len = offsetof(DeviceConfig, checksum);
    for (size_t i = 0; i < len; i++) sum = (sum * 31U) + raw[i];
    return sum;
}

static String sanitizeHostname(const String &raw) {
    String out;
    for (unsigned int i = 0; i < raw.length() && out.length() < 24; i++) {
        char c = tolower(raw[i]);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
            out += c;
        }
    }
    while (out.startsWith("-")) out.remove(0, 1);
    while (out.endsWith("-")) out.remove(out.length() - 1, 1);
    if (out.length() == 0) out = "edgebot";
    return out;
}

static void clampDeviceConfig(DeviceConfig &cfg) {
    if (cfg.streamMode > STREAM_MODE_SKELETON_ONLY) cfg.streamMode = STREAM_MODE_AV;
    if (cfg.videoQuality > VIDEO_QUAL_480P_ECO) cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    if (cfg.audioQuality > AUDIO_QUAL_8KHZ) cfg.audioQuality = AUDIO_QUAL_16KHZ;
    if (cfg.micBoost > MIC_BOOST_36DB) cfg.micBoost = MIC_BOOST_24DB;
    if (cfg.ledMode > LED_MODE_ON) cfg.ledMode = LED_MODE_AUTO;
    if (cfg.ledBrightness > LED_BRIGHT_100) cfg.ledBrightness = LED_BRIGHT_50;
    if (cfg.ledSensitivity > LED_SENS_LOW) cfg.ledSensitivity = LED_SENS_MEDIUM;
    cfg.gestureEnable = cfg.gestureEnable ? 1 : 0;
    if (strlen(cfg.hostname) == 0) strncpy(cfg.hostname, "edgebot", sizeof(cfg.hostname) - 1);
}

static bool loadDeviceConfig(DeviceConfig &outCfg) {
    setDefaultDeviceConfig(outCfg);

    FlashMemory.begin(FLASH_MEMORY_APP_BASE, CONFIG_FLASH_SIZE);
    FlashMemory.read();

    uint32_t magic = 0;
    memcpy(&magic, FlashMemory.buf, sizeof(magic));

    if (magic == CONFIG_MAGIC_V3) {
        DeviceConfig tmp;
        memcpy(&tmp, FlashMemory.buf, sizeof(tmp));
        FlashMemory.end();

        tmp.ssid[sizeof(tmp.ssid) - 1] = '\0';
        tmp.pass[sizeof(tmp.pass) - 1] = '\0';
        tmp.hostname[sizeof(tmp.hostname) - 1] = '\0';
        if (tmp.checksum == calcChecksumV3(tmp)) {
            clampDeviceConfig(tmp);
            outCfg = tmp;
            return true;
        }
        return false;
    }

    if (magic == CONFIG_MAGIC_V2) {
        DeviceConfigV2 oldCfg;
        memcpy(&oldCfg, FlashMemory.buf, sizeof(oldCfg));
        FlashMemory.end();

        oldCfg.ssid[sizeof(oldCfg.ssid) - 1] = '\0';
        oldCfg.pass[sizeof(oldCfg.pass) - 1] = '\0';
        oldCfg.hostname[sizeof(oldCfg.hostname) - 1] = '\0';
        if (oldCfg.checksum == calcChecksumV2(oldCfg)) {
            strncpy(outCfg.ssid, oldCfg.ssid, sizeof(outCfg.ssid) - 1);
            strncpy(outCfg.pass, oldCfg.pass, sizeof(outCfg.pass) - 1);
            strncpy(outCfg.hostname, oldCfg.hostname, sizeof(outCfg.hostname) - 1);
            outCfg.streamMode = oldCfg.streamMode;
            outCfg.videoQuality = oldCfg.videoQuality;
            outCfg.audioQuality = oldCfg.audioQuality;
            outCfg.micBoost = oldCfg.micBoost;
            clampDeviceConfig(outCfg);
            return true;
        }
        return false;
    }

    if (magic == CONFIG_MAGIC_V1) {
        StoredWiFiConfigV1 oldCfg;
        memcpy(&oldCfg, FlashMemory.buf, sizeof(oldCfg));
        FlashMemory.end();
        oldCfg.ssid[sizeof(oldCfg.ssid) - 1] = '\0';
        oldCfg.pass[sizeof(oldCfg.pass) - 1] = '\0';
        if (oldCfg.checksum == calcChecksumV1(oldCfg)) {
            strncpy(outCfg.ssid, oldCfg.ssid, sizeof(outCfg.ssid) - 1);
            strncpy(outCfg.pass, oldCfg.pass, sizeof(outCfg.pass) - 1);
            return true;
        }
        return false;
    }

    FlashMemory.end();
    return false;
}

static void saveDeviceConfig(DeviceConfig &cfg) {
    cfg.magic = CONFIG_MAGIC_V3;
    cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
    cfg.pass[sizeof(cfg.pass) - 1] = '\0';
    String cleanHost = sanitizeHostname(String(cfg.hostname));
    memset(cfg.hostname, 0, sizeof(cfg.hostname));
    strncpy(cfg.hostname, cleanHost.c_str(), sizeof(cfg.hostname) - 1);
    clampDeviceConfig(cfg);
    cfg.checksum = calcChecksumV3(cfg);

    FlashMemory.begin(FLASH_MEMORY_APP_BASE, CONFIG_FLASH_SIZE);
    memset(FlashMemory.buf, 0xFF, CONFIG_FLASH_SIZE);
    memcpy(FlashMemory.buf, &cfg, sizeof(cfg));
    FlashMemory.write();
    FlashMemory.end();
}

static void clearWiFiInConfig(DeviceConfig &cfg) {
    memset(cfg.ssid, 0, sizeof(cfg.ssid));
    memset(cfg.pass, 0, sizeof(cfg.pass));
    saveDeviceConfig(cfg);
}

#endif
