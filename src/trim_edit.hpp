#pragma once
#include "trim_units.hpp"
#include <algorithm>
namespace bmd {
struct VideoTrimPoint {double seconds=0,previous=-1;bool resolved=false;};
// A millisecond value rounded UP can select the next source frame on reload.
// Prefer a lower representation, strictly after the preceding frame. Extra
// digits are needed only for source frames too close to distinguish in 1 ms.
inline std::string video_trim_time_text(double time,TrimUnit unit,double previous=-1,int minimum_digits=3){
    if(unit!=TrimUnit::Timecode&&unit!=TrimUnit::Seconds)throw std::runtime_error("Video Trim time needs time units");
    if(!std::isfinite(time)||time<0)throw std::runtime_error("Invalid video Trim timestamp");
    int digits=std::clamp(minimum_digits,3,9);long double scale=std::pow(10.0L,digits);std::int64_t value=0;
    for(;;++digits,scale*=10){
        const long double scaled=static_cast<long double>(time)*scale;
        if(scaled>std::numeric_limits<std::int64_t>::max()-1)throw std::runtime_error("Trim value is too large");
        const auto tolerance=8*std::numeric_limits<double>::epsilon()*std::max(1.0L,std::abs(scaled));
        value=static_cast<std::int64_t>(std::floor(scaled+tolerance));
        const long double shown=value/scale;
        const double slack=8*std::numeric_limits<double>::epsilon()*std::max(1.0,std::abs(previous));
        if(previous<0||static_cast<double>(shown)>previous+slack||digits==9)break;
    }
    std::ostringstream out;out.imbue(std::locale::classic());
    if(unit==TrimUnit::Seconds){
        out<<std::fixed<<std::setprecision(digits)<<value/scale;auto s=out.str();
        while(s.size()>1&&s.back()=='0'){s.pop_back();}
        if(s.back()=='.'){s.pop_back();}
        return s;
    }
    const auto ticks=static_cast<std::int64_t>(scale),whole=value/ticks;
    out<<std::setfill('0')<<std::setw(2)<<whole/3600<<':'<<std::setw(2)<<whole/60%60<<':'<<std::setw(2)<<whole%60<<'.'<<std::setw(digits)<<value%ticks;return out.str();
}
inline std::string video_trim_unit_text(const std::string& input,TrimUnit old,TrimUnit next,double fps){
    const double value=static_cast<double>(trim_detail::seconds(input,old,fps,0));
    if(next==TrimUnit::Frames){
        const long double n=value>0?static_cast<long double>(value)*trim_detail::frequency(next,fps,0):0;
        if(n>std::numeric_limits<std::int64_t>::max()-1)throw std::runtime_error("Trim value is too large");
        const auto slack=8*std::numeric_limits<double>::epsilon()*std::max(1.0L,std::abs(n));
        return std::to_string(static_cast<std::int64_t>(std::ceil(n-slack)));
    }
    int digits=3;double previous=-1;
    if(old==TrimUnit::Frames&&value>0)previous=std::max(0.0,value-1/fps);
    else {auto dot=input.find('.');if(dot!=std::string::npos)digits=std::clamp(int(input.size()-dot-1),3,9);}
    return video_trim_time_text(value,next,previous,digits);
}
template<class Resolver>
std::string correct_video_trim_text(const std::string& input,TrimUnit unit,double fps,bool end,Resolver&& resolve){
    trim_detail::unit(unit);if(unit==TrimUnit::Samples)throw std::runtime_error("Video Trim does not use samples");
    const double requested=static_cast<double>(trim_detail::seconds(input,unit,fps,0));
    if(requested==0)return unit==TrimUnit::Timecode?"00:00:00.000":"0";
    // Frames already contain an integer selection; its existing CFR/average-
    // FPS interpretation is retained. Only time fields need a visible snap.
    if(unit==TrimUnit::Frames)return trim_detail::format(requested,unit,fps,0);
    const auto point=resolve(requested,end);
    return point.resolved?video_trim_time_text(point.seconds,unit,point.previous):input;
}
}
