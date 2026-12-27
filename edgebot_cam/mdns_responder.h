#ifndef EDGEBOT_MDNS_RESPONDER_H
#define EDGEBOT_MDNS_RESPONDER_H

#include <Arduino.h>
#include <WiFi.h>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
}

// 避免 lwIP POSIX 巨集污染 Arduino 的 read()/write()/close()/poll() 方法名稱
#ifdef read
#undef read
#endif
#ifdef write
#undef write
#endif
#ifdef close
#undef close
#endif
#ifdef poll
#undef poll
#endif
#ifdef connect
#undef connect
#endif
#ifdef send
#undef send
#endif
#ifdef recv
#undef recv
#endif

class SimpleMDNSResponder {
public:
    SimpleMDNSResponder() : _sock(-1), _lastAnnounceMs(0), _taskHandle(NULL), _running(false) {}

    bool begin(const String &hostname, IPAddress ip) {
        end();
        _host = hostname;
        _host.trim();
        _host.toLowerCase();
        if (_host.length() == 0) _host = "edgebot";
        _ip = ip;

        _sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
        if (_sock < 0) {
            Serial.println("[mDNS] 建立 UDP socket 失敗");
            return false;
        }

        int reuse = 1;
        lwip_setsockopt(_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(5353);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if (lwip_bind(_sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            Serial.println("[mDNS] 綁定 UDP 5353 失敗");
            end();
            return false;
        }

        struct ip_mreq mreq;
        memset(&mreq, 0, sizeof(mreq));
        mreq.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        if (lwip_setsockopt(_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
            Serial.println("[mDNS] 加入多播群組 224.0.0.251 失敗");
            end();
            return false;
        }

        uint8_t ttl = 255;
        lwip_setsockopt(_sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));

        // 啟動時主動廣播兩次，讓 macOS / iOS 立刻快取 <hostname>.local
        sendAnnouncement();
        delay(100);
        sendAnnouncement();
        _lastAnnounceMs = millis();

        // 啟動獨立 FreeRTOS 背景 Task，避免被 HTTP 伺服器阻塞
        _running = true;
        xTaskCreate(mdnsTaskEntry, "edgebot_mdns", 1024, this, tskIDLE_PRIORITY + 1, &_taskHandle);

        Serial.print("[mDNS] 已於背景 Task 啟動：http://");
        Serial.print(_host);
        Serial.println(".local");
        return true;
    }

    void end() {
        _running = false;
        if (_taskHandle != NULL) {
            vTaskDelete(_taskHandle);
            _taskHandle = NULL;
        }
        if (_sock >= 0) {
            lwip_close(_sock);
            _sock = -1;
        }
    }

    void handle() {
        if (_sock < 0) return;

        // 每 30 秒定期廣播一次，維持 macOS Bonjour 快取
        unsigned long now = millis();
        if (now - _lastAnnounceMs >= 30000) {
            _lastAnnounceMs = now;
            sendAnnouncement();
        }

        uint8_t rxBuf[512];
        struct sockaddr_in srcAddr;
        socklen_t srcLen = sizeof(srcAddr);
        int len = lwip_recvfrom(_sock, rxBuf, sizeof(rxBuf), MSG_DONTWAIT, (struct sockaddr *)&srcAddr, &srcLen);
        if (len < 12) return;

        // 只處理標準 DNS Query (QR bit == 0)
        uint16_t flags = ((uint16_t)rxBuf[2] << 8) | rxBuf[3];
        if ((flags & 0x8000) != 0) return;

        uint16_t qdcount = ((uint16_t)rxBuf[4] << 8) | rxBuf[5];
        if (qdcount == 0 || qdcount > 16) return;

        int offset = 12;
        String targetFull = _host + ".local";
        for (uint16_t q = 0; q < qdcount; q++) {
            String qname;
            if (!parseDnsName(rxBuf, len, offset, qname)) {
                return;
            }
            if (offset + 4 > len) return;
            uint16_t qtype = ((uint16_t)rxBuf[offset] << 8) | rxBuf[offset + 1];
            offset += 4; // QTYPE + QCLASS

            qname.toLowerCase();
            if (qname == targetFull && (qtype == 1 || qtype == 255)) {
                sendAnnouncement();
                return;
            }
        }
    }

private:
    int _sock;
    String _host;
    IPAddress _ip;
    unsigned long _lastAnnounceMs;
    TaskHandle_t _taskHandle;
    volatile bool _running;

    static void mdnsTaskEntry(void *param) {
        SimpleMDNSResponder *self = (SimpleMDNSResponder *)param;
        while (self->_running) {
            self->handle();
            vTaskDelay(20 / portTICK_PERIOD_MS);
        }
        vTaskDelete(NULL);
    }

    bool parseDnsName(const uint8_t *buf, int len, int &offset, String &outName) {
        outName = "";
        int jumped = 0;
        int cur = offset;
        int safety = 0;
        while (cur < len && safety++ < 64) {
            uint8_t l = buf[cur];
            if (l == 0) {
                if (!jumped) offset = cur + 1;
                return true;
            }
            if ((l & 0xC0) == 0xC0) {
                if (cur + 1 >= len) return false;
                if (!jumped) offset = cur + 2;
                cur = ((l & 0x3F) << 8) | buf[cur + 1];
                jumped = 1;
                continue;
            }
            cur++;
            if (cur + l > len) return false;
            if (outName.length() > 0) outName += '.';
            for (uint8_t i = 0; i < l; i++) {
                outName += (char)buf[cur + i];
            }
            cur += l;
        }
        return false;
    }

    void sendAnnouncement() {
        if (_sock < 0) return;

        uint8_t pkt[256];
        int p = 0;

        // DNS Header: ID=0, Flags=0x8400 (Response, Authoritative), ANCOUNT=1
        pkt[p++] = 0x00; pkt[p++] = 0x00;
        pkt[p++] = 0x84; pkt[p++] = 0x00;
        pkt[p++] = 0x00; pkt[p++] = 0x00; // QDCOUNT
        pkt[p++] = 0x00; pkt[p++] = 0x01; // ANCOUNT = 1
        pkt[p++] = 0x00; pkt[p++] = 0x00; // NSCOUNT
        pkt[p++] = 0x00; pkt[p++] = 0x00; // ARCOUNT

        // Answer Name: <host>.local
        uint8_t hlen = (uint8_t)_host.length();
        if (hlen == 0 || hlen > 63) return;
        pkt[p++] = hlen;
        memcpy(&pkt[p], _host.c_str(), hlen);
        p += hlen;
        pkt[p++] = 5;
        memcpy(&pkt[p], "local", 5);
        p += 5;
        pkt[p++] = 0x00;

        // TYPE = A (1)
        pkt[p++] = 0x00; pkt[p++] = 0x01;
        // CLASS = IN (1) + Cache-Flush (0x8000)
        pkt[p++] = 0x80; pkt[p++] = 0x01;
        // TTL = 120 seconds
        pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 0x78;
        // RDLENGTH = 4
        pkt[p++] = 0x00; pkt[p++] = 0x04;
        // RDATA = IPv4
        pkt[p++] = _ip[0];
        pkt[p++] = _ip[1];
        pkt[p++] = _ip[2];
        pkt[p++] = _ip[3];

        struct sockaddr_in dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(5353);
        dst.sin_addr.s_addr = inet_addr("224.0.0.251");

        lwip_sendto(_sock, pkt, p, 0, (struct sockaddr *)&dst, sizeof(dst));
    }
};

#endif
