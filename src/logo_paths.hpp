#pragma once
#include "resource.h"
#include <filesystem>
#include <nlohmann/json.hpp>

namespace bmd {
inline nlohmann::json resolve_logo_path(nlohmann::json item,const std::filesystem::path& base) {
    const auto key=std::to_string(IDC_ITEM_LOGO_FILE);
    if(!item.contains("controls")||!item["controls"].is_object()||!item["controls"].contains(key))return item;
    auto& value=item["controls"][key];if(!value.is_string()||value.get_ref<const std::string&>().empty())return item;
    auto path=std::filesystem::u8path(value.get<std::string>());
    if(path.is_relative())path=base/path;
    value=path.lexically_normal().u8string();return item;
}
inline nlohmann::json rebase_logo_path(nlohmann::json item,const std::filesystem::path& from,const std::filesystem::path& to) {
    item=resolve_logo_path(std::move(item),from);const auto key=std::to_string(IDC_ITEM_LOGO_FILE);
    if(!item.contains("controls")||!item["controls"].contains(key))return item;
    auto& value=item["controls"][key];if(!value.is_string()||value.get_ref<const std::string&>().empty())return item;
    auto path=std::filesystem::u8path(value.get<std::string>()),relative=path.lexically_relative(to);
    if(!relative.empty())value=relative.u8string();return item;
}
inline std::string portable_logo_path(const std::filesystem::path& path,const std::filesystem::path& base) {
    const auto relative=path.lexically_relative(base);
    return !relative.empty()&&*relative.begin()!=std::filesystem::path("..")?relative.u8string():path.u8string();
}
}
