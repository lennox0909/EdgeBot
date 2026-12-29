# EdgeBot UVC Webcam（Type-C 有線網路攝影機）

基於 **HUB 8735 ultra**（WinsTec SM35B02 / Realtek RTL8735B）的免驅動 **USB UVC 網路攝影機**韌體，可透過 Type-C OTG 埠直接連接電腦，用於 Zoom、Microsoft Teams、Google Meet、OBS 等遠端會議軟體。

## 目前進度

- [x] 新增 `edgebot_uvc` 專案（裝置名稱：`EdgeBot Webcam`）
- [x] 整合內建白光補光燈（Pin 13 / `PF10`）與 ISP `AE Gain` 自動低亮度補光（背景 FreeRTOS 任務）
- [x] 支援序列埠互動指令控制補光燈與檢視 UVC 狀態變更日誌
- [x] **Windows**：已實測可正常顯示畫面
- [x] **macOS（AVFoundation / Photo Booth / QuickTime）**：已實測可正常顯示畫面，並支援 **720p（預設）/ 1080p / 480p** 動態切換（24 / 15 / 10 fps）
- [x] **NPU 手掌與 21 點手部骨架偵測**：已整合 Channel 3 RGB `192×192` → `PalmDetection` → `HandLandmark`（[skeleton_tracker.h](./skeleton_tracker.h)）
- [x] **1080p OSD 即時骨架疊加**：已透過 `VideoStreamOverlay`（`OSDLAYER0` / `OSDLAYER1`）在視訊畫面上繪製手掌邊界框、22 條骨架連線、21 個關節點與手勢文字，Photo Booth / VLC / QuickTime 皆可直接觀看（隨主機切換 1080p / 720p / 480p 自動縮放）
- [x] **單條 OTG 線傳輸 21 點座標（可行性驗證通過）**：透過 **UVC Extension Unit（Unit ID 3, `CS 0x0A`, `GET_CUR`）** 在不中斷視訊串流的情況下即時讀取 64-byte 骨架封包（延遲約 `1.0 ms`）

## 硬體接線提醒

HUB 8735 ultra 具有**兩個 Type-C 連接埠**，用途不同：

| 連接埠 | 功能 |
| :--- | :--- |
| **USB / Debug 埠（CH340）** | 燒錄韌體、序列埠監控與補光燈控制（`115200` baud） |
| **OTG 埠** | 連接電腦作為免驅動 USB 攝影機（**不能用來燒錄程式**） |

> **音訊提醒**：官方 Arduino `UVCD` 函式庫目前僅支援 **USB 視訊（UVC）**，不包含 **USB 麥克風（UAC）**。遠端會議時請將「攝影機」選為 `EdgeBot Webcam`，「麥克風」選用電腦或耳機麥克風。

## 編譯與燒錄

```bash
cd edgebot_uvc
arduino-cli compile
# Windows:
arduino-cli upload -p COM5
arduino-cli monitor -p COM5 -c baudrate=115200
# macOS:
arduino-cli upload -p /dev/cu.usbserial-110
arduino-cli monitor -p /dev/cu.usbserial-110 -c baudrate=115200
```

> 若燒錄時出現 `Uart boot fail` / `upload fail`，請先拔除 **OTG 線**（避免反向供電影響自動重啟），或手動進入燒錄模式（按住功能鍵 → 按一下 RST → 放開功能鍵）。
>
> **macOS 安裝 `ideasHatch:AmebaPro2` 提醒**：若 `arduino-cli core install ideasHatch:AmebaPro2` 出現 `ameba_pro2_nn_models@1.0.3` checksum 不符（官方 `ideasHatch.json` 中 macOS URL 誤植為 `1.0.2`），可先手動下載正確的 `1.0.3` 壓縮檔至快取再重跑安裝：
> ```bash
> curl -fL -o ~/Library/Arduino15/staging/packages/ameba_pro2_nn_models-1.0.3.tar.gz \
>   https://github.com/ideashatch/HUB-8735/raw/main/amebapro2_arduino/Arduino_package/release/ameba_pro2_nn_models-1.0.3.tar.gz
> arduino-cli core install ideasHatch:AmebaPro2
> ```

## 序列埠指令（`115200` baud）

| 指令 | 功能 |
| :--- | :--- |
| `s` | 顯示目前狀態（UVC 協商格式／解析度／FPS、補光燈模式、亮度、`AE Gain`、NPU `cb`/`seq`/手勢） |
| `h` | 輸出目前手部 21 點座標與手勢 JSON |
| `a` | 補光燈切換為 **自動（低亮度補光）** |
| `o` | 補光燈切換為 **恆亮** |
| `f` | 補光燈切換為 **關閉** |
| `+` / `-` | 調整補光燈亮度（25% / 50% / 75% / 100%） |

啟動後當主機切換 UVC 狀態時，會自動輸出：

```text
[UVC] 主機狀態變更 -> MJPEG 1280x720@24fps state=1
```

## macOS 相容性修正說明（套用於 `ideasHatch:AmebaPro2` SDK）

`ideasHatch:AmebaPro2@4.1.1-Release` 內建的 `libraries/USB/src/` 預設 UVC 描述子存在數個 macOS 相容性問題（Windows 會寬容忽略，但 macOS CoreMedia / AVFoundation / Photo Booth 會因此畫面全黑）。

若要在其他電腦重現此修正，請修改以下兩個檔案：

### 1. `libraries/USB/src/UVCD_pram.h`
維持 `MAX_W = 1920`、`MAX_H = 1080`（確保 VOE 預留 1080p 緩衝區），並僅啟用 **MJPEG**：
```c
#define VIDEO_FHD_WIDTH_UVCD  1920
#define VIDEO_FHD_HEIGHT_UVCD 1080

#define UVCD_YUY2 0
#define UVCD_NV12 0
#define UVCD_MJPG 1
#define UVCD_H264 0
#define UVCD_H265 0
```

### 2. `libraries/USB/src/usbd_uvc_parm.c`
1. **修正 `uvc_input_header` 的格式數量與長度**（保留 `UVC_INPUT_HEADER_DESCRIPTOR(1, 4)` 型別以相容 `usbd_uvc_desc.h`）：
   ```c
   #define UVCD_NUM_FORMATS (UVCD_YUY2 + UVCD_NV12 + UVCD_MJPG + UVCD_H264 + UVCD_H265)
   // .bLength = UVC_DT_INPUT_HEADER_SIZE(1, UVCD_NUM_FORMATS),
   // .bNumFormats = UVCD_NUM_FORMATS,
   ```
2. **修正 `uvc_format_mjpg` 並宣告 3 組解析度**：
   - `.bFormatIndex = (UVCD_NUM_FORMATS == 1) ? 1 : (FORMAT_TYPE_MJPEG + 1),`
   - `.bNumFrameDescriptors = 3,`
   - `.bmFlags = 0,`（不可設為 `1`，否則 macOS 會誤認 MJPEG 為固定大小影格而丟棄畫面）
   - `.bDefaultFrameIndex = 1,`
3. **新增三組 `UVC_FRAME_MJPEG(3)` 描述子**（每組 `dwMaxVideoFrameBufferSize = cpu_to_le32(w * h * 2)`）並加入 `uvc_fs_streaming_cls[]`、`uvc_hs_streaming_cls[]`、`usbd_uvc_descriptors_FS[]`、`usbd_uvc_descriptors_HS[]` 與 `uvc_frames_mjpeg[]`：
   - Frame 1（預設）：`1280×720`
   - Frame 2：`1920×1080`
   - Frame 3：`640×480`
4. **讓 `uvc_formats[]` 加上對應的 `#if UVCD_*` 保護**，確保 `bFormatIndex = 1` 時索引正確指向 `FORMAT_TYPE_MJPEG`。

### 3. `cores/ambpro2/video_drv.h`、`video_drv.c` 與 `libraries/USB/src/UVCD.cpp`（動態切換解析度）
SDK 原本的 `cameraReSetParams()` 只更新編碼格式與 FPS、未更新寬高。需補上 `cameraReSetResolution(int width, int height)`（對應更新 `video_params.resolution` / `width` / `height`），並在 `UVCD.cpp` 偵測到主機變更格式／解析度時先呼叫 `cameraReSetResolution(uvc_format_ptr->width, uvc_format_ptr->height)`。

### 4. 已內建於 `edgebot_uvc.ino` 的兩項 macOS 關鍵修正
除上述 SDK 調整外，[edgebot_uvc.ino](./edgebot_uvc.ino) 也已直接處理兩項會導致 macOS `UVCAssistant` / `VideoToolbox` 拒絕串流或解碼的問題（無需額外修改 `libusbd.a`）：
1. **設定 `probe.dwMaxPayloadTransferSize = 1000` 與 `commit.dwMaxPayloadTransferSize = 1000`**：SDK 預設為 `0`，macOS `UVCAssistant` 會回退預設 `3072` bytes，超過 Alt Setting 1 Endpoint 的 `wMaxPacketSize = 1000` 而報 `Invalid stream in pipe`。
2. **將 `stream_config._w` / `_h` 對齊 `UVCD_pram.h` 的 `MAX_W × MAX_H`**：避免初始 VOE 編碼器尺寸與 UVC 協商尺寸不符導致 macOS `VideoToolbox` 回傳 `kVTParameterErr (-12902)`。

## macOS 播放方式與裝置 Unique ID 說明

### 常見軟體開啟與解析度選擇
- **Photo Booth / QuickTime Player / VLC**：支援直接開啟 `EdgeBot Webcam`，但不提供解析度選單，會自動以最高解析度（`1920×1080` @ 24 fps）串流。
  - **VLC GUI**：檔案 → 開啟擷取裝置（`⌘R`）→ 勾選視訊並選擇 `EdgeBot Webcam`。
  - **VLC 指令**：
    ```bash
    /Applications/VLC.app/Contents/MacOS/VLC "avcapture://<Unique ID>"
    ```
- **OBS Studio**：新增「視訊擷取裝置」選擇 `EdgeBot Webcam`，可在預設選單中自由切換 `1920×1080` / `1280×720` / `640×480`。
- **`ffplay`（指令列測試／自由切換解析度）**：
  ```bash
  ffplay -f avfoundation -pixel_format nv12 -video_size 1280x720 -framerate 24 -i "EdgeBot Webcam"
  ```
- **IINA**：未宣告 macOS 相機權限（`NSCameraUsageDescription`），無法直接開啟 USB 攝影機；如需使用 IINA 播放，可透過 `ffmpeg` 管線輸入：
  ```bash
  ffmpeg -f avfoundation -pixel_format nv12 -video_size 1920x1080 -framerate 24 -i "EdgeBot Webcam" -f matroska -c:v rawvideo - | /Applications/IINA.app/Contents/MacOS/iina-cli --stdin --mpv-profile=low-latency --mpv-untimed
  ```

### macOS Unique ID（例如 `0x11000001d6b0102`）說明
透過 `system_profiler SPCameraDataType` 查到的 Unique ID 是 macOS 分配給該 USB 攝影機的唯一裝置識別碼，由 3 段十六進位數值組成（補齊前導零為 `0x01100000` + `1d6b` + `0102`）：

| 區段 | 十六進位範例 | 意義 |
| :--- | :--- | :--- |
| **USB 連接埠位置（`locationID`）** | `01100000` | 目前插在 Mac 的哪一個 USB 控制器與連接埠（十進位 `17825792`） |
| **廠商代碼（Vendor ID / VID）** | `1d6b` | 十進位 `7531`，Linux Foundation（Realtek AmebaPro2 UVC 驅動預設 VID） |
| **產品代碼（Product ID / PID）** | `0102` | 十進位 `258`，USB Gadget Webcam 預設 PID |

> 若將開發板改插到不同 Type-C 孔或換到其他電腦（例如 Mac mini），前段的 `locationID` 會跟著改變，可重新執行 `system_profiler SPCameraDataType` 查詢新的 Unique ID。

## OTG 即時傳輸 21 點手部骨架（UVC Extension Unit 實測）

本分支（`feat/uvc-hand-skeleton`）已驗證可在**單條 Type-C OTG 線**上，**同時傳輸 UVC 影像與即時讀取 NPU 手部 21 點骨架座標**，不需要額外接 Debug 序列埠或 Wi-Fi。

### USB Control Transfer 請求參數
透過 SDK 內建的 **UVC Extension Unit**（由 [uvc_ext_bridge.c](./uvc_ext_bridge.c) 註冊 `usbd_uvc_ext_get_cb`），主機端以標準 USB Control Transfer（Endpoint 0）輪詢讀取，不會中斷 UVC 視訊串流：

| 參數 | 數值 | 說明 |
| :--- | :--- | :--- |
| `idVendor` (VID) | `0x1D6B` | Realtek AmebaPro2 UVC 預設 VID |
| `idProduct` (PID) | `0x0102` | Realtek AmebaPro2 UVC 預設 PID |
| `bmRequestType` | `0xA1` | Device-to-Host / Class / Interface |
| `bRequest` | `0x81` | `UVC_GET_CUR`（讀取目前狀態） |
| `wValue` | `0x0A00` | High byte = `Control Selector` (`0x0A` / `VendorCommand`)，Low byte = `0x00` |
| `wIndex` | `0x0300` | High byte = `Unit ID` (`0x03`)，Low byte = VideoControl Interface (`0x00`) |
| `wLength` | `64` | 固定回傳 **64 bytes** |

### 64-byte 二進位封包結構

| 位元組 | 型別 | 欄位 | 說明 |
| :--- | :--- | :--- | :--- |
| `0..1` | `char[2]` | `magic` | 固定為 `'E'`, `'H'`（`0x45`, `0x48`），用於辨識有效封包 |
| `2` | `uint8` | `flags` | `bit0 (0x01)` = 目前是否偵測到手部（距上次更新 `< 900 ms`）；`bit1 (0x02)` = 開機後是否曾偵測過資料；其餘 bits 保留 |
| `3` | `uint8` | `gestureId` | 手勢代碼（見下表）；未偵測到手部時固定為 `0` |
| `4..5` | `uint16` LE | `seq` | 骨架更新序號（每次成功辨識並更新 21 點座標時 `+1`，溢位回繞 `0..65535`） |
| `6..7` | `uint16` LE | `cbCount` | NPU HandLandmark 回呼累計次數（即使畫面無手掌也會遞增，可用來確認 NPU 運作中） |
| `8..60` | 53 bytes | `points` | 21 個關鍵點的 `(x, y)` 正規化座標，共 `21 × 2 = 42` 個 **10-bit unsigned little-endian** 數值（`420 bits`，最後 4 bits 補 `0`） |
| `61..62` | `uint8[2]` | `reserved` | 保留欄位（固定為 `0x00`） |
| `63` | `uint8` | `checksum` | bytes `0..62` 逐位元組 `XOR` 校驗碼 |

### `gestureId` 手勢代碼表

| 代碼 | 中文 | OSD 英文標籤 | 說明 |
| :---: | :--- | :--- | :--- |
| `0` | 無手掌 | *(不顯示)* | 畫面中未偵測到手部 |
| `1` | 握拳 | `FIST` | 0 指張開且拇指收合 |
| `2` | 比讚 | `THUMBS UP` | 0 指張開且拇指張開 |
| `3` | 比一 (食指) | `ONE` | 1 指張開 |
| `4` | 比耶 (V) | `PEACE (V)` | 2 指張開 |
| `5` | 比三 | `THREE` | 3 指張開 |
| `6` | 比四 | `FOUR` | 4 指張開且拇指收合 |
| `7` | 張開手掌 (五指) | `OPEN PALM` | 4 指張開且拇指張開 |
| `8` | 偵測到手部 | `HAND` | 其他未歸類手勢 |

### 10-bit 座標編碼／解碼規則
- `payload = raw[8:61]`（共 53 bytes），採 **LSB-first（little-endian bit stream）** 連續排列。
- 第 `i` 個關節點（`i = 0..20`）：
  - `x10` 位於 bit offset `i * 20`（長度 10 bits，值域 `0..1023`）
  - `y10` 位於 bit offset `i * 20 + 10`（長度 10 bits，值域 `0..1023`）
- 還原為 `[0.0, 1.0]` 正規化座標：
  ```python
  x = x10 / 1023.0
  y = y10 / 1023.0
  ```
- **座標系說明**：`(0, 0)` 為 NPU **中央正方形 `192×192` 辨識區** 的左上角，`(1, 1)` 為右下角。若要對應至 `16:9` 視訊畫面 `(W, H)`（例如 `1920×1080`）：
  ```python
  side = min(W, H)
  px = x * side + (W - side) / 2
  py = y * side + (H - side) / 2
  ```

### 21 個關節點編號與 22 條骨架連線
- **關節編號**：
  - `0`：手腕（Wrist）
  - `1..4`：拇指（`4` 為指尖）
  - `5..8`：食指（`8` 為指尖）
  - `9..12`：中指（`12` 為指尖）
  - `13..16`：無名指（`16` 為指尖）
  - `17..20`：小指（`20` 為指尖）
- **骨架連線（22 組）**：
  ```text
  (0,1), (1,2), (2,3), (3,4),
  (5,6), (6,7), (7,8),
  (9,10), (10,11), (11,12),
  (13,14), (14,15), (15,16),
  (17,18), (18,19), (19,20),
  (0,5), (5,9), (9,13), (13,17), (0,17), (2,5)
  ```

### Python 解碼參考範例
```python
def read_bits_le(data: bytes, bit_pos: int, num_bits: int) -> int:
    val = 0
    for b in range(num_bits):
        pos = bit_pos + b
        if (data[pos >> 3] >> (pos & 7)) & 1:
            val |= 1 << b
    return val

def parse_packet(raw: bytes):
    assert len(raw) == 64 and raw[0:2] == b"EH"
    xsum = 0
    for b in raw[:63]:
        xsum ^= b
    assert xsum == raw[63], "checksum mismatch"

    detected = bool(raw[2] & 0x01)
    gesture_id = raw[3]
    seq = raw[4] | (raw[5] << 8)
    cb_count = raw[6] | (raw[7] << 8)

    points = []
    if detected:
        payload = raw[8:61]
        for i in range(21):
            x10 = read_bits_le(payload, i * 20, 10)
            y10 = read_bits_le(payload, i * 20 + 10, 10)
            points.append((round(x10 / 1023.0, 3), round(y10 / 1023.0, 3)))
    return detected, gesture_id, seq, cb_count, points
```

> 完整可執行程式請參考 [read_otg_skeleton.py](./tools/read_otg_skeleton.py) 與 [skeleton_viewer.py](./tools/skeleton_viewer.py)；韌體打包邏輯位於 [skeleton_tracker.h](./skeleton_tracker.h) 的 `packHandSkeletonPacket()`。

### 電腦端測試工具（macOS / `libusb`）
1. **文字監控**：
   ```bash
   python3 edgebot_uvc/tools/read_otg_skeleton.py --hz 15
   ```
2. **即時可視化視窗**（零額外 `pip` 套件，自動開啟瀏覽器 `http://127.0.0.1:8765`，支援水平鏡像、關節編號 `0–20`、手掌邊界框、延遲與 21 點座標清單，斷線自動重連）：
   ```bash
   python3 edgebot_uvc/tools/skeleton_viewer.py --hz 25
   ```

### 畫面 OSD 手掌框與骨架疊加提醒
- 韌體以 `OSDLAYER0` 繪製綠色手掌框、青色 22 條骨架連線與黃色英文手勢標籤（如 `OPEN PALM`、`FOUR`、`PEACE (V)`、`FIST`、`THUMBS UP`），以 `OSDLAYER1` 繪製紅色 21 個關節點，並於手掌離開畫面 `900 ms` 後自動清除。
- **Photo Booth 預覽鏡像提醒**：Photo Booth 預設會水平翻轉預覽畫面，因此畫面中的英文手勢標籤在預覽時會呈水平鏡像（如 `ЯUOF`）；改用 **VLC / QuickTime Player / OBS** 或遠端會議接收端觀看時皆為正向文字，韌體本身無需翻轉。

### 實測結果
- **單獨讀取延遲**：`0.9 – 1.3 ms`（64 bytes，Magic 與 XOR 校驗碼 100% 通過）
- **與 1280×720 MJPEG 視訊並行**：`ffmpeg` 同時錄影期間 30/30 次輪詢全數成功、無 USB 衝突或斷線（啟動後 `0.7 – 59 ms`）
- **實測辨識輸出範例**：
  ```text
  [1]  1.1ms | cb=  244 seq= 111 | detected=True gesture=張開手掌 (五指) | wrist=(0.537, 0.877) index_tip=(0.265, 0.095)
  [30] 1.2ms | cb=  255 seq= 121 | detected=True gesture=張開手掌 (五指) | wrist=(0.568, 0.847) index_tip=(0.283, 0.043)
  ```
