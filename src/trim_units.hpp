#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>

namespace bmd {
enum class TrimUnit { Timecode, Seconds, Frames, Samples };
struct TrimRange { std::string from, to; };

inline double trim_audio_sample_rate(const nlohmann::json& probe,int index) {
    if(index==-1)index=probe.value("best_audio",-1);
    if(index<0)return 0;
    for(const auto& stream:probe.value("streams",nlohmann::json::array()))
        if(stream.value("type","")=="audio"&&stream.value("index",-1)==index)
            return stream.value("sample_rate",0.0);
    return 0;
}
namespace trim_detail {
inline void unit(TrimUnit u) {
    if(u<TrimUnit::Timecode||u>TrimUnit::Samples)throw std::runtime_error("Invalid Trim units");
}
inline long double frequency(TrimUnit u,double fps,double hz) {
    const double f=u==TrimUnit::Frames?fps:hz;
    if(!std::isfinite(f)||f<=0)throw std::runtime_error(u==TrimUnit::Frames?
        "Trim conversion needs a known source video frame rate":
        "Trim conversion needs the sample rate of the selected external audio track");
    return f;
}
inline long double seconds(const std::string& text,TrimUnit u,double fps,double hz) {
    if(text.find_first_not_of(" \t\r\n")==std::string::npos)return 0;
    std::istringstream in(text);in.imbue(std::locale::classic());long double n=0;
    if(text.find(':')!=std::string::npos) {
        if(u==TrimUnit::Samples)throw std::runtime_error("Samples must be whole nonnegative numbers");
        long long h=0,m=0;char a=0,b=0;
        if(!(in>>h>>a>>m>>b>>n)||a!=':'||b!=':'||h<0||m<0||m>=60||!std::isfinite(n)||n<0||n>=60)
            throw std::runtime_error("Use HH:MM:SS.mmm for Trim timecode");
        n+=static_cast<long double>(h)*3600+m*60;
    } else {
        if(!(in>>n)||!std::isfinite(n)||n<0)throw std::runtime_error("Invalid Trim value");
        if(u==TrimUnit::Frames||u==TrimUnit::Samples) {
            if(std::floor(n)!=n)throw std::runtime_error("Frames and Samples must be whole nonnegative numbers");
            if(n>0)n/=frequency(u,fps,hz);
        }
    }
    in>>std::ws;
    if(!in.eof()||!std::isfinite(n))throw std::runtime_error("Invalid Trim value");
    return n;
}
inline std::string format(long double seconds,TrimUnit u,double fps,double hz) {
    constexpr auto limit=std::numeric_limits<std::int64_t>::max();
    if(u==TrimUnit::Frames||u==TrimUnit::Samples) {
        const long double n=seconds>0?seconds*frequency(u,fps,hz):0;
        if(!std::isfinite(n)||n>static_cast<long double>(limit)-1)throw std::runtime_error("Trim value is too large");
        return std::to_string(static_cast<std::int64_t>(std::floor(n+0.5L)));
    }
    std::ostringstream out;out.imbue(std::locale::classic());
    if(u==TrimUnit::Seconds) {
        out<<std::fixed<<std::setprecision(9)<<seconds;auto s=out.str();
        while(!s.empty()&&s.back()=='0')s.pop_back();
        if(!s.empty()&&s.back()=='.')s.pop_back();
        return s.empty()?"0":s;
    }
    if(seconds>static_cast<long double>(limit)/1000-1)throw std::runtime_error("Trim value is too large");
    const auto ms=static_cast<std::int64_t>(std::floor(seconds*1000+0.5L));
    out<<std::setfill('0')<<std::setw(2)<<ms/3600000<<':'<<std::setw(2)<<ms/60000%60
       <<':'<<std::setw(2)<<ms/1000%60<<'.'<<std::setw(3)<<ms%1000;
    return out.str();
}
} // namespace trim_detail

// Compute both fields before committing any UI/model changes. Zero To stays EOF.
// Counts use the source video FPS / selected source audio Hz, before processing.
inline TrimRange convert_trim_units(const TrimRange& input,TrimUnit old,TrimUnit next,double fps=0,double hz=0) {
    trim_detail::unit(old);trim_detail::unit(next);
    if(old==next)return input;
    const auto from=trim_detail::seconds(input.from,old,fps,hz);
    const auto to=trim_detail::seconds(input.to,old,fps,hz);
    TrimRange out{trim_detail::format(from,next,fps,hz),trim_detail::format(to,next,fps,hz)};
    // A short nonzero To must not accidentally turn into the EOF sentinel.
    if(to>0&&trim_detail::seconds(out.to,next,fps,hz)==0)
        throw std::runtime_error("Trim To is too small for these units; keep a more precise time unit");
    return out;
}
} // namespace bmd
