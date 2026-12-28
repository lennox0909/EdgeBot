# EdgeBot

基於 **HUB 8735 ultra**（搭載台灣 **WinsTec SM35B02 / Realtek RTL8735B AmebaPro2** 核心模組）的邊緣 AIoT 即時監視器與錄影專案。

> **重要硬體與套件提醒**：
> 1. 本開發板為 **HUB 8735 ultra**（核心晶片為 **Realtek RTL8735B / AmebaPro2**，並非 ESP32），具備 500 MHz ARMv8-M、NPU、MIPI CSI（JXF37 鏡頭）、H.264/H.265 硬體編碼、**內建數位 PDM 麥克風（DMIC）**、白光補光 LED、USB Type-C 內建自動燒錄 IC、MicroSD 卡槽，以及 2.4GHz / 5GHz 雙頻 Wi-Fi + BLE 5.1。
> 2. **務必安裝 HUB 8735 專屬的 `ideasHatch:AmebaPro2` Arduino 核心**，**不要**使用 ESP32 工具鏈，也**不要**只用通用的 `realtek:AmebaPro2:Ameba_AMB82-MINI`（因 HUB 8735 ultra 的數位麥克風 `DMIC_CLK_PIN` 腳位與 AMB82-MINI 不同，使用通用板型會導致收音全部為靜音）。
>

- HUB 8735 ultra 官方工具包 [GitHub](https://github.com/ideashatch/HUB-8735)
- HUB 8735 Ultra 全方位開發指南-基礎篇 [文章](https://www.nmking.io/index.php/2026/02/05/2800/)
- 硬體規格請參閱 [WinsTec SM35B02 高度整合 AIoT 開發板.md](./WinsTec%20SM35B02%20高度整合%20AIoT%20開發板.md)。

---

## 專案結構

```text
EdgeBot/
├── README.md
├── .gitignore
├── WinsTec SM35B02 高度整合 AIoT 開發板.md   # 開發板硬體規格與結構介紹
├── sm35b02_wifi_test/                      # 序列埠與 2.4G/5G Wi-Fi 掃描測試程式
│   ├── sketch.yaml                         # arduino-cli 預設 HUB-8735_ultra 設定
│   └── sm35b02_wifi_test.ino               # 測試主程式
└── edgebot_cam/                            # 家用監視器（RTSP 串流＋SD 循環錄影＋mDNS＋管理網頁）
    ├── sketch.yaml                         # 預設 HUB-8735_ultra 自動燒錄與 JXF37 鏡頭
    ├── arduino_secrets.h.example           # 預設 Wi-Fi 範本（也支援直接用網頁配網存 Flash）
    ├── config_store.h                      # FlashMemory Wi-Fi 與串流設定持久化模組
    ├── mdns_responder.h                    # 輕量級 mDNS 回應器（支援 edgebot.local）
    ├── skeleton_tracker.h                  # 純骨架隱私模式（Channel 3 RGB -> NPU 21 點座標）
    ├── web_server.h                        # 迷你 HTTP 伺服器（配網、串流品質、骨架畫布、SD 卡管理）
    └── edgebot_cam.ino                     # 監視器主程式（AP 配網 + STA 家用監視器）
```

---

## 應該使用哪些軟體套件？

| 類別 | 套件／工具名稱 | 說明與用途 |
| :--- | :--- | :--- |
| **CLI 編譯與燒錄工具** | `arduino-cli`（Homebrew 安裝） | 取代重量級 IDE，直接在終端機完成編譯、燒錄與序列埠監控 |
| **HUB 8735 專屬核心（必裝）** | `ideasHatch:AmebaPro2`（`4.1.1-Release`） | 官方維護的 HUB 8735 / HUB 8735 ultra 核心，內含正確的 `DMIC_CLK_PIN`、LED、鏡頭與自動燒錄定義 |
| **對應開發板 FQBN** | `ideasHatch:AmebaPro2:Ameba_HUB-8735_ultra` | 對應 HUB 8735 ultra 硬體，建議加上 `01_AutoUploadMode=Enable,04_CameraOption=f37` |
| **隨附工具鏈與 AI 模型** | `ameba_pro2_toolchain` / `ameba_pro2_tools` / `ameba_pro2_nn_models` | 安裝 `ideasHatch:AmebaPro2` 時會自動下載安裝 |
| **內建多媒體函式庫** | `VideoStream`、`AudioStream`、`AudioEncoder`、`RTSP`、`MP4Recording`、`StreamIO`、`AmebaFatFS`、`NTPClient`、`WiFi` | 皆已內建於 `ideasHatch:AmebaPro2` 核心中，免額外安裝第三方 Library |
| **電腦端串流播放器** | **IINA**（搭配 `iina-cli` TCP 模式）或 **VLC** | 播放 `rtsp://<開發板IP>:554` 即時影音串流 |

> **為什麼不用 PlatformIO 或通用 `AMB82-MINI`？**
> * **PlatformIO**：目前不原生支援 Realtek RTL8735B（AmebaPro2）。
> * **通用 `realtek:AmebaPro2:Ameba_AMB82-MINI`**：雖然影像與 Wi-Fi 可編譯運作，但缺少 `#ifdef BOARD_AMB82_HUB8735` 的 `audio_dmic_pinmux` 重映射，會導致內建數位麥克風完全無聲（`-91.0 dB`）。

---

## 開發環境建置（macOS + `arduino-cli`）

### 1. 安裝 `arduino-cli`

```bash
brew install arduino-cli
```

### 2. 初始化設定並加入 HUB 8735 官方套件來源（`ideasHatch.json`）

```bash
arduino-cli config init
arduino-cli config add board_manager.additional_urls \
  https://raw.githubusercontent.com/ideashatch/HUB-8735/main/amebapro2_arduino/Arduino_package/ideasHatch.json
```

### 3. 更新索引並安裝 `ideasHatch:AmebaPro2` 核心

```bash
arduino-cli core update-index
arduino-cli core install ideasHatch:AmebaPro2
```

安裝完成後可執行以下指令確認開發板 FQBN：

```bash
arduino-cli board listall | grep -i hub
# 預期輸出：
# HUB-8735        ideasHatch:AmebaPro2:Ameba_HUB-8735
# HUB-8735_ultra  ideasHatch:AmebaPro2:Ameba_HUB-8735_ultra
```

---

## 家用即時監視器與迷你網頁控制台（`edgebot_cam`）

`edgebot_cam` 整合了 **AP 網頁配網**、**區網迷你管理伺服器（Port 80）**、**1080P H.264 + 16kHz 數位麥克風 RTSP 即時串流** 與 **MicroSD 卡分段循環錄影（MP4）**。

### 1. 燒錄韌體

```bash
cd edgebot_cam
arduino-cli compile
arduino-cli upload -p /dev/cu.usbserial-2120
```

> 預設會優先讀取儲存在內部 Flash 的 Wi-Fi 帳密；若尚未透過網頁配網，也會嘗試讀取 `edgebot_cam/arduino_secrets.h`（可從 `arduino_secrets.h.example` 複製）。若兩者皆未設定或 15 秒內連不上，會自動啟動 **AP 配網模式**。

### 2. 透過迷你網頁設定家用 Wi-Fi（AP 配網模式）

1. 用手機或電腦連上開發板熱點：
   * **Wi-Fi 名稱**：`EdgeBot-Setup`
   * **密碼**：`12345678`
2. 打開瀏覽器前往 **`http://192.168.1.1`**。
3. 點擊 **「掃描附近 Wi-Fi」**（或手動輸入 SSID 與密碼），按下 **「儲存並重啟連線」**。
4. 開發板會將 Wi-Fi 帳密永久寫入 Flash 並自動重開機，連上你家 Wi-Fi 後即自動切換為 **家用監視器模式**。

### 3. 連上家用 Wi-Fi 後的功能（家用監視器模式）

開啟序列埠監控即可看到開發板取得的區網 IP（例如 `192.168.68.148`）：

```bash
arduino-cli monitor -p /dev/cu.usbserial-2120 -c baudrate=115200
```

* **管理網頁（直接輸入 `http://edgebot.local`，免查 IP）**：
  * 查看與一鍵複製 RTSP 網址（`rtsp://edgebot.local:554`）、切換開始／暫停 SD 卡錄影。
  * **LED 補光燈與 AI 手勢辨識**：
    * 內建白光補光燈（Pin 13 / `PF10`）：支援 **低亮度自動補光**（透過 ISP `AE Gain` 偵測暗度，含防閃爍遲滯機制）／**恆亮**／**關閉**、4 段 PWM 亮度（25%～100%）與 3 段靈敏度，**修改立即生效免重開機**。
    * 端側 NPU 手勢辨識（`PalmDetect` + `HandLandmark`）：即時在 RTSP 畫面繪製藍色偵測區與手部骨架 OSD，並在控制台顯示狀態。
  * **串流選項與影音品質設定**（永久存 Flash，重開機自動套用）：
    * 串流模式：**影音同步（影像＋聲音）** / **只有影像** / **只有聲音** / **只串流手掌骨架（Channel 3 端側 NPU，無真實影像，瀏覽 `http://edgebot.local/skeleton` 或 `/api/hand`）**
    * 影像畫質：**1080P 高畫質 (3M)** / **1080P 標準 (2M)** / **720P 流暢 (1.5M)** / **720P 省頻寬 (15fps/1M)** / **480P 低頻寬 (15fps/512K)**
    * 音訊品質：**16 kHz** / **8 kHz**，數位麥克風增益：**+12 dB / +24 dB / +36 dB**
    * 自訂 mDNS 網址名稱（預設 `edgebot` → `edgebot.local`）
  * **更換 Wi-Fi**：隨時掃描或輸入新的 Wi-Fi 帳密，或一鍵清除設定回到 AP 配網模式。
  * **MicroSD 卡管理**：檢視已用／剩餘容量、列出所有 `.mp4` 錄影檔、**一鍵下載**或**刪除**檔案。
  * **一鍵格式化記憶卡（FAT32）**：自動停止錄影、透過 FatFS `f_mkfs` 將 SD 卡格式化為 FAT32，完成後自動重啟並開始錄影。
* **序列埠互動指令**：
  * `s`：顯示目前模式、管理網頁網址、RTSP 網址、SD 卡與錄影狀態
  * `r`：手動開始／停止 SD 卡錄影
  * `l`：列出 SD 卡根目錄檔案
  * `w`：清除已儲存 Wi-Fi 並重啟回到 `EdgeBot-Setup` 配網模式

### 4. 在 macOS 播放即時畫面與聲音

* **方式 A：使用 IINA（終端機低延遲 + TCP 模式，推薦）**
  ```bash
  /Applications/IINA.app/Contents/MacOS/iina-cli \
    --mpv-profile=low-latency \
    --mpv-rtsp-transport=tcp \
    rtsp://edgebot.local:554
  ```
* **方式 B：在 IINA 視窗直接開啟**
  1. 打開 **IINA → 設定（`⌘ + ,`）→ 進階** → 勾選 **啟用進階設定**。
  2. 在「額外的 mpv 選項」新增：名稱 `rtsp-transport`、值 `tcp`，並重開 IINA。
  3. 按 `⌘ + Shift + O` 輸入 `rtsp://edgebot.local:554/`。
* **方式 C：使用 VLC（免設定）**
  * 打開 **VLC** → 按 **`⌘ + N`** → 貼上 `rtsp://edgebot.local:554` → 開啟。

---

## 常用終端機指令速查表（macOS）

### 開發板編譯、燒錄與除錯

```bash
# 1. 查看已接上的 USB 序列埠名稱（例如 /dev/cu.usbserial-2120）
arduino-cli board list

# 2. 編譯 edgebot_cam 韌體
cd /Users/leno/Desktop/IT專案/EdgeBot/edgebot_cam
arduino-cli compile

# 3. 燒錄韌體（燒錄前請先按 Ctrl + C 關閉序列埠監控）
arduino-cli upload -p /dev/cu.usbserial-2120

# 4. 開啟序列埠監控（按一下板子 Reset 可重看完整開機日誌；按 Ctrl + C 離開）
arduino-cli monitor -p /dev/cu.usbserial-2120 -c baudrate=115200
```

### 即時串流播放與網路／影音診斷

```bash
# 1. 用 IINA 低延遲播放 RTSP 串流（TCP 模式）
/Applications/IINA.app/Contents/MacOS/iina-cli \
  --mpv-profile=low-latency \
  --mpv-rtsp-transport=tcp \
  rtsp://edgebot.local:554

# 2. 測試 mDNS（edgebot.local）是否能正常解析與連線
ping -c 3 edgebot.local

# 3. 測試迷你管理網頁伺服器（Port 80）回應
curl -I http://edgebot.local/

# 4. 檢查 RTSP 影像與音訊串流格式（需安裝 ffmpeg）
ffprobe -v error -show_streams -rtsp_transport tcp rtsp://edgebot.local:554

# 5. 量測開發板即時收音音量（3 秒取樣，確認麥克風是否有聲音）
ffmpeg -rtsp_transport tcp -t 3 -i rtsp://edgebot.local:554 -vn -af volumedetect -f null -

# 6. 測試純骨架模式的即時手部 21 點座標 JSON API（切換為「只串流手掌骨架」模式時）
curl -s http://edgebot.local/api/hand
```

### 純骨架隱私模式（`/skeleton` 與 `/api/hand`）
* 切換至 **「只串流手掌骨架（Channel 3 端側 NPU，無真實影像）」** 後，開發板不會開啟 RTSP 或傳送任何真實影像，只在晶片內部透過 Channel 3（`192×192` RGB）驅動 NPU 運算 21 個手部關節座標。
* 瀏覽器直接開啟 **`http://edgebot.local/skeleton`** 即可即時觀看手掌骨架與手勢辨識結果（握拳／比讚／比一／比耶 V／比三／比四／張開手掌），也支援鏡像切換。
* 外部程式可輪詢 **`GET http://edgebot.local/api/hand`** 取得即時 JSON（含 `detected`、`gesture`、`cb`、`seq` 與 21 個正規化座標 `points`）。

---

## 基礎 Wi-Fi 與序列埠測試（`sm35b02_wifi_test`）

若只需先測試板子序列埠與 2.4GHz / 5GHz Wi-Fi 掃描，可編譯燒錄 `sm35b02_wifi_test`：

```bash
cd sm35b02_wifi_test
arduino-cli compile
arduino-cli upload -p /dev/cu.usbserial-2120
arduino-cli monitor -p /dev/cu.usbserial-2120 -c baudrate=115200
```

---

## 常見問題排除（Troubleshooting）

### 1. 只有影像沒有聲音（音軌音量為 `-91.0 dB`）
* **原因**：使用了通用的 `realtek:AmebaPro2:Ameba_AMB82-MINI` 核心，或誤設成類比麥克風（`USE_AUDIO_AMIC`）。
* **解法**：確認使用 **`ideasHatch:AmebaPro2:Ameba_HUB-8735_ultra`** 核心，且麥克風設定為 **`USE_AUDIO_LEFT_DMIC`**（`16000 Hz` + `DMIC_BOOST_24DB`）。

### 2. 序列埠出現 `Need MP4 init first`
* **原因**：MicroSD 卡未插入、接觸不良，或格式不是 **FAT32**（64GB 以上記憶卡出廠多為 exFAT）。
* **解法**：在 macOS「磁碟工具程式」將 SD 卡清除為 **`MS-DOS (FAT)`** + **`主開機紀錄 (MBR)`**，插回卡槽後按 Reset 鍵重啟。

### 3. 燒錄時出現 `ping fail` / `Uart boot fail` / `download fail`
* **原因**：`Auto Flash Mode` 預設為關閉（`Disable`），或燒錄鮑率過高。
* **解法**：
  1. 確認開啟自動燒錄模式：`-b ideasHatch:AmebaPro2:Ameba_HUB-8735_ultra:01_AutoUploadMode=Enable`。
  2. 或手動進燒錄模式：按住 **功能鍵（Download）** 不放 → 按一下 **Reset** 鍵 → 放開 **功能鍵**，再執行 `arduino-cli upload`。
  3. 若線材不穩可降速：加上 `,02_UploadBaudrate=230400`。

### 4. IINA 視窗顯示「無法打開檔案或媒體串流」
* **原因**：IINA 預設以 RTSP UDP 連線或 URL 少了結尾 `/`。
* **解法**：改用上方 `iina-cli --mpv-rtsp-transport=tcp` 指令，或在 IINA 進階設定加入 `rtsp-transport = tcp`，或直接用 VLC 開啟。

### 5. 手勢辨識只出現藍色框沒有骨架（序列埠印出 `error: vipnn not applied`）
* **原因**：AmebaPro2 的前置編譯工具（`prebuild_tool`）會以**單行**方式掃描 `.ino` 裡的 `modelSelect(...)` 來決定要打包哪些 `.nb` 模型；若將 `modelSelect(...)` 拆成多行換行，NPU 模型不會被打包進韌體。
* **解法**：確保 `gesturedetect.modelSelect(GESTURE_DETECTION, ...)` 寫在同一行（打包成功時韌體大小約 10 MB / 60% Flash），並將畫質設為 **1080P**、手掌正面朝鏡頭放進藍色框內。
