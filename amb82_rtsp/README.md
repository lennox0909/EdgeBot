# AMB82-MINI RTSP 影音串流 ＋ SD 卡循環錄影 ＋ mDNS 網頁控制台

專為 **Realtek AMB82-MINI AI Camera（RTL8735B）** 打造的 RTSP 即時影音串流、MicroSD 卡循環錄影與 mDNS 管理伺服器。

## 功能特色

* **RTSP 影像＋聲音串流**（`rtsp://amb82.local:554`）：
  * 串流模式：**影音同步（影像＋聲音）** / **只有影像** / **只有聲音**
  * 影像畫質（H.264）：**1080P 高畫質 (3M)** / **1080P 標準 (2M)** / **720P 流暢 (1.5M)** / **720P 省頻寬 (15fps/1M)** / **480P 低頻寬 (15fps/512K)**
  * 音訊品質（AAC，板載類比麥克風 `USE_AUDIO_AMIC`）：**16 kHz / 8 kHz**，類比增益 **+0 / +20 / +30（預設）/ +40 dB**
* **MicroSD 卡循環錄影與管理（可於網頁開關，存入 Flash）**：
  * 預設為**純 RTSP 順暢模式**（關閉自動錄影、不掛載 MP4 寫入管線以確保即時畫面流暢）；有需要時可在網頁一鍵開啟「SD 卡自動循環錄影」（每段 300 秒 / 5 分鐘 MP4，NTP 台灣時間命名）。
  * 網頁控制台可直接檢視剩餘容量、開始／暫停錄影、下載或刪除錄影檔，以及**一鍵格式化記憶卡為 FAT32**。
* **mDNS 零設定伺服器**（獨立 FreeRTOS 背景 Task）：
  * 控制台：**`http://amb82.local`**（可在網頁自訂裝置名稱）
  * RTSP：**`rtsp://amb82.local:554`**
* **AP 網頁配網、雙頻顯示與 2.4G / 5G 頻段選擇**：
  * 未設定 Wi-Fi 或 15 秒連線逾時會自動開啟熱點 **`AMB82-Setup`**（密碼 `12345678`），瀏覽 **`http://192.168.1.1`** 即可掃描並指定家用 Wi-Fi。
  * 控制台狀態列即時顯示目前連線頻段（**2.4GHz / 5GHz**）、頻道編號（Channel）與訊號強度（RSSI dBm）。
  * Wi-Fi 設定卡片支援選擇 **自動雙頻**、**指定 5GHz**（高頻寬抗干擾）或 **指定 2.4GHz**（穿牆距離遠）；對雙頻合一 Mesh 路由器會自動鎖定目標頻段訊號最強的 BSSID（只換頻段時密碼欄可留空沿用原密碼）。
* **板載指示燈**：
  * 藍燈（`LED_B` / PF9）：連線中或 AP 配網模式閃爍、Wi-Fi 連線成功恆亮。
  * 綠燈（`LED_G` / PE6）：RTSP 串流啟動後恆亮。

## 編譯與燒錄

```bash
# 1. 插上 Micro USB 1 (Log/Upload 埠) 並查詢序列埠名稱
arduino-cli board list

# 2. 編譯
cd amb82_rtsp
arduino-cli compile

# 3. 進入燒錄模式（按住 Download 鍵不放 -> 按一下 Reset 鍵 -> 放開 Download 鍵），再執行燒錄
arduino-cli upload -p /dev/cu.usbserial-xxxx

# 4. 燒錄完成後按一下 Reset 鍵，開啟序列埠監控（關閉 dtr/rts 避免干擾開機；按 Ctrl + C 離開）
arduino-cli monitor -p /dev/cu.usbserial-xxxx -c baudrate=115200,dtr=off,rts=off
```

> `sketch.yaml` 已預設 `02_UploadBaudrate=1M,09_Ard_logs=DisableAllLogs`（避開 macOS CH340 在 2M 下易出現的 `ucfg fail`，並關閉非阻塞 `WiFiServer` 的洗版提示）；若線材不穩可降速為 `02_UploadBaudrate=230400`。

## 配網與播放步驟

1. **首次配網**：用手機或電腦連上 Wi-Fi 熱點 **`AMB82-Setup`**（密碼 `12345678`）→ 瀏覽器打開 **`http://192.168.1.1`** → 掃描或輸入家用 Wi-Fi 並儲存重啟。
2. **開啟控制台**：切換回同一個家用 Wi-Fi，打開 **`http://amb82.local`** 即可隨時修改串流模式、畫質、音質、麥克風增益、mDNS 名稱與 Wi-Fi 設定。
3. **播放 RTSP 影音串流**：
   * **macOS IINA（UDP 穩定模式，強烈建議使用 `udp` 且不加 `low-latency` 以保留緩衝）**：
     ```bash
     /Applications/IINA.app/Contents/MacOS/iina-cli \
       --mpv-rtsp-transport=udp \
       rtsp://amb82.local:554
     ```
   * **VLC**：按 `⌘ + N` → 輸入 `rtsp://amb82.local:554` → 開啟（預設即為 UDP）。

## 序列埠互動指令（`115200` baud）

* `s`：顯示目前模式、mDNS 網址、IP、RTSP 網址、串流與 SD 卡錄影狀態
* `r`：手動開始／停止 SD 卡錄影
* `l`：列出 SD 卡根目錄檔案
* `w`：清除 Flash 中已儲存的 Wi-Fi 並重啟回到 `AMB82-Setup` 配網模式

## 常見問題與實測修正紀錄（AMB82-MINI / `realtek:AmebaPro2@4.1.0`）

1. **上傳時出現 `ucfg fail`（macOS CH340/CH341）**：
   * 預設 `2M`（2,000,000 bps）燒錄鮑率在 macOS 上常會握手後切速失敗。
   * **解法**：`sketch.yaml` 已預設 `02_UploadBaudrate=1M`（必要時可改 `230400`），且上傳前需先確認已關閉 `arduino-cli monitor` 並透過「按住 Download → 按 Reset → 放開 Download」進入 `[test mode PG]`。
2. **開啟序列埠監控造成亂碼或板子重置／洗版 log**：
   * 預設 `dtr=on, rts=on` 會干擾 AMB82-MINI 開機；非阻塞 `WiFiServer` 則會持續印出無害的 `[ERROR] get_available Accept connection failed`。
   * **解法**：監控時加上 `-c baudrate=115200,dtr=off,rts=off`，並在 `sketch.yaml` 加入 `09_Ard_logs=DisableAllLogs`。
3. **編譯時 `lwip/sockets.h` 報 `template with C linkage`**：
   * `realtek:AmebaPro2@4.1.0` 的 `platform_stdlib_rtl8735b.h` 內含 C++ `<atomic>` 標頭。
   * **解法**：在 `mdns_responder.h` 中直接 `#include "lwip/sockets.h"` 與 `FreeRTOS.h`，不可包在 `extern "C" { ... }` 區塊內。
4. **開機同步 NTP 校時阻塞導致綠燈不亮**：
   * 若在 `startRtspMode()` 同步呼叫 `timeClient.forceUpdate()`，網路或 NTP 回應慢會卡住 RTSP 啟動。
   * **解法**：移除開機同步校時，改為僅在偵測到 FAT32 SD 卡並建立錄影批次檔名時才呼叫 `timeClient.update()`。
5. **控制台 HTML 頁面截斷或內容重複錯位（`DOCTYPE` → `OCTYPE`）**：
   * 連續小塊 `client.print()` 後立刻 `client.stop()` 會截斷後半段 `<select>` 選項；此外 `realtek:AmebaPro2` 的 `WiFiClient::write(buf, len)` 回傳的是成功布林值 `1` 而非實際位元組數 `len`。
   * **解法**：`sendDashboard()` 改先組好完整 HTML、送出精確 `Content-Length` 與 `Content-Disposition: inline`（單封包送出 Header，避免表單送出被瀏覽器誤判成檔案下載），分塊傳送時固定推進 `ptr += chunk; remaining -= chunk;`，送完後呼叫 `client.flush()` 再關閉連線。
6. **開啟 RTSP 串流幾秒後當機（`[RTP Err][H264] RTP send fail` → `queue.c:781` → `== NS Dump ==`）**：
   * `realtek:AmebaPro2@4.1.0` 底層 `lib_rtsp2` 在使用 **RTSP over TCP**（例如 IINA 的 `--mpv-rtsp-transport=tcp`）時，一旦發生傳送失敗就會在斷線清理期間觸發 FreeRTOS `queue.c:781` 斷言崩潰（`== NS Dump ==`）。
   * **解法**：播放器務必使用 **UDP 傳輸**（IINA 加上 `--mpv-rtsp-transport=udp`，VLC 預設即為 UDP），實測 `rtp started (UDP)` 可長時間穩定播放不中斷；同時移除 `audio.configMicAGC`、補回非阻塞 `timeClient.begin()` 並將 mDNS Task Stack 擴增至 2048 words。

## MicroSD 記憶卡格式說明（FAT32 / MBR）

### 1. 讀取與錄影：必須為 FAT32（MBR）
* AmebaPro2 內建的 FatFS 預設僅支援 **FAT32**，無法讀取 **exFAT**（64GB 以上記憶卡出廠預設）、**APFS**、**NTFS** 或 **ext4**。
* 非 FAT32 的記憶卡插上後，開機掛載會失敗、無法讀取檔案也無法錄影（系統會自動降級為純 RTSP 模式）。

### 2. 網頁「一鍵格式化」的適用範圍
* 底層 `AmebaFatFS::begin()` 在掛載非 FAT32 記憶卡失敗時會一併卸載底層 SD 磁碟機（`"0:/"`），因此：
  * **原本已是 FAT32 的卡**：可直接在 `http://amb82.local` 點擊「格式化記憶卡為 FAT32」快速清空重格。
  * **原本是 exFAT / APFS / NTFS 的卡（或全新 64GB+ 大卡）**：請先在電腦上格式化成 **FAT32（MBR）** 一次，插回開發板後即可正常讀寫與在網頁一鍵重格。

### 3. 在 macOS 將記憶卡格式化為 FAT32（含 64GB / 128GB）
* **32GB 以下**：打開「磁碟工具程式」→ 選取記憶卡（外層裝置）→ **清除** → 格式選 **`MS-DOS (FAT)`**、架構選 **`主開機紀錄 (MBR)`**。
* **64GB 以上**（磁碟工具程式有時不提供 FAT32 選項，可用終端機執行）：
  ```bash
  # 1. 插卡後確認外接記憶卡的磁碟代號（例如 /dev/disk4，務必確認別選錯系統碟！）
  diskutil list external

  # 2. 將該記憶卡格式化為 FAT32 (MBR)（將 disk4 換成實際代號）
  diskutil eraseDisk FAT32 AMB82 MBRFormat /dev/disk4
  ```
  完成退出後插進 AMB82-MINI 背面卡槽、按一下 **Reset 鍵** 即可自動開始循環錄影。
