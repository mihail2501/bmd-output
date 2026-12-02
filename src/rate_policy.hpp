#pragma once
#include "media.hpp"
#include "deinterlace.hpp"
#include <numeric>
#include <nlohmann/json.hpp>

namespace bmd {
struct SourceCadence {
    std::int64_t num=0,den=1;
    bool vfr=false,interlaced=false,top_first=true;
};
inline SourceCadence source_cadence(const nlohmann::json& probe) {
    if(probe.contains("streams"))for(const auto& stream:probe["streams"])
        if(stream.value("type","")=="video"&&stream.value("index",-1)==probe.value("best_video",-1)) {
            const auto scan=stream.value("scan","");
            return {stream.value("fps_num",0LL),stream.value("fps_den",1LL),stream.value("vfr",false),scan=="TFF"||scan=="BFF",scan!="BFF"};
        }
    return {};
}
inline bool deinterlace_choice_enabled(int scan,const nlohmann::json& probe){
 if(scan==1)return false;
 if(scan==2||scan==3)return true;
 if(probe.contains("streams"))for(auto& st:probe["streams"])if(st.value("type","")=="video"&&st.value("index",-1)==probe.value("best_video",-1))return st.value("scan","")!="Prog.";
 return true;
}
inline SourceCadence effective_cadence(SourceCadence source,const MediaSpec& spec) {
    validate_deinterlace(spec.deinterlace);
    if(spec.input_scan!="auto")source.interlaced=spec.input_scan!="prog";
    if(source.interlaced&&spec.deinterlace!="off") {
        source.interlaced=false;
        if(is_ivtc(spec.deinterlace)) {
            if(source.num>0&&source.num<=INT64_MAX/4&&source.den>0&&source.den<=INT64_MAX/5){source.num*=4;source.den*=5;}
            else source.num=0;
        }else if(field_rate_deinterlace(spec.deinterlace)) {
            if(source.den%2==0)source.den/=2;
            else if(source.num<=INT64_MAX/2)source.num*=2;
            else source.num=0;
        }
    }
    return source;
}
inline bool exact_rate(std::int64_t num,std::int64_t den,std::int64_t wanted_num,std::int64_t wanted_den=1) {
    if(num<=0||den<=0)return false;
    const auto divisor=std::gcd(num,den);
    return num/divisor==wanted_num&&den/divisor==wanted_den;
}
inline std::string telecine_pattern(const MediaSpec& spec,SourceCadence source) {
    source=effective_cadence(source,spec);
    if(spec.still||spec.scan==Scan::Progressive||source.vfr||source.interlaced)return {};
    if(exact_rate(source.num,source.den,24000,1001)&&exact_rate(spec.timescale,spec.duration,30000,1001))return "23";
    if(exact_rate(source.num,source.den,24)&&exact_rate(spec.timescale,spec.duration,30))return "23";
    if(exact_rate(source.num,source.den,24)&&exact_rate(spec.timescale,spec.duration,25))return "222222222223";
    if(exact_rate(source.num,source.den,25)&&exact_rate(spec.timescale,spec.duration,30))return "23232";
    return {};
}
inline const char* interlace_name(InterlaceFilter filter) {
    switch(filter){case InterlaceFilter::Linear:return "Linear VLPF";case InterlaceFilter::Complex:return "Complex FFMPEG";case InterlaceFilter::LinearAlt:return "Linear VLPF (alt)";case InterlaceFilter::Lanczos:return "Lanczos VLPF";default:return "Simple";}
}
inline bool packed_interlace(InterlaceFilter filter) {
    return filter==InterlaceFilter::LinearAlt||filter==InterlaceFilter::Lanczos;
}
inline VideoRatePlan video_rate_plan(const MediaSpec& spec,SourceCadence source) {
    const auto effective=effective_cadence(source,spec);
    const bool input_interlaced=spec.input_scan=="auto"?source.interlaced:spec.input_scan!="prog";
    const bool top=spec.input_scan=="auto"?source.top_first:spec.input_scan!="bff";
    return {telecine_pattern(spec,source),effective.num,effective.den,input_interlaced,input_interlaced&&spec.deinterlace=="off",top};
}
inline bool interlace_choice_enabled(const MediaSpec& spec,SourceCadence source) {
    const auto plan=video_rate_plan(spec,source);
    return spec.scan!=Scan::Progressive&&plan.telecine.empty()&&!plan.preserve_interlaced;
}
}
