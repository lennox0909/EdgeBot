#ifndef EDGEBOT_WEB_SERVER_H
#define EDGEBOT_WEB_SERVER_H

#include <Arduino.h>
#include <WiFi.h>
#include "AmebaFatFS.h"
#include "MP4Recording.h"
#include "RTSP.h"
#include "config_store.h"
#include "skeleton_tracker.h"

extern "C" {
#include "sys_api.h"
}

// 由主程式提供的狀態與控制函式
extern bool isApMode;
extern bool sdCardReady;
extern bool recordingEnabled;
extern bool ledCurrentlyOn;
extern int currentAeGain;
extern int lastHandCount;
extern String lastGestureText;
extern unsigned long lastGestureMs;
extern DeviceConfig deviceCfg;
extern String apSsid;
extern AmebaFatFS fs;
extern MP4Recording mp4;
extern RTSP rtsp;

extern void startRecordingBatch();
extern bool formatSDCardFAT32(String &outMessage);
extern void applyLedStateNow();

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
        if (pair.startsWith(search)) {
            return true;
        }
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
    if (mode == STREAM_MODE_SKELETON_ONLY) return "只串流手掌骨架（Channel 3 端側 NPU，無真實影像）";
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

static String ledModeLabel(uint8_t m) {
    if (m == LED_MODE_ON) return "恆亮開啟";
    if (m == LED_MODE_AUTO) return "低亮度自動補光";
    return "關閉";
}

static void sendRedirect(WiFiClient &client, const String &location) {
    client.print("HTTP/1.1 303 See Other\r\n");
    client.print("Location: " + location + "\r\n");
    client.print("Connection: close\r\n\r\n");
}

static void sendHtmlMessage(WiFiClient &client, const String &title, const String &msg, const String &redirectUrl = "") {
    client.print("HTTP/1.1 200 OK\r\n");
    client.print("Content-Type: text/html; charset=utf-8\r\n");
    client.print("Connection: close\r\n\r\n");
    client.print("<!DOCTYPE html><html lang='zh-Hant'><head><meta charset='utf-8'>");
    client.print("<meta name='viewport' content='width=device-width,initial-scale=1'>");
    if (redirectUrl.length() > 0) {
        client.print("<meta http-equiv='refresh' content='6;url=" + htmlEscape(redirectUrl) + "'>");
    }
    client.print("<title>" + htmlEscape(title) + "</title>");
    client.print("<style>body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:24px;}");
    client.print(".box{max-width:560px;margin:40px auto;background:#1e293b;padding:24px;border-radius:14px;border:1px solid #334155;}");
    client.print("a.btn{display:inline-block;margin-top:16px;padding:10px 18px;background:#3b82f6;color:#fff;text-decoration:none;border-radius:8px;}</style>");
    client.print("</head><body><div class='box'><h2>" + htmlEscape(title) + "</h2><p>" + htmlEscape(msg) + "</p>");
    client.print("<a class='btn' href='" + (redirectUrl.length() > 0 ? htmlEscape(redirectUrl) : String("/")) + "'>返回控制台</a></div></body></html>");
}

static void sendSelectOption(WiFiClient &client, int val, int cur, const String &label) {
    client.print("<option value='" + String(val) + "'");
    if (val == cur) client.print(" selected");
    client.print(">" + htmlEscape(label) + "</option>");
}

static void sendSkeletonViewerPage(WiFiClient &client) {
    client.print("HTTP/1.1 200 OK\r\n");
    client.print("Content-Type: text/html; charset=utf-8\r\n");
    client.print("Connection: close\r\n\r\n");
    client.print(
        "<!DOCTYPE html><html lang='zh-Hant'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>EdgeBot 手掌骨架即時串流</title>"
        "<style>"
        "body{margin:0;background:#020617;color:#e2e8f0;font-family:-apple-system,BlinkMacSystemFont,sans-serif;display:flex;flex-direction:column;align-items:center;min-height:100vh;padding:16px;box-sizing:border-box;}"
        ".bar{width:100%;max-width:640px;display:flex;justify-content:space-between;align-items:center;margin-bottom:12px;gap:8px;flex-wrap:wrap;}"
        ".pill{background:#0f172a;border:1px solid #334155;padding:6px 12px;border-radius:999px;font-size:13px;}"
        ".btn{background:#2563eb;color:#fff;text-decoration:none;border:none;border-radius:8px;padding:7px 12px;font-size:13px;cursor:pointer;font-weight:600;}"
        ".btn-gray{background:#475569;}"
        "canvas{width:100%;max-width:640px;aspect-ratio:1/1;background:#0b1120;border:2px solid #1d4ed8;border-radius:16px;box-shadow:0 0 32px rgba(37,99,235,.25);}"
        ".sub{font-size:12px;color:#94a3b8;margin-top:10px;text-align:center;}"
        "</style></head><body>"
        "<div class='bar'>"
        "<a class='btn btn-gray' href='/'>← 返回控制台</a>"
        "<span class='pill' id='gst'>連線中...</span>"
        "<button class='btn btn-gray' id='mirBtn' onclick='mirror=!mirror'>鏡像切換</button>"
        "</div>"
        "<canvas id='c' width='640' height='640'></canvas>"
        "<div class='sub'>隱私保護模式：僅內部 Channel 3 (192×192 RGB) 餵給 NPU，網路只傳輸 21 個手部關節座標，不傳輸任何真實影像。</div>"
        "<script>"
        "const cv=document.getElementById('c'),ctx=cv.getContext('2d'),gst=document.getElementById('gst');"
        "let mirror=true;"
        "const links=[[0,1],[1,2],[2,3],[3,4],[5,6],[6,7],[7,8],[9,10],[10,11],[11,12],[13,14],[14,15],[15,16],[17,18],[18,19],[19,20],[0,5],[5,9],[9,13],[13,17],[0,17],[2,5]];"
        "function draw(d){"
        "ctx.clearRect(0,0,640,640);"
        "ctx.strokeStyle='#1e293b';ctx.lineWidth=1;"
        "for(let i=80;i<640;i+=80){ctx.beginPath();ctx.moveTo(i,0);ctx.lineTo(i,640);ctx.stroke();ctx.beginPath();ctx.moveTo(0,i);ctx.lineTo(640,i);ctx.stroke();}"
        "if(!d||!d.detected||!d.points||d.points.length<21){"
        "gst.textContent='等待手掌進入偵測區...';return;}"
        "gst.textContent='手勢：'+d.gesture;"
        "const pts=d.points.map(p=>[(mirror?(1-p[0]):p[0])*640,p[1]*640]);"
        "ctx.strokeStyle='#22c55e';ctx.lineWidth=6;ctx.lineCap='round';"
        "for(const [a,b] of links){ctx.beginPath();ctx.moveTo(pts[a][0],pts[a][1]);ctx.lineTo(pts[b][0],pts[b][1]);ctx.stroke();}"
        "for(let i=0;i<pts.length;i++){ctx.fillStyle=(i===0)?'#38bdf8':'#ef4444';ctx.beginPath();ctx.arc(pts[i][0],pts[i][1],7,0,Math.PI*2);ctx.fill();}"
        "}"
        "async function tick(){"
        "const ac=new AbortController();const t=setTimeout(()=>ac.abort(),1500);"
        "try{const r=await fetch('/api/hand',{cache:'no-store',signal:ac.signal});if(r.ok){draw(await r.json());}}catch(e){gst.textContent='連線重試中...';}"
        "finally{clearTimeout(t);setTimeout(tick,180);}"
        "}"
        "tick();"
        "</script></body></html>"
    );
}

static void sendDashboard(WiFiClient &client, const String &flashMsg, bool doWifiScan) {
    IPAddress ip = WiFi.localIP();
    char ipStr[32];
    snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    String mdnsHost = String(deviceCfg.hostname) + ".local";

    client.print("HTTP/1.1 200 OK\r\n");
    client.print("Content-Type: text/html; charset=utf-8\r\n");
    client.print("Connection: close\r\n\r\n");

    client.print(
        "<!DOCTYPE html><html lang='zh-Hant'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>EdgeBot 監視器控制台</title>"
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
        ".btn-red{background:#dc2626;}"
        ".btn-amber{background:#d97706;}"
        "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:10px;}"
        "th,td{text-align:left;padding:8px 6px;border-bottom:1px solid #334155;}"
        "th{color:#94a3b8;}"
        ".wifi-item{display:flex;justify-content:space-between;align-items:center;padding:8px 10px;background:#0f172a;border-radius:8px;margin-top:6px;font-size:13px;}"
        ".hint{font-size:12px;color:#94a3b8;margin-top:8px;line-height:1.5;}"
        "</style></head><body><div class='wrap'>"
    );

    client.print("<h1>EdgeBot 監視器控制台 ");
    if (isApMode) {
        client.print("<span class='badge ap'>AP 配網模式</span>");
    } else {
        client.print("<span class='badge'>家用監視器模式</span>");
    }
    client.print("</h1>");

    if (flashMsg.length() > 0) {
        client.print("<div class='msg'>" + htmlEscape(flashMsg) + "</div>");
    }

    // 卡片 1：系統與 RTSP 狀態
    client.print("<div class='card'><h2>系統與即時串流狀態</h2>");
    client.print("<div class='kv'><b>目前模式</b><span>" + String(isApMode ? "AP 配網熱點 (" + apSsid + ")" : "已連線家用 Wi-Fi") + "</span></div>");
    if (!isApMode) {
        client.print("<div class='kv'><b>Wi-Fi SSID</b><span>" + htmlEscape(String(deviceCfg.ssid)) + "</span></div>");
        client.print("<div class='kv'><b>控制台網址</b><span><code>http://" + htmlEscape(mdnsHost) + "</code> （IP: <code>" + String(ipStr) + "</code>）</span></div>");
        if (deviceCfg.streamMode == STREAM_MODE_SKELETON_ONLY) {
            client.print("<div class='kv'><b>骨架串流網址</b><span><code>http://" + htmlEscape(mdnsHost) + "/skeleton</code> （JSON API：<code>/api/hand</code>）</span></div>");
            client.print("<div class='kv'><b>目前串流設定</b><span>" + htmlEscape(streamModeLabel(deviceCfg.streamMode)) + "</span></div>");
            client.print("<div class='kv'><b>補光燈狀態</b><span>" + htmlEscape(ledModeLabel(deviceCfg.ledMode)) + " ｜ 目前：" + String(ledCurrentlyOn ? "開啟中" : "熄滅") + "（環境 AE Gain: " + String(currentAeGain) + "）</span></div>");
            client.print("<div class='row'>");
            client.print("<a class='btn btn-green' href='/skeleton'>打開即時手掌骨架畫面</a>");
            client.print("<a class='btn btn-gray' href='/'>重新整理狀態</a>");
            client.print("<form method='POST' action='/reboot' style='margin:0' onsubmit=\"return confirm('確定要重新啟動 EdgeBot 嗎？');\"><button class='btn-gray' type='submit'>重新啟動</button></form>");
            client.print("</div>");
            client.print("<div class='hint'>隱私保護：此模式不開啟 Channel 0 主影像也不啟動 RTSP，僅在晶片內部使用 Channel 3 (192×192 RGB) 餵給 NPU 並透過瀏覽器即時繪製 21 點手掌骨架。</div>");
        } else {
            String rtspMdns = "rtsp://" + mdnsHost + ":" + String(rtsp.getPort());
            String rtspIp = "rtsp://" + String(ipStr) + ":" + String(rtsp.getPort());
            client.print("<div class='kv'><b>RTSP 網址</b><span><code id='rtsp'>" + htmlEscape(rtspMdns) + "</code> <span style='color:#94a3b8;font-size:12px'>（備用：" + rtspIp + "）</span></span></div>");
            client.print("<div class='kv'><b>目前串流設定</b><span>" + htmlEscape(streamModeLabel(deviceCfg.streamMode)));
            if (deviceCfg.streamMode != STREAM_MODE_AUDIO_ONLY) {
                client.print(" ｜ " + htmlEscape(videoQualityLabel(deviceCfg.videoQuality)));
            }
            if (deviceCfg.streamMode != STREAM_MODE_VIDEO_ONLY) {
                client.print(" ｜ " + htmlEscape(audioQualityLabel(deviceCfg.audioQuality)));
            }
            client.print("</span></div>");
            client.print("<div class='kv'><b>補光燈狀態</b><span>" + htmlEscape(ledModeLabel(deviceCfg.ledMode)) + " ｜ 目前：" + String(ledCurrentlyOn ? "開啟中" : "熄滅") + "（環境 AE Gain: " + String(currentAeGain) + "，數值越高越暗）</span></div>");

            String gestureStatus = "未啟用";
            if (deviceCfg.streamMode == STREAM_MODE_AUDIO_ONLY) {
                gestureStatus = "純音訊模式下停用";
            } else if (deviceCfg.gestureEnable) {
                gestureStatus = "已啟用（NPU 運作中；請將手掌正面伸入 RTSP 藍色框內，距離約 30~70cm）";
            }
            client.print("<div class='kv'><b>AI 手勢辨識</b><span>" + htmlEscape(gestureStatus) + "</span></div>");
            client.print("<div class='kv'><b>SD 卡錄影</b><span>" + String((sdCardReady && mp4.getRecordingState()) ? "錄影中" : (sdCardReady ? "已暫停" : "未就緒（請確認 FAT32 SD 卡）")) + "</span></div>");

            client.print("<div class='row'>");
            client.print("<button class='btn-gray' type='button' onclick=\"navigator.clipboard&&navigator.clipboard.writeText(document.getElementById('rtsp').textContent);alert('已複製 RTSP 網址');\">複製 RTSP 網址</button>");
            client.print("<a class='btn btn-gray' href='/'>重新整理狀態</a>");
            if (sdCardReady) {
                client.print("<form method='POST' action='/record/toggle' style='margin:0'><button class='" + String(recordingEnabled ? "btn-amber" : "btn-green") + "' type='submit'>" + String(recordingEnabled ? "暫停 SD 錄影" : "開始 SD 錄影") + "</button></form>");
            }
            client.print("<form method='POST' action='/reboot' style='margin:0' onsubmit=\"return confirm('確定要重新啟動 EdgeBot 嗎？');\"><button class='btn-gray' type='submit'>重新啟動</button></form>");
            client.print("</div>");
            client.print("<div class='hint'>IINA 播放指令：<code>/Applications/IINA.app/Contents/MacOS/iina-cli --mpv-profile=low-latency --mpv-rtsp-transport=tcp " + htmlEscape(rtspMdns) + "</code></div>");
        }
    } else {
        client.print("<div class='kv'><b>裝置 IP</b><span><code>" + String(ipStr) + "</code></span></div>");
        client.print("<div class='hint'>請在下方輸入家裡的 Wi-Fi 帳號與密碼並儲存，開發板會自動重開機並連上家用 Wi-Fi，之後即可直接用 <code>http://" + htmlEscape(mdnsHost) + "</code> 連線。</div>");
    }
    client.print("</div>");

    // 卡片 2：LED 補光燈與 AI 手勢辨識設定
    client.print("<div class='card'><h2>LED 補光燈與 AI 手勢辨識</h2>");
    client.print("<form method='POST' action='/ai-led'>");
    client.print("<div class='grid2'>");

    client.print("<div><label for='ledmode'>內建白光補光燈模式</label><select id='ledmode' name='ledmode'>");
    sendSelectOption(client, LED_MODE_AUTO, deviceCfg.ledMode, "低亮度自動開啟補光燈（推薦）");
    sendSelectOption(client, LED_MODE_ON, deviceCfg.ledMode, "恆亮開啟");
    sendSelectOption(client, LED_MODE_OFF, deviceCfg.ledMode, "關閉補光燈");
    client.print("</select></div>");

    client.print("<div><label for='ledbright'>補光燈亮度（PWM）</label><select id='ledbright' name='ledbright'>");
    sendSelectOption(client, LED_BRIGHT_25, deviceCfg.ledBrightness, "25%（微亮）");
    sendSelectOption(client, LED_BRIGHT_50, deviceCfg.ledBrightness, "50%（標準推薦）");
    sendSelectOption(client, LED_BRIGHT_75, deviceCfg.ledBrightness, "75%（高亮度）");
    sendSelectOption(client, LED_BRIGHT_100, deviceCfg.ledBrightness, "100%（最亮）");
    client.print("</select></div>");

    client.print("<div><label for='ledsens'>自動補光靈敏度（環境暗度門檻）</label><select id='ledsens' name='ledsens'>");
    sendSelectOption(client, LED_SENS_HIGH, deviceCfg.ledSensitivity, "高靈敏（稍暗即亮，AE >= 1500）");
    sendSelectOption(client, LED_SENS_MEDIUM, deviceCfg.ledSensitivity, "標準（室內偏暗，AE >= 2500）");
    sendSelectOption(client, LED_SENS_LOW, deviceCfg.ledSensitivity, "低靈敏（僅昏暗環境，AE >= 4500）");
    client.print("</select></div>");

    client.print("<div><label for='gesture'>AI 手勢辨識（NPU + RTSP 骨架繪製）</label><select id='gesture' name='gesture'>");
    sendSelectOption(client, 1, deviceCfg.gestureEnable, "開啟手勢辨識（PalmDetect + HandLandmark）");
    sendSelectOption(client, 0, deviceCfg.gestureEnable, "關閉手勢辨識");
    client.print("</select></div>");

    client.print("</div>"); // grid2
    client.print("<div class='row'><button class='btn-green' type='submit'>儲存補光燈與手勢設定</button></div>");
    client.print("<div class='hint'>提示：只修改補光燈設定會 <b>立即生效免重開機</b>；若變更「手勢辨識開關」，系統會自動重開機以重新配置 NPU 管線。</div>");
    client.print("</form></div>");

    // 卡片 3：串流模式、畫質、音質與 mDNS 名稱設定
    client.print("<div class='card'><h2>串流選項與影音品質設定</h2>");
    client.print("<form method='POST' action='/stream'>");
    client.print("<div class='grid2'>");

    client.print("<div><label for='mode'>串流與錄影模式</label><select id='mode' name='mode'>");
    sendSelectOption(client, STREAM_MODE_AV, deviceCfg.streamMode, "影音同步（影像＋聲音）");
    sendSelectOption(client, STREAM_MODE_VIDEO_ONLY, deviceCfg.streamMode, "只有影像（純畫面，不收音）");
    sendSelectOption(client, STREAM_MODE_AUDIO_ONLY, deviceCfg.streamMode, "只有聲音（純音訊，省電低頻寬）");
    sendSelectOption(client, STREAM_MODE_SKELETON_ONLY, deviceCfg.streamMode, "只串流手掌骨架（Channel 3 端側 NPU，無真實影像）");
    client.print("</select></div>");

    client.print("<div><label for='vqual'>影像畫質（解析度／幀率／位元率）</label><select id='vqual' name='vqual'>");
    sendSelectOption(client, VIDEO_QUAL_1080P_HIGH, deviceCfg.videoQuality, "1080P 高畫質 (30fps / 3 Mbps)");
    sendSelectOption(client, VIDEO_QUAL_1080P_STD, deviceCfg.videoQuality, "1080P 標準 (30fps / 2 Mbps)");
    sendSelectOption(client, VIDEO_QUAL_720P_SMOOTH, deviceCfg.videoQuality, "720P 流暢 (30fps / 1.5 Mbps)");
    sendSelectOption(client, VIDEO_QUAL_720P_LOW, deviceCfg.videoQuality, "720P 省頻寬 (15fps / 1 Mbps)");
    sendSelectOption(client, VIDEO_QUAL_480P_ECO, deviceCfg.videoQuality, "480P 低頻寬 (15fps / 512 Kbps)");
    client.print("</select></div>");

    client.print("<div><label for='aqual'>音訊品質（取樣率）</label><select id='aqual' name='aqual'>");
    sendSelectOption(client, AUDIO_QUAL_16KHZ, deviceCfg.audioQuality, "16 kHz（清晰人聲）");
    sendSelectOption(client, AUDIO_QUAL_8KHZ, deviceCfg.audioQuality, "8 kHz（省頻寬通話品質）");
    client.print("</select></div>");

    client.print("<div><label for='mboost'>數位麥克風增益</label><select id='mboost' name='mboost'>");
    sendSelectOption(client, MIC_BOOST_12DB, deviceCfg.micBoost, "+12 dB（近距離／防爆音）");
    sendSelectOption(client, MIC_BOOST_24DB, deviceCfg.micBoost, "+24 dB（標準推薦）");
    sendSelectOption(client, MIC_BOOST_36DB, deviceCfg.micBoost, "+36 dB（遠距高靈敏度）");
    client.print("</select></div>");

    client.print("</div>"); // grid2

    client.print("<label for='host'>mDNS 裝置網址名稱（僅限英文小寫、數字與連字號，將成為 <code>http://&lt;名稱&gt;.local</code>）</label>");
    client.print("<input id='host' name='host' type='text' value='" + htmlEscape(String(deviceCfg.hostname)) + "' placeholder='edgebot'>");

    client.print("<div class='row'><button class='btn-green' type='submit'>儲存並重啟套用串流設定</button></div>");
    client.print("</form></div>");

    // 卡片 4：Wi-Fi 設定
    client.print("<div class='card'><h2>Wi-Fi 網路設定</h2>");
    client.print("<form method='POST' action='/wifi'>");
    client.print("<label for='ssid'>Wi-Fi 名稱 (SSID，支援 2.4GHz / 5GHz)</label>");
    client.print("<input id='ssid' name='ssid' type='text' required value='" + htmlEscape(String(deviceCfg.ssid)) + "' placeholder='請輸入 Wi-Fi 名稱'>");
    client.print("<label for='pass'>Wi-Fi 密碼</label>");
    client.print("<input id='pass' name='pass' type='password' placeholder='請輸入 Wi-Fi 密碼（無密碼可留空）'>");
    client.print("<div class='row'>");
    client.print("<button class='btn-green' type='submit'>儲存並重啟連線</button>");
    client.print("<a class='btn btn-gray' href='/?scan=1'>掃描附近 Wi-Fi</a>");
    client.print("</div></form>");

    if (doWifiScan) {
        int n = WiFi.scanNetworks();
        if (n > 0) {
            client.print("<div style='margin-top:12px'><div class='hint'>點擊「選取」可自動填入上方 SSID：</div>");
            int limit = n > 12 ? 12 : n;
            for (int i = 0; i < limit; i++) {
                String s = String(WiFi.SSID(i));
                if (s.length() == 0) continue;
                int32_t rssi = WiFi.RSSI(i);
                client.print("<div class='wifi-item'><span>" + htmlEscape(s) + " (" + String(rssi) + " dBm)</span>");
                client.print("<button type='button' class='btn-gray' onclick=\"document.getElementById('ssid').value='" + htmlEscape(s) + "';document.getElementById('pass').focus();\">選取</button></div>");
            }
            client.print("</div>");
        } else {
            client.print("<div class='hint'>未掃描到 Wi-Fi 網路，請直接手動輸入。</div>");
        }
    }

    client.print("<form method='POST' action='/wifi/clear' style='margin-top:12px' onsubmit=\"return confirm('確定要清除已儲存的 Wi-Fi 並重啟進入 AP 配網模式嗎？');\">");
    client.print("<button class='btn-red' type='submit'>清除已存 Wi-Fi（回到配網模式）</button></form>");
    client.print("</div>");

    // 卡片 5：MicroSD 卡內容與格式化
    client.print("<div class='card'><h2>MicroSD 記憶卡管理</h2>");
    bool mountedForList = false;
    if (sdCardReady || fs.begin()) {
        mountedForList = true;
        long long int freeBytes = fs.get_free_space();
        long long int usedBytes = fs.get_used_space();
        if (freeBytes >= 0 && usedBytes >= 0) {
            client.print("<div class='kv'><b>容量資訊</b><span>已用 " + formatBytes((uint64_t)usedBytes) + " / 剩餘 " + formatBytes((uint64_t)freeBytes) + "</span></div>");
        }

        char dirBuf[2048];
        memset(dirBuf, 0, sizeof(dirBuf));
        fs.readDir(fs.getRootPath(), dirBuf, sizeof(dirBuf));

        client.print("<table><thead><tr><th>檔案名稱</th><th>大小</th><th>操作</th></tr></thead><tbody>");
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
            client.print("<tr><td>" + htmlEscape(fname) + "</td><td>" + formatBytes(fsize) + "</td><td>");
            client.print("<a class='btn btn-gray' href='/download?file=" + enc + "'>下載</a> ");
            client.print("<form method='POST' action='/delete?file=" + enc + "' style='display:inline' onsubmit=\"return confirm('確定要刪除 " + htmlEscape(fname) + " 嗎？');\"><button class='btn-red' type='submit'>刪除</button></form>");
            client.print("</td></tr>");
            fileCount++;
            if (fileCount >= 60) break;
        }
        if (fileCount == 0) {
            client.print("<tr><td colspan='3' style='color:#94a3b8'>目前記憶卡內沒有檔案</td></tr>");
        }
        client.print("</tbody></table>");

        if (!sdCardReady && mountedForList) {
            fs.end();
        }
    } else {
        client.print("<p style='color:#fca5a5;font-size:14px'>目前無法讀取 MicroSD 卡（未插卡、接觸不良，或尚未格式化為 FAT32）。若已插卡，可直接點擊下方按鈕嘗試格式化為 FAT32。</p>");
    }

    client.print("<div class='row' style='margin-top:16px'>");
    client.print("<form method='POST' action='/sd/format' style='margin:0' onsubmit=\"return confirm('警告：這會將 MicroSD 卡完整格式化為 FAT32，清除所有錄影檔案！確定要繼續嗎？');\">");
    client.print("<button class='btn-red' type='submit'>格式化記憶卡為 FAT32（清除所有資料）</button></form>");
    client.print("</div>");
    client.print("<div class='hint'>提示：格式化會先暫停錄影、將記憶卡格式化為 FAT32，完成後自動重新啟動監視器以確保錄影管線正常掛載。</div>");
    client.print("</div>");

    client.print("</div></body></html>");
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
    if (tempMount) fs.end();
}

static void handleWebClient() {
    WiFiClient client = webServer.available();
    if (!client) {
        return;
    }

    // 切回阻塞模式搭配短逾時，避免 AmebaPro2 的 available() 在 EAGAIN 時誤關 socket，且快速釋放瀏覽器空白預連線
    client.setBlockingMode();
    client.setRecvTimeout(150);

    // 一次讀取整個 HTTP 請求（Header + Body），最多 3072 bytes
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

            if (headerEnd >= 0) {
                int bodyGot = totalRead - headerEnd;
                if (bodyGot >= contentLength) {
                    break;
                }
            }
        } else {
            // 瀏覽器空白預連線（150ms 內沒送出任何資料）直接結束，避免卡住 Port 80
            if (totalRead == 0) {
                break;
            }
            if (headerEnd >= 0 && (totalRead - headerEnd) >= contentLength) {
                break;
            }
            if (!client.connected()) {
                break;
            }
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
    Serial.print(fullTarget);
    if (body.length() > 0) {
        Serial.print(" | bodyLen=");
        Serial.print(body.length());
    }
    Serial.println();

    if (method == "GET" && path == "/") {
        bool doScan = (getFormParam(query, "scan") == "1");
        String msg = getFormParam(query, "msg");
        sendDashboard(client, msg, doScan);
    } else if (method == "GET" && path == "/skeleton") {
        sendSkeletonViewerPage(client);
    } else if (method == "GET" && path == "/api/hand") {
        String json = buildHandSkeletonJson();
        client.print("HTTP/1.1 200 OK\r\n");
        client.print("Content-Type: application/json; charset=utf-8\r\n");
        client.print("Cache-Control: no-store\r\n");
        client.print("Content-Length: " + String(json.length()) + "\r\n");
        client.print("Connection: close\r\n\r\n");
        client.print(json);
    } else if (method == "GET" && path == "/download") {
        String fname = getFormParam(query, "file");
        handleDownload(client, fname);
    } else if (method == "POST" && path == "/ai-led") {
        uint8_t oldGesture = deviceCfg.gestureEnable;
        if (hasFormParam(body, "ledmode")) {
            int ledm = getFormParam(body, "ledmode").toInt();
            if (ledm >= LED_MODE_OFF && ledm <= LED_MODE_ON) deviceCfg.ledMode = (uint8_t)ledm;
        }
        if (hasFormParam(body, "ledbright")) {
            int ledb = getFormParam(body, "ledbright").toInt();
            if (ledb >= LED_BRIGHT_25 && ledb <= LED_BRIGHT_100) deviceCfg.ledBrightness = (uint8_t)ledb;
        }
        if (hasFormParam(body, "ledsens")) {
            int leds = getFormParam(body, "ledsens").toInt();
            if (leds >= LED_SENS_HIGH && leds <= LED_SENS_LOW) deviceCfg.ledSensitivity = (uint8_t)leds;
        }
        if (hasFormParam(body, "gesture")) {
            int gest = getFormParam(body, "gesture").toInt();
            deviceCfg.gestureEnable = gest ? 1 : 0;
        }

        saveDeviceConfig(deviceCfg);
        applyLedStateNow();

        if (oldGesture != deviceCfg.gestureEnable) {
            sendHtmlMessage(
                client,
                "手勢辨識設定已變更，正在重開機套用",
                "手勢辨識已設為「" + String(deviceCfg.gestureEnable ? "開啟" : "關閉") + "」，系統將在 2 秒後重啟以重新配置 NPU 管線。",
                "/"
            );
            client.flush();
            delay(500);
            client.stop();
            delay(1500);
            sys_reset();
            return;
        } else {
            sendRedirect(client, "/?msg=" + urlEncode("已儲存並即時套用補光燈設定（" + ledModeLabel(deviceCfg.ledMode) + "）"));
        }
    } else if (method == "POST" && path == "/stream") {
        if (hasFormParam(body, "mode")) {
            int mode = getFormParam(body, "mode").toInt();
            if (mode >= STREAM_MODE_AV && mode <= STREAM_MODE_SKELETON_ONLY) deviceCfg.streamMode = (uint8_t)mode;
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
            if (mboost >= MIC_BOOST_12DB && mboost <= MIC_BOOST_36DB) deviceCfg.micBoost = (uint8_t)mboost;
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
        client.flush();
        delay(500);
        client.stop();
        delay(1500);
        sys_reset();
        return;
    } else if (method == "POST" && path == "/wifi") {
        String newSsid = getFormParam(body, "ssid");
        String newPass = getFormParam(body, "pass");
        newSsid.trim();
        if (newSsid.length() == 0) {
            sendHtmlMessage(client, "設定失敗", "Wi-Fi 名稱 (SSID) 不能為空。");
        } else {
            memset(deviceCfg.ssid, 0, sizeof(deviceCfg.ssid));
            memset(deviceCfg.pass, 0, sizeof(deviceCfg.pass));
            strncpy(deviceCfg.ssid, newSsid.c_str(), sizeof(deviceCfg.ssid) - 1);
            strncpy(deviceCfg.pass, newPass.c_str(), sizeof(deviceCfg.pass) - 1);
            saveDeviceConfig(deviceCfg);
            String mdnsUrl = "http://" + String(deviceCfg.hostname) + ".local/";
            sendHtmlMessage(
                client,
                "Wi-Fi 已儲存，正在重開機",
                "已將 Wi-Fi 設為「" + newSsid + "」。開發板將在 2 秒後重啟並連上該網路，請切換回同一個 Wi-Fi 後前往 " + mdnsUrl
            );
            client.flush();
            delay(500);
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
        client.flush();
        delay(500);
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
        if (!sdCardReady) {
            resultMsg = "尚未偵測到 FAT32 SD 卡，無法啟動錄影。";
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
        sendHtmlMessage(
            client,
            ok ? "SD 卡格式化完成，正在重啟" : "SD 卡格式化失敗",
            fmtMsg,
            ok ? String("/") : String("")
        );
        client.flush();
        delay(500);
        client.stop();
        if (ok) {
            delay(1500);
            sys_reset();
        }
        return;
    } else if (method == "POST" && path == "/reboot") {
        sendHtmlMessage(client, "正在重新啟動", "開發板將於 2 秒後重新啟動。", "/");
        client.flush();
        delay(500);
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
