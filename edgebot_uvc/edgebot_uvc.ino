/*
 * EdgeBot UVC - HUB 8735 ultra (WinsTec SM35B02 / Realtek RTL8735B)
 * Type-C 有線 USB 網路攝影機（UVC Webcam），適用於 Zoom / Teams / Google Meet / OBS
 *
 * 硬體接線提醒（HUB 8735 ultra 具有兩個 Type-C 連接埠）：
 *   1. USB / Debug 埠（CH340）：用於燒錄韌體與序列埠監控（115200 baud）
 *   2. OTG 埠：接上電腦後會被識別為標準免驅動 USB 攝影機（EdgeBot Webcam）
 *
 * 內建功能：
 *   - 標準 UVC 視訊輸出（最高 1080P，隨插即用）
 *   - 內建白光補光 LED（Pin 13 / PF10），支援低亮度自動補光與手動開關
 *   - 序列埠指令（透過 Debug 埠）：
 *       s : 顯示目前狀態（補光燈模式、亮度、AE Gain）
 *       a : 補光燈切換為「自動（低亮度補光）」
 *       o : 補光燈切換為「恆亮」
 *       f : 補光燈切換為「關閉」
 *       + : 提高補光燈亮度（25% / 50% / 75% / 100%）
 *       - : 降低補光燈亮度
 *
 * 注意：Arduino UVCD 函式庫僅提供 USB 視訊（UVC），不包含 USB 麥克風（UAC）。
 *       遠端會議時請將「攝影機」選為 EdgeBot Webcam，「麥克風」選用電腦或耳機麥克風。
 */

#include <CameraLED.h>

#include "StreamIO.h"
#include "VideoStream.h"
#include "UVCD.h"
#include "UVCD_pram.h"
#include "NNGestureDetection.h"
#include "VideoStreamOverlay.h"

extern "C" {
#include "isp_ctrl_api.h"
#include "FreeRTOS.h"
#include "task.h"
void register_uvc_ext_get_cb(void (*cb)(unsigned char *, unsigned short));
}

#include "skeleton_tracker.h"

// ================= 系統參數 =================
#define STREAM_CHANNEL        0
#define NN_CHANNEL            3
#define NN_WIDTH              192
#define NN_HEIGHT             192
#define CAMERA_LED_PIN        13          // HUB 8735 ultra 內建白光補光燈 (PF10)
#define UVC_DEVICE_NAME       "EdgeBot Webcam"

// 自動補光遲滯門檻（AE Gain 越高代表環境越暗）
#define AE_GAIN_ON_THRESHOLD  1500
#define AE_GAIN_OFF_THRESHOLD 900
#define LED_MIN_HOLD_MS       3000        // 亮燈後至少維持 3 秒避免閃爍
// ============================================

enum LedMode {
    LED_MODE_AUTO = 0,
    LED_MODE_ON   = 1,
    LED_MODE_OFF  = 2
};

VideoSetting stream_config(USB_UVCD_STREAM_PRESET);
VideoSetting configNN(NN_WIDTH, NN_HEIGHT, 10, VIDEO_RGB, 0);
Video camera_uvcd;
UVCD usb_uvcd(UVC_DEVICE_NAME);
StreamIO videoStreamer(1, 1);
StreamIO nnStreamer(1, 1);
SkeletonOnlyTracker skeletonTracker;
NNGestureDetection nnModelSelector; // 供 AmebaPro2 prebuild 打包 PalmDetection + HandLandmark 模型
CameraLED cameraLed;

static void onUvcExtGetHandSkeleton(unsigned char *buf, unsigned short len) {
    packHandSkeletonPacket((uint8_t *)buf, (uint16_t)len);
}

static const uint8_t HAND_BONE_LINKS[22][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 4},
    {5, 6}, {6, 7}, {7, 8},
    {9, 10}, {10, 11}, {11, 12},
    {13, 14}, {14, 15}, {15, 16},
    {17, 18}, {18, 19}, {19, 20},
    {0, 5}, {5, 9}, {9, 13}, {13, 17}, {0, 17}, {2, 5}
};

static const char *getGestureAsciiLabel(uint8_t gid) {
    switch (gid) {
        case GESTURE_FIST:      return "FIST";
        case GESTURE_THUMBS_UP: return "THUMBS UP";
        case GESTURE_ONE:       return "ONE";
        case GESTURE_PEACE:     return "PEACE (V)";
        case GESTURE_THREE:     return "THREE";
        case GESTURE_FOUR:      return "FOUR";
        case GESTURE_OPEN_PALM: return "OPEN PALM";
        case GESTURE_HAND:      return "HAND";
        default:                return "";
    }
}

static int clampInt(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void renderHandSkeletonOsd(int osdW, int osdH, bool active) {
    OSD.createBitmap(STREAM_CHANNEL, OSDLAYER0);
    OSD.createBitmap(STREAM_CHANNEL, OSDLAYER1);

    if (active) {
        int side = (osdW < osdH) ? osdW : osdH;
        int offX = (osdW - side) / 2;
        int offY = (osdH - side) / 2;
        int px[21];
        int py[21];
        int minX = osdW, minY = osdH, maxX = 0, maxY = 0;

        for (int i = 0; i < 21; i++) {
            px[i] = clampInt((int)lroundf(g_handState.x[i] * side) + offX, 0, osdW - 1);
            py[i] = clampInt((int)lroundf(g_handState.y[i] * side) + offY, 0, osdH - 1);
            if (px[i] < minX) minX = px[i];
            if (py[i] < minY) minY = py[i];
            if (px[i] > maxX) maxX = px[i];
            if (py[i] > maxY) maxY = py[i];
        }

        // 手掌/手部邊界框（含適度外擴）
        int pad = (side >= 1000) ? 24 : 16;
        minX = clampInt(minX - pad, 0, osdW - 1);
        minY = clampInt(minY - pad, 0, osdH - 1);
        maxX = clampInt(maxX + pad, 0, osdW - 1);
        maxY = clampInt(maxY + pad, 0, osdH - 1);
        int boxW = (side >= 1000) ? 4 : 3;
        int linkW = (side >= 1000) ? 5 : 3;
        int dotW = (side >= 1000) ? 12 : 8;

        OSD.drawRect(STREAM_CHANNEL, minX, minY, maxX, maxY, boxW, OSD_COLOR_GREEN, OSDLAYER0);

        const char *label = getGestureAsciiLabel(g_handState.gestureId);
        if (label[0] != '\0') {
            int textH = OSD.getTextHeight(STREAM_CHANNEL);
            int ty = (minY > textH + 4) ? (minY - textH - 4) : (maxY + 4);
            ty = clampInt(ty, 0, osdH - textH - 1);
            OSD.drawText(STREAM_CHANNEL, minX, ty, label, OSD_COLOR_YELLOW, OSDLAYER0);
        }

        // 22 條手部骨架連線
        for (int i = 0; i < 22; i++) {
            uint8_t a = HAND_BONE_LINKS[i][0];
            uint8_t b = HAND_BONE_LINKS[i][1];
            OSD.drawLine(STREAM_CHANNEL, px[a], py[a], px[b], py[b], linkW, OSD_COLOR_CYAN, OSDLAYER0);
        }

        // 21 個關鍵關節點
        for (int i = 0; i < 21; i++) {
            OSD.drawPoint(STREAM_CHANNEL, px[i], py[i], dotW, OSD_COLOR_RED, OSDLAYER1);
        }
    }

    OSD.update(STREAM_CHANNEL, OSDLAYER0);
    OSD.update(STREAM_CHANNEL, OSDLAYER1);
}

static volatile uint8_t ledMode = LED_MODE_AUTO;
static volatile uint8_t ledBrightness = 1; // 0:25%, 1:50%, 2:75%, 3:100%
static volatile bool ledCurrentlyOn = false;
static volatile int currentAeGain = 0;
static unsigned long ledTurnedOnMs = 0;

static int getLedPwmUs(uint8_t level) {
    switch (level) {
        case 0:  return 400;   // 25%
        case 1:  return 800;   // 50%
        case 2:  return 1200;  // 75%
        case 3:  return 1600;  // 100%
        default: return 800;
    }
}

static const char *getLedModeName(uint8_t mode) {
    switch (mode) {
        case LED_MODE_AUTO: return "AUTO (低亮度自動補光)";
        case LED_MODE_ON:   return "ON (恆亮)";
        case LED_MODE_OFF:  return "OFF (關閉)";
        default:            return "UNKNOWN";
    }
}

static void setLedOutput(bool on) {
    if (on == ledCurrentlyOn) {
        return;
    }
    ledCurrentlyOn = on;
    if (on) {
        cameraLed.writeMicroseconds(getLedPwmUs(ledBrightness));
        ledTurnedOnMs = millis();
    } else {
        cameraLed.writeMicroseconds(0);
    }
}

static void applyLedNow() {
    if (ledMode == LED_MODE_ON) {
        ledCurrentlyOn = false; // 強制更新 PWM 亮度
        setLedOutput(true);
    } else if (ledMode == LED_MODE_OFF) {
        setLedOutput(false);
    } else if (ledCurrentlyOn) {
        cameraLed.writeMicroseconds(getLedPwmUs(ledBrightness));
    }
}

extern struct uvc_format *uvc_format_ptr;

static const char *getUvcFormatName(int fmt) {
    switch (fmt) {
        case FORMAT_TYPE_YUY2:  return "YUY2/NV16";
        case FORMAT_TYPE_NV12:  return "NV12";
        case FORMAT_TYPE_MJPEG: return "MJPEG";
        case FORMAT_TYPE_H264:  return "H264";
        case FORMAT_TYPE_H265:  return "H265";
        default:                return "UNKNOWN";
    }
}

static void printStatus() {
    Serial.println();
    Serial.println("===== EdgeBot UVC Webcam 狀態 =====");
    Serial.print("裝置名稱   : ");
    Serial.println(UVC_DEVICE_NAME);
    if (uvc_format_ptr != NULL) {
        Serial.print("UVC 格式   : ");
        Serial.print(getUvcFormatName(uvc_format_ptr->format));
        Serial.print(" ");
        Serial.print(uvc_format_ptr->width);
        Serial.print("x");
        Serial.print(uvc_format_ptr->height);
        Serial.print("@");
        Serial.print(uvc_format_ptr->fps);
        Serial.print("fps (state=");
        Serial.print(uvc_format_ptr->state);
        Serial.println(")");
    }
    Serial.print("補光燈模式 : ");
    Serial.println(getLedModeName(ledMode));
    Serial.print("補光燈亮度 : ");
    Serial.print((ledBrightness + 1) * 25);
    Serial.println("%");
    Serial.print("目前亮燈   : ");
    Serial.println(ledCurrentlyOn ? "ON" : "OFF");
    Serial.print("ISP AE Gain: ");
    Serial.println(currentAeGain);
    Serial.print("NPU 骨架   : cb=");
    Serial.print(g_handState.cbCount);
    Serial.print(" seq=");
    Serial.print(g_handState.frameSeq);
    Serial.print(" gesture=");
    Serial.println(g_handState.gesture);
    Serial.println("指令: s=狀態 h=手部21點JSON a=自動補光 o=恆亮 f=關閉 +=加亮 -=調暗");
    Serial.println("===================================");
}

static void handleSerialCommand(char cmd) {
    switch (cmd) {
        case 's':
        case 'S':
            printStatus();
            break;
        case 'h':
        case 'H':
            Serial.println(buildHandSkeletonJson());
            break;
        case 'a':
        case 'A':
            ledMode = LED_MODE_AUTO;
            Serial.println("[LED] 已切換為：自動補光");
            break;
        case 'o':
        case 'O':
            ledMode = LED_MODE_ON;
            applyLedNow();
            Serial.println("[LED] 已切換為：恆亮");
            break;
        case 'f':
        case 'F':
            ledMode = LED_MODE_OFF;
            applyLedNow();
            Serial.println("[LED] 已切換為：關閉");
            break;
        case '+':
            if (ledBrightness < 3) {
                ledBrightness++;
            }
            applyLedNow();
            Serial.print("[LED] 亮度調整為 ");
            Serial.print((ledBrightness + 1) * 25);
            Serial.println("%");
            break;
        case '-':
            if (ledBrightness > 0) {
                ledBrightness--;
            }
            applyLedNow();
            Serial.print("[LED] 亮度調整為 ");
            Serial.print((ledBrightness + 1) * 25);
            Serial.println("%");
            break;
        case '\r':
        case '\n':
            break;
        default:
            Serial.println("[提示] 未知指令，輸入 s 查看可用指令");
            break;
    }
}

// 由於 usb_uvcd.begin() 會阻塞於無窮迴圈，將補光燈、OSD 骨架繪製與序列埠控制放在背景任務
static void controlTask(void *pvParameters) {
    (void)pvParameters;
    unsigned long lastCheckMs = 0;
    int lastFmt = -1, lastW = -1, lastH = -1, lastFps = -1, lastState = -1;
    uint32_t lastOsdSeq = 0;
    bool lastOsdActive = false;
    int osdW = MAX_W;
    int osdH = MAX_H;

    for (;;) {
        while (Serial.available() > 0) {
            handleSerialCommand((char)Serial.read());
        }

        if (uvc_format_ptr != NULL &&
            (uvc_format_ptr->format != lastFmt ||
             uvc_format_ptr->width != lastW ||
             uvc_format_ptr->height != lastH ||
             uvc_format_ptr->fps != lastFps ||
             uvc_format_ptr->state != lastState)) {
            bool resChanged = (uvc_format_ptr->width != lastW || uvc_format_ptr->height != lastH);
            lastFmt = uvc_format_ptr->format;
            lastW = uvc_format_ptr->width;
            lastH = uvc_format_ptr->height;
            lastFps = uvc_format_ptr->fps;
            lastState = uvc_format_ptr->state;
            if (lastW > 0 && lastH > 0) {
                osdW = lastW;
                osdH = lastH;
                if (resChanged) {
                    rts_osd_set_frame_size(STREAM_CHANNEL, osdW, osdH);
                    lastOsdActive = false;
                }
            }
            Serial.print("[UVC] 主機狀態變更 -> ");
            Serial.print(getUvcFormatName(lastFmt));
            Serial.print(" ");
            Serial.print(lastW);
            Serial.print("x");
            Serial.print(lastH);
            Serial.print("@");
            Serial.print(lastFps);
            Serial.print("fps state=");
            Serial.println(lastState);
        }

        unsigned long now = millis();
        bool handActive = g_handState.hasData && ((now - g_handState.updatedMs) < 900);
        if (handActive && g_handState.frameSeq != lastOsdSeq) {
            lastOsdSeq = g_handState.frameSeq;
            lastOsdActive = true;
            renderHandSkeletonOsd(osdW, osdH, true);
        } else if (!handActive && lastOsdActive) {
            lastOsdActive = false;
            renderHandSkeletonOsd(osdW, osdH, false);
        }

        if (now - lastCheckMs >= 500) {
            lastCheckMs = now;
            int aeGain = 0;
            isp_get_ae_gain(&aeGain);
            currentAeGain = aeGain;

            if (ledMode == LED_MODE_AUTO) {
                if (!ledCurrentlyOn && aeGain >= AE_GAIN_ON_THRESHOLD) {
                    setLedOutput(true);
                } else if (ledCurrentlyOn && aeGain <= AE_GAIN_OFF_THRESHOLD &&
                           (now - ledTurnedOnMs >= LED_MIN_HOLD_MS)) {
                    setLedOutput(false);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void setup() {
    Serial.begin(115200);
    delay(300);

    Serial.println();
    Serial.println("===========================================");
    Serial.println("  EdgeBot UVC Webcam (HUB 8735 ultra)");
    Serial.println("===========================================");
    Serial.println("請將電腦連接至開發板的 Type-C OTG 埠作為 Webcam 使用");

    // 初始化內建白光補光燈（Pin 13 / PF10）
    cameraLed.attach(CAMERA_LED_PIN);
    cameraLed.writeMicroseconds(0);

    // 讓編碼器解析度與 UVCD_pram.h 描述子（MAX_W x MAX_H）一致，
    // 避免 macOS VideoToolbox 因 JPEG 尺寸與 UVC 協商尺寸不符回傳 kVTParameterErr (-12902)
    stream_config._resolution = (MAX_W == 1280 && MAX_H == 720) ? VIDEO_HD : VIDEO_FHD;
    stream_config._w = MAX_W;
    stream_config._h = MAX_H;

    // 宣告使用 Palm Detection + Hand Landmark NPU 模型（AmebaPro2 prebuild 會據此打包 .nb 模型）
    nnModelSelector.modelSelect(GESTURE_DETECTION, NA_MODEL, NA_MODEL, NA_MODEL, NA_MODEL, NA_MODEL, DEFAULT_PALMDETECT, DEFAULT_HANDLANDMARK);

    // 設定相機視訊通道（Channel 0: USB UVC；Channel 3: RGB NPU 手部骨架）
    camera_uvcd.configVideoChannel(STREAM_CHANNEL, stream_config);
    camera_uvcd.configVideoChannel(NN_CHANNEL, configNN);
    camera_uvcd.videoInit();

    // macOS UVCAssistant 要求 Probe/Commit 回報的 dwMaxPayloadTransferSize
    // 不可為 0（否則會預設 3072，超過 Alt 1 Endpoint wMaxPacketSize=1000 而導致串流啟動失敗）
    probe.dwMaxPayloadTransferSize = 1000;
    commit.dwMaxPayloadTransferSize = 1000;

    // 設定 USB UVC 輸出
    usb_uvcd.configVideo(stream_config);

    // 註冊 UVC Extension Unit (Unit ID 3, CS 0x0A) GET_CUR 回呼，透過 OTG 傳送 21 點手部骨架
    register_uvc_ext_get_cb(onUvcExtGetHandSkeleton);

    // 串接相機 -> USB UVC
    videoStreamer.registerInput(camera_uvcd.getStream(STREAM_CHANNEL));
    videoStreamer.registerOutput(usb_uvcd);
    if (videoStreamer.begin() != 0) {
        Serial.println("[錯誤] StreamIO 串接失敗！");
    }

    // 啟動 NPU 手掌與 21 點骨架偵測（Channel 3 RGB -> PalmDetection -> HandLandmark）
    skeletonTracker.configVideo(configNN);
    skeletonTracker.begin();
    nnStreamer.registerInput(camera_uvcd.getStream(NN_CHANNEL));
    nnStreamer.setStackSize();
    nnStreamer.setTaskPriority();
    nnStreamer.registerOutput(skeletonTracker);
    if (nnStreamer.begin() != 0) {
        Serial.println("[錯誤] Skeleton StreamIO 串接失敗！");
    }

    // 啟動相機串流
    camera_uvcd.channelBegin(STREAM_CHANNEL);
    camera_uvcd.channelBegin(NN_CHANNEL);

    // 啟動 OSD 圖層（在 UVC 視訊畫面上繪製手掌邊界框、21 點骨架與手勢文字）
    OSD.configVideo(STREAM_CHANNEL, stream_config);
    OSD.configTextSize(STREAM_CHANNEL, 24, 48);
    OSD.begin();

    // 啟動背景控制任務（自動補光 + OSD 骨架繪製 + 序列埠指令）
    xTaskCreate(controlTask, "uvc_ctrl", 2048, NULL, tskIDLE_PRIORITY + 1, NULL);

    printStatus();
    Serial.println("[資訊] USB UVC 啟動中，等待主機連接...");

    // 啟動 USB UVCD（內部為無窮迴圈，處理主機解析度／格式協商）
    usb_uvcd.begin(camera_uvcd.getStream(STREAM_CHANNEL), videoStreamer.linker, STREAM_CHANNEL);
}

void loop() {
    delay(1000);
}
