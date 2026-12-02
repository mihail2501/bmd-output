#pragma once
#include "core.hpp"
#include "media.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <stdexcept>

namespace bmd {
// A private endpoint, never a DeckLink driver index.
inline constexpr const char* virtual_device_id="bmd-output:virtual";
struct OutputMode {
    std::uint32_t id;
    const char* name;
    int width,height;
    std::int64_t duration,timescale;
    Scan scan;
};
constexpr std::uint32_t fourcc(const char (&s)[5]) {
    return (std::uint32_t(s[0])<<24)|(std::uint32_t(s[1])<<16)|(std::uint32_t(s[2])<<8)|std::uint32_t(s[3]);
}
// Intensity Pro 4K's catalogue plus the requested three Shuttle SD processing
// modes. Exact SDK IDs and rational WHOLE-frame rates; i modes name FIELD rates.
// nt23 is a logical 23.976p processing mode here. A physical card's NTSC23.98
// wire/pulldown behaviour is still determined by its driver, not this catalogue.
inline constexpr std::array<OutputMode,24> virtual_output_modes{{
    {fourcc("ntsc"),"525i59.94 NTSC",720,486,1001,30000,Scan::BFF},
    {fourcc("nt23"),"525p23.976 NTSC",720,486,1001,24000,Scan::Progressive},
    {fourcc("ntsp"),"525p59.94 NTSC",720,486,1001,60000,Scan::Progressive},
    {fourcc("pal "),"625i50 PAL",720,576,1000,25000,Scan::TFF},
    {fourcc("palp"),"625p50 PAL",720,576,1000,50000,Scan::Progressive},
    {fourcc("hp50"),"720p50",1280,720,1000,50000,Scan::Progressive},
    {fourcc("hp59"),"720p59.94",1280,720,1001,60000,Scan::Progressive},
    {fourcc("hp60"),"720p60",1280,720,1000,60000,Scan::Progressive},
    {fourcc("23ps"),"1080p23.98",1920,1080,1001,24000,Scan::Progressive},
    {fourcc("24ps"),"1080p24",1920,1080,1000,24000,Scan::Progressive},
    {fourcc("Hp25"),"1080p25",1920,1080,1000,25000,Scan::Progressive},
    {fourcc("Hp29"),"1080p29.97",1920,1080,1001,30000,Scan::Progressive},
    {fourcc("Hp30"),"1080p30",1920,1080,1000,30000,Scan::Progressive},
    {fourcc("Hp50"),"1080p50",1920,1080,1000,50000,Scan::Progressive},
    {fourcc("Hp59"),"1080p59.94",1920,1080,1001,60000,Scan::Progressive},
    {fourcc("Hp60"),"1080p60",1920,1080,1000,60000,Scan::Progressive},
    {fourcc("Hi50"),"1080i50",1920,1080,1000,25000,Scan::TFF},
    {fourcc("Hi59"),"1080i59.94",1920,1080,1001,30000,Scan::TFF},
    {fourcc("Hi60"),"1080i60",1920,1080,1000,30000,Scan::TFF},
    {fourcc("4k23"),"2160p23.98",3840,2160,1001,24000,Scan::Progressive},
    {fourcc("4k24"),"2160p24",3840,2160,1000,24000,Scan::Progressive},
    {fourcc("4k25"),"2160p25",3840,2160,1000,25000,Scan::Progressive},
    {fourcc("4k29"),"2160p29.97",3840,2160,1001,30000,Scan::Progressive},
    {fourcc("4k30"),"2160p30",3840,2160,1000,30000,Scan::Progressive}
}};
inline const OutputMode* virtual_mode(std::uint32_t id) {
    for(const auto& m:virtual_output_modes)if(m.id==id)return &m;
    return nullptr;
}
inline nlohmann::json output_mode_json(const OutputMode& m) {
    return {{"id",m.id},{"name",m.name},{"width",m.width},{"height",m.height},
        {"duration",m.duration},{"timescale",m.timescale},
        {"scan",m.scan==Scan::TFF?"interlaced-TFF":m.scan==Scan::BFF?"interlaced-BFF":"progressive"}};
}
inline nlohmann::json virtual_modes_json() {
    auto modes=nlohmann::json::array();
    for(const auto& m:virtual_output_modes)modes.push_back(output_mode_json(m));
    return modes;
}
inline nlohmann::json virtual_device_json() {
    return {{"index",virtual_device_index},{"id",virtual_device_id},{"name","Virtual output (Preview only)"},
        {"virtual",true},{"connections",nlohmann::json::array()},
        {"audio_monitoring","PCM is processed; computer audio playback is not enabled"}};
}
inline std::string device_label(const nlohmann::json& d) {
    auto name=d.at("name").get<std::string>();
    return d.value("virtual",false)?name:"["+std::to_string(d.at("index").get<int>())+"] "+name;
}
inline std::string unavailable_mode_message(const std::string& name,std::uint32_t id) {
    return "Output mode "+(name.empty()?mode_code(id):name)+" ("+hex32(id)+") is unavailable for the selected device / connection in UYVY 8-bit format";
}
// Keep a saved selection visible when the next card/connector cannot use it.
// Missing metadata is retained as an explicit unavailable entry, never row 0.
inline nlohmann::json retain_saved_mode(nlohmann::json modes,const nlohmann::json& item) {
    const auto id=item.value("mode",0U);if(!id)return modes;
    for(const auto& m:modes)if(m.at("id")==id)return modes;
    nlohmann::json saved=item.value("mode_spec",nlohmann::json::object());
    if(auto known=virtual_mode(id))saved=output_mode_json(*known);
    saved["id"]=id;saved["name"]=item.value("mode_name",mode_code(id));saved["available"]=false;
    modes.push_back(std::move(saved));return modes;
}
inline std::string mode_resolution(const nlohmann::json& mode) {
    const int w=mode.value("width",0),h=mode.value("height",0);
    return w>0&&h>0?std::to_string(w)+" x "+std::to_string(h):"Saved mode (unavailable)";
}
}
