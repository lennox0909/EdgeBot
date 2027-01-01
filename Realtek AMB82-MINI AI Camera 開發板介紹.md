# 📷 Realtek AMB82-MINI AI Camera 開發板介紹

**Realtek AMB82-MINI AI Camera** 是一款搭載瑞昱 **RTL8735B (AmebaPro2)** 系統單晶片的超低功耗 AI 影像開發板，專為電池供電的無線網路攝影機與邊緣 AI 視覺應用所設計。它將 500MHz MCU、0.4 TOPS 神經網路加速器 (NPU)、雙頻 Wi-Fi、BLE 5.1 與 H.264/H.265 硬體影像編碼器高度整合於單一晶片中。

## 🔧 核心硬體規格

* **核心晶片 (SoC)**：Realtek RTL8735BDM (AmebaPro2)，8 合 1 超低功耗 AI Wi-Fi IP Camera SoC。
* **微控制器 (MCU)**：32-bit ARMv8-M (Real-M500 / TM9)，最高時脈達 **500MHz**，內建 32KB I-Cache 與 32KB D-Cache。
* **AI 加速器 (NPU)**：內建神經網路智慧引擎 (Intelligent Engine)，運算效能達 **0.4 TOPS**，支援本地端執行 YOLOv4-Tiny、YOLOv7-Tiny、人臉偵測與辨識、TensorFlow Lite 精簡版等模型。
* **記憶體與儲存**：
  * 晶片內建 768KB ROM、512KB RAM，以及封裝內整合 **128MB DDR2** 記憶體。
  * 開發板載 **16MB 外部 SPI NOR Flash**，並配備 MicroSD 卡槽（支援 SD 3.0，最高支援 2TB 容量）。
* **影像處理與編碼 (ISP / Video)**：
  * 標配 **JXF37 1920×1080 Full HD CMOS** 影像感測器與 **130° 廣角鏡頭**（MIPI CSI-2 介面）。
  * 支援 HDR / WDR / 3DNR 影像降噪，硬體支援即時多碼流 H.265 / H.264 / JPEG 編碼（最高支援 5MP / 2K，可同時輸出 1080p@30fps + 720p@30fps）。
* **音訊介面**：內建音訊編解碼器 (ADC / DAC / I2S)，板載 1 組類比麥克風與 1 組耳機類比音訊輸出。
* **周邊與介面**：2 組 Micro USB-B、2 顆實體按鍵（Reset 與燒錄鍵）、3 顆 LED 指示燈（電源、藍燈、綠燈），提供豐富的可配置 GPIO（含 3× UART、2× SPI、I2C、PWM、12-bit ADC）。

## 📡 支援的通訊方式

* **Wi-Fi**：支援 802.11 a/b/g/n (1×1) **2.4GHz / 5GHz 雙頻無線網路**，配置外接第 4 代 IPEX 雙頻天線，支援 WMM QoS、Wi-Fi Simple Config，以及 WEP / WPA / WPA2 / WPA3 / WPS 加密協定。
* **藍牙**：支援 **Bluetooth Low Energy (BLE) 5.1**，具備 LE Secure Connections、Scatternet 與 1 Master / 1 Slave 模式。
* **有線與擴充匯流排**：USB 2.0 Host / Device、MIPI CSI-2、SD 3.0 Host、UART、SPI、I2C、I2S、SWD 除錯介面。

## 🚀 架構的先進特色

* **單晶片高整合度**：把 MCU、NPU、ISP、硬體影音編碼器、128MB DDR2 與雙頻無線通訊全部濃縮進單一模組，相較於傳統 ESP32-CAM 類方案，大幅簡化高畫質 AI 影像串流的硬體設計。
* **毫秒級快啟與微安級超低功耗**：針對電池供電的無線安防與智慧門鈴最佳化，支援毫秒級快速啟動 (Fast Boot) 與微安培 (µA) 等級待機耗電。
* **多碼流硬體編碼與 OSD**：可同時壓縮輸出多路不同解析度的 H.265/H.264/JPEG 串流，每路串流皆可獨立加上 OSD 疊加、移動偵測與隱私遮罩。
* **企業級硬體資安**：具備 ARM TrustZone（選配）、Secure Boot 安全開機與硬體加解密引擎（支援 AES、SHA-256、MD5、HMAC、RSA、ECDSA、ED25519），保障物聯網影像傳輸安全。
* **彈性邊緣 AI 模型部署**：可將自行訓練的 YOLO 等模型上傳至瑞昱官方線上轉換工具，轉成 NPU 專用的 `.nb` 格式後，透過 Arduino SDK 或直接由 SD 卡載入執行即時推論。

## 📏 外型尺寸規格

* **開發板尺寸**：**60 mm × 37.4 mm**
* **排針封裝**：標準 **DIP-30**（2.54 mm 標準間距排針），另附 5 個測試點 (Test Points)
* **供電規格**：輸入電壓 **5V**（可經由 Micro USB 或 `V_USB` / `GND` 腳位供電），建議電源供應器額定電流 **≧ 1A (1000mA)**
* **工作溫度**：-20°C ~ 85°C（以主晶片為基準）；儲存環境為 -40°C ~ 105°C

## 🗺️ 文字化開發板接腳與結構示意圖

### 開發板正面結構示意圖 (60 mm × 37.4 mm)

```text
          [ JXF37 1080P Camera Module ]
                       | | (MIPI CSI-2 FPC)
   +===================|=|===================+
   | [IPEX Ant]   [FPC Connector]   [MicroSD]|
   |                                 (Back)  |
   |  o  +-----------------------------+  o  |
   |  o  |                             |  o  |
   |  o  |      Realtek RTL8735BDM     |  o  |
   |  o  |        (AmebaPro2)          |  o  |
   |  o  |    500MHz MCU + 0.4T NPU    |  o  |
   |  o  |    128MB DDR2 + Dual WiFi   |  o  |
   |  o  |                             |  o  |
   |  o  +-----------------------------+  o  |
   |  o                                   o  |
   |  o   [MIC]    [LED_B] [LED_G]        o  |
   |  o            [PWR LED]              o  |
   |  o   [BTN: Burn]       [BTN: Reset]  o  |
   +======[Micro USB 1]=====[Micro USB 2]====+
          (Log/Upload)       (USB OTG/Pwr)
```

### 主要 GPIO 邏輯腳位與複用功能對照圖

```text
+-----+-------+-----------------------------------------------+
| Pin | Port  | 主要複用功能 (ADC / PWM / UART / SPI / I2C)    |
+-----+-------+-----------------------------------------------+
|  0  | PF5   | SPI1_MISO                                     |
|  1  | PF6   | PWM / SPI1_SCLK                               |
|  2  | PF7   | PWM / SPI1_MOSI                               |
|  3  | PF8   | PWM / SPI1_SS                                 |
|  4  | PF11  | PWM                                           |
|  5  | PF12  | PWM                                           |
|  6  | PF13  | PWM                                           |
|  7  | PF14  | PWM                                           |
|  8  | PF15  | PWM                                           |
|  9  | PF2   | ADC (A2) / I2C1_SDA (Master)                  |
| 10  | PF1   | ADC (A1) / I2C1_SCL (Master)                  |
| 11  | PF0   | ADC (A0)                                      |
| 12  | PE4   | SPI_SS   / I2C_SDA (Master)                   |
| 13  | PE3   | SPI_MOSI / I2C_SCL (Master)                   |
| 14  | PE2   | SERIAL3_RX / SPI_MISO                         |
| 15  | PE1   | SERIAL3_TX / SPI_SCLK                         |
| 16  | PD18  | GPIO / INT                                    |
| 17  | PD17  | GPIO / INT                                    |
| 18  | PD16  | SERIAL2_RX                                    |
| 19  | PD15  | SERIAL2_TX                                    |
| 20  | PD14  | GPIO / INT                                    |
| 21  | PA2   | ADC (A6) / SERIAL1_TX                         |
| 22  | PA3   | ADC (A7) / SERIAL1_RX                         |
| 23  | PF9   | PWM / LED_BUILTIN (板載藍燈 LED_B)            |
| 24  | PE6   | LED_G (板載綠燈)                              |
| 25  | PF4   | LOG_TX (序列埠除錯輸出)                       |
| 26  | PF3   | ADC (A3) / LOG_RX                             |
| 27  | PA1   | ADC (A5) / I2C2_SDA / SWD_CLK                 |
| 28  | PA0   | ADC (A4) / I2C2_SCL / SWD_DATA                |
| 29  | PF10  | GPIO / INT                                    |
+-----+-------+-----------------------------------------------+
```

## 💻 在 VS Code + PlatformIO 開發環境中需要怎麼設定？

> **重要提醒**：PlatformIO 官方目前**尚未原生支援** Realtek AmebaPro2 (RTL8735B / AMB82-MINI) 平台（GitHub 上仍處於社群請求階段）。若想在 **VS Code** 中維持 PlatformIO 的開發體驗，建議先安裝 `arduino-cli` 並註冊瑞昱官方的 AmebaPro2 Arduino Core，再透過 PlatformIO 的自訂腳本或 VS Code 終端機任務進行編譯與燒錄。

### 前置作業（安裝官方 AmebaPro2 Core）

先確認電腦已安裝 CH341 USB 轉序列埠驅動程式，並在終端機透過 `arduino-cli` 安裝官方開發板套件：

```bash
arduino-cli config add board_manager.additional_urls \
  https://github.com/Ameba-AIoT/ameba-arduino-pro2/raw/main/Arduino_package/package_realtek_amebapro2_index.json
arduino-cli core update-index
arduino-cli core install realtek:AmebaPro2
```

### 專案設定檔 (`platformio.ini`)

由於缺乏原生 `platform = realtek_ameba`，以下提供**橋接架構範本**：利用 PlatformIO 管理序列埠監控 (`monitor_speed`) 與工作區設定，並透過 `extra_scripts` 呼叫 `arduino-cli` 執行 `realtek:AmebaPro2:Ameba_AMB82-MINI` 的編譯與燒錄（實際 FQBN 名稱請依 `arduino-cli board listall` 查詢結果微調，如區分 V1 / V2 版本）：

```ini
; PlatformIO Project Configuration File (Bridged via arduino-cli for AMB82-MINI)
[env:amb82_mini]
; 因 PlatformIO 尚未原生支援 RTL8735B，此處僅作環境容器與序列埠監控設定
platform = native
monitor_speed = 115200
upload_port = COM3  ; Windows 請改為實際 COM 埠；macOS/Linux 請改為 /dev/cu.usbserial-* 或 /dev/ttyUSB0 等

; 透過自訂 Python 腳本呼叫 arduino-cli 進行編譯與燒錄
extra_scripts = pre:scripts/amb82_build_upload.py

; 自訂變數供腳本讀取 (依硬體版本選擇對應的 FQBN)
custom_fqbn = realtek:AmebaPro2:Ameba_AMB82-MINI
```

*(註：若不需維持 PlatformIO 結構，直接在 VS Code 搭配 `arduino-cli` 或安裝官方相容的 Arduino 擴充套件並載入上述 Boards Manager URL 是最省事的做法。)*

### 測試範例程式碼 (`src/main.cpp`)

以下範例會交替閃爍 AMB82-MINI 板載的藍色 LED（`LED_BUILTIN` / Pin 23 / PF9）與綠色 LED（`LED_G` / Pin 24 / PE6），並透過序列埠印出運作狀態：

```cpp
#include <Arduino.h>

// AMB82-MINI 板載 LED 腳位定義
// Pin 23 (PF9) = LED_BUILTIN / LED_B (藍燈)
// Pin 24 (PE6) = LED_G (綠燈)
#ifndef LED_B
#define LED_B 23
#endif

#ifndef LED_G
#define LED_G 24
#endif

void setup() {
    // 初始化序列埠監控，鮑率設為 115200
    Serial.begin(115200);
    while (!Serial) {
        delay(10);
    }

    pinMode(LED_B, OUTPUT);
    pinMode(LED_G, OUTPUT);

    Serial.println("=========================================");
    Serial.println("Realtek AMB82-MINI (RTL8735B) 啟動成功！");
    Serial.println("開始執行板載 LED 交替閃爍測試...");
    Serial.println("=========================================");
}

void loop() {
    // 藍燈亮、綠燈滅
    digitalWrite(LED_B, HIGH);
    digitalWrite(LED_G, LOW);
    Serial.println("[Status] Blue LED (PF9): ON  | Green LED (PE6): OFF");
    delay(1000);

    // 藍燈滅、綠燈亮
    digitalWrite(LED_B, LOW);
    digitalWrite(LED_G, HIGH);
    Serial.println("[Status] Blue LED (PF9): OFF | Green LED (PE6): ON");
    delay(1000);
}
```

> **燒錄小技巧**：上傳程式前，請先按住開發板上的 **Download（燒錄）鍵** 不放，按一下 **Reset 鍵** 後放開 Reset，再放開 Download 鍵，即可進入燒錄模式；燒錄完成後按一下 Reset 鍵即可開始執行程式。
