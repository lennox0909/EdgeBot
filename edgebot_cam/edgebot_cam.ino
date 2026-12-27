/*
 * EdgeBot - WinsTec SM35B02 (Realtek RTL8735B / AmebaPro2)
 * 即時監視器（RTSP 影音串流）＋ SD 卡連續分段循環錄影（MP4）
 *
 * 功能特色：
 * 1. 1080P 30fps H.264 硬體編碼 + AAC 音訊編碼
 * 2. 透過 StreamIO MIMO 同時輸出到：
 *    - RTSP 即時串流（可用 VLC / IINA / FFplay 觀看）
 *    - MicroSD 卡連續分段循環錄影（每段 60 秒一個 MP4）
 * 3. 支援 NTP 校時（台灣時間 UTC+8），自動以時間命名錄影批次
 * 4. 序列埠互動指令：
 *    - 輸入 's'：顯示系統狀態（IP、RTSP 網址、錄影狀態）
 *    - 輸入 'r'：手動切換開始／停止錄影
 *    - 輸入 'l'：列出 SD 卡根目錄錄影檔案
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

// ================= 使用者可調參數 =================
#define VIDEO_CHANNEL         0                // 0: 1920x1080 30FPS H.264, 1: 1280x720 30FPS H.264
#define VIDEO_BITRATE         (2 * 1024 * 1024) // 2 Mbps（兼顧畫質、Wi-Fi RTSP 順暢度與 SD 卡空間）

// 麥克風設定（HUB 8735 ultra 內建數位 PDM 麥克風）
// 可選：USE_AUDIO_RIGHT_DMIC / USE_AUDIO_LEFT_DMIC / USE_AUDIO_AMIC
#define AUDIO_SAMPLE_RATE     16000
#define AUDIO_MIC_TYPE        USE_AUDIO_LEFT_DMIC

#define RECORD_SEGMENT_SECS   60               // 每個 MP4 分段錄影長度（秒）
#define RECORD_BATCH_COUNT    60               // 每批次連續錄製段數（60段 × 60秒 = 1小時後自動換新時間戳記）
#define NTP_SERVER            "tw.pool.ntp.org"
#define NTP_TIMEZONE_OFFSET   28800            // UTC+8（台灣時間）
// ==================================================

char ssid[] = SECRET_SSID;
char pass[] = SECRET_PASS;

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, NTP_SERVER, NTP_TIMEZONE_OFFSET, 60000);
AmebaFatFS fs;

VideoSetting configV(VIDEO_CHANNEL);
AudioSetting configA(AUDIO_SAMPLE_RATE, 1, AUDIO_MIC_TYPE);
Audio audio;
AAC aac;
RTSP rtsp;
MP4Recording mp4;

StreamIO audioStreamer(1, 1);     // Audio -> AAC
StreamIO avMixStreamer(2, 2);     // (Video + AAC) -> (RTSP + MP4)（有 SD 卡時）
StreamIO avRtspOnlyStreamer(2, 1); // (Video + AAC) -> (RTSP)（無 SD 卡降級模式）

bool sdCardReady = false;
bool recordingEnabled = false;
uint32_t fallbackBatchIndex = 1;
unsigned long lastStatusCheckMs = 0;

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

void listSDCardFiles() {
    if (!fs.begin()) {
        Serial.println("[SD卡] 無法掛載 MicroSD 卡，請確認卡片已插入且為 FAT32/exFAT 格式。");
        return;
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
    fs.end();
}

void printStatus() {
    IPAddress ip = WiFi.localIP();
    Serial.println();
    Serial.println("=========================================");
    Serial.println("  EdgeBot 即時監視器與 SD 錄影狀態");
    Serial.println("=========================================");
    Serial.print("  Wi-Fi SSID : ");
    Serial.println(ssid);
    Serial.print("  IP 位址    : ");
    Serial.println(ip);
    Serial.print("  RTSP 網址  : rtsp://");
    Serial.print(ip);
    Serial.print(":");
    Serial.println(rtsp.getPort());
    Serial.print("  SD 卡狀態  : ");
    Serial.println(sdCardReady ? "已就緒 (FAT32)" : "未偵測到或格式非 FAT32（目前為純 RTSP 模式）");
    Serial.print("  錄影開關   : ");
    Serial.println(recordingEnabled ? "開啟 (自動循環分段)" : "已停止");
    Serial.print("  錄影狀態   : ");
    Serial.println((sdCardReady && mp4.getRecordingState()) ? "錄影中" : "待機");
    if (sdCardReady) {
        Serial.print("  目前檔名   : ");
        Serial.println(mp4.getRecordingFileName());
    }
    Serial.println("  指令提示   : [s] 狀態  [r] 開始/停止錄影  [l] 列出SD卡檔案");
    Serial.println("=========================================");
}

void connectWiFi() {
    int status = WL_IDLE_STATUS;
    Serial.print("[Wi-Fi] 正在連線至 ");
    Serial.println(ssid);

    while (status != WL_CONNECTED) {
        status = WiFi.begin(ssid, pass);
        delay(2000);
        Serial.print(".");
    }
    Serial.println();
    Serial.print("[Wi-Fi] 連線成功！IP: ");
    Serial.println(WiFi.localIP());
}

void setup() {
    Serial.begin(115200);
    delay(1500);

    Serial.println("=========================================");
    Serial.println("  EdgeBot 啟動中 (WinsTec SM35B02)");
    Serial.println("=========================================");

    // 1. 連線 Wi-Fi 與初始化 NTP 校時
    connectWiFi();
    timeClient.begin();
    for (int i = 0; i < 3; i++) {
        if (timeClient.forceUpdate()) {
            break;
        }
        delay(500);
    }

    // 2. 初始化攝影機（H.264 硬體編碼）
    configV.setBitrate(VIDEO_BITRATE);
    Camera.configVideoChannel(VIDEO_CHANNEL, configV);
    Camera.videoInit();

    // 3. 初始化麥克風與 AAC 音訊編碼
    audio.configAudio(configA);
#if (AUDIO_MIC_TYPE == USE_AUDIO_AMIC)
    audio.setAMicBoost(MIC_30DB);
#else
    audio.setDMicBoost(DMIC_BOOST_24DB);
#endif
    audio.begin();
    aac.configAudio(configA);
    aac.begin();

    // 4. 設定 RTSP 即時串流（影像 + AAC 音訊）
    rtsp.configVideo(configV);
    rtsp.configAudio(configA, CODEC_AAC);
    rtsp.begin();

    // 5. 偵測 MicroSD 卡（需為 FAT32 格式）
    if (fs.begin()) {
        sdCardReady = true;
        recordingEnabled = true;
        fs.end();
        Serial.println("[SD卡] 偵測成功，啟用 RTSP 即時串流 + SD 卡循環錄影模式。");
    } else {
        sdCardReady = false;
        recordingEnabled = false;
        Serial.println("[警告] 無法掛載 MicroSD 卡（未插卡、接觸不良或非 FAT32 格式）。");
        Serial.println("[警告] 自動切換為「純 RTSP 即時監視模式」；插好 FAT32 SD 卡後按 Reset 即可錄影。");
    }

    // 6. 建立串流管線：Audio -> AAC
    audioStreamer.registerInput(audio);
    audioStreamer.registerOutput(aac);
    if (audioStreamer.begin() != 0) {
        Serial.println("[錯誤] Audio StreamIO 啟動失敗");
    }

    if (sdCardReady) {
        // 設定 SD 卡 MP4 連續分段循環錄影（影像 + AAC 音訊）
        mp4.configVideo(configV);
        mp4.configAudio(configA, CODEC_AAC);
        mp4.setRecordingDuration(RECORD_SEGMENT_SECS);
        mp4.setRecordingFileCount(RECORD_BATCH_COUNT);
        mp4.setLoopRecording(1);
        mp4.setRecordingDataType(STORAGE_ALL);

        // (Video + AAC) -> (RTSP + MP4)
        avMixStreamer.registerInput1(Camera.getStream(VIDEO_CHANNEL));
        avMixStreamer.registerInput2(aac);
        avMixStreamer.registerOutput1(rtsp);
        avMixStreamer.registerOutput2(mp4);
        if (avMixStreamer.begin() != 0) {
            Serial.println("[錯誤] AV Mix StreamIO 啟動失敗");
        }
    } else {
        // (Video + AAC) -> (RTSP only)
        avRtspOnlyStreamer.registerInput1(Camera.getStream(VIDEO_CHANNEL));
        avRtspOnlyStreamer.registerInput2(aac);
        avRtspOnlyStreamer.registerOutput(rtsp);
        if (avRtspOnlyStreamer.begin() != 0) {
            Serial.println("[錯誤] AV RTSP-only StreamIO 啟動失敗");
        }
    }

    // 7. 啟動影像串流與 SD 卡錄影
    Camera.channelBegin(VIDEO_CHANNEL);
    if (sdCardReady && recordingEnabled) {
        startRecordingBatch();
    }

    delay(1000);
    printStatus();
}

void loop() {
    // 處理序列埠互動指令
    if (Serial.available() > 0) {
        char cmd = Serial.read();
        if (cmd == 's' || cmd == 'S') {
            printStatus();
        } else if (cmd == 'r' || cmd == 'R') {
            if (!sdCardReady) {
                Serial.println("[錄影] 尚未偵測到 FAT32 MicroSD 卡，請插卡後按 Reset 重啟。");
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
        }
    }

    // 每 2 秒檢查錄影狀態：若單一批次結束且錄影仍為開啟，自動開始下一批（帶最新時間戳記）
    unsigned long now = millis();
    if (now - lastStatusCheckMs >= 2000) {
        lastStatusCheckMs = now;
        if (sdCardReady && recordingEnabled && mp4.getRecordingState() == 0) {
            Serial.println("[錄影] 目前批次完成，自動啟動下一批循環錄影...");
            startRecordingBatch();
        }
    }

    delay(50);
}
