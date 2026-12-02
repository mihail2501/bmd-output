#pragma once
#include <nlohmann/json.hpp>
#include <string>
namespace bmd {
inline std::string subtitle_kind(const std::string& codec){return codec=="ass"||codec=="ssa"?"ASS":codec=="subrip"||codec=="srt"?"SRT":"";}
inline bool subtitle_supported(const nlohmann::json& stream,int layer){auto kind=subtitle_kind(stream.value("codec",""));return stream.value("type","")=="subtitle"&&(kind=="SRT"||(!layer&&kind=="ASS"));}
inline constexpr int subtitle_vertical_margin_percent=8;
inline constexpr double subtitle_vertical_margin=subtitle_vertical_margin_percent/100.0;
inline constexpr double subtitle_horizontal_margin=0.03;
inline constexpr int subtitle_reference_height=1080;
}
