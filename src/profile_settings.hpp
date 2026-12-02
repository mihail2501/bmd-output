#pragma once

#include "portable.hpp"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string_view>

namespace bmd {
inline constexpr std::wstring_view default_profile=L"Default";

inline bool valid_profile_filename(std::wstring_view name){
    if(name.empty()||name.size()>246||name.front()==L' '||name.back()==L' '||name.back()==L'.')return false;
    if(std::any_of(name.begin(),name.end(),[](wchar_t c){
        return c<32||std::wstring_view(L"<>:\"/\\|?*").find(c)!=std::wstring_view::npos;
    }))return false;
    auto stem=name.substr(0,name.find(L'.'));
    while(!stem.empty()&&stem.back()==L' ')stem.remove_suffix(1);
    std::wstring device(stem);
    for(auto& c:device)if(c>=L'a'&&c<=L'z')c-=L'a'-L'A';
    if(device==L"CON"||device==L"PRN"||device==L"AUX"||device==L"NUL"||
       device==L"CONIN$"||device==L"CONOUT$")return false;
    return device.size()!=4||
           (device.compare(0,3,L"COM")!=0&&device.compare(0,3,L"LPT")!=0)||
           std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(device.back())==std::wstring_view::npos;
}

inline Json fresh_profile_settings(const Json& defaults){
    const auto ffmpeg=defaults.find("ffmpeg_folder");
    return {{"format","bmd-settings"},{"version",1},{"items",Json::array()},{"choose_device",true},
            {"ffmpeg_folder",ffmpeg!=defaults.end()&&ffmpeg->is_string()?*ffmpeg:Json("ffmpeg")}};
}

inline void validate_profile_settings(const Json& settings){
    if(settings.value("format","")!="bmd-settings"||settings.value("version",0)!=1)
        throw std::runtime_error("Unsupported settings format.");
    validate_playlist(Json{{"format","bmd-playlist"},{"version",1},
                           {"items",settings.value("items",Json::array())}});
    auto check=[&](std::initializer_list<const char*> keys,auto valid){
        for(auto key:keys){
            const auto value=settings.find(key);
            if(value!=settings.end()&&!valid(*value))
                throw std::runtime_error(std::string("Invalid setting: ")+key);
        }
    };
    check({"ffmpeg_folder","device_id","button_style"},[](const Json& v){return v.is_string();});
    check({"debug","hold_last","extract_all_subtitles","skip_unplayable","preview_keep","preview_top","choose_device"},
          [](const Json& v){return v.is_boolean();});
    check({"repeat","master_volume_db","sd_active_pixels","preview_aspect","preview_size_mode"},
          [](const Json& v){return v.is_number_integer();});
    check({"still_seconds"},[](const Json& v){return v.is_number()&&std::isfinite(v.get<double>())&&v.get<double>()>0;});
}
}
