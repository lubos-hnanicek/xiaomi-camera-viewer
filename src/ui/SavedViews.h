#pragma once
#include "config/Config.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <algorithm>
#include <windows.h>

namespace xv::saved {
using Json = nlohmann::json;
inline Json key(const CameraConfig& c) {
    return Json::array({c.did, c.channel.empty() ? "0" : c.channel});
}
inline Json snapshot(const std::vector<CameraConfig>& cameras, GridLayout layout,
                     int selected, bool focused) {
    Json order=Json::array();
    for (const auto& c:cameras) order.push_back(key(c));
    return {{"version",1},{"layout",int(layout)},{"order",order},
            {"selected",selected},{"focus",focused}};
}
struct Plan {
    std::vector<size_t> order;
    GridLayout layout=GridLayout::Auto;
    int selected=-1;
    bool focus=false;
};
inline Plan resolve(const Json& j,const std::vector<CameraConfig>& cameras) {
    Plan p;
    try {
        const auto& order=j.at("order");
        const auto& layout=j.at("layout");
        if (j.at("version")!=1 || !layout.is_number_integer() || layout<0 || layout>static_cast<int>(GridLayout::Auto) ||
            !order.is_array() || !j.at("selected").is_number_integer() ||
            !j.at("focus").is_boolean()) return {};
        p.layout=GridLayout(layout.get<int>());
        std::vector<bool> used(cameras.size());
        for (size_t i=0;i<order.size();++i) {
            const auto& k=order[i];
            if (!k.is_array() || k.size()!=2 || !k[0].is_string() || !k[1].is_string()) return {};
            for (size_t a=0;a<cameras.size();++a) {
                if (used[a] || key(cameras[a])!=k) continue;
                used[a]=true;
                if (j.at("selected")==i) p.selected=int(p.order.size());
                p.order.push_back(a);
                break;
            }
        }
        if (p.order.empty()) return {};
        for(size_t a=0;a<cameras.size();++a) if(!used[a]) p.order.push_back(a);
        p.focus=p.selected>=0 && j.at("focus").get<bool>();
    } catch (const Json::exception&) { return {}; }
    return p;
}
inline Json read(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary);
    if (!in) return {};
    return Json::parse(in,nullptr,false);
}
inline bool write(const std::filesystem::path& path,const Json& j) {
    auto temp=path;
    temp+=L".tmp";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    if (!out) return false;
    out << j.dump();
    out.close();
    if (out && MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}
}
