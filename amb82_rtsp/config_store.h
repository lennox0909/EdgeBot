#ifndef AMB82_CONFIG_STORE_H
#define AMB82_CONFIG_STORE_H

#include <Arduino.h>
#include <FlashMemory.h>

#define AMB82_CONFIG_MAGIC      0xA82B0001UL
#define AMB82_CONFIG_FLASH_SIZE 0x1000  // 4KB sector

// 串流模式
#define STREAM_MODE_AV          0  // 影音同步（影像＋聲音）
#define STREAM_MODE_VIDEO_ONLY  1  // 只有影像
#define STREAM_MODE_AUDIO_ONLY  2  // 只有聲音

// 畫質等級
#define VIDEO_QUAL_1080P_HIGH   0  // 1920x1080 30fps 3 Mbps
#define VIDEO_QUAL_1080P_STD    1  // 1920x1080 30fps 2 Mbps（預設）
#define VIDEO_QUAL_720P_SMOOTH  2  // 1280x720  30fps 1.5 Mbps
#define VIDEO_QUAL_720P_LOW     3  // 1280x720  15fps 1 Mbps
#define VIDEO_QUAL_480P_ECO     4  // 720x480   15fps 512 Kbps

// 音質等級
#define AUDIO_QUAL_16KHZ        0  // 16 kHz（清晰人聲，預設）
#define AUDIO_QUAL_8KHZ         1  // 8 kHz（省頻寬通話品質）

// 類比麥克風增益（AMB82-MINI 板載類比麥克風）
#define AMIC_BOOST_0DB          0  // +0 dB
#define AMIC_BOOST_20DB         1  // +20 dB
#define AMIC_BOOST_30DB         2  // +30 dB（預設推薦）
#define AMIC_BOOST_40DB         3  // +40 dB（遠距高靈敏）

struct DeviceConfig {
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

static void setDefaultDeviceConfig(DeviceConfig &cfg) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic = AMB82_CONFIG_MAGIC;
    strncpy(cfg.hostname, "amb82", sizeof(cfg.hostname) - 1);
    cfg.streamMode = STREAM_MODE_AV;
    cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    cfg.audioQuality = AUDIO_QUAL_16KHZ;
    cfg.micBoost = AMIC_BOOST_30DB;
}

static uint32_t calcDeviceConfigChecksum(const DeviceConfig &cfg) {
    uint32_t sum = 0x5A82C3D1UL ^ cfg.magic;
    const uint8_t *raw = (const uint8_t *)&cfg;
    size_t len = offsetof(DeviceConfig, checksum);
    for (size_t i = 0; i < len; i++) {
        sum = (sum * 31U) + raw[i];
    }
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
    if (out.length() == 0) out = "amb82";
    return out;
}

static void clampDeviceConfig(DeviceConfig &cfg) {
    if (cfg.streamMode > STREAM_MODE_AUDIO_ONLY) cfg.streamMode = STREAM_MODE_AV;
    if (cfg.videoQuality > VIDEO_QUAL_480P_ECO) cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    if (cfg.audioQuality > AUDIO_QUAL_8KHZ) cfg.audioQuality = AUDIO_QUAL_16KHZ;
    if (cfg.micBoost > AMIC_BOOST_40DB) cfg.micBoost = AMIC_BOOST_30DB;
    if (strlen(cfg.hostname) == 0) strncpy(cfg.hostname, "amb82", sizeof(cfg.hostname) - 1);
}

static bool loadDeviceConfig(DeviceConfig &outCfg) {
    setDefaultDeviceConfig(outCfg);

    FlashMemory.begin(FLASH_MEMORY_APP_BASE, AMB82_CONFIG_FLASH_SIZE);
    FlashMemory.read();

    DeviceConfig tmp;
    memcpy(&tmp, FlashMemory.buf, sizeof(tmp));
    FlashMemory.end();

    if (tmp.magic != AMB82_CONFIG_MAGIC) {
        return false;
    }
    tmp.ssid[sizeof(tmp.ssid) - 1] = '\0';
    tmp.pass[sizeof(tmp.pass) - 1] = '\0';
    tmp.hostname[sizeof(tmp.hostname) - 1] = '\0';
    if (tmp.checksum != calcDeviceConfigChecksum(tmp)) {
        return false;
    }

    clampDeviceConfig(tmp);
    outCfg = tmp;
    return true;
}

static void saveDeviceConfig(DeviceConfig &cfg) {
    cfg.magic = AMB82_CONFIG_MAGIC;
    cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
    cfg.pass[sizeof(cfg.pass) - 1] = '\0';
    String cleanHost = sanitizeHostname(String(cfg.hostname));
    memset(cfg.hostname, 0, sizeof(cfg.hostname));
    strncpy(cfg.hostname, cleanHost.c_str(), sizeof(cfg.hostname) - 1);
    clampDeviceConfig(cfg);
    cfg.checksum = calcDeviceConfigChecksum(cfg);

    FlashMemory.begin(FLASH_MEMORY_APP_BASE, AMB82_CONFIG_FLASH_SIZE);
    memset(FlashMemory.buf, 0xFF, AMB82_CONFIG_FLASH_SIZE);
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
