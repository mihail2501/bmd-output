#pragma once
#include "chroma.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace bmd {
struct FrameTimestamp {
    std::int64_t pts,index,display_units;
};
struct FrameCadence {
    bool sufficient=false,variable=false;
    double frames_per_tick=0;
};
inline FrameCadence decoded_cadence(const std::vector<FrameTimestamp>& frames) {
    if(frames.size()<13)return {};
    std::vector<double> intervals;
    for(std::size_t i=1;i<frames.size();++i) {
        const auto ticks=frames[i].pts-frames[i-1].pts;
        const auto units=frames[i].display_units-frames[i-1].display_units;
        if(ticks<=0||units<=0)return {}; // Discontinuous/invalid timestamps do not prove VFR.
        // Missing timestamps leave frame indices/display units intact. MPEG
        // repeat_pict extends a frame's display time without changing its rate.
        intervals.push_back(double(ticks)*2/units);
    }
    std::sort(intervals.begin(),intervals.end());
    const double median=intervals[intervals.size()/2];
    const double tolerance=std::max(1.0,median*.01);
    // Require repeated evidence at BOTH ends; one or two bad timestamps are
    // not a reliable reason to label the entire clip as variable-rate.
    const bool variable=intervals[intervals.size()-3]-intervals[2]>tolerance;
    const auto ticks=frames.back().pts-frames.front().pts;
    const auto count=frames.back().index-frames.front().index;
    return {true,variable,count>0&&ticks>0?double(count)/ticks:0};
}
// Packet PTS are presentation timestamps. Sorting handles B-frame reordering;
// trimming the sample tail avoids treating an unfinished reorder group as VFR.
// A one-tick tolerance is needed for e.g. 23.976 fps in a millisecond time base.
// This is ONLY a cheap candidate check. Packet PTS alone never establish VFR.
inline bool variable_cadence(std::vector<std::int64_t> pts) {
    std::sort(pts.begin(),pts.end());pts.erase(std::unique(pts.begin(),pts.end()),pts.end());
    if(pts.size()<12)return false;
    const auto end=pts.size()-std::min<std::size_t>(32,pts.size()/4);
    std::int64_t smallest=INT64_MAX,largest=0;
    for(std::size_t i=1;i<end;++i){auto delta=pts[i]-pts[i-1];if(delta>0){smallest=std::min(smallest,delta);largest=std::max(largest,delta);}}
    return smallest!=INT64_MAX && largest-smallest>1;
}
inline std::string compact_fps(double fps) {
    if(!(fps>0)||!std::isfinite(fps))return "?";
    std::ostringstream out;out<<std::fixed<<std::setprecision(3)<<fps;auto text=out.str();
    while(!text.empty()&&text.back()=='0')text.pop_back();
    if(!text.empty()&&text.back()=='.')text.pop_back();
    return text;
}
inline const nlohmann::json* primary_video_stream(const nlohmann::json& probe) {
    if(probe.contains("streams"))for(const auto& stream:probe["streams"])
        if(stream.value("type","")=="video"&&(!probe.contains("best_video")||stream.value("index",-1)==probe.value("best_video",-1)))return &stream;
    return nullptr;
}
inline ChromaGrid source_chroma_grid(const nlohmann::json& stream) {
    const auto step=[](int n){return n==2||n==4?n:1;};
    return {step(stream.value("chroma_x",1)),step(stream.value("chroma_y",1))};
}
inline std::string source_info_line(const nlohmann::json& probe) {
    std::ostringstream out;double duration=probe.value("seconds",-1.0);
    if(probe.value("still",false))out<<"Still image";
    else if(duration>=0&&std::isfinite(duration)){auto sec=static_cast<long long>(duration);out<<std::setfill('0')<<std::setw(2)<<sec/3600<<':'<<std::setw(2)<<(sec/60)%60<<':'<<std::setw(2)<<sec%60;}
    else out<<'?';
    if(const auto* source=primary_video_stream(probe)) {
        const auto& stream=*source;
        out<<" | "<<stream.value("width",0)<<'x'<<stream.value("height",0);
        if(!probe.value("still",false)){out<<" | ";
        if(stream.value("vfr",false))out<<"VFR "<<(stream.value("fps_avg_estimated",false)?"~":"")<<compact_fps(stream.value("fps_avg",stream.value("fps",0.0)))<<" fps (avg)";
        else out<<compact_fps(stream.value("fps",0.0))<<" fps";
        }
        auto ratio=[&](const char* n,const char* d){auto num=stream.value(n,0),den=stream.value(d,0);return num>0&&den>0?std::to_string(num)+":"+std::to_string(den):std::string("?");};
        out<<" | SAR "<<ratio("sar_num","sar_den")<<" | DAR "<<ratio("dar_num","dar_den")<<" | "<<stream.value("scan","?");
        const auto chroma=stream.value("chroma","");if(!chroma.empty())out<<" | "<<chroma;
    }
    return out.str();
}
inline std::vector<int> playlist_widths(int outer_width,int dpi) {
    auto scale=[&](int value){return (value*dpi+48)/96;};
    std::vector<int> widths={scale(37),0,scale(56),scale(95),scale(31)};
    widths[1]=std::max(scale(1),outer_width-scale(21)-widths[0]-widths[2]-widths[3]-widths[4]);return widths;
}
}
