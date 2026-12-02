#pragma once
#include "resource.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace bmd {
enum class PlaylistActivation {None, Settings, Play};
inline PlaylistActivation playlist_activation(const nlohmann::json& items,int row) {
    if(row<0||row>=int(items.size()))return PlaylistActivation::None;
    return items.at(row).value("mode",0U)?PlaylistActivation::Play:PlaylistActivation::Settings;
}
struct PlaylistOutput {
    nlohmann::json mode;
    std::string connection="current";
    std::array<int,3> indices{}; // Connection, resolution, rate in this device's lists.
};
inline void validate_playlist_output(const PlaylistOutput& output) {
    const auto& m=output.mode;
    if(!m.is_object()||!m.value("id",0U)||m.value("width",0)<=0||m.value("height",0)<=0||
       m.value("duration",0LL)<=0||m.value("timescale",0LL)<=0||!m.value("available",true))
        throw std::runtime_error("Select an available output mode");
}
// Shared by the editor's OK and mass application. SD aspect belongs to each
// item's Filters page; retain it and derive that item's output aspect as before.
inline void set_playlist_output(nlohmann::json& item,const PlaylistOutput& output) {
    validate_playlist_output(output);
    auto mode=output.mode;mode.erase("available");
    item["mode"]=mode.at("id");item["mode_name"]=mode.at("name");item["mode_spec"]=std::move(mode);
    item["connection"]=output.connection;
    auto& c=item["controls"];if(c.is_null())c=nlohmann::json::object();
    const int ids[]={IDC_ITEM_OUTPUT_CONNECTION,IDC_ITEM_OUTPUT_RESOLUTION,IDC_ITEM_OUTPUT_RATE};
    for(int i=0;i<3;++i)c[std::to_string(ids[i])]=output.indices[i];
    item["aspect"]=output.mode.at("width").get<int>()<=720?
        (c.value(std::to_string(IDC_ITEM_SD_ASPECT),0)==1?"16:9":"4:3"):"auto";
}
inline std::size_t apply_playlist_output(nlohmann::json& items,const PlaylistOutput& output,bool only_unset) {
    validate_playlist_output(output);
    auto updated=items;std::size_t changed=0;
    for(auto& item:updated){
        if(only_unset&&item.value("mode",0U))continue;
        const auto before=item;set_playlist_output(item,output);if(item!=before)++changed;
    }
    items.swap(updated);return changed;
}
}
