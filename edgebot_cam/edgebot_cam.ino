/*
 * EdgeBot - HUB 8735 ultra (WinsTec SM35B02 / Realtek RTL8735B)
 * 家用即時監視器（RTSP 串流＋SD 卡循環錄影＋mDNS＋低亮度自動補光燈＋AI 手勢辨識＋迷你網頁控制台）
 *
 * 功能特色：
 * 1. mDNS 零設定網址：連上家用 Wi-Fi 後直接瀏覽 http://edgebot.local/ 與 rtsp://edgebot.local:554
 * 2. 低亮度自動 LED 補光燈（HUB 8735 ultra 內建白光 LED，Pin 13 / PF10）：
 *    - 透過 ISP AE Gain 自動偵測環境亮度，支援「自動／恆亮／關閉」、4 段 PWM 亮度與 3 段靈敏度
 *    - 內建遲滯防閃爍機制，修改補光燈設定即時生效免重開機
 * 3. 端側 NPU 手勢辨識（PalmDetect + HandLandmark）：
 *    - 即時在 RTSP 畫面透過 OSD 繪製手部骨架與區域，並在控制台顯示偵測狀態
 * 4. 網頁控制台可設定：串流模式（影音／純影／純音）、畫質、音質、Wi-Fi 配網、SD 卡下載／刪除／FAT32 格式化
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <CameraLED.h>

#include "StreamIO.h"
#include "VideoStream.h"
#include "AudioStream.h"
#include "AudioEncoder.h"
#include "RTSP.h"
#include "MP4Recording.h"
#include "AmebaFatFS.h"
#include "NNGestureDetection.h"
#include "VideoStreamOverlay.h"

extern "C" {
#include "isp_ctrl_api.h"
}

#include "arduino_secrets.h"
#include "config_store.h"
#include "mdns_responder.h"
#include "skeleton_tracker.h"
#include "web_server.h"

// ================= 固定系統參數 =================
#define AP_SSID               "EdgeBot-Setup"
#define AP_PASS               "12345678"
#define AP_CHANNEL            "6"
#define WIFI_CONNECT_TIMEOUT  15000

#define VIDEO_CHANNEL         0
#define NN_CHANNEL            3
#define NN_WIDTH              192
#define NN_HEIGHT             192
#define AUDIO_MIC_TYPE        USE_AUDIO_LEFT_DMIC
#define CAMERA_LED_PIN        13               // HUB 8735 ultra 內建白光補光燈 (PF10)

#define RECORD_SEGMENT_SECS   60
#define RECORD_BATCH_COUNT    60
#define NTP_SERVER            "tw.pool.ntp.org"
#define NTP_TIMEZONE_OFFSET   28800            // UTC+8（台灣時間）
// ===============================================

bool isApMode = false;
bool sdCardReady = false;
bool recordingEnabled = false;
bool ledCurrentlyOn = false;
int currentAeGain = 0;
int lastHandCount = 0;
String lastGestureText = "等待偵測";
unsigned long lastGestureMs = 0;
DeviceConfig deviceCfg;
String apSsid = AP_SSID;

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, NTP_SERVER, NTP_TIMEZONE_OFFSET, 60000);
AmebaFatFS fs;
SimpleMDNSResponder mdns;
CameraLED cameraLed;

// 全域靜態配置，確保 VideoSetting / AudioSetting 內部未初始化欄位皆歸零
VideoSetting configV(VIDEO_CHANNEL);
VideoSetting configNN(NN_WIDTH, NN_HEIGHT, 10, VIDEO_RGB, 0);
AudioSetting configA(16000, 1, AUDIO_MIC_TYPE);
Audio audio;
AAC aac;
RTSP rtsp;
MP4Recording mp4;
NNGestureDetection gesturedetect;
SkeletonOnlyTracker skeletonTracker;

StreamIO *pAudioStreamer = NULL;
StreamIO *pMainStreamer = NULL;
StreamIO *pGestureStreamer = NULL;

uint32_t fallbackBatchIndex = 1;
unsigned long lastStatusCheckMs = 0;
unsigned long lastLightCheckMs = 0;
unsigned long ledTurnedOnMs = 0;

int getLedPwmUs(uint8_t bright) {
    switch (bright) {
        case LED_BRIGHT_25:  return 400;
        case LED_BRIGHT_75:  return 1200;
        case LED_BRIGHT_100: return 1600;
        case LED_BRIGHT_50:
        default:             return 800;
    }
}

void setCameraLedOutput(bool on) {
    ledCurrentlyOn = on;
    if (on) {
        cameraLed.writeMicroseconds(getLedPwmUs(deviceCfg.ledBrightness));
    } else {
        cameraLed.writeMicroseconds(0);
    }
}

void applyLedStateNow() {
    if (deviceCfg.ledMode == LED_MODE_ON) {
        setCameraLedOutput(true);
    } else if (deviceCfg.ledMode == LED_MODE_OFF) {
        setCameraLedOutput(false);
    } else {
        // AUTO 模式下若目前是亮著的，立即更新亮度 PWM
        if (ledCurrentlyOn) {
            setCameraLedOutput(true);
        }
    }
}

void updateAutoFillLight() {
    if (isApMode || deviceCfg.streamMode == STREAM_MODE_AUDIO_ONLY) {
        return;
    }

    int gain = 0;
    isp_get_ae_gain(&gain);
    currentAeGain = gain;

    if (deviceCfg.ledMode == LED_MODE_ON) {
        if (!ledCurrentlyOn) setCameraLedOutput(true);
        return;
    }
    if (deviceCfg.ledMode == LED_MODE_OFF) {
        if (ledCurrentlyOn) setCameraLedOutput(false);
        return;
    }

    // 低亮度自動補光（含遲滯門檻與 10 秒最短點亮防閃爍）
    int onThresh = 2500;
    int offThresh = 600;
    if (deviceCfg.ledSensitivity == LED_SENS_HIGH) {
        onThresh = 1500;
        offThresh = 450;
    } else if (deviceCfg.ledSensitivity == LED_SENS_LOW) {
        onThresh = 4500;
        offThresh = 900;
    }

    unsigned long now = millis();
    if (!ledCurrentlyOn && currentAeGain >= onThresh) {
        setCameraLedOutput(true);
        ledTurnedOnMs = now;
        Serial.print("[補光燈] 環境偏暗 (AE Gain=");
        Serial.print(currentAeGain);
        Serial.println(")，自動開啟白光補光燈");
    } else if (ledCurrentlyOn && currentAeGain <= offThresh && (now - ledTurnedOnMs >= 10000)) {
        setCameraLedOutput(false);
        Serial.print("[補光燈] 環境已恢復明亮 (AE Gain=");
        Serial.print(currentAeGain);
        Serial.println(")，自動關閉補光燈");
    }
}

void onGestureDetected(std::vector<GestureDetectionResult> results) {
    int cnt = (int)results.size();
    if (cnt <= 0) return;

    lastHandCount = cnt;
    lastGestureMs = millis();
    lastGestureText = "偵測到手部動作";
}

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

uint8_t getDMicBoostEnum(uint8_t b) {
    if (b == MIC_BOOST_12DB) return DMIC_BOOST_12DB;
    if (b == MIC_BOOST_36DB) return DMIC_BOOST_36DB;
    return DMIC_BOOST_24DB;
}

String makeBatchFileName() {
    timeClient.update();
    int year = timeClient.getYear();
    if (year >= 2024) {
        char buf[40];
        snprintf(
            buf,
            sizeof(buf),
            "EdgeBot_%04d%02d%02d_%02d%02d%02d",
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
    snprintf(buf, sizeof(buf), "EdgeBot_batch_%04lu", (unsigned long)fallbackBatchIndex++);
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

    if (sdCardReady && mp4.getRecordingState()) {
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
    Serial.println("  EdgeBot 系統狀態 (HUB 8735 ultra)");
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
        Serial.println("  目前模式   : 家用監視器 (STA)");
        Serial.print("  Wi-Fi SSID : ");
        Serial.println(deviceCfg.ssid);
        Serial.print("  mDNS 控制台: http://");
        Serial.print(deviceCfg.hostname);
        Serial.println(".local");
        Serial.print("  IP 控制台  : http://");
        Serial.println(ip);
        if (deviceCfg.streamMode == STREAM_MODE_SKELETON_ONLY) {
            Serial.print("  骨架畫面   : http://");
            Serial.print(deviceCfg.hostname);
            Serial.println(".local/skeleton");
            Serial.print("  座標 API   : http://");
            Serial.print(deviceCfg.hostname);
            Serial.println(".local/api/hand");
        } else {
            Serial.print("  RTSP 網址  : rtsp://");
            Serial.print(deviceCfg.hostname);
            Serial.print(".local:");
            Serial.println(rtsp.getPort());
        }
        Serial.print("  串流設定   : ");
        Serial.println(streamModeLabel(deviceCfg.streamMode));
        Serial.print("  補光燈     : ");
        Serial.print(ledModeLabel(deviceCfg.ledMode));
        Serial.print(" / ");
        Serial.print(ledCurrentlyOn ? "開啟" : "關閉");
        Serial.print(" (AE Gain=");
        Serial.print(currentAeGain);
        Serial.println(")");
        Serial.print("  手勢辨識   : ");
        Serial.println((deviceCfg.gestureEnable && deviceCfg.streamMode != STREAM_MODE_AUDIO_ONLY) ? "開啟 (NPU + OSD)" : "關閉");
        Serial.print("  SD 卡狀態  : ");
        Serial.println(sdCardReady ? "已就緒 (FAT32)" : "未偵測到或非 FAT32（可透過管理網頁格式化）");
        Serial.print("  錄影狀態   : ");
        Serial.println((sdCardReady && mp4.getRecordingState()) ? "錄影中" : "待機");
    }
    Serial.println("  指令提示   : [s] 狀態  [r] 開關錄影  [l] SD檔案  [w] 清除Wi-Fi進配網");
    Serial.println("=========================================");
}

bool tryConnectWiFi(const char *ssid, const char *pass) {
    if (strlen(ssid) == 0) return false;

    WiFi.setHostname(deviceCfg.hostname);
    Serial.print("[Wi-Fi] 嘗試連線至 ");
    Serial.println(ssid);

    char ssidBuf[64];
    char passBuf[64];
    strncpy(ssidBuf, ssid, sizeof(ssidBuf) - 1);
    ssidBuf[sizeof(ssidBuf) - 1] = '\0';
    strncpy(passBuf, pass, sizeof(passBuf) - 1);
    passBuf[sizeof(passBuf) - 1] = '\0';

    unsigned long startMs = millis();
    int status = WL_IDLE_STATUS;
    while (status != WL_CONNECTED && (millis() - startMs < WIFI_CONNECT_TIMEOUT)) {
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
        Serial.print("[Wi-Fi] 連線成功！IP: ");
        Serial.println(WiFi.localIP());
        return true;
    }

    Serial.println("[Wi-Fi] 連線逾時，將切換至 AP 配網模式。");
    return false;
}

void startAPMode() {
    isApMode = true;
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

void startMonitorMode() {
    isApMode = false;

    // 1. 啟動 mDNS、管理網頁與 NTP 校時
    mdns.begin(String(deviceCfg.hostname), WiFi.localIP());
    webServer.begin();
    Serial.println("[啟動] 迷你管理網頁伺服器已啟動 (Port 80)");

    timeClient.begin();
    timeClient.forceUpdate();

    // 模式 3：只串流手掌骨架（僅內部啟動攝影機餵給 NPU，不開 RTSP、不傳真實畫面）
    if (deviceCfg.streamMode == STREAM_MODE_SKELETON_ONLY) {
        Serial.println("[啟動] 進入「只串流手掌骨架」隱私模式（僅內部 Channel 3 192x192 RGB -> NPU）...");
        // RTL8735B VOE 管線需同步初始化 Channel 0 才會驅動 Channel 3 RGB 輸出，但完全不接 RTSP/MP4
        applyVideoQuality(configV, VIDEO_QUAL_480P_ECO);
        Camera.configVideoChannel(VIDEO_CHANNEL, configV);
        Camera.configVideoChannel(NN_CHANNEL, configNN);
        Camera.videoInit();

        skeletonTracker.configVideo(configNN);
        skeletonTracker.begin();

        pGestureStreamer = new StreamIO(1, 1);
        pGestureStreamer->registerInput(Camera.getStream(NN_CHANNEL));
        pGestureStreamer->setStackSize();
        pGestureStreamer->setTaskPriority();
        pGestureStreamer->registerOutput(skeletonTracker);
        if (pGestureStreamer->begin() != 0) {
            Serial.println("[錯誤] Skeleton StreamIO 啟動失敗");
        }
        Camera.channelBegin(VIDEO_CHANNEL);
        Camera.channelBegin(NN_CHANNEL);

        sdCardReady = fs.begin();
        recordingEnabled = false;
        applyLedStateNow();
        delay(500);
        printStatus();
        return;
    }

    bool enableVideo = (deviceCfg.streamMode != STREAM_MODE_AUDIO_ONLY);
    bool enableAudio = (deviceCfg.streamMode != STREAM_MODE_VIDEO_ONLY);
    bool enableGesture = (enableVideo && deviceCfg.gestureEnable);

    // 2. 初始化攝影機（含手勢辨識 RGB NN 通道）
    if (enableVideo) {
        Serial.println("[啟動] 初始化攝影機...");
        applyVideoQuality(configV, deviceCfg.videoQuality);
        Camera.configVideoChannel(VIDEO_CHANNEL, configV);
        if (enableGesture) {
            Camera.configVideoChannel(NN_CHANNEL, configNN);
        }
        Camera.videoInit();
        rtsp.configVideo(configV);
    }

    // 3. 初始化數位麥克風與 AAC
    if (enableAudio) {
        Serial.println("[啟動] 初始化數位麥克風與 AAC...");
        applyAudioQuality(configA, deviceCfg.audioQuality);
        audio.configAudio(configA);
        audio.setDMicBoost(getDMicBoostEnum(deviceCfg.micBoost));
        audio.begin();
        aac.configAudio(configA);
        aac.begin();
        rtsp.configAudio(configA, CODEC_AAC);

        pAudioStreamer = new StreamIO(1, 1);
        pAudioStreamer->registerInput(audio);
        pAudioStreamer->registerOutput(aac);
        if (pAudioStreamer->begin() != 0) {
            Serial.println("[錯誤] Audio StreamIO 啟動失敗");
        }
    }

    // 4. 啟動 RTSP
    rtsp.begin();
    Serial.println("[啟動] RTSP 串流伺服器已啟動 (Port 554)");

    // 5. 初始化手勢辨識 NPU 模型（PalmDetect + HandLandmark）
    if (enableGesture) {
        Serial.println("[啟動] 初始化 AI 手勢辨識 (NPU)...");
        gesturedetect.configVideo(configNN);
        gesturedetect.configThreshold(0.35, 0.3);
        gesturedetect.modelSelect(GESTURE_DETECTION, NA_MODEL, NA_MODEL, NA_MODEL, NA_MODEL, NA_MODEL, DEFAULT_PALMDETECT, DEFAULT_HANDLANDMARK);
        gesturedetect.setResultCallback(onGestureDetected);
        gesturedetect.begin();
    }

    // 6. 偵測 MicroSD 卡（FAT32）
    if (fs.begin()) {
        sdCardReady = true;
        recordingEnabled = true;
        Serial.println("[SD卡] 偵測成功，啟用分段循環錄影。");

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
        sdCardReady = false;
        recordingEnabled = false;
        Serial.println("[警告] 無法掛載 MicroSD 卡，自動切換為純 RTSP 模式（可從網頁格式化 SD 卡）。");
    }

    // 7. 建立主串流管線
    if (enableVideo && enableAudio) {
        if (sdCardReady) {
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
        if (sdCardReady) {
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

    // 8. 啟動攝影機主頻道、手勢辨識管線與 OSD 繪製
    if (enableVideo) {
        Camera.channelBegin(VIDEO_CHANNEL);
    }

    if (enableGesture) {
        pGestureStreamer = new StreamIO(1, 1);
        pGestureStreamer->registerInput(Camera.getStream(NN_CHANNEL));
        pGestureStreamer->setStackSize();
        pGestureStreamer->setTaskPriority();
        pGestureStreamer->registerOutput(gesturedetect);
        if (pGestureStreamer->begin() != 0) {
            Serial.println("[錯誤] Gesture StreamIO 啟動失敗");
        }
        Camera.channelBegin(NN_CHANNEL);

        OSD.configVideo(VIDEO_CHANNEL, configV);
        OSD.configTextSize(VIDEO_CHANNEL, 16, 32);
        OSD.begin();
        gesturedetect.drawHandRegion();
        Serial.println("[啟動] AI 手勢辨識與 RTSP OSD 骨架繪製已啟動");
    }

    if (sdCardReady && recordingEnabled) {
        startRecordingBatch();
    }

    applyLedStateNow();
    delay(1000);
    printStatus();
}

void setup() {
    Serial.begin(115200);
    delay(1500);

    // 初始化內建白光補光燈（預設先熄滅）
    cameraLed.attach(CAMERA_LED_PIN, 1, 2000);
    cameraLed.writeMicroseconds(0);

    Serial.println("=========================================");
    Serial.println("  EdgeBot 啟動中 (HUB 8735 ultra)");
    Serial.println("=========================================");

    bool loaded = loadDeviceConfig(deviceCfg);
    if (!loaded || strlen(deviceCfg.ssid) == 0) {
        String fallbackSsid = String(SECRET_SSID);
        if (fallbackSsid.length() > 0 && fallbackSsid != "YOUR_WIFI_SSID" && fallbackSsid != "你的Wi-Fi名稱") {
            strncpy(deviceCfg.ssid, fallbackSsid.c_str(), sizeof(deviceCfg.ssid) - 1);
            strncpy(deviceCfg.pass, String(SECRET_PASS).c_str(), sizeof(deviceCfg.pass) - 1);
            Serial.println("[Wi-Fi] 使用 arduino_secrets.h 預設設定。");
        }
    } else {
        Serial.println("[設定] 已從 Flash 載入裝置與 Wi-Fi 設定。");
    }

    if (strlen(deviceCfg.ssid) > 0 && tryConnectWiFi(deviceCfg.ssid, deviceCfg.pass)) {
        startMonitorMode();
    } else {
        startAPMode();
    }
}

void loop() {
    // 處理迷你網頁伺服器連線（mDNS 已獨立於 FreeRTOS 背景 Task 運行）
    handleWebClient();

    // 處理序列埠互動指令
    if (Serial.available() > 0) {
        char cmd = Serial.read();
        if (cmd == 's' || cmd == 'S') {
            printStatus();
        } else if (cmd == 'r' || cmd == 'R') {
            if (isApMode) {
                Serial.println("[提示] 目前為 AP 配網模式，請先透過網頁設定家用 Wi-Fi。");
            } else if (!sdCardReady) {
                Serial.println("[錄影] 尚未偵測到 FAT32 MicroSD 卡，可透過管理網頁進行格式化。");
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

    if (!isApMode) {
        unsigned long now = millis();

        // 每 1.5 秒檢查環境亮度（AE Gain）並控制自動補光燈
        if (now - lastLightCheckMs >= 1500) {
            lastLightCheckMs = now;
            updateAutoFillLight();
        }

        // 每 2 秒檢查錄影批次狀態，自動續錄下一批
        if (now - lastStatusCheckMs >= 2000) {
            lastStatusCheckMs = now;
            if (sdCardReady && recordingEnabled && mp4.getRecordingState() == 0) {
                Serial.println("[錄影] 目前批次完成，自動啟動下一批循環錄影...");
                startRecordingBatch();
            }
        }
    }

    delay(10);
}
