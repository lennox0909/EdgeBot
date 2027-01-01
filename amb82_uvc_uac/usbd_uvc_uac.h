#ifndef AMB82_USBD_UVC_UAC_H
#define AMB82_USBD_UVC_UAC_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool usbd_uvc_uac_begin(void);

// UAC 1.0 音訊介面（48 kHz / 16-bit / Mono PCM + Feature Unit 增益／靜音控制）
void usbd_uac_ring_write(const uint8_t *data, uint32_t len);
uint8_t usbd_uac_is_streaming(void);
void usbd_uac_set_test_tone(uint8_t enable);
uint8_t usbd_uac_get_test_tone(void);
bool usbd_uac_poll_gain_change(uint8_t *out_mute, int16_t *out_vol_db_q8);

// UVC 1.1 影像介面（640x480 MJPEG Bulk）
uint8_t usbd_uvc_is_streaming(void);
uint8_t usbd_uvc_is_frame_busy(void);
bool usbd_uvc_submit_frame(const uint8_t *jpeg_data, uint32_t jpeg_len);

// 狀態與除錯統計
void usbd_uvc_uac_get_stats(
    uint8_t *usb_status,
    uint32_t *uvc_frames,
    uint32_t *uvc_packets,
    uint32_t *uac_packets,
    uint32_t *uac_mic_bytes,
    uint32_t *uac_underruns
);

#ifdef __cplusplus
}
#endif

#endif
