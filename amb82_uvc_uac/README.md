# AMB82-MINI 單線複合 USB 視訊攝影機 ＋ 麥克風（UVC 1.1 + UAC 1.0）

基於 `realtek:AmebaPro2@4.1.0` 底層 `usbd_register_class()` 從零實作的**單線複合 USB 影音裝置**，只需右側一條 **Micro USB 2 (OTG)** 線接上電腦，即可免驅動同時使用攝影機與麥克風（裝置名稱：**`AMB82-MINI Webcam & Mic`**）。

## 架構與技術規格
* **USB 複合裝置（IAD）**：VID `0x0BDA` / PID `0x8739`，運行於 `USB_SPEED_HIGH_IN_FULL`（FIFO PIO 模式 `dma_enable = 0`）。
* **影像（UVC 1.1 Bulk MJPEG）**：
  * Interface 0 (VC) + Interface 1 (VS)
  * **EP1 IN (`0x81`, Bulk)**，使用獨立 NPTX FIFO
  * 解析度 `640×480 @ 15fps` MJPEG（單包 `62 bytes` = 2-byte UVC 標頭 ＋ 60-byte JPEG，免 ZLP；正確處理 macOS `CLEAR_FEATURE(ENDPOINT_HALT)` DATA0 重置）
* **音訊（UAC 1.0 ISOC PCM）**：
  * Interface 2 (AC) + Interface 3 (AS Alt0/Alt1)
  * **EP3 IN (`0x83`, Isochronous)**，使用獨立 PTX FIFO 搭配 `SOF` 看門狗
  * 格式 **`48 kHz / 16-bit / Mono PCM`**（每 1 ms 傳送 96 bytes，板載類比麥克風 `USE_AUDIO_AMIC`）
  * **硬體增益控制（UAC Feature Unit）**：支援直接拉動 **macOS 系統設定 → 聲音 → 輸入音量滑桿**（0～+40 dB，自動對應硬體類比增益 `+0/+20/+30/+40 dB` ＋ 數位 ADC 微調）與靜音；序列埠也支援 `0/1/2/3`（類比增益）、`+ / -`（數位增益）、`m`（靜音）。
* **實測驗證**：macOS **QuickTime Player（新增影片錄製）** 免驅動同時輸出即時影像與聲音。

## 編譯與燒錄

```bash
# 1. 編譯
arduino-cli compile amb82_uvc_uac

# 2. 進入燒錄模式（按住 Download -> 按 Reset -> 放開 Download）後燒錄
arduino-cli upload -p /dev/cu.usbserial-3120 amb82_uvc_uac

# 3. 按 Reset 後開啟序列埠監控
arduino-cli monitor -p /dev/cu.usbserial-3120 -c baudrate=115200,dtr=off,rts=off
```

## macOS 實測方式
1. 將右側 **Micro USB 2 (OTG)** 接到 Mac。
2. 打開 **QuickTime Player → 檔案 → 新增影片錄製**。
3. 點錄影鈕旁的下拉箭頭，將**相機**與**麥克風**都選成 **`AMB82-MINI Webcam & Mic`**，即可同時看到即時畫面並聽到聲音！
