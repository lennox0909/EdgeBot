#ifndef AMB82_CONFIG_STORE_H
#define AMB82_CONFIG_STORE_H

#include <Arduino.h>
#include <FlashMemory.h>

#define AMB82_CONFIG_MAGIC_V1   0xA82B0001UL
#define AMB82_CONFIG_MAGIC_V2   0xA82B0002UL
#define AMB82_CONFIG_MAGIC_V3   0xA82B0003UL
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

// Wi-Fi 頻段偏好
#define WIFI_BAND_AUTO          0  // 自動雙頻（2.4G / 5G）
#define WIFI_BAND_2G            1  // 優先／指定 2.4GHz（穿透力佳、省電）
#define WIFI_BAND_5G            2  // 優先／指定 5GHz（高頻寬、抗干擾）

struct DeviceConfigV1 {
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

struct DeviceConfigV2 {
    uint32_t magic;
    char ssid[64];
    char pass[64];
    char hostname[32];
    uint8_t streamMode;
    uint8_t videoQuality;
    uint8_t audioQuality;
    uint8_t micBoost;
    uint8_t wifiBand;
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
    uint8_t wifiBand;
    uint8_t sdRecordEnable;  // 0 = 關閉（純 RTSP 最順暢）, 1 = 開啟 SD 循環錄影
    uint32_t checksum;
};

static void setDefaultDeviceConfig(DeviceConfig &cfg) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic = AMB82_CONFIG_MAGIC_V3;
    strncpy(cfg.hostname, "amb82", sizeof(cfg.hostname) - 1);
    cfg.streamMode = STREAM_MODE_AV;
    cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    cfg.audioQuality = AUDIO_QUAL_16KHZ;
    cfg.micBoost = AMIC_BOOST_30DB;
    cfg.wifiBand = WIFI_BAND_AUTO;
    cfg.sdRecordEnable = 0;
}

static uint32_t calcChecksumV1(const DeviceConfigV1 &cfg) {
    uint32_t sum = 0x5A82C3D1UL ^ cfg.magic;
    const uint8_t *raw = (const uint8_t *)&cfg;
    size_t len = offsetof(DeviceConfigV1, checksum);
    for (size_t i = 0; i < len; i++) sum = (sum * 31U) + raw[i];
    return sum;
}

static uint32_t calcChecksumV2(const DeviceConfigV2 &cfg) {
    uint32_t sum = 0x82A5C3D2UL ^ cfg.magic;
    const uint8_t *raw = (const uint8_t *)&cfg;
    size_t len = offsetof(DeviceConfigV2, checksum);
    for (size_t i = 0; i < len; i++) sum = (sum * 31U) + raw[i];
    return sum;
}

static uint32_t calcChecksumV3(const DeviceConfig &cfg) {
    uint32_t sum = 0x82A5C3D3UL ^ cfg.magic;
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
    if (out.length() == 0) out = "amb82";
    return out;
}

static void clampDeviceConfig(DeviceConfig &cfg) {
    if (cfg.streamMode > STREAM_MODE_AUDIO_ONLY) cfg.streamMode = STREAM_MODE_AV;
    if (cfg.videoQuality > VIDEO_QUAL_480P_ECO) cfg.videoQuality = VIDEO_QUAL_1080P_STD;
    if (cfg.audioQuality > AUDIO_QUAL_8KHZ) cfg.audioQuality = AUDIO_QUAL_16KHZ;
    if (cfg.micBoost > AMIC_BOOST_40DB) cfg.micBoost = AMIC_BOOST_30DB;
    if (cfg.wifiBand > WIFI_BAND_5G) cfg.wifiBand = WIFI_BAND_AUTO;
    cfg.sdRecordEnable = cfg.sdRecordEnable ? 1 : 0;
    if (strlen(cfg.hostname) == 0) strncpy(cfg.hostname, "amb82", sizeof(cfg.hostname) - 1);
}

static bool loadDeviceConfig(DeviceConfig &outCfg) {
    setDefaultDeviceConfig(outCfg);

    FlashMemory.begin(FLASH_MEMORY_APP_BASE, AMB82_CONFIG_FLASH_SIZE);
    FlashMemory.read();

    uint32_t magic = 0;
    memcpy(&magic, FlashMemory.buf, sizeof(magic));

    if (magic == AMB82_CONFIG_MAGIC_V3) {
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

    if (magic == AMB82_CONFIG_MAGIC_V2) {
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
            outCfg.wifiBand = oldCfg.wifiBand;
            outCfg.sdRecordEnable = 0;
            clampDeviceConfig(outCfg);
            return true;
        }
        return false;
    }

    if (magic == AMB82_CONFIG_MAGIC_V1) {
        DeviceConfigV1 oldCfg;
        memcpy(&oldCfg, FlashMemory.buf, sizeof(oldCfg));
        FlashMemory.end();

        oldCfg.ssid[sizeof(oldCfg.ssid) - 1] = '\0';
        oldCfg.pass[sizeof(oldCfg.pass) - 1] = '\0';
        oldCfg.hostname[sizeof(oldCfg.hostname) - 1] = '\0';
        if (oldCfg.checksum == calcChecksumV1(oldCfg)) {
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

    FlashMemory.end();
    return false;
}

static void saveDeviceConfig(DeviceConfig &cfg) {
    cfg.magic = AMB82_CONFIG_MAGIC_V3;
    cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
    cfg.pass[sizeof(cfg.pass) - 1] = '\0';
    String cleanHost = sanitizeHostname(String(cfg.hostname));
    memset(cfg.hostname, 0, sizeof(cfg.hostname));
    strncpy(cfg.hostname, cleanHost.c_str(), sizeof(cfg.hostname) - 1);
    clampDeviceConfig(cfg);
    cfg.checksum = calcChecksumV3(cfg);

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
