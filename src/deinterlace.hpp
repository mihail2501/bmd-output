#pragma once
#include "media.hpp"
#include <array>
#include <stdexcept>

namespace bmd {
struct DeinterlaceChoice {const char* label;const char* value;};
inline constexpr std::array<DeinterlaceChoice,13> deinterlace_choices{{
    {"BWDIF","bwdif"},{"YADIF","yadif"},
    {"W3FDIF Simple","w3fdif-simple"},{"W3FDIF Complex","w3fdif-complex"},
    {"ESTDIF","estdif"},{"IVTC (3:2)","ivtc"},{"IVTC + BWDIF","ivtc-bwdif"},
    {"Separate fields","separatefields"},{"Keep top field","field-top"},
    {"Keep bottom field","field-bottom"},{"Bob (line doubling)","bob"},{"Off","off"},
    {"Weave (PsF)","weave-psf"}
}};
inline std::string deinterlace_value(int index) {
    if(index<0||index>=int(deinterlace_choices.size()))throw std::invalid_argument("Invalid deinterlace selection");
    return deinterlace_choices[index].value;
}
inline void validate_deinterlace(const std::string& value) {
    for(const auto& choice:deinterlace_choices)if(value==choice.value)return;
    throw std::invalid_argument("Unknown deinterlace filter: "+value);
}
inline bool half_height_deinterlace(const std::string& value) {
    return value=="separatefields"||value=="field-top"||value=="field-bottom";
}
inline bool is_ivtc(const std::string& value) {
    return value=="ivtc"||value=="ivtc-bwdif";
}
inline bool field_rate_deinterlace(const std::string& value) {
    return value=="bwdif"||value=="yadif"||value=="w3fdif-simple"||value=="w3fdif-complex"||value=="estdif"||value=="separatefields"||value=="bob";
}
inline int deinterlaced_height(const MediaSpec& spec,int height,bool interlaced) {
    return interlaced&&half_height_deinterlace(spec.deinterlace)?(height+(spec.deinterlace=="field-top"?1:0))/2:height;
}
// swscale's two field contexts need a complete chroma row for each field.
// For example 486-line 4:2:0 has 243 chroma rows: the bottom field is one short.
// Pad to the field/chroma grid and reflect the missing edge from the SAME field,
// then crop after conversion. No original luma row is changed or rescaled.
struct FieldColorEdges {std::string before,after;};
inline FieldColorEdges field_color_edges(int height,int vertical_subsampling=1){
    if(height<=0)return {};
    const int alignment=2<<vertical_subsampling,padding=(alignment-height%alignment)%alignment;
    if(!padding)return {};
    return {"pad=iw:"+std::to_string(height+padding)+":0:0,fillborders=bottom="+std::to_string(padding)+":mode=reflect,",
            "crop=iw:"+std::to_string(height)+":0:0:exact=1,"};
}
inline std::string field_color_422(int height,int vertical_subsampling=1){
    auto edge=field_color_edges(height,vertical_subsampling);
    return edge.before+"scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,"+edge.after;
}
inline std::string deinterlace_chain(const MediaSpec& spec,bool interlaced,int height=0,int vertical_subsampling=1,const std::string& psf_format="yuv422p",bool full_range=false) {
    const auto& value=spec.deinterlace;validate_deinterlace(value);
    if(value=="off")return {};
    if(value=="weave-psf"){
        if(spec.input_scan=="prog")return {}; // Explicit Progressive keeps its existing bypass.
        // The decoder already supplies a complete woven frame. Reconstruct only
        // chroma, following each frame's flags, before clearing the field flag.
        // Keep the native component depth/range and horizontal chroma grid.
        std::string result;
        if(vertical_subsampling>0&&!psf_format.empty()){
            auto edge=field_color_edges(height,vertical_subsampling);
            result=edge.before+"scale=iw:ih:interl=-1:flags=bicubic:out_range="+(full_range?"full":"limited")+",format="+psf_format+","+edge.after;
        }
        return result+"setfield=prog,";
    }
    if(value=="bwdif"||value=="yadif")return value+"=mode=send_field:parity=auto:deint=interlaced,";
    if(value=="estdif")return "estdif=mode=field:parity=auto:deint=interlaced,";
    if(value=="w3fdif-simple"||value=="w3fdif-complex")return std::string("w3fdif=filter=")+(value=="w3fdif-simple"?"simple":"complex")+":mode=field:parity=auto:deint=interlaced,";
    if(!interlaced)return {}; // Explicit Progressive/ordinary progressive input is passed through.
    if(is_ivtc(value)) {
        std::string result="fieldmatch=order=auto:combmatch=full,";
        // Preserve fieldmatch's flags until conditional repair is complete.
        // send_frame retains one frame per input frame, before 4/5 decimation.
        if(value=="ivtc-bwdif")result+="bwdif=mode=send_frame:parity=auto:deint=interlaced,";
        return result+"decimate=cycle=5,setfield=prog,";
    }
    // Reconstruct chroma independently inside each field before splitting.
    // Plain format would insert a progressive 4:2:0 -> 4:2:2 auto_scale.
    // 4:2:2 also supports the odd 243-line fields of a 486-line raster.
    const std::string prefix=field_color_422(height,vertical_subsampling);
    if(value=="field-top"||value=="field-bottom")return prefix+"field="+(value=="field-top"?"top":"bottom")+",setsar=sar/2,setfield=prog,";
    // FFmpeg 6.1 separatefields exposes EOF at the last field's START to fps.
    // One look-ahead field lets fps emit that final real field; the clone itself
    // lies on the exclusive end boundary and is not displayed.
    std::string result=prefix+"separatefields,setsar=sar/2,setfield=prog,tpad=stop=1:stop_mode=clone,";
    if(value=="bob")result+="scale=iw:ih*2:flags=neighbor,";
    return result;
}
inline std::vector<const char*> deinterlace_dependencies(const MediaSpec& spec) {
    const auto& value=spec.deinterlace;validate_deinterlace(value);
    if(value=="bwdif"||value=="yadif"||value=="estdif")return {value.c_str()};
    if(value=="w3fdif-simple"||value=="w3fdif-complex")return {"w3fdif"};
    if(value=="weave-psf")return {"setfield"};
    if(value=="ivtc")return {"fieldmatch","decimate","setfield"};
    if(value=="ivtc-bwdif")return {"fieldmatch","bwdif","decimate","setfield"};
    if(value=="field-top"||value=="field-bottom")return {"field","setfield"};
    if(value=="separatefields"||value=="bob")return {"separatefields","setfield","tpad"};
    return {};
}
}
