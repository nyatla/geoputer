#pragma once
#include <string_view>
namespace geoputer::wifi {
inline bool canonicalHost(std::string_view host,std::string_view ip) {
    return host==ip || (host.size()==ip.size()+3 && host.substr(0,ip.size())==ip && host.substr(ip.size())==":80");
}

inline bool captiveProbe(std::string_view host, std::string_view path) {
    if (host.size() >= 3 && host.substr(host.size()-3) == ":80") host.remove_suffix(3);
    if (host == "captive.apple.com" || host == "www.apple.com")
        return path == "/hotspot-detect.html" || path == "/library/test/success.html";
    if (host == "connectivitycheck.gstatic.com" || host == "connectivitycheck.android.com" ||
        host == "clients3.google.com" || host == "www.google.com")
        return path == "/generate_204" || path == "/gen_204";
    if (host == "www.msftconnecttest.com" || host == "ipv6.msftconnecttest.com")
        return path == "/connecttest.txt";
    return host == "www.msftncsi.com" && path == "/ncsi.txt";
}

// Only used for links from the connection page. Direct browser access does
// not depend on identifying the browser.
inline bool captiveWindow(std::string_view agent) {
    const auto has = [agent](std::string_view token) { return agent.find(token) != agent.npos; };
    if (has("CaptiveNetworkSupport") || (has("Android") && has("; wv"))) return true;
    const bool ios = has("iPhone") || has("iPad") || has("iPod");
    return ios && has("AppleWebKit/") &&
        !has("Safari/") && !has("CriOS/") && !has("FxiOS/") && !has("EdgiOS/");
}
}
