# AMB82-MINI 自製 USB Audio Class 1.0 (UAC 1.0) USB 麥克風

直接基於 `realtek:AmebaPro2@4.1.0` 底層 `usbd_register_class()` 實作的標準 **USB Audio Class 1.0（UAC 1.0）** 麥克風驅動，免安裝驅動程式即可讓 macOS / Windows / Linux 辨識為 **`AMB82-MINI UAC Mic`**。

## 技術規格
* **USB 介面**：USB Full-Speed（`USB_SPEED_HIGH_IN_FULL`、`dma_enable = 0` FIFO PIO 模式，VID `0x0BDA` / PID `0x873A`），使用 **EP3 IN (`0x83`) Isochronous** 端點（`bInterval = 1`，每幀 1 ms）搭配 `SOF` 看門狗防漏幀。
* **音訊格式**：`48 kHz`、`16-bit`、單聲道 PCM（每 1 ms 傳送 96 bytes，每秒約 1,000 個 USB ISOC 封包）。
* **硬體增益控制（UAC Feature Unit）**：支援直接拉動 **macOS 系統設定 → 聲音 → 輸入音量滑桿**（0～+40 dB，自動對應硬體類比增益 `+0/+20/+30/+40 dB` ＋ 數位 ADC 微調）與靜音；序列埠也支援 `0/1/2/3`（類比增益）、`+ / -`（數位增益）、`m`（靜音）。
* **音訊來源**：AMB82-MINI 板載類比麥克風（`USE_AUDIO_AMIC`），經由自訂 MMF2 Sink 寫入 16KB Ring Buffer 餵給 USB ISOC 傳送。
* **實測驗證**：macOS 免驅動辨識為 `AMB82-MINI UAC Mic`，連續傳送超過 50,000+ USB 封包穩定收音無中斷。
* **指示燈**：
  * **藍燈 (`LED_B`)**：保持熄滅。
  * **綠燈 (`LED_G`)**：平時熄滅，僅於電腦端開啟麥克風收音（且未靜音）時亮起。
  * *(註：板載紅色電源燈 `PWR LED` 為硬體供電直連，無法由軟體關閉)*

## 接線方式
1. **左側 `Micro USB 1 (Log/Upload)`**：連接電腦供燒錄與序列埠監控（`115200` baud）。
2. **右側 `Micro USB 2 (USB OTG/Pwr)`**：使用**具備資料傳輸功能的 Micro USB 線**連接電腦，系統就會辨識出 **`AMB82-MINI UAC Mic`**。

## 編譯與燒錄

```bash
# 1. 編譯
arduino-cli compile amb82_uac_mic

# 2. 進入燒錄模式（按住 Download -> 按 Reset -> 放開 Download）後燒錄
arduino-cli upload -p /dev/cu.usbserial-3120 amb82_uac_mic

# 3. 按 Reset 後開啟序列埠監控
arduino-cli monitor -p /dev/cu.usbserial-3120 -c baudrate=115200,dtr=off,rts=off
```

## 測試方式（macOS）
1. 插上右側 **Micro USB 2 (OTG)** 到 Mac。
2. 打開 **系統設定 → 聲音 → 輸入**，應可看到 **`AMB82-MINI UAC Mic`**。
3. 打開 **QuickTime Player → 檔案 → 新增音訊錄製**（輸入選 `AMB82-MINI UAC Mic`），此時板載綠燈應會亮起，對著麥克風講話即可即時聽到／錄下聲音。
4. 在序列埠輸入 `t` 可切換為 **1 kHz 標準測試音**，方便排除環境音量問題。
