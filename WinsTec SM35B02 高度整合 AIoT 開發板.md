# 🧠 HUB 8735 ultra（WinsTec SM35B02）高度整合 AIoT 開發板／模組介紹

> **實測確認更新**：此開發板完整型號為 **HUB 8735 ultra**（核心採用台灣 **Winstec Corporation SM35B02 / Realtek RTL8735B AmebaPro2** 模組），板載 **USB Type-C（內建自動燒錄 IC）**、**數位 PDM 麥克風（DMIC）**、**白光補光 LED** 與 **MicroSD 卡槽**。
> 開發時請務必使用官方專屬套件 **`ideasHatch:AmebaPro2`**（板型：`ideasHatch:AmebaPro2:Ameba_HUB-8735_ultra`），完整安裝與操作步驟請見 [README.md](./README.md)。

您照片中的開發板核心搭載的是台灣廠商 **Winstec Corporation** 推出的 **WinsTec SM35B02** 高度整合 AIoT 模組（Made in Taiwan，FCC ID：`2AOAOSM35B02`，NCC 認證字號：`CCAL23Y11150T...`）。從其型號命名（`35B`）與硬體規格（500MHz ARM 處理器、NPU、MIPI 相機介面、H.264/H.265 編碼、雙頻 Wi-Fi + BLE 5.1）來看，該模組屬於 **Realtek RTL8735B（AmebaPro2）** 生態系架構，並焊接在具備雙排排針、MicroSD 卡槽與外接天線接口的載板上，專為低功耗邊緣 AI 影像辨識與物聯網應用設計。

---

## ⚙️ 核心硬體規格

* **核心處理器 (MCU)**：32 位元低功耗 ARM 處理器（ARMv8-M 架構），最高運作時脈可達 **500 MHz**
* **AI 運算引擎 (NPU)**：內建專用神經網路處理單元（NPU），支援預訓練 AI 模型加速推理（如人臉辨識、物件偵測與影像分類）
* **視訊編碼與相機介面**：
  * 支援 **MIPI CSI** 高解析度相機輸入介面（支援 1080P 影像擷取）
  * 內建硬體 **H.264 / H.265** 視訊編碼器，可進行低延遲串流傳輸
* **音訊介面**：支援數位與類比麥克風輸入（含 I2S 介面），並提供類比音訊輸出
* **儲存與擴充介面**：
  * 內建 SPI Flash 介面（腳位含 `FLASH_D0`~`FLASH_D3`）
  * 載板右側整合 **MicroSD 記憶卡槽**，方便本地端影像錄製與模型儲存
  * 提供豐富通用周邊腳位：GPIO、UART、I2S、I2C、SPI 等
* **供電與電氣特性**：
  * 5V 電源輸入 (`5VDD`)：4.75V ~ 5.25V
  * 3.3V 電源輸入 (`VDD33`)：3.135V ~ 3.465V
  * 運作溫度範圍：**-20°C ~ 85°C**

---

## 📡 支援的通訊方式

* **Wi-Fi 無線網路**：支援 **雙頻 2.4GHz / 5GHz**，符合 IEEE **802.11 a/b/g/n** 標準，適合高頻寬、低延遲的即時影像串流
* **藍牙 (Bluetooth)**：支援 **Bluetooth Low Energy (BLE) 5.1**（頻段 2402 ~ 2480 MHz），可用於低功耗裝置配網、感測器資料收集與近距離控制
* **天線架構**：模組右上角具備 **IPEX / U.FL 外接天線座**，可外接高增益雙頻天線以強化無線穿透力與收訊距離

---

## 🚀 架構的先進特色

* **端側 AI 視覺加速 (Edge AI)**：內建 NPU 運算引擎，不需將所有影像上傳雲端即可在本地端即時完成人臉辨識與影像分析，兼顧隱私與低延遲，適用於智慧家庭、智慧零售與工業智慧控制
* **雙頻 Wi-Fi 抗干擾能力**：相較於僅支援 2.4GHz 的傳統入門物聯網晶片（如一般 ESP32-CAM），支援 **5GHz Wi-Fi** 能在擁擠的無線環境中大幅提升 1080P 影音串流的穩定度
* **硬體級 H.264 / H.265 壓縮**：直接透過晶片內建編碼器壓縮高畫質影片，大幅降低 CPU 負載與網路頻寬佔用
* **高整合度與低功耗**：將 MCU、NPU、雙頻 Wi-Fi、BLE 5.1、影音編解碼與電源管理高度整合於單一金屬屏蔽模組內，並已通過台灣 NCC 與美國 FCC 認證，加速產品量產上市

---

## 📐 外型尺寸規格

* **封裝與載板形式**：核心 `SM35B02` 為金屬屏蔽罩表面貼裝模組（共 68+ 腳位定義，包含電源、MIPI、I2S、UART 與 GPIO），目前照片中已焊接於 **雙排 2.54mm 間距排針（DIP 風格）** 的綠色評估載板上
* **尺寸參考**：WinsTec 官方公開手冊中未明列該綠色測試載板的精確長寬毫米數；就外觀比例與同系列 Realtek RTL8735B 開發板（如 AMB82-MINI 採用 60 mm × 37.4 mm 雙排 2.54mm 排針配置）對照，屬於可直接插接於標準麵包板或杜邦線測試的緊湊型開發板尺寸

---

## 🗺️ 文字化開發板接腳與結構示意圖

以下依據照片正面視角繪製載板結構與主要功能區塊示意圖（實際各排針編號對應需以載板背面絲印為準）：

```text
         [ 2.54mm 上排排針 (GPIO / UART / I2C / SPI / I2S / 電源) ]
       +------------------------------------------------------------+
       | o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o       |
       |                                             +----+         |
  +----+  [周邊元件區]   +---------------------------|IPEX|=========> 外接天線
  |    |  - 電源管理IC   |                           +----+    |    | (2.4G/5G)
  |    |  - 濾波電容     |        WinsTec                      |----+--+
  |左  |  - 電阻網路     |      AIoT Module                    |MicroSD|
  |側  |  - 測試點       |     Model: SM35B02                  | 卡槽  |
  |電  |                 |   FCC ID: 2AOAOSM35B02              | (右側)|
  |路  |  [SPI Flash /   |   NCC: CCAL23Y11150T...             |----+--+
  |區  |   邏輯控制IC]   |      Made in Taiwan                 |    |
  +----+                 +-------------------------------------+    |
       |                                                            |
       | o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o  o       |
       +------------------------------------------------------------+
         [ 2.54mm 下排排針 (VDD33 / 5VDD / GND / GPIO / MIPI / 音訊) ]

  註：USB 燒錄埠、按鍵 (Reset / Download) 或 MIPI 相機排線座通常位於載板背面。
```

---

## 💻 在 VS Code + PlatformIO 開發環境中需要怎麼設定？

> **重要相容性說明**：截至目前，PlatformIO 官方尚未原生收錄 Realtek RTL8735B（AmebaPro2 / SM35B02）的標準開發板支援包。
> * **最穩定的實務開發方式**：建議在 **Arduino IDE** 安裝 Realtek 官方的 `AmebaPro2` Board Package（或於 **VS Code** 安裝 `Arduino Maker Workshop` 搭配 `arduino-cli`），即可直接編譯與燒錄 Wi-Fi、BLE 與 NPU 範例。
> * **若要在 VS Code + PlatformIO 中管理專案**：需搭配社群移植的 Ameba 平台套件，或先建立專案結構以使用 PlatformIO 的 Serial Monitor 與程式碼編輯環境。

### 📄 專案設定檔 (`platformio.ini`)

以下為對應 AmebaPro2 / RTL8735B 架構之 `platformio.ini` 設定參考範本（實際 `platform` 與 `board` 名稱需依您所安裝的社群自訂平台套件調整）：

```ini
; PlatformIO Project Configuration File
; 注意：PlatformIO 官方目前尚未原生支援 RTL8735B (AmebaPro2)
; 此設定檔供搭配社群自訂平台套件或管理專案序列埠監控使用

[env:winstec_sm35b02]
; 若使用社群移植的 Realtek Ameba 平台，請填入對應 Git URL
platform = [https://github.com/ambiot/ambpro2_arduino.git](https://github.com/ambiot/ambpro2_arduino.git)
board = ameba_rtl8735b
framework = arduino

; 序列埠監控設定（AmebaPro2 預設鮑率為 115200）
monitor_speed = 115200
upload_speed = 1500000

; 編譯除錯旗標
build_flags =
    -D BOARD_WINSTEC_SM35B02
    -D CORE_DEBUG_LEVEL=3
```

### 📝 測試範例程式碼 (`src/main.cpp`)

此範例程式可用於測試開發板的序列埠通訊與雙頻 Wi-Fi 掃描功能（相容於 Arduino 框架與 Realtek AmebaPro2 SDK）：

```cpp
#include <Arduino.h>
#include <WiFi.h>

void setup() {
    // 初始化序列埠，鮑率設為 115200
    Serial.begin(115200);
    while (!Serial) {
        delay(10);
    }

    Serial.println("=========================================");
    Serial.println("  WinsTec SM35B02 (AIoT Module) 啟動測試  ");
    Serial.println("=========================================");

    // 確認 Wi-Fi 模組狀態
    if (WiFi.status() == WL_NO_SHIELD) {
        Serial.println("[錯誤] 無法偵測到 Wi-Fi 模組！");
        while (true) {
            delay(1000);
        }
    }

    Serial.println("[資訊] 開始掃描附近 2.4GHz / 5GHz Wi-Fi 網路...");
    int numSsid = WiFi.scanNetworks();

    if (numSsid == -1) {
        Serial.println("[錯誤] 無法取得 Wi-Fi 掃描清單");
    } else {
        Serial.print("[完成] 共掃描到 ");
        Serial.print(numSsid);
        Serial.println(" 個無線網路：");

        for (int i = 0; i < numSsid; i++) {
            Serial.print("  ");
            Serial.print(i + 1);
            Serial.print(") ");
            Serial.print(WiFi.SSID(i));
            Serial.print(" \t| 訊號強度: ");
            Serial.print(WiFi.RSSI(i));
            Serial.println(" dBm");
        }
    }
}

void loop() {
    // 每 5 秒輸出一次系統存活心跳訊號
    Serial.println("[心跳] WinsTec SM35B02 運作正常...");
    delay(5000);
}
```