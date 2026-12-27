#include <Arduino.h>
#include <WiFi.h>

void setup() {
    // 初始化序列埠，AmebaPro2 預設鮑率為 115200
    Serial.begin(115200);
    delay(1500);

    Serial.println("=========================================");
    Serial.println("  WinsTec SM35B02 (RTL8735B) 啟動測試    ");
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
            Serial.print("\t| 訊號強度: ");
            Serial.print(WiFi.RSSI(i));
            Serial.println(" dBm");
        }
    }
}

void loop() {
    Serial.println("[心跳] WinsTec SM35B02 運作正常...");
    delay(5000);
}
