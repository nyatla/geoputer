#pragma once
#include <string_view>
namespace geoputer::wifi {
inline bool canonicalHost(std::string_view host,std::string_view ip) {
    return host==ip || (host.size()==ip.size()+3 && host.substr(0,ip.size())==ip && host.substr(ip.size())==":80");
}

}
