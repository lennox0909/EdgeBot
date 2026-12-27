# EdgeBot

基於 **WinsTec SM35B02（Realtek RTL8735B / AmebaPro2）** AIoT 開發板的邊緣運算專案。

> **重要提醒**：WinsTec SM35B02 核心為 **Realtek RTL8735B（AmebaPro2 架構，與 AMB82-MINI 同系列）**，具備 500 MHz ARMv8-M、NPU、MIPI CSI、H.264/H.265 硬體編碼與 2.4GHz / 5GHz 雙頻 Wi-Fi + BLE 5.1。它**不是 ESP32**，請使用 Realtek AmebaPro2 官方 Arduino Core，而非 ESP-IDF 或 ESP32 套件。
>
> 詳細硬體規格與腳位說明請參閱 [WinsTec SM35B02 高度整合 AIoT 開發板.md](./WinsTec%20SM35B02%20高度整合%20AIoT%20開發板.md)。

---

## 專案結構

```text
EdgeBot/
├── README.md
├── .gitignore
├── WinsTec SM35B02 高度整合 AIoT 開發板.md   # 開發板硬體規格與結構介紹
└── sm35b02_wifi_test/                      # 序列埠與 2.4G/5G Wi-Fi 掃描測試程式
    ├── sketch.yaml                         # arduino-cli 預設開發板與序列埠設定
    └── sm35b02_wifi_test.ino               # 測試主程式
```

---

## 開發環境建置（macOS + `arduino-cli`）

### 1. 安裝 `arduino-cli`

```bash
brew install arduino-cli
```

### 2. 初始化設定並加入 Realtek AmebaPro2 官方套件來源

```bash
arduino-cli config init
arduino-cli config add board_manager.additional_urls \
  https://github.com/Ameba-AIoT/ameba-arduino-pro2/raw/main/Arduino_package/package_realtek_amebapro2_index.json
```

### 3. 更新索引並安裝 `realtek:AmebaPro2` 核心

```bash
arduino-cli core update-index
arduino-cli core install realtek:AmebaPro2
```

安裝完成後會一併包含 AmebaPro2 編譯工具鏈、燒錄工具與預訓練 NN 模型。可執行以下指令確認開發板 FQBN：

```bash
arduino-cli board listall | grep -i ameba
# 預期輸出：AMB82-MINI   realtek:AmebaPro2:Ameba_AMB82-MINI
```

---

## 編譯、燒錄與測試（`sm35b02_wifi_test`）

`sm35b02_wifi_test/sketch.yaml` 已預設好開發板型號與自動燒錄模式：

```yaml
default_fqbn: realtek:AmebaPro2:Ameba_AMB82-MINI:01_AutoUploadMode=Enable
default_port_config:
  baudrate: "115200"
```

### 1. 編譯程式

```bash
cd sm35b02_wifi_test
arduino-cli compile
```

### 2. 查詢開發板序列埠

接上 USB 線後執行：

```bash
arduino-cli board list
```

記下 macOS 偵測到的序列埠（例如 `/dev/cu.usbserial-2120`）。

### 3. 燒錄韌體

```bash
arduino-cli upload -p /dev/cu.usbserial-2120
```

成功時會看到類似以下輸出：

```text
  Enter Auto Flash Mode!
  Start Upload Flash
    Uploading..............................upload success
  End Upload Flash
```

### 4. 開啟序列埠監控

```bash
arduino-cli monitor -p /dev/cu.usbserial-2120 -c baudrate=115200
```

* 若開啟時只看到 `[心跳]` 訊息，按一下板子上的 **Reset** 鍵即可重新觀看開機與 2.4GHz / 5GHz Wi-Fi 掃描清單。
* 離開監控請按 `Ctrl + C`。

---

## 常見問題排除（Troubleshooting）

### 燒錄時出現 `ping fail` / `Uart boot fail` / `download fail`

Realtek AmebaPro2 的 `Auto Flash Mode` 預設為關閉（`Disable`），且即使失敗，燒錄工具仍可能在結尾誤印 `upload success`。若遇到 `ping fail` 或 `download fail`，請依序確認：

1. **開啟自動燒錄模式**（SM35B02 載板實測支援）：
   ```bash
   arduino-cli upload -p /dev/cu.usbserial-2120 \
     -b realtek:AmebaPro2:Ameba_AMB82-MINI:01_AutoUploadMode=Enable
   ```
2. **若仍無法自動進入，改用手動進入 UART Download 模式**：
   * 按住板子上的 **Download / Boot** 鍵不放 → 按一下 **Reset** 鍵後放開 → 放開 **Download / Boot** 鍵，再執行 `arduino-cli upload`。
3. **降低燒錄鮑率**（預設為 `2M`，若線材或 USB-UART 晶片不穩定可降至 `230400`）：
   ```bash
   arduino-cli upload -p /dev/cu.usbserial-2120 \
     -b realtek:AmebaPro2:Ameba_AMB82-MINI:01_AutoUploadMode=Enable,02_UploadBaudrate=230400
   ```
