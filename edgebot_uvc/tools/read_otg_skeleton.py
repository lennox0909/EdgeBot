#!/usr/bin/env python3
"""
透過單條 Type-C OTG 線（UVC Extension Unit Control Transfer）即時讀取
EdgeBot Webcam (HUB 8735 ultra) 的 NPU 21 點手部骨架座標。

用法：
  python3 edgebot_uvc/tools/read_otg_skeleton.py [--hz 20] [--count 0]
"""

import argparse
import ctypes
import glob
import os
import sys
import time

VID = 0x1D6B
PID = 0x0102
XU_UNIT_ID = 0x03
XU_CS_VENDOR_CMD = 0x0A
UVC_GET_CUR = 0x81

GESTURE_NAMES = {
    0: "無手掌",
    1: "握拳",
    2: "比讚",
    3: "比一 (食指)",
    4: "比耶 (V)",
    5: "比三",
    6: "比四",
    7: "張開手掌 (五指)",
    8: "偵測到手部",
}


def find_libusb():
    candidates = [
        "/opt/homebrew/lib/libusb-1.0.dylib",
        "/usr/local/lib/libusb-1.0.dylib",
        "libusb-1.0.so.0",
        "libusb-1.0.dylib",
    ] + glob.glob("/opt/homebrew/Cellar/libusb/*/lib/libusb-1.0.dylib")
    for p in candidates:
        if os.path.exists(p):
            return ctypes.CDLL(p)
    return ctypes.CDLL("libusb-1.0.dylib")


def read_bits_le(data: bytes, bit_pos: int, num_bits: int) -> int:
    val = 0
    for b in range(num_bits):
        pos = bit_pos + b
        if (data[pos >> 3] >> (pos & 7)) & 1:
            val |= 1 << b
    return val


def parse_packet(raw: bytes):
    if len(raw) != 64:
        return None, f"unexpected length {len(raw)}"
    if raw[0:2] != b"EH":
        return None, f"bad magic {raw[0:2]!r}"
    xsum = 0
    for b in raw[:63]:
        xsum ^= b
    if xsum != raw[63]:
        return None, f"checksum mismatch (got {raw[63]:02x}, want {xsum:02x})"

    flags = raw[2]
    detected = bool(flags & 0x01)
    gesture_id = raw[3]
    seq = raw[4] | (raw[5] << 8)
    cb_count = raw[6] | (raw[7] << 8)

    points = []
    if detected:
        bit_pos = 0
        payload = raw[8:61]
        for _ in range(21):
            x10 = read_bits_le(payload, bit_pos, 10)
            bit_pos += 10
            y10 = read_bits_le(payload, bit_pos, 10)
            bit_pos += 10
            points.append((round(x10 / 1023.0, 3), round(y10 / 1023.0, 3)))

    return {
        "detected": detected,
        "gesture_id": gesture_id,
        "gesture": GESTURE_NAMES.get(gesture_id, f"UNKNOWN({gesture_id})"),
        "seq": seq,
        "cb": cb_count,
        "points": points,
    }, None


def main():
    parser = argparse.ArgumentParser(description="Read 21-point hand skeleton over OTG UVC XU")
    parser.add_argument("--hz", type=float, default=15.0, help="Polling rate in Hz (default: 15)")
    parser.add_argument("--count", type=int, default=0, help="Number of reads (0 = infinite)")
    args = parser.parse_args()

    lib = find_libusb()
    lib.libusb_init.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
    lib.libusb_open_device_with_vid_pid.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_uint16]
    lib.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
    lib.libusb_close.argtypes = [ctypes.c_void_p]
    lib.libusb_exit.argtypes = [ctypes.c_void_p]
    lib.libusb_error_name.argtypes = [ctypes.c_int]
    lib.libusb_error_name.restype = ctypes.c_char_p
    lib.libusb_control_transfer.argtypes = [
        ctypes.c_void_p, ctypes.c_uint8, ctypes.c_uint8,
        ctypes.c_uint16, ctypes.c_uint16, ctypes.c_char_p, ctypes.c_uint16, ctypes.c_uint,
    ]
    lib.libusb_control_transfer.restype = ctypes.c_int

    ctx = ctypes.c_void_p()
    if lib.libusb_init(ctypes.byref(ctx)) != 0:
        print("libusb_init failed", file=sys.stderr)
        sys.exit(1)

    dev = lib.libusb_open_device_with_vid_pid(ctx, VID, PID)
    if not dev:
        print(f"找不到 EdgeBot Webcam (VID=0x{VID:04x}, PID=0x{PID:04x})，請確認 OTG 線已連接。", file=sys.stderr)
        lib.libusb_exit(ctx)
        sys.exit(1)

    buf = ctypes.create_string_buffer(64)
    w_value = XU_CS_VENDOR_CMD << 8
    w_index = XU_UNIT_ID << 8
    interval = 1.0 / max(args.hz, 0.5)
    n = 0

    try:
        while args.count == 0 or n < args.count:
            t0 = time.monotonic()
            ret = lib.libusb_control_transfer(dev, 0xA1, UVC_GET_CUR, w_value, w_index, buf, 64, 1000)
            dt_ms = (time.monotonic() - t0) * 1000.0
            n += 1
            if ret < 0:
                err = lib.libusb_error_name(ret).decode(errors="ignore")
                print(f"[{n}] USB error: {ret} ({err})")
            else:
                pkt, perr = parse_packet(buf.raw[:ret])
                if perr:
                    print(f"[{n}] Parse error: {perr} raw={buf.raw[:ret].hex()}")
                else:
                    wrist = pkt["points"][0] if pkt["points"] else None
                    index_tip = pkt["points"][8] if pkt["points"] else None
                    print(
                        f"[{n}] {dt_ms:4.1f}ms | cb={pkt['cb']:5d} seq={pkt['seq']:4d} | "
                        f"detected={pkt['detected']} gesture={pkt['gesture']} | "
                        f"wrist={wrist} index_tip={index_tip}"
                    )
            sleep_s = interval - (time.monotonic() - t0)
            if sleep_s > 0 and (args.count == 0 or n < args.count):
                time.sleep(sleep_s)
    except KeyboardInterrupt:
        pass
    finally:
        lib.libusb_close(dev)
        lib.libusb_exit(ctx)


if __name__ == "__main__":
    main()
