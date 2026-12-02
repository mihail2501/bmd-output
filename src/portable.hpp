#pragma once
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <windows.h>
#endif
namespace bmd {
using Json=nlohmann::json;
inline Json read_json(const std::filesystem::path& path) {
    if(!std::filesystem::exists(path))return Json::object();
    std::ifstream f(path,std::ios::binary);
    if(!f)throw std::runtime_error("Cannot read "+path.u8string());
    auto j=Json::parse(f);
    if(!j.is_object())throw std::runtime_error("Expected JSON object: "+path.u8string());
    return j;
}
inline void write_json(const std::filesystem::path& path,const Json& j) {
    auto tmp=path;tmp+=".tmp";
    {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
     if(!f)throw std::runtime_error("Cannot write "+tmp.u8string());
     f<<j.dump(2)<<'\n';f.flush();
     if(!f)throw std::runtime_error("Cannot save "+tmp.u8string());}
#ifdef _WIN32
    if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Cannot replace "+path.u8string()+" (Windows "+std::to_string(GetLastError())+")");
#else
    std::filesystem::rename(tmp,path);
#endif
}
inline void validate_playlist(const Json& doc) {
    if(doc.value("format","")!="bmd-playlist"||doc.value("version",0)!=1||!doc.contains("items")||!doc["items"].is_array()||doc["items"].size()>10000)
        throw std::runtime_error("Unsupported playlist format");
    for(const auto& item:doc["items"]){
        if(!item.is_object()||!item.contains("file")||!item["file"].is_string()||!item.contains("controls")||!item["controls"].is_object())
            throw std::runtime_error("Invalid playlist item");
        if(item.contains("skip")&&!item["skip"].is_boolean())throw std::runtime_error("Invalid Skip value");
        if(item.contains("mode")&&!item["mode"].is_number_unsigned()&&!item["mode"].is_number_integer())throw std::runtime_error("Invalid output mode");
        for(auto it=item["controls"].begin();it!=item["controls"].end();++it)
            if(!it.value().is_primitive()||it.value().is_null())throw std::runtime_error("Invalid setting value");
    }
}
}
