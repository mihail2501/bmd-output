#pragma once
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <algorithm>
#include <cctype>
#include <utility>

namespace bmd {
inline std::string connection_label(const std::string& value) {
    if(value=="hdmi")return "HDMI";
    if(value=="sdi")return "SDI";
    if(value=="opticalsdi")return "Optical SDI";
    if(value=="svideo")return "S-Video";
    if(value=="component")return "Component";
    if(value=="composite")return "Composite";
    return value; // Keep unfamiliar connections reported by other/future boards.
}
inline std::string property_label(std::string key) {
    std::replace(key.begin(),key.end(),'_',' ');
    if(!key.empty())key[0]=static_cast<char>(std::toupper(static_cast<unsigned char>(key[0])));
    return key;
}
inline std::string detail_scalar(const nlohmann::json& value) {
    if(value.is_string())return value.get<std::string>();
    if(value.is_null())return "Not reported";
    if(value.is_boolean())return value.get<bool>()?"Yes":"No";
    return value.dump();
}
inline void detail_property(std::ostringstream& out,const std::string& label,const nlohmann::json& value,int indent=0) {
    const std::string pad(indent,' ');
    out<<pad<<label<<':';
    if(value.is_object()) {
        out<<"\r\n";
        for(auto it=value.begin();it!=value.end();++it)detail_property(out,property_label(it.key()),it.value(),indent+2);
    }else if(value.is_array()) {
        out<<"\r\n";
        for(const auto& item:value) {
            if(item.is_structured())detail_property(out,"Item",item,indent+2);
            else out<<pad<<"  - "<<detail_scalar(item)<<"\r\n";
        }
    }else out<<' '<<detail_scalar(value)<<"\r\n";
}
inline std::string device_details_text(const nlohmann::json& device) {
    std::ostringstream out;
    for(auto entry:{std::pair<const char*,const char*>{"name","Device"},{"index","Device index"},{"id","Device ID"}}) {
        if(device.value("virtual",false)&&std::string(entry.first)=="index")continue;
        detail_property(out,entry.second,device.contains(entry.first)?device.at(entry.first):nlohmann::json());
    }
    out<<"\r\nVideo output connections";
    if(device.contains("connections")&&device["connections"].is_array()&&!device["connections"].empty()) {
        out<<" ("<<device["connections"].size()<<"):\r\n";
        for(const auto& connection:device["connections"])
            out<<"  - "<<(connection.is_string()?connection_label(connection.get<std::string>()):detail_scalar(connection))<<"\r\n";
    }else out<<(device.value("virtual",false)?":\r\n  Driver default (virtual output; no physical connector)\r\n":":\r\n  Not reported by the driver\r\n");
    for(auto it=device.begin();it!=device.end();++it)
        if(it.key()!="name"&&it.key()!="index"&&it.key()!="id"&&it.key()!="connections") {
            out<<"\r\n";detail_property(out,property_label(it.key()),it.value());
        }
    return out.str();
}
}
