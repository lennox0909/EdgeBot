/*
 * Realtek AMB82-MINI AI Camera - RTSP 影音串流 ＋ SD 卡循環錄影 ＋ mDNS 網頁控制台
 *
 * 功能特色：
 * 1. RTSP 即時影音串流（影像 H.264 + 板載類比麥克風 AAC），支援：
 *    - 串流模式：影音同步 / 只有影像 / 只有聲音
 *    - 畫質選擇：1080P (3M/2M) / 720P (1.5M/1M) / 480P (512K)
 *    - 音質與增益：16kHz / 8kHz、類比麥克風增益 +0 / +20 / +30 / +40 dB
 * 2. MicroSD 卡循環錄影與管理：
 *    - 偵測到 FAT32 SD 卡時自動同步分段循環錄影（每段 60 秒，NTP 台灣時間命名）
 *    - 網頁支援瀏覽檔案、下載、刪除、開始／暫停錄影與一鍵格式化為 FAT32
 *    - 未插卡或非 FAT32 時自動降級為純 RTSP 模式
 * 3. mDNS 零設定網址（獨立 FreeRTOS 背景 Task）：
 *    - 控制台：http://amb82.local（可在網頁自訂名稱）
 *    - RTSP ：rtsp://amb82.local:554
 * 4. AP 網頁配網模式：
 *    - 尚未設定 Wi-Fi 或連線逾時自動開啟熱點「AMB82-Setup」（密碼 12345678）
 *    - 連上熱點瀏覽 http://192.168.1.1 即可掃描並指定 Wi-Fi，永久存入 Flash
 * 5. 序列埠指令 (115200 baud)：
 *    - [s] 狀態  [r] 開關 SD 錄影  [l] 列出 SD 檔案  [w] 清除 Wi-Fi 進配網
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <NTPClient.h>

#include "StreamIO.h"
#include "VideoStream.h"
#include "AudioStream.h"
#include "AudioEncoder.h"
#include "RTSP.h"
#include "MP4Recording.h"
#include "AmebaFatFS.h"

#include "arduino_secrets.h"
#include "config_store.h"

#include "wifi_conf.h"
#include "lwip_netconf.h"
#include "lwip/netif.h"
extern struct netif xnetif[NET_IF_NUM];

#include "mdns_responder.h"
#include "web_server.h"

// ================= 系統參數 =================
#define AP_SSID               "AMB82-Setup"
#define AP_PASS               "12345678"
#define AP_CHANNEL            "6"
#define WIFI_CONNECT_TIMEOUT  15000

#define VIDEO_CHANNEL         0
#define AUDIO_MIC_TYPE        USE_AUDIO_AMIC   // AMB82-MINI 板載類比麥克風

#define RECORD_SEGMENT_SECS   300              // 每個 MP4 分段長度（300秒 = 5分鐘，減少切檔延遲）
#define RECORD_BATCH_COUNT    12               // 每批次段數（12段 × 5分鐘 = 1小時換新時間戳）
#define NTP_SERVER            "tw.pool.ntp.org"
#define NTP_TIMEZONE_OFFSET   28800            // UTC+8（台灣時間）

#ifndef LED_B
#define LED_B                 23               // PF9 藍燈
#endif
#ifndef LED_G
#define LED_G                 24               // PE6 綠燈
#endif
// ============================================

bool isApMode = false;
bool sdCardReady = false;
bool mp4Initialized = false;
bool recordingEnabled = false;
DeviceConfig deviceCfg;
String apSsid = AP_SSID;

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, NTP_SERVER, NTP_TIMEZONE_OFFSET, 60000);
AmebaFatFS fs;
SimpleMDNSResponder mdns;

// 全域靜態配置，確保 VideoSetting / AudioSetting 所有內部欄位歸零
VideoSetting configV(VIDEO_CHANNEL);
AudioSetting configA(16000, 1, AUDIO_MIC_TYPE);
Audio audio;
AAC aac;
RTSP rtsp;
MP4Recording mp4;

StreamIO *pAudioStreamer = NULL;
StreamIO *pMainStreamer = NULL;

uint32_t fallbackBatchIndex = 1;
unsigned long lastStatusCheckMs = 0;
unsigned long lastBlinkMs = 0;
bool blinkState = false;

void applyVideoQuality(VideoSetting &vs, uint8_t q) {
    vs._encoder = VIDEO_H264;
    vs._snapshot = 0;
    vs._rotation = 0;
    vs._gop = 0;
    vs._rc_mode = 0;
    vs._use_static_addr = 0;
    vs._meta_enable = 0;

    switch (q) {
        case VIDEO_QUAL_1080P_HIGH:
            vs._resolution = VIDEO_FHD;
            vs._w = VIDEO_FHD_WIDTH;
            vs._h = VIDEO_FHD_HEIGHT;
            vs._fps = 30;
            vs.setBitrate(3 * 1024 * 1024);
            break;
        case VIDEO_QUAL_720P_SMOOTH:
            vs._resolution = VIDEO_HD;
            vs._w = VIDEO_HD_WIDTH;
            vs._h = VIDEO_HD_HEIGHT;
            vs._fps = 30;
            vs.setBitrate(1536 * 1024);
            break;
        case VIDEO_QUAL_720P_LOW:
            vs._resolution = VIDEO_HD;
            vs._w = VIDEO_HD_WIDTH;
            vs._h = VIDEO_HD_HEIGHT;
            vs._fps = 15;
            vs.setBitrate(1024 * 1024);
            break;
        case VIDEO_QUAL_480P_ECO:
            vs._resolution = VIDEO_D1;
            vs._w = VIDEO_D1_WIDTH;
            vs._h = VIDEO_D1_HEIGHT;
            vs._fps = 15;
            vs.setBitrate(512 * 1024);
            break;
        case VIDEO_QUAL_1080P_STD:
        default:
            vs._resolution = VIDEO_FHD;
            vs._w = VIDEO_FHD_WIDTH;
            vs._h = VIDEO_FHD_HEIGHT;
            vs._fps = 30;
            vs.setBitrate(2 * 1024 * 1024);
            break;
    }
}

void applyAudioQuality(AudioSetting &as, uint8_t q) {
    if (q == AUDIO_QUAL_8KHZ) {
        as._sampleRate = 8000;
        as._audioParams.sample_rate = ASR_8KHZ;
    } else {
        as._sampleRate = 16000;
        as._audioParams.sample_rate = ASR_16KHZ;
    }
    as._audioParams.channel = 1;
    as._audioParams.use_mic_type = AUDIO_MIC_TYPE;
}

uint8_t getAMicBoostEnum(uint8_t b) {
    switch (b) {
        case AMIC_BOOST_0DB:  return MIC_0DB;
        case AMIC_BOOST_20DB: return MIC_20DB;
        case AMIC_BOOST_40DB: return MIC_40DB;
        case AMIC_BOOST_30DB:
        default:              return MIC_30DB;
    }
}

String makeBatchFileName() {
    timeClient.update();
    int year = timeClient.getYear();
    if (year >= 2024) {
        char buf[40];
        snprintf(
            buf,
            sizeof(buf),
            "AMB82_%04d%02d%02d_%02d%02d%02d",
            year,
            timeClient.getMonth(),
            timeClient.getMonthDay(),
            timeClient.getHours(),
            timeClient.getMinutes(),
            timeClient.getSeconds()
        );
        return String(buf);
    }

    char buf[32];
    snprintf(buf, sizeof(buf), "AMB82_batch_%04lu", (unsigned long)fallbackBatchIndex++);
    return String(buf);
}

void startRecordingBatch() {
    String prefix = makeBatchFileName();
    mp4.setRecordingFileName(prefix);
    mp4.begin();
    Serial.print("[錄影] 開始分段循環錄影，檔名前綴: ");
    Serial.println(prefix);
}

bool formatSDCardFAT32(String &outMessage) {
    Serial.println("[SD卡] 準備格式化為 FAT32...");

    if (mp4Initialized && mp4.getRecordingState()) {
        recordingEnabled = false;
        mp4.end();
        delay(500);
    }

    if (!sdCardReady) {
        fs.begin();
    }

    static uint8_t workBuf[4096];
    MKFS_PARM opt;
    memset(&opt, 0, sizeof(opt));
    opt.fmt = FM_FAT32;

    FRESULT res = f_mkfs("0:/", &opt, workBuf, sizeof(workBuf));
    fs.end();

    if (res == FR_OK) {
        Serial.println("[SD卡] FAT32 格式化成功！");
        outMessage = "MicroSD 卡已成功格式化為 FAT32，開發板將在 2 秒後重新啟動並啟用錄影。";
        return true;
    }

    Serial.print("[SD卡] FAT32 格式化失敗，錯誤碼: ");
    Serial.println((int)res);
    outMessage = "格式化失敗（FatFS 錯誤碼 " + String((int)res) + "）。請確認 MicroSD 卡已插妥且未損壞。";
    return false;
}

void listSDCardFiles() {
    bool tempMount = false;
    if (!sdCardReady) {
        if (!fs.begin()) {
            Serial.println("[SD卡] 無法掛載 MicroSD 卡，請確認已插入且為 FAT32 格式（或由網頁執行格式化）。");
            return;
        }
        tempMount = true;
    }

    char buf[1024];
    memset(buf, 0, sizeof(buf));
    fs.readDir(fs.getRootPath(), buf, sizeof(buf));
    Serial.println("---------- SD 卡檔案清單 ----------");
    char *p = buf;
    int count = 0;
    while (strlen(p) > 0) {
        Serial.print("  ");
        Serial.println(p);
        p += strlen(p) + 1;
        count++;
    }
    if (count == 0) {
        Serial.println("  (目前沒有檔案)");
    }
    Serial.println("----------------------------------");

    if (tempMount) {
        fs.end();
    }
}

void printStatus() {
    IPAddress ip = WiFi.localIP();
    Serial.println();
    Serial.println("=========================================");
    Serial.println("  AMB82-MINI RTSP 系統狀態");
    Serial.println("=========================================");
    if (isApMode) {
        Serial.print("  目前模式   : AP 配網熱點 (SSID: ");
        Serial.print(AP_SSID);
        Serial.print(" / 密碼: ");
        Serial.print(AP_PASS);
        Serial.println(")");
        Serial.print("  管理網頁   : http://");
        Serial.println(ip);
    } else {
        Serial.println("  目前模式   : RTSP 串流中 (STA)");
        Serial.print("  Wi-Fi SSID : ");
        Serial.println(deviceCfg.ssid);
        Serial.print("  mDNS 控制台: http://");
        Serial.print(deviceCfg.hostname);
        Serial.println(".local");
        Serial.print("  IP 控制台  : http://");
        Serial.println(ip);
        Serial.print("  RTSP 網址  : rtsp://");
        Serial.print(deviceCfg.hostname);
        Serial.print(".local:");
        Serial.println(rtsp.getPort());
        Serial.print("  串流設定   : ");
        Serial.println(streamModeLabel(deviceCfg.streamMode));
        Serial.print("  SD 卡狀態  : ");
        Serial.println(sdCardReady ? "已就緒 (FAT32)" : "未偵測到或非 FAT32（可透過管理網頁格式化）");
        Serial.print("  錄影狀態   : ");
        Serial.println((mp4Initialized && mp4.getRecordingState()) ? "錄影中" : (deviceCfg.sdRecordEnable ? "待機" : "已關閉（純 RTSP 順暢模式）"));
    }
    Serial.println("  指令提示   : [s] 狀態  [r] 開關錄影  [l] SD檔案  [w] 清除Wi-Fi進配網");
    Serial.println("=========================================");
}

String getCurrentWiFiBandInfo() {
    uint8_t ch = 0;
    int32_t rssi = WiFi.RSSI();
    if (wifi_get_channel(&ch) == 0 && ch > 0) {
        String band = (ch <= 14) ? "2.4GHz" : "5GHz";
        return band + " (Ch " + String(ch) + ") ｜ " + String(rssi) + " dBm";
    }
    return "訊號 " + String(rssi) + " dBm";
}

struct BandScanTarget {
    const char *ssid;
    uint8_t targetBand;
    bool found;
    uint8_t bssid[6];
    uint8_t channel;
    int32_t bestRssi;
    rtw_security_t security;
};

static BandScanTarget g_bandTarget;

static rtw_result_t onBandScanDone(unsigned int scanned_AP_num, void *user_data) {
    (void)user_data;
    if (scanned_AP_num == 0) return RTW_SUCCESS;

    unsigned int count = scanned_AP_num > 64 ? 64 : scanned_AP_num;
    rtw_scan_result_t *list = (rtw_scan_result_t *)malloc(count * sizeof(rtw_scan_result_t));
    if (!list) return RTW_ERROR;
    memset(list, 0, count * sizeof(rtw_scan_result_t));

    if (wifi_get_scan_records(&count, (char *)list) >= 0) {
        size_t targetLen = strlen(g_bandTarget.ssid);
        for (unsigned int i = 0; i < count; i++) {
            rtw_scan_result_t *ap = &list[i];
            if (ap->SSID.len != targetLen) continue;
            if (memcmp(ap->SSID.val, g_bandTarget.ssid, targetLen) != 0) continue;

            bool is2G = (ap->channel >= 1 && ap->channel <= 14);
            bool is5G = (ap->channel >= 36);
            if (g_bandTarget.targetBand == WIFI_BAND_2G && !is2G) continue;
            if (g_bandTarget.targetBand == WIFI_BAND_5G && !is5G) continue;

            if (!g_bandTarget.found || ap->signal_strength > g_bandTarget.bestRssi) {
                g_bandTarget.found = true;
                g_bandTarget.bestRssi = ap->signal_strength;
                g_bandTarget.channel = ap->channel;
                g_bandTarget.security = ap->security;
                memcpy(g_bandTarget.bssid, ap->BSSID.octet, 6);
            }
        }
    }

    free(list);
    return RTW_SUCCESS;
}

bool tryConnectSpecificBand(const char *ssid, const char *pass, uint8_t targetBand) {
    // 先確保 Wi-Fi 驅動已初始化
    WiFi.scanNetworks();

    memset(&g_bandTarget, 0, sizeof(g_bandTarget));
    g_bandTarget.ssid = ssid;
    g_bandTarget.targetBand = targetBand;
    g_bandTarget.bestRssi = -127;

    rtw_scan_param_t sp;
    memset(&sp, 0, sizeof(sp));
    sp.scan_user_callback = onBandScanDone;
    if (wifi_scan_networks(&sp, 1) != RTW_SUCCESS) {
        return false;
    }

    if (!g_bandTarget.found) {
        Serial.println("[Wi-Fi] 指定頻段未掃描到目標 SSID，將改用自動雙頻連線。");
        return false;
    }

    Serial.print("[Wi-Fi] 找到目標頻段節點 (Ch ");
    Serial.print(g_bandTarget.channel);
    Serial.print(", ");
    Serial.print(g_bandTarget.bestRssi);
    Serial.println(" dBm)，開始鎖頻連線...");

    rtw_network_info_t net;
    memset(&net, 0, sizeof(net));
    size_t slen = strlen(ssid);
    if (slen > 32) slen = 32;
    memcpy(net.ssid.val, ssid, slen);
    net.ssid.len = slen;
    memcpy(net.bssid.octet, g_bandTarget.bssid, 6);
    net.channel = g_bandTarget.channel;

    unsigned char passBuf[65];
    memset(passBuf, 0, sizeof(passBuf));
    size_t plen = strlen(pass);
    if (plen > 64) plen = 64;
    if (plen > 0) {
        memcpy(passBuf, pass, plen);
        net.password = passBuf;
        net.password_len = plen;
        net.security_type = (g_bandTarget.security != RTW_SECURITY_OPEN) ? g_bandTarget.security : RTW_SECURITY_WPA2_AES_PSK;
        net.key_id = 0;
    } else {
        net.security_type = RTW_SECURITY_OPEN;
        net.key_id = -1;
    }

    if (wifi_connect(&net, 1) == RTW_SUCCESS) {
        netif_set_hostname(&xnetif[0], deviceCfg.hostname);
        if (LwIP_DHCP(0, DHCP_START) == DHCP_ADDRESS_ASSIGNED) {
            digitalWrite(LED_B, HIGH);
            Serial.print("[Wi-Fi] 鎖頻連線成功！IP: ");
            Serial.print(WiFi.localIP());
            Serial.print(" | ");
            Serial.println(getCurrentWiFiBandInfo());
            return true;
        }
        wifi_disconnect();
    }

    Serial.println("[Wi-Fi] 鎖頻連線失敗，將改用自動雙頻連線。");
    return false;
}

bool tryConnectWiFi(const char *ssid, const char *pass) {
    if (strlen(ssid) == 0) return false;

    WiFi.setHostname(deviceCfg.hostname);
    Serial.print("[Wi-Fi] 嘗試連線至 ");
    Serial.print(ssid);
    Serial.print("（偏好：");
    Serial.print(wifiBandPrefLabel(deviceCfg.wifiBand));
    Serial.println("）");

    if (deviceCfg.wifiBand == WIFI_BAND_2G || deviceCfg.wifiBand == WIFI_BAND_5G) {
        if (tryConnectSpecificBand(ssid, pass, deviceCfg.wifiBand)) {
            return true;
        }
    }

    char ssidBuf[64];
    char passBuf[64];
    strncpy(ssidBuf, ssid, sizeof(ssidBuf) - 1);
    ssidBuf[sizeof(ssidBuf) - 1] = '\0';
    strncpy(passBuf, pass, sizeof(passBuf) - 1);
    passBuf[sizeof(passBuf) - 1] = '\0';

    unsigned long startMs = millis();
    int status = WL_IDLE_STATUS;
    while (status != WL_CONNECTED && (millis() - startMs < WIFI_CONNECT_TIMEOUT)) {
        digitalWrite(LED_B, !digitalRead(LED_B));
        if (strlen(passBuf) > 0) {
            status = WiFi.begin(ssidBuf, passBuf);
        } else {
            status = WiFi.begin(ssidBuf);
        }
        if (status == WL_CONNECTED) break;
        delay(1000);
        Serial.print(".");
    }
    Serial.println();

    if (status == WL_CONNECTED) {
        digitalWrite(LED_B, HIGH);
        Serial.print("[Wi-Fi] 連線成功！IP: ");
        Serial.print(WiFi.localIP());
        Serial.print(" | ");
        Serial.println(getCurrentWiFiBandInfo());
        return true;
    }

    Serial.println("[Wi-Fi] 連線逾時，將切換至 AP 配網模式。");
    return false;
}

void startAPMode() {
    isApMode = true;
    digitalWrite(LED_G, LOW);

    char apSsidBuf[32] = AP_SSID;
    char apPassBuf[32] = AP_PASS;
    char apChanBuf[8] = AP_CHANNEL;

    Serial.println("[AP] 啟動配網熱點...");
    WiFi.apbegin(apSsidBuf, apPassBuf, apChanBuf);
    delay(1000);

    sdCardReady = fs.begin();
    mdns.begin(String(deviceCfg.hostname), WiFi.localIP());
    webServer.begin();
    printStatus();
}

void startRtspMode() {
    isApMode = false;

    mdns.begin(String(deviceCfg.hostname), WiFi.localIP());
    webServer.begin();
    timeClient.begin();
    Serial.println("[啟動] 迷你管理網頁伺服器已啟動 (Port 80)");

    bool enableVideo = (deviceCfg.streamMode != STREAM_MODE_AUDIO_ONLY);
    bool enableAudio = (deviceCfg.streamMode != STREAM_MODE_VIDEO_ONLY);

    if (enableVideo) {
        Serial.println("[啟動] 初始化攝影機 (H.264)...");
        applyVideoQuality(configV, deviceCfg.videoQuality);
        Camera.configVideoChannel(VIDEO_CHANNEL, configV);
        Camera.videoInit();
    }

    if (enableAudio) {
        Serial.println("[啟動] 初始化板載類比麥克風 (AMIC) 與 AAC...");
        applyAudioQuality(configA, deviceCfg.audioQuality);
        audio.configAudio(configA);
        audio.setAMicBoost(getAMicBoostEnum(deviceCfg.micBoost));
        audio.begin();

        aac.configAudio(configA);
        aac.begin();
    }

    if (enableVideo) {
        rtsp.configVideo(configV);
    }
    if (enableAudio) {
        rtsp.configAudio(configA, CODEC_AAC);
    }
    rtsp.begin();
    Serial.println("[啟動] RTSP 串流伺服器已啟動 (Port 554)");

    if (enableAudio) {
        pAudioStreamer = new StreamIO(1, 1);
        pAudioStreamer->registerInput(audio);
        pAudioStreamer->registerOutput(aac);
        if (pAudioStreamer->begin() != 0) {
            Serial.println("[錯誤] Audio StreamIO 啟動失敗");
        }
    }

    // 偵測 MicroSD 卡（FAT32），僅在「SD 卡錄影設定為開啟」時才掛載 MP4 管線
    mp4Initialized = false;
    if (fs.begin()) {
        sdCardReady = true;
        if (deviceCfg.sdRecordEnable) {
            recordingEnabled = true;
            mp4Initialized = true;
            Serial.println("[SD卡] 偵測成功，啟用分段循環錄影（每段 300 秒）。");

            if (enableVideo) mp4.configVideo(configV);
            if (enableAudio) mp4.configAudio(configA, CODEC_AAC);
            mp4.setRecordingDuration(RECORD_SEGMENT_SECS);
            mp4.setRecordingFileCount(RECORD_BATCH_COUNT);
            mp4.setLoopRecording(1);
            if (enableVideo && enableAudio) {
                mp4.setRecordingDataType(STORAGE_ALL);
            } else if (enableVideo) {
                mp4.setRecordingDataType(STORAGE_VIDEO);
            } else {
                mp4.setRecordingDataType(STORAGE_AUDIO);
            }
        } else {
            recordingEnabled = false;
            Serial.println("[SD卡] 已掛載（可供網頁存取／格式化）；目前為純 RTSP 順暢模式，不啟動錄影。");
        }
    } else {
        sdCardReady = false;
        recordingEnabled = false;
        Serial.println("[警告] 無法掛載 MicroSD 卡，自動切換為純 RTSP 模式（可從網頁格式化 SD 卡）。");
    }

    // 建立單一編碼主串流管線（純 RTSP 模式使用最輕量 StreamIO(2, 1)，無 SD 寫入負擔）
    if (enableVideo && enableAudio) {
        if (mp4Initialized) {
            pMainStreamer = new StreamIO(2, 2);
            pMainStreamer->registerInput1(Camera.getStream(VIDEO_CHANNEL));
            pMainStreamer->registerInput2(aac);
            pMainStreamer->registerOutput1(rtsp);
            pMainStreamer->registerOutput2(mp4);
        } else {
            pMainStreamer = new StreamIO(2, 1);
            pMainStreamer->registerInput1(Camera.getStream(VIDEO_CHANNEL));
            pMainStreamer->registerInput2(aac);
            pMainStreamer->registerOutput(rtsp);
        }
    } else {
        if (mp4Initialized) {
            pMainStreamer = new StreamIO(1, 2);
            if (enableVideo) {
                pMainStreamer->registerInput(Camera.getStream(VIDEO_CHANNEL));
            } else {
                pMainStreamer->registerInput(aac);
            }
            pMainStreamer->registerOutput1(rtsp);
            pMainStreamer->registerOutput2(mp4);
        } else {
            pMainStreamer = new StreamIO(1, 1);
            if (enableVideo) {
                pMainStreamer->registerInput(Camera.getStream(VIDEO_CHANNEL));
            } else {
                pMainStreamer->registerInput(aac);
            }
            pMainStreamer->registerOutput(rtsp);
        }
    }

    if (pMainStreamer->begin() != 0) {
        Serial.println("[錯誤] Main StreamIO 啟動失敗");
    }

    if (enableVideo) {
        Camera.channelBegin(VIDEO_CHANNEL);
    }
    if (mp4Initialized && recordingEnabled) {
        startRecordingBatch();
    }

    digitalWrite(LED_G, HIGH);
    delay(500);
    printStatus();
}

void setup() {
    Serial.begin(115200);
    delay(1500);

    pinMode(LED_B, OUTPUT);
    pinMode(LED_G, OUTPUT);
    digitalWrite(LED_B, LOW);
    digitalWrite(LED_G, LOW);

    Serial.println("=========================================");
    Serial.println("  AMB82-MINI RTSP 啟動中");
    Serial.println("=========================================");

    bool loaded = loadDeviceConfig(deviceCfg);
    if (!loaded || strlen(deviceCfg.ssid) == 0) {
        String fallbackSsid = String(SECRET_SSID);
        if (fallbackSsid.length() > 0 && fallbackSsid != "YOUR_WIFI_SSID") {
            strncpy(deviceCfg.ssid, fallbackSsid.c_str(), sizeof(deviceCfg.ssid) - 1);
            strncpy(deviceCfg.pass, String(SECRET_PASS).c_str(), sizeof(deviceCfg.pass) - 1);
            Serial.println("[Wi-Fi] 使用 arduino_secrets.h 預設設定。");
        }
    } else {
        Serial.println("[設定] 已從 Flash 載入裝置與 Wi-Fi 設定。");
    }

    if (strlen(deviceCfg.ssid) > 0 && tryConnectWiFi(deviceCfg.ssid, deviceCfg.pass)) {
        startRtspMode();
    } else {
        startAPMode();
    }
}

void loop() {
    handleWebClient();

    // AP 模式下藍燈慢閃提示等待配網
    if (isApMode) {
        unsigned long now = millis();
        if (now - lastBlinkMs >= 500) {
            lastBlinkMs = now;
            blinkState = !blinkState;
            digitalWrite(LED_B, blinkState ? HIGH : LOW);
        }
    } else {
        // 每 2 秒檢查錄影狀態，批次結束自動續錄下一批
        unsigned long now = millis();
        if (now - lastStatusCheckMs >= 2000) {
            lastStatusCheckMs = now;
            if (mp4Initialized && recordingEnabled && mp4.getRecordingState() == 0) {
                Serial.println("[錄影] 目前批次完成，自動啟動下一批循環錄影...");
                startRecordingBatch();
            }
        }
    }

    if (Serial.available() > 0) {
        char cmd = Serial.read();
        if (cmd == 's' || cmd == 'S') {
            printStatus();
        } else if (cmd == 'r' || cmd == 'R') {
            if (isApMode) {
                Serial.println("[提示] 目前為 AP 配網模式，請先透過網頁設定家用 Wi-Fi。");
            } else if (!mp4Initialized) {
                Serial.println("[錄影] 目前未啟用 SD 卡錄影（請先確認已插 FAT32 卡，並在網頁開啟「SD 卡循環錄影」）。");
            } else {
                recordingEnabled = !recordingEnabled;
                if (recordingEnabled) {
                    startRecordingBatch();
                } else {
                    mp4.end();
                    Serial.println("[錄影] 已手動停止錄影。");
                }
            }
        } else if (cmd == 'l' || cmd == 'L') {
            listSDCardFiles();
        } else if (cmd == 'w' || cmd == 'W') {
            Serial.println("[Wi-Fi] 清除已儲存的 Wi-Fi 設定，即將重開機進入 AP 配網模式...");
            clearWiFiInConfig(deviceCfg);
            delay(500);
            sys_reset();
        }
    }

    delay(10);
}
