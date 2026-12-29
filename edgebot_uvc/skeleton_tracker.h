#ifndef EDGEBOT_UVC_SKELETON_TRACKER_H
#define EDGEBOT_UVC_SKELETON_TRACKER_H

#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "VideoStream.h"

#ifdef __cplusplus
extern "C" {
#endif
#include "mmf2_module.h"
#include "module_vipnn.h"
#include "model_palm_detection.h"
#include "model_hand_landmark.h"
#include "siso_drv.h"
#include "avcodec.h"

extern int vipnn_control(void *p, int cmd, int arg);
#ifdef __cplusplus
}
#endif

enum HandGestureId : uint8_t {
    GESTURE_NONE      = 0,
    GESTURE_FIST      = 1,
    GESTURE_THUMBS_UP = 2,
    GESTURE_ONE       = 3,
    GESTURE_PEACE     = 4,
    GESTURE_THREE     = 5,
    GESTURE_FOUR      = 6,
    GESTURE_OPEN_PALM = 7,
    GESTURE_HAND      = 8
};

struct HandSkeletonState {
    volatile bool hasData;
    volatile uint32_t cbCount;
    volatile uint32_t frameSeq;
    volatile unsigned long updatedMs;
    volatile uint8_t gestureId;
    float x[21];
    float y[21];
    char gesture[32];
};

static HandSkeletonState g_handState = { false, 0, 0, 0, GESTURE_NONE, {0}, {0}, "等待手掌進入畫面" };
static nn_data_param_t g_skelPalmRoi = {0};
static nn_data_param_t g_skelLmRoi = {0};

static float clampFloat01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static uint8_t classifyHandGesture(const float x[21], const float y[21], char *outBuf, size_t outSize) {
    int up = 0;
    if (y[8] < y[6] - 0.02f) up++;
    if (y[12] < y[10] - 0.02f) up++;
    if (y[16] < y[14] - 0.02f) up++;
    if (y[20] < y[18] - 0.02f) up++;

    bool thumbOpen = fabsf(x[4] - x[9]) > fabsf(x[3] - x[9]) + 0.02f;

    uint8_t gid = GESTURE_HAND;
    const char *label = "偵測到手部";
    if (up == 0 && !thumbOpen)      { gid = GESTURE_FIST;      label = "握拳"; }
    else if (up == 0 && thumbOpen)  { gid = GESTURE_THUMBS_UP; label = "比讚"; }
    else if (up == 1)               { gid = GESTURE_ONE;       label = "比一 (食指)"; }
    else if (up == 2)               { gid = GESTURE_PEACE;     label = "比耶 (V)"; }
    else if (up == 3)               { gid = GESTURE_THREE;     label = "比三"; }
    else if (up == 4 && !thumbOpen) { gid = GESTURE_FOUR;      label = "比四"; }
    else if (up == 4 && thumbOpen)  { gid = GESTURE_OPEN_PALM; label = "張開手掌 (五指)"; }

    strncpy(outBuf, label, outSize - 1);
    outBuf[outSize - 1] = '\0';
    return gid;
}

static void onSkeletonLandmarkResult(void *p, void *img_param) {
    if (!p || !img_param) return;
    g_handState.cbCount++;

    vipnn_out_buf_t *out = (vipnn_out_buf_t *)p;
    handland_res_t *res = (handland_res_t *)&out->res[0];
    if (res->handedness == HANDEDNESS_NOTFOUND) {
        return;
    }

    float lmW = (float)g_skelLmRoi.img.width;
    float lmH = (float)g_skelLmRoi.img.height;
    if (lmW <= 0.0f || lmH <= 0.0f) return;

    float cx = lmW * 0.5f;
    float cy = lmH * 0.5f;
    float cos_theta = cosf(res->theta);
    float sin_theta = sinf(res->theta);
    float scale = (res->ratio > 0.0001f) ? (res->w / (lmW * 0.5f) / res->ratio) : 1.0f;

    float nx[21];
    float ny[21];

    for (int i = 0; i < 21; i++) {
        float px = res->landmark3d.pos[i].x;
        float py = res->landmark3d.pos[i].y;
        if (px < 0.0f) px = 0.0f;
        if (px > lmW) px = lmW;
        if (py < 0.0f) py = 0.0f;
        if (py > lmH) py = lmH;

        float dx = px - cx;
        float dy = py - cy;
        float rx = dx * cos_theta - dy * sin_theta + cx;
        float ry = dx * sin_theta + dy * cos_theta + cy;
        if (rx < 0.0f || ry < 0.0f) return;

        rx = rx * scale + res->offset_x;
        ry = ry * scale + res->offset_y;

        if (res->offset_x < 20) rx -= (20 - res->offset_x);
        if (res->offset_y < 20) ry -= (20 - res->offset_y);

        nx[i] = clampFloat01(rx / lmW);
        ny[i] = clampFloat01(ry / lmH);
    }

    for (int i = 0; i < 21; i++) {
        g_handState.x[i] = nx[i];
        g_handState.y[i] = ny[i];
    }
    g_handState.gestureId = classifyHandGesture(nx, ny, g_handState.gesture, sizeof(g_handState.gesture));
    g_handState.updatedMs = millis();
    g_handState.frameSeq++;
    g_handState.hasData = true;
}

class SkeletonOnlyTracker : public MMFModule {
public:
    SkeletonOnlyTracker() : _lmCtx(NULL), _sisoCtx(NULL), _confThresh(0.35f), _nmsThresh(0.3f) {}

    void configVideo(VideoSetting &config) {
        g_skelPalmRoi.img.width = config._w;
        g_skelPalmRoi.img.height = config._h;
        g_skelPalmRoi.img.rgb = 0;
        g_skelPalmRoi.img.roi.xmin = 0;
        g_skelPalmRoi.img.roi.xmax = config._w;
        g_skelPalmRoi.img.roi.ymin = 0;
        g_skelPalmRoi.img.roi.ymax = config._h;
        g_skelPalmRoi.codec_type = AV_CODEC_ID_RGB888;

        g_skelLmRoi.img.width = 224;
        g_skelLmRoi.img.height = 224;
        g_skelLmRoi.img.rgb = 0;
        g_skelLmRoi.img.roi.xmin = 0;
        g_skelLmRoi.img.roi.xmax = 224;
        g_skelLmRoi.img.roi.ymin = 0;
        g_skelLmRoi.img.roi.ymax = 224;
        g_skelLmRoi.codec_type = AV_CODEC_ID_NN_RAW;
    }

    void begin() {
        if (_p_mmf_context == NULL) {
            _p_mmf_context = mm_module_open(&vipnn_module);
        }
        if (_p_mmf_context == NULL) {
            Serial.println("[骨架] PalmDetection NPU 初始化失敗");
            return;
        }

        vipnn_control(_p_mmf_context->priv, CMD_VIPNN_SET_MODEL, (int)&palm_detection_fwfs);
        vipnn_control(_p_mmf_context->priv, CMD_VIPNN_SET_IN_PARAMS, (int)&g_skelPalmRoi);
        mm_module_ctrl(_p_mmf_context, CMD_VIPNN_SET_RES_SIZE, sizeof(palmdetect_res_t));
        mm_module_ctrl(_p_mmf_context, CMD_VIPNN_SET_RES_MAX_CNT, MAX_HAND_DETECT_NUM);
        mm_module_ctrl(_p_mmf_context, MM_CMD_SET_DATAGROUP, MM_GROUP_START);
        vipnn_control(_p_mmf_context->priv, CMD_VIPNN_SET_CONFIDENCE_THRES, (int)&_confThresh);
        vipnn_control(_p_mmf_context->priv, CMD_VIPNN_SET_NMS_THRES, (int)&_nmsThresh);
        mm_module_ctrl(_p_mmf_context, CMD_VIPNN_SET_OUTPUT, 1);
        mm_module_ctrl(_p_mmf_context, MM_CMD_SET_QUEUE_LEN, 1);
        mm_module_ctrl(_p_mmf_context, MM_CMD_INIT_QUEUE_ITEMS, MMQI_FLAG_STATIC);
        vipnn_control(_p_mmf_context->priv, CMD_VIPNN_APPLY, 0);

        if (_lmCtx == NULL) {
            _lmCtx = mm_module_open(&vipnn_module);
        }
        if (_lmCtx == NULL) {
            Serial.println("[骨架] HandLandmark NPU 初始化失敗");
            return;
        }
        if (_sisoCtx == NULL) {
            _sisoCtx = (void *)sisoCreate();
        }

        vipnn_control(_lmCtx->priv, CMD_VIPNN_SET_MODEL, (int)&hand_landmark_fwfs);
        mm_module_ctrl(_lmCtx, CMD_VIPNN_SET_IN_PARAMS, (int)&g_skelLmRoi);
        vipnn_control(_lmCtx->priv, CMD_VIPNN_SET_CASCADE, 2);
        vipnn_control(_lmCtx->priv, CMD_VIPNN_SET_OUTPUT, 1);
        mm_module_ctrl(_lmCtx, CMD_VIPNN_SET_RES_SIZE, sizeof(handland_res_t));
        mm_module_ctrl(_lmCtx, CMD_VIPNN_SET_RES_MAX_CNT, MAX_HAND_DETECT_NUM);
        mm_module_ctrl(_lmCtx, MM_CMD_SET_DATAGROUP, MM_GROUP_END);
        mm_module_ctrl(_lmCtx, MM_CMD_SET_QUEUE_LEN, 1);
        mm_module_ctrl(_lmCtx, MM_CMD_INIT_QUEUE_ITEMS, MMQI_FLAG_STATIC);
        mm_module_ctrl(_lmCtx, CMD_VIPNN_SET_DISPPOST, (int)onSkeletonLandmarkResult);
        vipnn_control(_lmCtx->priv, CMD_VIPNN_APPLY, 0);

        sisoRegIn(_sisoCtx, _p_mmf_context);
        sisoRegOut(_sisoCtx, _lmCtx);
        sisoStart(_sisoCtx);
    }

private:
    mm_context_t *_lmCtx;
    void *_sisoCtx;
    float _confThresh;
    float _nmsThresh;
};

static inline void writeBitsLE(uint8_t *dst, int bitPos, uint32_t value, int numBits) {
    for (int b = 0; b < numBits; b++) {
        if ((value >> b) & 1U) {
            int pos = bitPos + b;
            dst[pos >> 3] |= (uint8_t)(1U << (pos & 7));
        }
    }
}

/*
 * 將 21 點手部骨架打包為固定 64-byte UVC Extension Unit (XU) 控制封包：
 *   Byte 0..1  : Magic 'E', 'H' (0x45, 0x48)
 *   Byte 2     : flags (bit0 = detected, bit1 = hasData)
 *   Byte 3     : gestureId (0..8)
 *   Byte 4..5  : seq (uint16_t LE)
 *   Byte 6..7  : cbCount (uint16_t LE)
 *   Byte 8..60 : 21 點 (x10, y10) 各 10-bit (0..1023)，共 420 bits = 53 bytes
 *   Byte 61..62: reserved (0)
 *   Byte 63    : XOR checksum of bytes 0..62
 */
static void packHandSkeletonPacket(uint8_t *buf, uint16_t len) {
    if (!buf || len == 0) return;
    uint16_t clearLen = (len > 64) ? 64 : len;
    memset(buf, 0, clearLen);
    if (len < 64) return;

    unsigned long now = millis();
    bool active = g_handState.hasData && ((now - g_handState.updatedMs) < 900);
    uint16_t seq = (uint16_t)(g_handState.frameSeq & 0xFFFF);
    uint16_t cb  = (uint16_t)(g_handState.cbCount & 0xFFFF);

    buf[0] = 'E';
    buf[1] = 'H';
    buf[2] = (active ? 0x01 : 0x00) | (g_handState.hasData ? 0x02 : 0x00);
    buf[3] = active ? g_handState.gestureId : GESTURE_NONE;
    buf[4] = (uint8_t)(seq & 0xFF);
    buf[5] = (uint8_t)((seq >> 8) & 0xFF);
    buf[6] = (uint8_t)(cb & 0xFF);
    buf[7] = (uint8_t)((cb >> 8) & 0xFF);

    if (active) {
        int bitPos = 0;
        for (int i = 0; i < 21; i++) {
            uint32_t x10 = (uint32_t)lroundf(clampFloat01(g_handState.x[i]) * 1023.0f);
            uint32_t y10 = (uint32_t)lroundf(clampFloat01(g_handState.y[i]) * 1023.0f);
            if (x10 > 1023) x10 = 1023;
            if (y10 > 1023) y10 = 1023;
            writeBitsLE(buf + 8, bitPos, x10, 10);
            bitPos += 10;
            writeBitsLE(buf + 8, bitPos, y10, 10);
            bitPos += 10;
        }
    }

    uint8_t xsum = 0;
    for (int i = 0; i < 63; i++) {
        xsum ^= buf[i];
    }
    buf[63] = xsum;
}

static String buildHandSkeletonJson() {
    unsigned long now = millis();
    bool active = g_handState.hasData && ((now - g_handState.updatedMs) < 900);

    String json = "{\"detected\":";
    json += active ? "true" : "false";
    json += ",\"cb\":";
    json += String(g_handState.cbCount);
    json += ",\"seq\":";
    json += String(g_handState.frameSeq);
    json += ",\"gesture\":\"";
    json += active ? String(g_handState.gesture) : String("畫面中無手掌");
    json += "\",\"points\":[";

    if (active) {
        char pt[28];
        for (int i = 0; i < 21; i++) {
            if (i > 0) json += ",";
            snprintf(pt, sizeof(pt), "[%.3f,%.3f]", g_handState.x[i], g_handState.y[i]);
            json += pt;
        }
    }
    json += "]}";
    return json;
}

#endif
