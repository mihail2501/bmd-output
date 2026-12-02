#pragma once
#include "logo_paths.hpp"

namespace bmd {
inline nlohmann::json resolve_audio_path(nlohmann::json item,const std::filesystem::path& base) {
    const auto key=std::to_string(IDC_ITEM_AUDIO_FILE);
    if(!item.contains("controls")||!item["controls"].is_object()||!item["controls"].contains(key))return item;
    auto& value=item["controls"][key];if(!value.is_string()||value.get_ref<const std::string&>().empty())return item;
    auto path=std::filesystem::u8path(value.get<std::string>());if(path.is_relative())path=base/path;
    value=path.lexically_normal().u8string();return item;
}
inline nlohmann::json resolve_item_paths(nlohmann::json item,const std::filesystem::path& base) {
    item=resolve_audio_path(resolve_logo_path(std::move(item),base),base);
    for(int id:{IDC_ITEM_SUB1_FILE,IDC_ITEM_SUB2_FILE}){auto key=std::to_string(id);if(!item.contains("controls")||!item["controls"].contains(key))continue;auto& value=item["controls"][key];if(!value.is_string()||value.get_ref<const std::string&>().empty())continue;auto path=std::filesystem::u8path(value.get<std::string>());if(path.is_relative())path=base/path;value=path.lexically_normal().u8string();}
    return item;
}
inline nlohmann::json rebase_item_paths(nlohmann::json item,const std::filesystem::path& from,const std::filesystem::path& to) {
    item=resolve_item_paths(std::move(item),from);
    for(int id:{IDC_ITEM_LOGO_FILE,IDC_ITEM_AUDIO_FILE,IDC_ITEM_SUB1_FILE,IDC_ITEM_SUB2_FILE}){auto key=std::to_string(id);if(!item.contains("controls")||!item["controls"].contains(key))continue;auto& value=item["controls"][key];if(!value.is_string()||value.get_ref<const std::string&>().empty())continue;auto relative=std::filesystem::u8path(value.get<std::string>()).lexically_relative(to);if(!relative.empty())value=relative.u8string();}
    return item;
}
}
