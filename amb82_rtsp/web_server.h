#ifndef AMB82_WEB_SERVER_H
#define AMB82_WEB_SERVER_H

#include <Arduino.h>
#include <WiFi.h>
#include "AmebaFatFS.h"
#include "MP4Recording.h"
#include "RTSP.h"
#include "config_store.h"

extern "C" {
#include "sys_api.h"
}

extern bool isApMode;
extern bool sdCardReady;
extern bool mp4Initialized;
extern bool recordingEnabled;
extern DeviceConfig deviceCfg;
extern String apSsid;
extern AmebaFatFS fs;
extern MP4Recording mp4;
extern RTSP rtsp;

extern void startRecordingBatch();
extern bool formatSDCardFAT32(String &outMessage);
extern String getCurrentWiFiBandInfo();

static WiFiServer webServer(80, TCP_MODE, NON_BLOCKING_MODE);

static String urlDecode(const String &src) {
    String out;
    out.reserve(src.length());
    for (unsigned int i = 0; i < src.length(); i++) {
        char c = src[i];
        if (c == '+') {
            out += ' ';
        } else if (c == '%' && i + 2 < src.length()) {
            char hex[3] = { src[i + 1], src[i + 2], '\0' };
            out += (char)strtol(hex, NULL, 16);
            i += 2;
        } else {
            out += c;
        }
    }
    return out;
}

static String htmlEscape(const String &src) {
    String out;
    out.reserve(src.length() + 16);
    for (unsigned int i = 0; i < src.length(); i++) {
        char c = src[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&#39;";
        else out += c;
    }
    return out;
}

static String urlEncode(const String &src) {
    String out;
    const char *hex = "0123456789ABCDEF";
    for (unsigned int i = 0; i < src.length(); i++) {
        uint8_t c = (uint8_t)src[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[(c >> 4) & 0x0F];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

static bool hasFormParam(const String &body, const String &key) {
    String search = key + "=";
    int start = 0;
    while (start < (int)body.length()) {
        int amp = body.indexOf('&', start);
        if (amp < 0) amp = body.length();
        String pair = body.substring(start, amp);
        if (pair.startsWith(search)) return true;
        start = amp + 1;
    }
    return false;
}

static String getFormParam(const String &body, const String &key) {
    String search = key + "=";
    int start = 0;
    while (start < (int)body.length()) {
        int amp = body.indexOf('&', start);
        if (amp < 0) amp = body.length();
        String pair = body.substring(start, amp);
        if (pair.startsWith(search)) {
            return urlDecode(pair.substring(search.length()));
        }
        start = amp + 1;
    }
    return "";
}

static bool isSafeFilename(const String &name) {
    if (name.length() == 0 || name.length() > 120) return false;
    if (name.indexOf("..") >= 0 || name.indexOf('/') >= 0 || name.indexOf('\\') >= 0) return false;
    return true;
}

static String formatBytes(uint64_t bytes) {
    char buf[32];
    if (bytes >= (1024ULL * 1024ULL * 1024ULL)) {
        snprintf(buf, sizeof(buf), "%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= (1024ULL * 1024ULL)) {
        snprintf(buf, sizeof(buf), "%.2f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        snprintf(buf, sizeof(buf), "%.1f KB", (double)bytes / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
    }
    return String(buf);
}

static String streamModeLabel(uint8_t mode) {
    if (mode == STREAM_MODE_VIDEO_ONLY) return "只有影像（純畫面）";
    if (mode == STREAM_MODE_AUDIO_ONLY) return "只有聲音（純音訊）";
    return "影音同步（影像＋聲音）";
}

static String videoQualityLabel(uint8_t q) {
    switch (q) {
        case VIDEO_QUAL_1080P_HIGH:   return "1080P 高畫質 (30fps / 3 Mbps)";
        case VIDEO_QUAL_1080P_STD:    return "1080P 標準 (30fps / 2 Mbps)";
        case VIDEO_QUAL_720P_SMOOTH:  return "720P 流暢 (30fps / 1.5 Mbps)";
        case VIDEO_QUAL_720P_LOW:     return "720P 省頻寬 (15fps / 1 Mbps)";
        case VIDEO_QUAL_480P_ECO:     return "480P 低頻寬 (15fps / 512 Kbps)";
        default:                      return "1080P 標準";
    }
}

static String audioQualityLabel(uint8_t q) {
    return (q == AUDIO_QUAL_8KHZ) ? "8 kHz（省頻寬通話品質）" : "16 kHz（清晰人聲）";
}

static String wifiBandPrefLabel(uint8_t b) {
    if (b == WIFI_BAND_2G) return "指定 2.4GHz（穿透力佳）";
    if (b == WIFI_BAND_5G) return "指定 5GHz（高頻寬抗干擾）";
    return "自動雙頻（2.4G / 5G）";
}

static void sendRedirect(WiFiClient &client, const String &location) {
    String hdr = "HTTP/1.1 303 See Other\r\n"
                 "Location: " + location + "\r\n"
                 "Cache-Control: no-store\r\n"
                 "Content-Length: 0\r\n"
                 "Connection: close\r\n\r\n";
    client.write((const uint8_t *)hdr.c_str(), hdr.length());
    client.flush();
    delay(25);
}

static void sendHtmlResponse(WiFiClient &client, const String &html) {
    String hdr = "HTTP/1.1 200 OK\r\n"
                 "Content-Type: text/html; charset=utf-8\r\n"
                 "Content-Disposition: inline\r\n"
                 "Cache-Control: no-store\r\n"
                 "Content-Length: " + String(html.length()) + "\r\n"
                 "Connection: close\r\n\r\n";
    client.write((const uint8_t *)hdr.c_str(), hdr.length());

    const uint8_t *ptr = (const uint8_t *)html.c_str();
    size_t remaining = html.length();
    while (remaining > 0 && client.connected()) {
        size_t chunk = remaining > 1024 ? 1024 : remaining;
        size_t ok = client.write(ptr, chunk);
        if (ok == 0) {
            break;
        }
        ptr += chunk;
        remaining -= chunk;
        delay(2);
    }
    client.flush();
    delay(40);
}

static void sendHtmlMessage(WiFiClient &client, const String &title, const String &msg, const String &redirectUrl = "") {
    String html;
    html.reserve(1024);
    html += "<!DOCTYPE html><html lang='zh-Hant'><head><meta charset='utf-8'>";
    html += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
    if (redirectUrl.length() > 0) {
        html += "<meta http-equiv='refresh' content='6;url=" + htmlEscape(redirectUrl) + "'>";
    }
    html += "<title>" + htmlEscape(title) + "</title>";
    html += "<style>body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:24px;}";
    html += ".box{max-width:560px;margin:40px auto;background:#1e293b;padding:24px;border-radius:14px;border:1px solid #334155;}";
    html += "a.btn{display:inline-block;margin-top:16px;padding:10px 18px;background:#3b82f6;color:#fff;text-decoration:none;border-radius:8px;}</style>";
    html += "</head><body><div class='box'><h2>" + htmlEscape(title) + "</h2><p>" + htmlEscape(msg) + "</p>";
    html += "<a class='btn' href='" + (redirectUrl.length() > 0 ? htmlEscape(redirectUrl) : String("/")) + "'>返回控制台</a></div></body></html>";
    sendHtmlResponse(client, html);
}

static void appendSelectOption(String &html, int val, int cur, const String &label) {
    html += "<option value='" + String(val) + "'";
    if (val == cur) html += " selected";
    html += ">" + htmlEscape(label) + "</option>";
}

static void sendDashboard(WiFiClient &client, const String &flashMsg, bool doWifiScan) {
    IPAddress ip = WiFi.localIP();
    char ipStr[32];
    snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    String mdnsHost = String(deviceCfg.hostname) + ".local";

    String html;
    html.reserve(8192);

    html +=
        "<!DOCTYPE html><html lang='zh-Hant'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>AMB82-MINI RTSP 控制台</title>"
        "<style>"
        "body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:16px;}"
        ".wrap{max-width:860px;margin:0 auto;}"
        "h1{font-size:22px;margin:0 0 16px;display:flex;align-items:center;gap:10px;flex-wrap:wrap;}"
        ".badge{font-size:12px;padding:4px 10px;border-radius:999px;background:#1d4ed8;color:#fff;}"
        ".badge.ap{background:#d97706;}"
        ".card{background:#1e293b;border:1px solid #334155;border-radius:14px;padding:18px;margin-bottom:16px;}"
        ".card h2{font-size:16px;margin:0 0 12px;color:#93c5fd;}"
        ".msg{background:#064e3b;border:1px solid #10b981;color:#d1fae5;padding:12px 14px;border-radius:10px;margin-bottom:16px;}"
        ".kv{display:grid;grid-template-columns:130px 1fr;gap:8px;font-size:14px;margin-bottom:6px;}"
        ".kv b{color:#94a3b8;}"
        "code{background:#0f172a;padding:3px 8px;border-radius:6px;color:#38bdf8;word-break:break-all;}"
        "label{display:block;font-size:13px;color:#cbd5e1;margin:10px 0 4px;}"
        "input[type=text],input[type=password],select{width:100%;box-sizing:border-box;padding:10px 12px;border-radius:8px;border:1px solid #475569;background:#0f172a;color:#f8fafc;font-size:14px;}"
        ".grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px;}"
        "@media(max-width:600px){.grid2{grid-template-columns:1fr;}}"
        ".row{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px;}"
        "button,.btn{cursor:pointer;border:none;border-radius:8px;padding:9px 14px;font-size:13px;font-weight:600;color:#fff;background:#2563eb;text-decoration:none;display:inline-block;}"
        "button:hover,.btn:hover{opacity:.9;}"
        ".btn-gray{background:#475569;}"
        ".btn-green{background:#059669;}"
        ".btn-amber{background:#d97706;}"
        ".btn-red{background:#dc2626;}"
        "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:10px;}"
        "th,td{text-align:left;padding:8px 6px;border-bottom:1px solid #334155;}"
        "th{color:#94a3b8;}"
        ".wifi-item{display:flex;justify-content:space-between;align-items:center;padding:8px 10px;background:#0f172a;border-radius:8px;margin-top:6px;font-size:13px;}"
        ".hint{font-size:12px;color:#94a3b8;margin-top:8px;line-height:1.5;}"
        "</style></head><body><div class='wrap'>";

    html += "<h1>AMB82-MINI RTSP 控制台 ";
    if (isApMode) {
        html += "<span class='badge ap'>AP 配網模式</span>";
    } else {
        html += "<span class='badge'>RTSP 串流中</span>";
    }
    html += "</h1>";

    if (flashMsg.length() > 0) {
        html += "<div class='msg'>" + htmlEscape(flashMsg) + "</div>";
    }

    // 卡片 1：系統與 RTSP 狀態
    html += "<div class='card'><h2>系統與即時 RTSP 狀態</h2>";
    html += "<div class='kv'><b>目前模式</b><span>" + String(isApMode ? "AP 配網熱點 (" + apSsid + ")" : "已連線家用 Wi-Fi") + "</span></div>";
    if (!isApMode) {
        html += "<div class='kv'><b>Wi-Fi 連線</b><span>" + htmlEscape(String(deviceCfg.ssid)) + " ｜ " + htmlEscape(getCurrentWiFiBandInfo()) + "（偏好：" + htmlEscape(wifiBandPrefLabel(deviceCfg.wifiBand)) + "）</span></div>";
        html += "<div class='kv'><b>mDNS 控制台</b><span><code>http://" + htmlEscape(mdnsHost) + "</code> （IP: <code>" + String(ipStr) + "</code>）</span></div>";
        String rtspMdns = "rtsp://" + mdnsHost + ":" + String(rtsp.getPort());
        String rtspIp = "rtsp://" + String(ipStr) + ":" + String(rtsp.getPort());
        html += "<div class='kv'><b>RTSP 串流網址</b><span><code id='rtsp'>" + htmlEscape(rtspMdns) + "</code> <span style='color:#94a3b8;font-size:12px'>（備用：" + rtspIp + "）</span></span></div>";
        html += "<div class='kv'><b>目前串流設定</b><span>" + htmlEscape(streamModeLabel(deviceCfg.streamMode));
        if (deviceCfg.streamMode != STREAM_MODE_AUDIO_ONLY) {
            html += " ｜ " + htmlEscape(videoQualityLabel(deviceCfg.videoQuality));
        }
        if (deviceCfg.streamMode != STREAM_MODE_VIDEO_ONLY) {
            html += " ｜ " + htmlEscape(audioQualityLabel(deviceCfg.audioQuality));
        }
        html += "</span></div>";
        html += "<div class='kv'><b>SD 卡錄影</b><span>" + String((mp4Initialized && mp4.getRecordingState()) ? "錄影中（分段循環 MP4，每段 5 分鐘）" : (mp4Initialized ? "已暫停" : (sdCardReady ? "已關閉（純 RTSP 順暢模式，可在下方開啟）" : "未就緒（請確認 FAT32 SD 卡）"))) + "</span></div>";
        html += "<div class='row'>";
        html += "<button class='btn-gray' type='button' onclick=\"copyEl('rtsp',this)\">複製 RTSP 網址</button>";
        html += "<button class='btn-gray' type='button' onclick=\"copyEl('iina',this)\">複製 IINA 指令</button>";
        html += "<a class='btn btn-gray' href='/'>重新整理狀態</a>";
        if (mp4Initialized) {
            html += "<form method='POST' action='/record/toggle' style='margin:0'><button class='" + String(recordingEnabled ? "btn-amber" : "btn-green") + "' type='submit'>" + String(recordingEnabled ? "暫停 SD 錄影" : "開始 SD 錄影") + "</button></form>";
        }
        html += "<form method='POST' action='/reboot' style='margin:0' onsubmit=\"return confirm('確定要重新啟動 AMB82-MINI 嗎？');\"><button class='btn-gray' type='submit'>重新啟動</button></form>";
        html += "</div>";
        html += "<div class='hint'>IINA 播放指令（UDP 穩定模式）：<code id='iina'>/Applications/IINA.app/Contents/MacOS/iina-cli --mpv-rtsp-transport=udp " + htmlEscape(rtspMdns) + "</code></div>";
    } else {
        html += "<div class='kv'><b>裝置 IP</b><span><code>" + String(ipStr) + "</code></span></div>";
        html += "<div class='hint'>請在下方輸入 Wi-Fi 帳號與密碼並儲存，開發板會自動重開機並連上指定 Wi-Fi，之後可直接以 <code>http://" + htmlEscape(mdnsHost) + "</code> 與 <code>rtsp://" + htmlEscape(mdnsHost) + ":554</code> 連線。</div>";
    }
    html += "</div>";

    // 卡片 2：串流設定與 mDNS
    html += "<div class='card'><h2>RTSP 串流與 mDNS 設定</h2>";
    html += "<form method='POST' action='/stream'>";
    html += "<div class='grid2'>";

    html += "<div><label for='mode'>串流與錄影模式</label><select id='mode' name='mode'>";
    appendSelectOption(html, STREAM_MODE_AV, deviceCfg.streamMode, "影音同步（影像＋聲音）");
    appendSelectOption(html, STREAM_MODE_VIDEO_ONLY, deviceCfg.streamMode, "只有影像（純畫面）");
    appendSelectOption(html, STREAM_MODE_AUDIO_ONLY, deviceCfg.streamMode, "只有聲音（純音訊）");
    html += "</select></div>";

    html += "<div><label for='vqual'>影像畫質（H.264）</label><select id='vqual' name='vqual'>";
    appendSelectOption(html, VIDEO_QUAL_1080P_HIGH, deviceCfg.videoQuality, "1080P 高畫質 (30fps / 3 Mbps)");
    appendSelectOption(html, VIDEO_QUAL_1080P_STD, deviceCfg.videoQuality, "1080P 標準 (30fps / 2 Mbps)");
    appendSelectOption(html, VIDEO_QUAL_720P_SMOOTH, deviceCfg.videoQuality, "720P 流暢 (30fps / 1.5 Mbps)");
    appendSelectOption(html, VIDEO_QUAL_720P_LOW, deviceCfg.videoQuality, "720P 省頻寬 (15fps / 1 Mbps)");
    appendSelectOption(html, VIDEO_QUAL_480P_ECO, deviceCfg.videoQuality, "480P 低頻寬 (15fps / 512 Kbps)");
    html += "</select></div>";

    html += "<div><label for='aqual'>音訊取樣率（AAC）</label><select id='aqual' name='aqual'>";
    appendSelectOption(html, AUDIO_QUAL_16KHZ, deviceCfg.audioQuality, "16 kHz（清晰人聲）");
    appendSelectOption(html, AUDIO_QUAL_8KHZ, deviceCfg.audioQuality, "8 kHz（省頻寬通話品質）");
    html += "</select></div>";

    html += "<div><label for='mboost'>板載類比麥克風增益</label><select id='mboost' name='mboost'>";
    appendSelectOption(html, AMIC_BOOST_0DB, deviceCfg.micBoost, "+0 dB（原音／極近距離）");
    appendSelectOption(html, AMIC_BOOST_20DB, deviceCfg.micBoost, "+20 dB（防爆音）");
    appendSelectOption(html, AMIC_BOOST_30DB, deviceCfg.micBoost, "+30 dB（標準推薦）");
    appendSelectOption(html, AMIC_BOOST_40DB, deviceCfg.micBoost, "+40 dB（遠距高靈敏度）");
    html += "</select></div>";

    html += "</div>";

    html += "<label for='sdrec'>開機自動 SD 卡循環錄影（純看即時串流建議關閉以獲得最佳流暢度）</label>";
    html += "<select id='sdrec' name='sdrec'>";
    appendSelectOption(html, 0, deviceCfg.sdRecordEnable, "關閉（純 RTSP 即時串流最順暢，推薦）");
    appendSelectOption(html, 1, deviceCfg.sdRecordEnable, "開啟（同時錄影至 FAT32 SD 卡，每段 5 分鐘）");
    html += "</select>";

    html += "<label for='host'>mDNS 裝置名稱（將成為 <code>http://&lt;名稱&gt;.local</code> 與 <code>rtsp://&lt;名稱&gt;.local:554</code>）</label>";
    html += "<input id='host' name='host' type='text' value='" + htmlEscape(String(deviceCfg.hostname)) + "' placeholder='amb82'>";

    html += "<div class='row'><button class='btn-green' type='submit'>儲存並重啟套用串流設定</button></div>";
    html += "</form></div>";

    // 卡片 3：Wi-Fi 設定
    html += "<div class='card'><h2>Wi-Fi 網路連線設定</h2>";
    html += "<form method='POST' action='/wifi'>";
    html += "<label for='ssid'>Wi-Fi 名稱 (SSID，支援 2.4GHz / 5GHz)</label>";
    html += "<input id='ssid' name='ssid' type='text' required value='" + htmlEscape(String(deviceCfg.ssid)) + "' placeholder='請輸入 Wi-Fi 名稱'>";
    html += "<label for='pass'>Wi-Fi 密碼</label>";
    html += "<input id='pass' name='pass' type='password' placeholder='若只換頻段且沿用原密碼可留空'>";
    html += "<label for='band'>連線頻段偏好（雙頻合一路由器如 Deco Mesh 可指定 2.4G 或 5G）</label>";
    html += "<select id='band' name='band'>";
    appendSelectOption(html, WIFI_BAND_AUTO, deviceCfg.wifiBand, "自動雙頻（由系統挑選最佳訊號）");
    appendSelectOption(html, WIFI_BAND_5G, deviceCfg.wifiBand, "指定 5GHz（高頻寬、1080P 串流較穩）");
    appendSelectOption(html, WIFI_BAND_2G, deviceCfg.wifiBand, "指定 2.4GHz（穿牆能力較佳、距離較遠）");
    html += "</select>";
    html += "<div class='row'>";
    html += "<button class='btn-green' type='submit'>儲存並重啟連線</button>";
    html += "<a class='btn btn-gray' href='/?scan=1'>掃描附近 Wi-Fi</a>";
    html += "</div></form>";

    if (doWifiScan) {
        int n = WiFi.scanNetworks();
        if (n > 0) {
            html += "<div style='margin-top:12px'><div class='hint'>點擊「選取」可自動填入上方 SSID：</div>";
            int limit = n > 12 ? 12 : n;
            for (int i = 0; i < limit; i++) {
                String s = String(WiFi.SSID(i));
                if (s.length() == 0) continue;
                int32_t rssi = WiFi.RSSI(i);
                html += "<div class='wifi-item'><span>" + htmlEscape(s) + " (" + String(rssi) + " dBm)</span>";
                html += "<button type='button' class='btn-gray' onclick=\"document.getElementById('ssid').value='" + htmlEscape(s) + "';document.getElementById('pass').focus();\">選取</button></div>";
            }
            html += "</div>";
        } else {
            html += "<div class='hint'>未掃描到 Wi-Fi 網路，請直接手動輸入。</div>";
        }
    }

    html += "<form method='POST' action='/wifi/clear' style='margin-top:12px' onsubmit=\"return confirm('確定要清除已儲存的 Wi-Fi 並重啟進入 AP 配網模式嗎？');\">";
    html += "<button class='btn-red' type='submit'>清除已存 Wi-Fi（回到配網模式）</button></form>";
    html += "</div>";

    // 卡片 4：MicroSD 卡內容與格式化
    html += "<div class='card'><h2>MicroSD 記憶卡管理</h2>";
    bool tempMount = false;
    if (sdCardReady || fs.begin()) {
        if (!sdCardReady) tempMount = true;
        long long int freeBytes = fs.get_free_space();
        long long int usedBytes = fs.get_used_space();
        if (freeBytes >= 0 && usedBytes >= 0) {
            html += "<div class='kv'><b>容量資訊</b><span>已用 " + formatBytes((uint64_t)usedBytes) + " / 剩餘 " + formatBytes((uint64_t)freeBytes) + "</span></div>";
        }

        char dirBuf[2048];
        memset(dirBuf, 0, sizeof(dirBuf));
        fs.readDir(fs.getRootPath(), dirBuf, sizeof(dirBuf));

        html += "<table><thead><tr><th>檔案名稱</th><th>大小</th><th>操作</th></tr></thead><tbody>";
        char *p = dirBuf;
        int fileCount = 0;
        while (strlen(p) > 0) {
            String fname = String(p);
            p += fname.length() + 1;
            if (fname == "System Volume Information" || fname.startsWith(".")) {
                continue;
            }
            String fullPath = String(fs.getRootPath()) + fname;
            if (!fs.isFile((char *)fullPath.c_str())) {
                continue;
            }
            uint32_t fsize = 0;
            File f = fs.open(fullPath);
            if (f) {
                fsize = f.size();
                f.close();
            }
            String enc = urlEncode(fname);
            html += "<tr><td>" + htmlEscape(fname) + "</td><td>" + formatBytes(fsize) + "</td><td>";
            html += "<a class='btn btn-gray' href='/download?file=" + enc + "'>下載</a> ";
            html += "<form method='POST' action='/delete?file=" + enc + "' style='display:inline' onsubmit=\"return confirm('確定要刪除 " + htmlEscape(fname) + " 嗎？');\"><button class='btn-red' type='submit'>刪除</button></form>";
            html += "</td></tr>";
            fileCount++;
            if (fileCount >= 60) break;
        }
        if (fileCount == 0) {
            html += "<tr><td colspan='3' style='color:#94a3b8'>目前記憶卡內沒有檔案</td></tr>";
        }
        html += "</tbody></table>";

        if (tempMount) fs.end();
    } else {
        html += "<p style='color:#fca5a5;font-size:14px'>目前無法讀取 MicroSD 卡（未插卡、接觸不良，或尚未格式化為 FAT32）。若已插卡，可直接點擊下方按鈕格式化為 FAT32。</p>";
    }

    html += "<div class='row' style='margin-top:16px'>";
    html += "<form method='POST' action='/sd/format' style='margin:0' onsubmit=\"return confirm('警告：這會將 MicroSD 卡完整格式化為 FAT32，清除所有錄影檔案！確定要繼續嗎？');\">";
    html += "<button class='btn-red' type='submit'>格式化記憶卡為 FAT32（清除所有資料）</button></form>";
    html += "</div>";
    html += "<div class='hint'>提示：格式化會先暫停錄影、將記憶卡格式化為 FAT32，完成後自動重新啟動並啟用錄影。</div>";
    html += "</div>";

    html += "</div><script>"
            "function copyEl(id,btn){"
            "var el=document.getElementById(id);if(!el)return;"
            "var t=el.textContent;"
            "function ok(){var o=btn.textContent;btn.textContent='已複製 ✓';setTimeout(function(){btn.textContent=o;},1500);}"
            "if(navigator.clipboard&&window.isSecureContext){navigator.clipboard.writeText(t).then(ok).catch(fb);}else{fb();}"
            "function fb(){var a=document.createElement('textarea');a.value=t;a.style.position='fixed';a.style.opacity='0';document.body.appendChild(a);a.focus();a.select();"
            "try{if(document.execCommand('copy'))ok();else prompt('請手動複製：',t);}catch(e){prompt('請手動複製：',t);}document.body.removeChild(a);}"
            "}"
            "</script></body></html>";

    sendHtmlResponse(client, html);
}

static void handleDownload(WiFiClient &client, const String &fname) {
    if (!isSafeFilename(fname)) {
        sendHtmlMessage(client, "無效檔名", "不允許存取該檔案路徑。");
        return;
    }

    bool tempMount = false;
    if (!sdCardReady) {
        if (!fs.begin()) {
            sendHtmlMessage(client, "SD 卡未就緒", "無法掛載 MicroSD 卡。");
            return;
        }
        tempMount = true;
    }

    String fullPath = String(fs.getRootPath()) + fname;
    File f = fs.open(fullPath);
    if (!f) {
        if (tempMount) fs.end();
        sendHtmlMessage(client, "找不到檔案", "記憶卡中找不到 " + fname);
        return;
    }

    uint32_t totalSize = f.size();
    client.print("HTTP/1.1 200 OK\r\n");
    client.print("Content-Type: application/octet-stream\r\n");
    client.print("Content-Disposition: attachment; filename=\"" + fname + "\"\r\n");
    client.print("Content-Length: " + String(totalSize) + "\r\n");
    client.print("Connection: close\r\n\r\n");

    uint8_t buf[4096];
    while (client.connected()) {
        int n = f.read(buf, sizeof(buf));
        if (n <= 0) break;
        client.write(buf, n);
    }

    f.close();
    client.flush();
    delay(20);
    if (tempMount) fs.end();
}

static void handleWebClient() {
    WiFiClient client = webServer.available();
    if (!client) {
        return;
    }

    client.setBlockingMode();
    client.setRecvTimeout(150);

    char rawBuf[3073];
    int totalRead = 0;
    int headerEnd = -1;
    int contentLength = 0;
    unsigned long startMs = millis();

    while (totalRead < 3072 && (millis() - startMs < 500)) {
        int n = client.read((uint8_t *)(rawBuf + totalRead), 3072 - totalRead);
        if (n > 0) {
            totalRead += n;
            rawBuf[totalRead] = '\0';

            if (headerEnd < 0) {
                char *pEnd = strstr(rawBuf, "\r\n\r\n");
                if (pEnd != NULL) {
                    headerEnd = (int)(pEnd - rawBuf) + 4;
                    String hdrs = String(rawBuf).substring(0, headerEnd);
                    String lowerHdrs = hdrs;
                    lowerHdrs.toLowerCase();
                    int clPos = lowerHdrs.indexOf("content-length:");
                    if (clPos >= 0) {
                        int clEnd = lowerHdrs.indexOf('\n', clPos);
                        if (clEnd < 0) clEnd = lowerHdrs.length();
                        String clVal = lowerHdrs.substring(clPos + 15, clEnd);
                        clVal.trim();
                        contentLength = clVal.toInt();
                    }
                }
            }

            if (headerEnd >= 0 && (totalRead - headerEnd) >= contentLength) {
                break;
            }
        } else {
            if (totalRead == 0) break;
            if (headerEnd >= 0 && (totalRead - headerEnd) >= contentLength) break;
            if (!client.connected()) break;
        }
    }

    if (totalRead <= 0) {
        client.stop();
        return;
    }

    rawBuf[totalRead] = '\0';
    String fullReq = String(rawBuf);
    int lineEnd = fullReq.indexOf("\r\n");
    if (lineEnd < 0) lineEnd = fullReq.indexOf('\n');
    if (lineEnd <= 0) {
        client.stop();
        return;
    }

    String reqLine = fullReq.substring(0, lineEnd);
    String body = (headerEnd >= 0 && totalRead > headerEnd) ? fullReq.substring(headerEnd) : "";

    int sp1 = reqLine.indexOf(' ');
    int sp2 = reqLine.indexOf(' ', sp1 + 1);
    if (sp1 < 0 || sp2 < 0) {
        client.stop();
        return;
    }

    String method = reqLine.substring(0, sp1);
    String fullTarget = reqLine.substring(sp1 + 1, sp2);
    String path = fullTarget;
    String query = "";
    int qPos = fullTarget.indexOf('?');
    if (qPos >= 0) {
        path = fullTarget.substring(0, qPos);
        query = fullTarget.substring(qPos + 1);
    }

    Serial.print("[Web] ");
    Serial.print(method);
    Serial.print(" ");
    Serial.println(fullTarget);

    if (method == "GET" && path == "/") {
        bool doScan = (getFormParam(query, "scan") == "1");
        String msg = getFormParam(query, "msg");
        sendDashboard(client, msg, doScan);
    } else if (method == "GET" && path == "/download") {
        String fname = getFormParam(query, "file");
        handleDownload(client, fname);
    } else if (method == "POST" && path == "/stream") {
        if (hasFormParam(body, "mode")) {
            int mode = getFormParam(body, "mode").toInt();
            if (mode >= STREAM_MODE_AV && mode <= STREAM_MODE_AUDIO_ONLY) deviceCfg.streamMode = (uint8_t)mode;
        }
        if (hasFormParam(body, "vqual")) {
            int vqual = getFormParam(body, "vqual").toInt();
            if (vqual >= VIDEO_QUAL_1080P_HIGH && vqual <= VIDEO_QUAL_480P_ECO) deviceCfg.videoQuality = (uint8_t)vqual;
        }
        if (hasFormParam(body, "aqual")) {
            int aqual = getFormParam(body, "aqual").toInt();
            if (aqual >= AUDIO_QUAL_16KHZ && aqual <= AUDIO_QUAL_8KHZ) deviceCfg.audioQuality = (uint8_t)aqual;
        }
        if (hasFormParam(body, "mboost")) {
            int mboost = getFormParam(body, "mboost").toInt();
            if (mboost >= AMIC_BOOST_0DB && mboost <= AMIC_BOOST_40DB) deviceCfg.micBoost = (uint8_t)mboost;
        }
        if (hasFormParam(body, "sdrec")) {
            deviceCfg.sdRecordEnable = (getFormParam(body, "sdrec").toInt() != 0) ? 1 : 0;
        }
        String newHost = String(deviceCfg.hostname);
        if (hasFormParam(body, "host")) {
            newHost = sanitizeHostname(getFormParam(body, "host"));
            memset(deviceCfg.hostname, 0, sizeof(deviceCfg.hostname));
            strncpy(deviceCfg.hostname, newHost.c_str(), sizeof(deviceCfg.hostname) - 1);
        }

        saveDeviceConfig(deviceCfg);

        String targetUrl = isApMode ? String("/") : ("http://" + newHost + ".local/");
        sendHtmlMessage(
            client,
            "串流設定已儲存，正在重開機套用",
            "模式：" + streamModeLabel(deviceCfg.streamMode) + "｜畫質：" + videoQualityLabel(deviceCfg.videoQuality) + "｜音質：" + audioQualityLabel(deviceCfg.audioQuality) + "｜mDNS：http://" + newHost + ".local",
            targetUrl
        );
        client.stop();
        delay(1500);
        sys_reset();
        return;
    } else if (method == "POST" && path == "/wifi") {
        String newSsid = getFormParam(body, "ssid");
        String newPass = getFormParam(body, "pass");
        int newBand = hasFormParam(body, "band") ? getFormParam(body, "band").toInt() : deviceCfg.wifiBand;
        newSsid.trim();
        if (newSsid.length() == 0) {
            sendHtmlMessage(client, "設定失敗", "Wi-Fi 名稱 (SSID) 不能為空。");
        } else {
            bool sameSsid = (newSsid == String(deviceCfg.ssid));
            memset(deviceCfg.ssid, 0, sizeof(deviceCfg.ssid));
            strncpy(deviceCfg.ssid, newSsid.c_str(), sizeof(deviceCfg.ssid) - 1);
            // 若只切換頻段且密碼留空，保留原本儲存的密碼；若換新 SSID 則更新密碼
            if (newPass.length() > 0 || !sameSsid) {
                memset(deviceCfg.pass, 0, sizeof(deviceCfg.pass));
                strncpy(deviceCfg.pass, newPass.c_str(), sizeof(deviceCfg.pass) - 1);
            }
            if (newBand >= WIFI_BAND_AUTO && newBand <= WIFI_BAND_5G) {
                deviceCfg.wifiBand = (uint8_t)newBand;
            }
            saveDeviceConfig(deviceCfg);
            String mdnsUrl = "http://" + String(deviceCfg.hostname) + ".local/";
            sendHtmlMessage(
                client,
                "Wi-Fi 已儲存，正在重開機",
                "已將 Wi-Fi 設為「" + newSsid + "」（" + wifiBandPrefLabel(deviceCfg.wifiBand) + "）。開發板將在 2 秒後重啟並連上該網路，請確認連線後前往 " + mdnsUrl,
                isApMode ? String("") : mdnsUrl
            );
            client.stop();
            delay(1500);
            sys_reset();
            return;
        }
    } else if (method == "POST" && path == "/wifi/clear") {
        clearWiFiInConfig(deviceCfg);
        sendHtmlMessage(
            client,
            "已清除 Wi-Fi 設定",
            "開發板即將重開機並回到 AP 配網模式（熱點名稱：" + apSsid + "）。"
        );
        client.stop();
        delay(1500);
        sys_reset();
        return;
    } else if (method == "POST" && path == "/delete") {
        String fname = getFormParam(query, "file");
        String resultMsg = "刪除失敗";
        if (isSafeFilename(fname)) {
            bool tempMount = false;
            if (!sdCardReady && fs.begin()) tempMount = true;
            if (sdCardReady || tempMount) {
                String fullPath = String(fs.getRootPath()) + fname;
                if (fs.remove(fullPath)) {
                    resultMsg = "已刪除檔案：" + fname;
                } else {
                    resultMsg = "無法刪除檔案（可能正在錄影中）：" + fname;
                }
                if (tempMount) fs.end();
            }
        }
        sendRedirect(client, "/?msg=" + urlEncode(resultMsg));
    } else if (method == "POST" && path == "/record/toggle") {
        String resultMsg;
        if (!mp4Initialized) {
            resultMsg = "目前未啟用 SD 卡錄影，請先在串流設定中開啟「開機自動 SD 卡循環錄影」並重啟。";
        } else {
            recordingEnabled = !recordingEnabled;
            if (recordingEnabled) {
                startRecordingBatch();
                resultMsg = "已開始 SD 卡循環錄影。";
            } else {
                mp4.end();
                resultMsg = "已暫停 SD 卡錄影。";
            }
        }
        sendRedirect(client, "/?msg=" + urlEncode(resultMsg));
    } else if (method == "POST" && path == "/sd/format") {
        String fmtMsg;
        bool ok = formatSDCardFAT32(fmtMsg);
        if (ok) {
            sendHtmlMessage(
                client,
                "SD 卡格式化完成，正在重啟",
                fmtMsg,
                "/"
            );
            client.stop();
            delay(1500);
            sys_reset();
            return;
        } else {
            sendRedirect(client, "/?msg=" + urlEncode(fmtMsg));
        }
    } else if (method == "POST" && path == "/reboot") {
        sendHtmlMessage(client, "正在重新啟動", "開發板將於 2 秒後重新啟動。", "/");
        client.stop();
        delay(1500);
        sys_reset();
        return;
    } else {
        sendRedirect(client, "/");
    }

    client.stop();
}

#endif
