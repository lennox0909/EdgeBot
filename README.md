# EdgeBot

基於 **HUB 8735 ultra**（搭載台灣 **WinsTec SM35B02 / Realtek RTL8735B AmebaPro2** 核心模組）的邊緣 AIoT 即時監視器與錄影專案。

> **重要硬體與套件提醒**：
> 1. 本開發板為 **HUB 8735 ultra**（核心晶片為 **Realtek RTL8735B / AmebaPro2**，並非 ESP32），具備 500 MHz ARMv8-M、NPU、MIPI CSI（JXF37 鏡頭）、H.264/H.265 硬體編碼、**內建數位 PDM 麥克風（DMIC）**、白光補光 LED、USB Type-C 內建自動燒錄 IC、MicroSD 卡槽，以及 2.4GHz / 5GHz 雙頻 Wi-Fi + BLE 5.1。
> 2. **務必安裝 HUB 8735 專屬的 `ideasHatch:AmebaPro2` Arduino 核心**，**不要**使用 ESP32 工具鏈，也**不要**只用通用的 `realtek:AmebaPro2:Ameba_AMB82-MINI`（因 HUB 8735 ultra 的數位麥克風 `DMIC_CLK_PIN` 腳位與 AMB82-MINI 不同，使用通用板型會導致收音全部為靜音）。
>
> 詳細硬體規格請參閱 [WinsTec SM35B02 高度整合 AIoT 開發板.md](./WinsTec%20SM35B02%20高度整合%20AIoT%20開發板.md)。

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
└── edgebot_cam/                            # 即時監視器（RTSP 影音串流＋SD 卡循環錄影）
    ├── sketch.yaml                         # 預設 HUB-8735_ultra 自動燒錄與 JXF37 鏡頭
    ├── arduino_secrets.h.example           # Wi-Fi 設定範本（實際密碼請放 arduino_secrets.h）
    └── edgebot_cam.ino                     # 監視器主程式（1080P H.264 + AAC 數位麥克風）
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

## 即時監視器與 SD 卡錄影（`edgebot_cam`）

`edgebot_cam` 同時提供 **1080P 30fps H.264 + 16kHz AAC 音訊 RTSP 即時串流** 與 **MicroSD 卡連續分段循環錄影（MP4）**，並支援 NTP 台灣時間（UTC+8）檔名標記；若未插入 FAT32 SD 卡，會自動降級為純 RTSP 即時監視模式。

### 1. 設定 Wi-Fi 帳密

複製範本並填入你的 Wi-Fi 名稱與密碼（`arduino_secrets.h` 已加入 `.gitignore`，不會上傳到 GitHub）：

```bash
cd edgebot_cam
cp arduino_secrets.h.example arduino_secrets.h
```

編輯 `edgebot_cam/arduino_secrets.h`：

```cpp
#define SECRET_SSID "你的Wi-Fi名稱"
#define SECRET_PASS "你的Wi-Fi密碼"
```

### 2. 插入 FAT32 MicroSD 卡並編譯燒錄

1. 將格式化為 **FAT32（MBR）** 的 MicroSD 卡插入開發板右側卡槽（AmebaPro2 的 FatFS 不支援 exFAT / APFS / NTFS）。
2. 查詢序列埠並執行編譯與燒錄（`edgebot_cam/sketch.yaml` 已預設 `HUB-8735_ultra`、自動燒錄與 JXF37 鏡頭）：

```bash
arduino-cli board list
cd edgebot_cam
arduino-cli compile
arduino-cli upload -p /dev/cu.usbserial-2120
```

成功時會看到：

```text
  Enter Auto Flash Mode!
  Start Upload Flash
    Uploading..............................upload success
  End Upload Flash
```

### 3. 開啟序列埠監控與互動指令

```bash
arduino-cli monitor -p /dev/cu.usbserial-2120 -c baudrate=115200
```

* 啟動後會印出 `RTSP 網址 : rtsp://<開發板IP>:554` 與 SD 卡錄影狀態。
* 序列埠互動指令：
  * `s`：顯示目前 IP、RTSP 網址、SD 卡與錄影狀態
  * `r`：手動開始／停止 SD 卡錄影
  * `l`：列出 SD 卡根目錄的錄影檔案
* 離開監控請按 `Ctrl + C`。

### 4. 在 macOS 播放即時畫面與聲音

* **方式 A：使用 IINA（終端機低延遲 + TCP 模式，推薦）**
  ```bash
  /Applications/IINA.app/Contents/MacOS/iina-cli \
    --mpv-profile=low-latency \
    --mpv-rtsp-transport=tcp \
    rtsp://<開發板IP>:554
  ```
* **方式 B：在 IINA 視窗直接開啟**
  1. 打開 **IINA → 設定（`⌘ + ,`）→ 進階** → 勾選 **啟用進階設定**。
  2. 在「額外的 mpv 選項」新增：名稱 `rtsp-transport`、值 `tcp`，並重開 IINA。
  3. 按 `⌘ + Shift + O` 輸入 `rtsp://<開發板IP>:554/`。
* **方式 C：使用 VLC（免設定）**
  * 打開 **VLC** → 按 **`⌘ + N`** → 貼上 `rtsp://<開發板IP>:554` → 開啟。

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
