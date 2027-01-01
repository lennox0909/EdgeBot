#ifndef AMB82_USBD_UAC_MIC_H
#define AMB82_USBD_UAC_MIC_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool usbd_uac_mic_begin(void);
void usbd_uac_ring_write(const uint8_t *data, uint32_t len);
uint8_t usbd_uac_is_streaming(void);
void usbd_uac_set_test_tone(uint8_t enable);
uint8_t usbd_uac_get_test_tone(void);
bool usbd_uac_poll_gain_change(uint8_t *out_mute, int16_t *out_vol_db_q8);
void usbd_uac_get_stats(uint32_t *tx_packets, uint32_t *mic_bytes, uint32_t *underruns);
void usbd_uac_get_debug(uint8_t *usb_status, uint32_t *desc_calls, uint32_t *setup_calls, uint32_t *set_cfg_calls, uint32_t *set_alt_calls);

#ifdef __cplusplus
}
#endif

#endif
