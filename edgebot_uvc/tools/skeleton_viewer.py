#!/usr/bin/env python3
"""
EdgeBot UVC 21 點手部骨架即時可視化工具（macOS / Linux，零額外 pip 套件）。

透過單條 Type-C OTG 線（UVC Extension Unit Control Transfer）即時讀取
EdgeBot Webcam (HUB 8735 ultra) 的 21 點手部骨架與手勢辨識結果，
並在瀏覽器 HTML5 Canvas 上即時繪製骨架、手掌框、延遲與座標數據。

用法：
  python3 edgebot_uvc/tools/skeleton_viewer.py [--port 8765] [--hz 30] [--no-browser]
"""

import argparse
import ctypes
import json
import os
import sys
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

# 確保可從任何工作目錄匯入同資料夾的 read_otg_skeleton.py
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from read_otg_skeleton import (
    PID,
    UVC_GET_CUR,
    VID,
    XU_CS_VENDOR_CMD,
    XU_UNIT_ID,
    find_libusb,
    parse_packet,
)

HTML_PAGE = r"""<!DOCTYPE html>
<html lang="zh-Hant">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>EdgeBot OTG 手部骨架即時監控</title>
<style>
  :root {
    --bg: #0b0f17;
    --panel: #131a26;
    --border: #223047;
    --text: #e6edf7;
    --muted: #8ea0b8;
    --accent: #22d3ee;
    --ok: #22c55e;
    --warn: #f59e0b;
    --err: #ef4444;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0;
    background: radial-gradient(circle at top, #121c2e 0%, var(--bg) 55%);
    color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", "PingFang TC", sans-serif;
    min-height: 100vh;
    display: flex;
    flex-direction: column;
    align-items: center;
    padding: 18px;
    gap: 14px;
  }
  header {
    width: 100%;
    max-width: 1060px;
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
  }
  .title {
    display: flex;
    align-items: center;
    gap: 10px;
    font-size: 18px;
    font-weight: 700;
  }
  .pill {
    display: inline-flex;
    align-items: center;
    gap: 7px;
    font-size: 13px;
    padding: 5px 11px;
    border-radius: 999px;
    background: var(--panel);
    border: 1px solid var(--border);
    color: var(--muted);
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--warn);
  }
  .dot.ok { background: var(--ok); box-shadow: 0 0 8px var(--ok); }
  .dot.err { background: var(--err); box-shadow: 0 0 8px var(--err); }
  main {
    width: 100%;
    max-width: 1060px;
    display: grid;
    grid-template-columns: minmax(320px, 1fr) 310px;
    gap: 14px;
  }
  @media (max-width: 840px) {
    main { grid-template-columns: 1fr; }
  }
  .card {
    background: var(--panel);
    border: 1px solid var(--border);
    border-radius: 14px;
    overflow: hidden;
  }
  .canvas-wrap {
    position: relative;
    aspect-ratio: 16 / 9;
    background: #070a10;
  }
  canvas {
    width: 100%;
    height: 100%;
    display: block;
  }
  .hud-gesture {
    position: absolute;
    left: 14px;
    top: 14px;
    padding: 6px 14px;
    border-radius: 10px;
    background: rgba(11, 15, 23, 0.78);
    border: 1px solid rgba(34, 211, 238, 0.35);
    font-size: 15px;
    font-weight: 600;
    backdrop-filter: blur(6px);
  }
  .hud-hint {
    position: absolute;
    right: 14px;
    bottom: 12px;
    font-size: 12px;
    color: var(--muted);
    background: rgba(11, 15, 23, 0.65);
    padding: 4px 9px;
    border-radius: 8px;
  }
  .side {
    padding: 14px;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }
  .stats {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 8px;
  }
  .stat {
    background: rgba(7, 10, 16, 0.55);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 8px 10px;
  }
  .stat-label { font-size: 11px; color: var(--muted); }
  .stat-val { font-size: 16px; font-weight: 700; margin-top: 2px; font-variant-numeric: tabular-nums; }
  .controls {
    display: flex;
    flex-direction: column;
    gap: 7px;
    font-size: 13px;
    color: var(--text);
  }
  label.toggle {
    display: flex;
    align-items: center;
    justify-content: space-between;
    background: rgba(7, 10, 16, 0.45);
    border: 1px solid var(--border);
    border-radius: 9px;
    padding: 7px 10px;
    cursor: pointer;
  }
  .points-box {
    flex: 1;
    min-height: 180px;
    max-height: 290px;
    overflow: auto;
    background: rgba(7, 10, 16, 0.55);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 8px;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    font-size: 11.5px;
    line-height: 1.55;
    color: #c8d6ea;
  }
  .pt-row {
    display: flex;
    justify-content: space-between;
    padding: 1px 4px;
    border-radius: 4px;
  }
  .pt-row:nth-child(odd) { background: rgba(255,255,255,0.025); }
  .pt-idx { color: var(--accent); min-width: 28px; }
</style>
</head>
<body>
<header>
  <div class="title">
    <span>EdgeBot OTG 手部骨架即時可視化</span>
    <span class="pill"><span id="connDot" class="dot"></span><span id="connText">連線中...</span></span>
  </div>
  <div class="pill">USB UVC Extension Unit (Unit 3 / CS 0x0A) · 單線免序列埠</div>
</header>

<main>
  <section class="card canvas-wrap">
    <canvas id="view" width="1280" height="720"></canvas>
    <div class="hud-gesture" id="gestureHud">等待手掌進入畫面</div>
    <div class="hud-hint">16:9 視窗 · 中央正方形為 NPU 192×192 辨識區</div>
  </section>

  <aside class="card side">
    <div class="stats">
      <div class="stat"><div class="stat-label">OTG 讀取延遲</div><div class="stat-val" id="latVal">-- ms</div></div>
      <div class="stat"><div class="stat-label">更新頻率</div><div class="stat-val" id="hzVal">-- Hz</div></div>
      <div class="stat"><div class="stat-label">骨架序號 (seq)</div><div class="stat-val" id="seqVal">0</div></div>
      <div class="stat"><div class="stat-label">NPU 回呼 (cb)</div><div class="stat-val" id="cbVal">0</div></div>
    </div>

    <div class="controls">
      <label class="toggle"><span>水平鏡像（如 Photo Booth）</span><input id="optMirror" type="checkbox" checked></label>
      <label class="toggle"><span>顯示關節編號 (0–20)</span><input id="optIdx" type="checkbox" checked></label>
      <label class="toggle"><span>顯示手掌邊界框</span><input id="optBox" type="checkbox" checked></label>
    </div>

    <div class="points-box" id="pointsBox">尚未偵測到手部座標</div>
  </aside>
</main>

<script>
const CONNECTIONS = [
  [0,1],[1,2],[2,3],[3,4],
  [5,6],[6,7],[7,8],
  [9,10],[10,11],[11,12],
  [13,14],[14,15],[15,16],
  [17,18],[18,19],[19,20],
  [0,5],[5,9],[9,13],[13,17],[0,17],[2,5]
];
const TIPS = new Set([4, 8, 12, 16, 20]);
const JOINT_NAMES = [
  "腕","拇1","拇2","拇3","拇尖",
  "食1","食2","食3","食尖",
  "中1","中2","中3","中尖",
  "無1","無2","無3","無尖",
  "小1","小2","小3","小尖"
];

const canvas = document.getElementById('view');
const ctx = canvas.getContext('2d');
const connDot = document.getElementById('connDot');
const connText = document.getElementById('connText');
const gestureHud = document.getElementById('gestureHud');
const latVal = document.getElementById('latVal');
const hzVal = document.getElementById('hzVal');
const seqVal = document.getElementById('seqVal');
const cbVal = document.getElementById('cbVal');
const pointsBox = document.getElementById('pointsBox');
const optMirror = document.getElementById('optMirror');
const optIdx = document.getElementById('optIdx');
const optBox = document.getElementById('optBox');

let latestState = null;

function draw(state) {
  const W = canvas.width, H = canvas.height;
  ctx.clearRect(0, 0, W, H);

  // 背景網格
  ctx.strokeStyle = 'rgba(34, 48, 71, 0.35)';
  ctx.lineWidth = 1;
  for (let x = 0; x <= W; x += 80) { ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke(); }
  for (let y = 0; y <= H; y += 80) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(W, y); ctx.stroke(); }

  // 中央正方形 NPU 推論區域提示框
  const side = Math.min(W, H);
  const offX = (W - side) / 2;
  const offY = (H - side) / 2;
  ctx.strokeStyle = 'rgba(142, 160, 184, 0.28)';
  ctx.setLineDash([8, 8]);
  ctx.lineWidth = 2;
  ctx.strokeRect(offX, offY, side, side);
  ctx.setLineDash([]);

  if (!state || !state.detected || !state.points || state.points.length !== 21) {
    return;
  }

  const mirror = optMirror.checked;
  const pts = state.points.map(([nx, ny]) => {
    const mx = mirror ? (1 - nx) : nx;
    return [offX + mx * side, offY + ny * side];
  });

  // 邊界框
  if (optBox.checked) {
    let minX = W, minY = H, maxX = 0, maxY = 0;
    for (const [x, y] of pts) {
      if (x < minX) minX = x;
      if (y < minY) minY = y;
      if (x > maxX) maxX = x;
      if (y > maxY) maxY = y;
    }
    const pad = 18;
    ctx.strokeStyle = 'rgba(34, 197, 94, 0.9)';
    ctx.lineWidth = 3;
    ctx.strokeRect(minX - pad, minY - pad, (maxX - minX) + pad * 2, (maxY - minY) + pad * 2);
  }

  // 骨架連線
  ctx.strokeStyle = '#22d3ee';
  ctx.lineWidth = 4;
  ctx.lineCap = 'round';
  for (const [a, b] of CONNECTIONS) {
    ctx.beginPath();
    ctx.moveTo(pts[a][0], pts[a][1]);
    ctx.lineTo(pts[b][0], pts[b][1]);
    ctx.stroke();
  }

  // 關節點
  for (let i = 0; i < 21; i++) {
    const [x, y] = pts[i];
    const r = i === 0 ? 8 : (TIPS.has(i) ? 7.5 : 5.5);
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fillStyle = i === 0 ? '#facc15' : (TIPS.has(i) ? '#22c55e' : '#ef4444');
    ctx.fill();
    ctx.lineWidth = 1.5;
    ctx.strokeStyle = '#0b0f17';
    ctx.stroke();

    if (optIdx.checked) {
      ctx.font = 'bold 13px ui-monospace, Menlo, monospace';
      ctx.fillStyle = '#e6edf7';
      ctx.fillText(String(i), x + 9, y + 4);
    }
  }
}

function updateUI(s) {
  latestState = s;
  if (s.connected) {
    connDot.className = 'dot ok';
    connText.textContent = '已連線 EdgeBot OTG';
  } else {
    connDot.className = 'dot err';
    connText.textContent = s.error ? `未連線 (${s.error})` : '等待 OTG 裝置...';
  }

  gestureHud.textContent = s.detected ? `手勢：${s.gesture}` : '等待手掌進入畫面';
  latVal.textContent = s.latency_ms != null ? `${s.latency_ms.toFixed(1)} ms` : '-- ms';
  hzVal.textContent = s.poll_hz != null ? `${s.poll_hz.toFixed(1)} Hz` : '-- Hz';
  seqVal.textContent = s.seq ?? 0;
  cbVal.textContent = s.cb ?? 0;

  if (s.detected && s.points && s.points.length === 21) {
    pointsBox.innerHTML = s.points.map(([x, y], i) =>
      `<div class="pt-row"><span class="pt-idx">#${String(i).padStart(2,'0')}</span><span>${JOINT_NAMES[i]}</span><span>(${x.toFixed(3)}, ${y.toFixed(3)})</span></div>`
    ).join('');
  } else {
    pointsBox.textContent = '尚未偵測到手部座標';
  }
  draw(s);
}

const es = new EventSource('/events');
es.onmessage = (ev) => {
  try { updateUI(JSON.parse(ev.data)); } catch (e) {}
};
es.onerror = () => {
  connDot.className = 'dot err';
  connText.textContent = '與本地服務斷線，重連中...';
};
</script>
</body>
</html>
"""


class SkeletonPoller:
    def __init__(self, hz: float):
        self.hz = max(hz, 1.0)
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.state = {
            "connected": False,
            "detected": False,
            "gesture": "等待手掌進入畫面",
            "seq": 0,
            "cb": 0,
            "points": [],
            "latency_ms": None,
            "poll_hz": None,
            "error": None,
        }

    def get_state(self):
        with self.lock:
            return dict(self.state)

    def run(self):
        lib = find_libusb()
        lib.libusb_init.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
        lib.libusb_open_device_with_vid_pid.argtypes = [
            ctypes.c_void_p, ctypes.c_uint16, ctypes.c_uint16
        ]
        lib.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
        lib.libusb_close.argtypes = [ctypes.c_void_p]
        lib.libusb_exit.argtypes = [ctypes.c_void_p]
        lib.libusb_error_name.argtypes = [ctypes.c_int]
        lib.libusb_error_name.restype = ctypes.c_char_p
        lib.libusb_control_transfer.argtypes = [
            ctypes.c_void_p, ctypes.c_uint8, ctypes.c_uint8,
            ctypes.c_uint16, ctypes.c_uint16, ctypes.c_char_p,
            ctypes.c_uint16, ctypes.c_uint,
        ]
        lib.libusb_control_transfer.restype = ctypes.c_int

        ctx = ctypes.c_void_p()
        if lib.libusb_init(ctypes.byref(ctx)) != 0:
            with self.lock:
                self.state["error"] = "libusb_init failed"
            return

        dev = None
        buf = ctypes.create_string_buffer(64)
        w_value = XU_CS_VENDOR_CMD << 8
        w_index = XU_UNIT_ID << 8
        interval = 1.0 / self.hz
        last_tick = time.monotonic()

        try:
            while not self.stop_event.is_set():
                if not dev:
                    dev = lib.libusb_open_device_with_vid_pid(ctx, VID, PID)
                    if not dev:
                        with self.lock:
                            self.state.update({
                                "connected": False,
                                "detected": False,
                                "points": [],
                                "error": "找不到 EdgeBot Webcam",
                            })
                        time.sleep(0.5)
                        continue

                t0 = time.monotonic()
                ret = lib.libusb_control_transfer(
                    dev, 0xA1, UVC_GET_CUR, w_value, w_index, buf, 64, 500
                )
                dt_ms = (time.monotonic() - t0) * 1000.0
                now = time.monotonic()
                poll_hz = 1.0 / max(now - last_tick, 0.001)
                last_tick = now

                if ret < 0:
                    err = lib.libusb_error_name(ret).decode(errors="ignore")
                    lib.libusb_close(dev)
                    dev = None
                    with self.lock:
                        self.state.update({
                            "connected": False,
                            "detected": False,
                            "points": [],
                            "error": err,
                        })
                    time.sleep(0.4)
                    continue

                pkt, perr = parse_packet(buf.raw[:ret])
                if perr:
                    with self.lock:
                        self.state.update({
                            "connected": True,
                            "latency_ms": dt_ms,
                            "poll_hz": poll_hz,
                            "error": perr,
                        })
                else:
                    with self.lock:
                        self.state.update({
                            "connected": True,
                            "detected": pkt["detected"],
                            "gesture": pkt["gesture"],
                            "seq": pkt["seq"],
                            "cb": pkt["cb"],
                            "points": [list(p) for p in pkt["points"]],
                            "latency_ms": dt_ms,
                            "poll_hz": poll_hz,
                            "error": None,
                        })

                sleep_s = interval - (time.monotonic() - t0)
                if sleep_s > 0:
                    self.stop_event.wait(sleep_s)
        finally:
            if dev:
                lib.libusb_close(dev)
            lib.libusb_exit(ctx)


def make_handler(poller: SkeletonPoller, hz: float):
    push_interval = 1.0 / max(hz, 1.0)

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format, *args):
            return

        def do_GET(self):
            if self.path == "/" or self.path.startswith("/index"):
                body = HTML_PAGE.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path == "/state":
                body = json.dumps(poller.get_state(), ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json; charset=utf-8")
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            elif self.path == "/events":
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream; charset=utf-8")
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "keep-alive")
                self.end_headers()
                try:
                    while not poller.stop_event.is_set():
                        payload = json.dumps(poller.get_state(), ensure_ascii=False)
                        self.wfile.write(f"data: {payload}\n\n".encode("utf-8"))
                        self.wfile.flush()
                        time.sleep(push_interval)
                except (BrokenPipeError, ConnectionResetError, OSError):
                    return
            else:
                self.send_error(404)

    return Handler


def main():
    parser = argparse.ArgumentParser(description="EdgeBot OTG 21-point hand skeleton live viewer")
    parser.add_argument("--port", type=int, default=8765, help="Local HTTP port (default: 8765)")
    parser.add_argument("--hz", type=float, default=25.0, help="Polling & UI update rate in Hz (default: 25)")
    parser.add_argument("--no-browser", action="store_true", help="Do not open browser automatically")
    args = parser.parse_args()

    poller = SkeletonPoller(hz=args.hz)
    t = threading.Thread(target=poller.run, daemon=True)
    t.start()

    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(poller, args.hz))
    url = f"http://127.0.0.1:{args.port}"
    print(f"EdgeBot OTG 手部骨架即時可視化已啟動：{url}")
    print("按 Ctrl+C 結束")

    if not args.no_browser:
        threading.Timer(0.3, lambda: webbrowser.open(url)).start()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n正在關閉...")
    finally:
        poller.stop_event.set()
        server.server_close()


if __name__ == "__main__":
    main()
