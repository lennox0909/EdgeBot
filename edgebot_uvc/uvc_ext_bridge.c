#include "uvc/inc/usbd_uvc_desc.h"

void register_uvc_ext_get_cb(void (*cb)(unsigned char *, unsigned short)) {
    usbd_uvc_ext_get_cb((int)cb);
}
