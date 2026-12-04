#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace geoputer::wifi {

inline constexpr uint8_t AccessPointAddress[]{192, 168, 4, 1};
inline constexpr char PortalPath[] = "/connect";

struct PortalProbe {
    std::string_view host;
    std::string_view path;
    bool android;
};

inline constexpr PortalProbe PortalProbes[]{
    {"connectivitycheck.gstatic.com", "/generate_204", true},
    {"connectivitycheck.android.com", "/generate_204", true},
    {"captive.apple.com", "/hotspot-detect.html", false},
    {"www.msftconnecttest.com", "/connecttest.txt", false},
    {"www.msftncsi.com", "/ncsi.txt", false},
    {"detectportal.firefox.com", "/canonical.html", false},
};

inline bool portalHostMatches(std::string_view host, std::string_view expected) {
    if (host.size() != expected.size()) return false;
    for (size_t i = 0; i < host.size(); ++i) {
        const char ch = host[i];
        if ((ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch) != expected[i]) return false;
    }
    return true;
}

inline const PortalProbe* findPortalProbe(std::string_view host, std::string_view path) {
    if (host.size() >= 3 && host.substr(host.size() - 3) == ":80") host.remove_suffix(3);
    for (const auto& probe : PortalProbes) {
        if (path == probe.path && portalHostMatches(host, probe.host)) return &probe;
    }
    return nullptr;
}

// Standard UDP queries for the probe hosts only. Ignore other DNS traffic,
// and never forward it on this local-only access point.
inline size_t makePortalDnsReply(uint8_t* packet, size_t size, size_t capacity) {
    constexpr size_t header_bytes = 12;
    if (size < header_bytes + 5 || size > capacity || (packet[2] & 0xf8) ||
        packet[4] != 0 || packet[5] != 1 || packet[6] || packet[7] || packet[8] || packet[9]) return 0;
    char host[64];
    size_t count = 0;
    size_t pos = header_bytes;
    while (pos < size && packet[pos] != 0) {
        const auto label = packet[pos++];
        if (label > 63 || label > size - pos || count + label + 1 > sizeof(host) ||
            std::memchr(packet + pos, '.', label)) return 0;
        if (count) host[count++] = '.';
        std::memcpy(host + count, packet + pos, label);
        count += label;
        pos += label;
    }
    if (size - pos < 5 || packet[pos + 3] != 0 || packet[pos + 4] != 1) return 0;
    bool known_host = false;
    for (const auto& probe : PortalProbes) {
        if (portalHostMatches({host, count}, probe.host)) {
            known_host = true;
            break;
        }
    }
    if (!known_host) return 0;

    const bool ipv4 = packet[pos + 1] == 0 && packet[pos + 2] == 1;
    pos += 5;
    constexpr uint8_t answer[]{0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 0, 0, 4,
        AccessPointAddress[0], AccessPointAddress[1], AccessPointAddress[2], AccessPointAddress[3]};
    if (ipv4 && capacity - pos < sizeof(answer)) return 0;
    packet[2] = 0x84 | (packet[2] & 1); // QR, AA, and the request's RD bit.
    packet[3] = 0;
    packet[7] = ipv4 ? 1 : 0;
    packet[10] = packet[11] = 0; // Drop trailing records such as EDNS.
    if (ipv4) {
        std::memcpy(packet + pos, answer, sizeof(answer));
        pos += sizeof(answer);
    }
    return pos;
}

inline constexpr char PortalPage[] = R"PORTAL(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="format-detection" content="telephone=no,address=no,email=no,url=no">
<title>Connected to Geoputer</title>
<style>
:root{color-scheme:light dark}
*{box-sizing:border-box}
body{margin:0;background:Canvas;color:CanvasText;font:16px/1.6 system-ui,sans-serif}
main{max-width:34rem;margin:auto;padding:clamp(16px,5vw,32px)}
header{display:flex;justify-content:flex-end;margin-bottom:1.2rem}
select{font:inherit;color:inherit;background:Canvas;border:1px solid;border-radius:4px;padding:6px 10px;min-height:44px}
h1{font-size:clamp(1.4rem,5vw,2rem);line-height:1.25;margin:0 0 .65rem}
p{margin:0 0 .8rem}
section{border-top:1px solid;margin-top:1.15rem;padding-top:1rem}
.open{display:block;min-height:44px;padding:.65rem .8rem;border:1px solid;border-radius:4px;color:LinkText;font-weight:600;text-align:center;text-decoration:none}
.open:hover{text-decoration:underline}
.open:focus-visible{outline:2px solid;outline-offset:3px}
</style>
</head>
<body>
<main>
<header><select id="language" aria-label="Language / 表示言語">
<option value="ja" lang="ja">日本語</option>
<option value="en" lang="en" selected>English</option>
</select></header>
<h1 id="title">Connected to Geoputer</h1>
<p id="intro">This Wi-Fi is for connecting to Geoputer and does not provide internet access.</p>
<section id="android-help" hidden>
<a id="open" class="open" href="/">Open management page</a>
</section>
</main>
<script>
'use strict';
const messages={
 ja:{
  title:'Geoputerに接続しました',
  intro:'このWi-FiはGeoputerとの接続用です。インターネット接続はありません。',
  open:'管理画面を開く'
 },
 en:{
  title:'Connected to Geoputer',
  intro:'This Wi-Fi is for connecting to Geoputer and does not provide internet access.',
  open:'Open management page'
 }
};
const language=document.getElementById('language');
function show(value){
 document.documentElement.lang=value;
 document.title=messages[value].title;
 for(const [id,text] of Object.entries(messages[value]))document.getElementById(id).textContent=text;
 language.value=value;
}
const android=/Android/i.test(navigator.userAgent)||new URLSearchParams(location.search).get('android')==='1';
document.getElementById('android-help').hidden=!android;
language.addEventListener('change',()=>show(language.value));
show(/^ja(?:-|$)/i.test(navigator.language||'')?'ja':'en');
</script>
</body>
</html>)PORTAL";

}  // namespace geoputer::wifi
