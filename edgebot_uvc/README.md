# EdgeBot UVC Webcam（Type-C 有線網路攝影機）

基於 **HUB 8735 ultra**（WinsTec SM35B02 / Realtek RTL8735B）的免驅動 **USB UVC 網路攝影機**韌體，可透過 Type-C OTG 埠直接連接電腦，用於 Zoom、Microsoft Teams、Google Meet、OBS 等遠端會議軟體。

## 目前進度

- [x] 新增 `edgebot_uvc` 專案（裝置名稱：`EdgeBot Webcam`）
- [x] 整合內建白光補光燈（Pin 13 / `PF10`）與 ISP `AE Gain` 自動低亮度補光（背景 FreeRTOS 任務）
- [x] 支援序列埠互動指令控制補光燈與檢視 UVC 狀態變更日誌
- [x] **Windows**：已實測可正常顯示畫面
- [ ] **macOS（Photo Booth / QuickTime）**：已修正多項 UVC 描述子問題（詳見下方），**待實測驗證**

## 硬體接線提醒

HUB 8735 ultra 具有**兩個 Type-C 連接埠**，用途不同：

| 連接埠 | 功能 |
| :--- | :--- |
| **USB / Debug 埠（CH340）** | 燒錄韌體、序列埠監控與補光燈控制（`115200` baud） |
| **OTG 埠** | 連接電腦作為免驅動 USB 攝影機（**不能用來燒錄程式**） |

> **音訊提醒**：官方 Arduino `UVCD` 函式庫目前僅支援 **USB 視訊（UVC）**，不包含 **USB 麥克風（UAC）**。遠端會議時請將「攝影機」選為 `EdgeBot Webcam`，「麥克風」選用電腦或耳機麥克風。

## 編譯與燒錄

```powershell
cd edgebot_uvc
arduino-cli compile
arduino-cli upload -p COM5
arduino-cli monitor -p COM5 -c baudrate=115200
```

> 若燒錄時出現 `Uart boot fail` / `upload fail`，請先拔除 **OTG 線**（避免反向供電影響自動重啟），或手動進入燒錄模式（按住功能鍵 → 按一下 RST → 放開功能鍵）。

## 序列埠指令（`115200` baud）

| 指令 | 功能 |
| :--- | :--- |
| `s` | 顯示目前狀態（UVC 協商格式／解析度／FPS、補光燈模式、亮度、`AE Gain`） |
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
改為僅啟用 **MJPEG 1280×720**：
```c
#define VIDEO_FHD_WIDTH_UVCD  1280
#define VIDEO_FHD_HEIGHT_UVCD 720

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
2. **修正 `uvc_format_mjpg`**：
   - `.bFormatIndex = (UVCD_NUM_FORMATS == 1) ? 1 : (FORMAT_TYPE_MJPEG + 1),`
   - `.bmFlags = 0,`（不可設為 `1`，否則 macOS 會誤認 MJPEG 為固定大小影格而丟棄畫面）
3. **放大 `uvc_frame_mjpg_1080p.dwMaxVideoFrameBufferSize`**：
   - 由 `cpu_to_le32(460800)` 改為 `cpu_to_le32(MAX_W * MAX_H * 2)`
4. **讓 `uvc_formats[]` 加上對應的 `#if UVCD_*` 保護**，確保 `bFormatIndex = 1` 時索引正確指向 `FORMAT_TYPE_MJPEG`。
