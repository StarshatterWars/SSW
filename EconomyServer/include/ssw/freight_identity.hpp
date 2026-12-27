#pragma once
#include <string>
#include <string_view>

namespace ssw::freight {
struct identity { std::string hull, name; };
// Both wire projections and clients talking to pre-upgrade servers use the
// same 128-bit journey key. No dependency on arrival order or local RNG.
inline identity for_journey(std::string_view key)
{
    std::string hull;
    for (char c:key) {
        if (c=='-' || c=='{' || c=='}') continue;
        if (c>='a' && c<='f') c=char(c-'a'+'A');
        if (!((c>='0' && c<='9') || (c>='A' && c<='F'))) return {};
        hull+=c;
    }
    if (hull.size()!=32 || hull.find_first_not_of('0')==std::string::npos) return {};
    // A reversible permutation of the nonzero GUIDs distinguishes hull and job.
    const std::string digits="0123456789ABCDEF";
    for (char& c:hull) c=digits[(digits.find(c)+1)%16];
    if (hull.find_first_not_of('0')==std::string::npos) hull.assign(32,'1');
    static constexpr const char* names[]={"Meridian","Venture","Atlas","Wayfarer","Resolute","Kestrel","Prospect","Nomad"};
    return {hull,std::string(names[digits.find(hull.front())%8])+"-"+hull.substr(0,6)+hull.substr(26)};
}
}
