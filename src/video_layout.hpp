#pragma once
#include "media.hpp"
#include "chroma.hpp"
#include <algorithm>
#include <numeric>
#include <limits>
#include <stdexcept>

namespace bmd {
struct VideoLayout {
    int width,left,height,top,sar_num,sar_den;
};
inline bool has_crop(const MediaSpec& spec) {
    return spec.crop_left||spec.crop_top||spec.crop_right||spec.crop_bottom;
}
inline void align_crop(MediaSpec& spec,ChromaGrid grid) {
    if(spec.precise_crop)return;
    spec.crop_left=round_crop_up(spec.crop_left,grid.x);
    spec.crop_right=round_crop_up(spec.crop_right,grid.x);
    spec.crop_top=round_crop_up(spec.crop_top,grid.y);
    spec.crop_bottom=round_crop_up(spec.crop_bottom,grid.y);
}
inline void validate_crop(const MediaSpec& spec,int width,int height) {
    const auto left=std::max(0,spec.crop_left),right=std::max(0,spec.crop_right);
    const auto top=std::max(0,spec.crop_top),bottom=std::max(0,spec.crop_bottom);
    if((width>0&&left+right&&width-left-right<2) ||
       (height>0&&top+bottom&&height-top-bottom<2))
        throw std::invalid_argument("Crop must leave at least two pixels on each trimmed axis");
    const auto horizontal=std::max(0,-spec.crop_left)+std::max(0,-spec.crop_right);
    const auto vertical=std::max(0,-spec.crop_top)+std::max(0,-spec.crop_bottom);
    if((horizontal||vertical)&&((width>0&&width-left-right+horizontal>8192) ||
                               (height>0&&height-top-bottom+vertical>8192)))
        throw std::invalid_argument("Crop / Pad canvas must be at most 8192 x 8192");
}
inline VideoLayout video_layout(const MediaSpec& spec,int source_height) {
    const int cropped_height=source_height-std::max(0,spec.crop_top)-std::max(0,spec.crop_bottom);
    // This is the agreed output placement policy, not an assumption about VBI
    // contained in arbitrary files. Keep the six extra rows above the picture.
    const int height=spec.width==720&&spec.height==486&&cropped_height!=486?480:spec.height;
    const int width=spec.sd_active_pixels==704&&spec.width==720&&(spec.height==576||spec.height==486||spec.height==480)?704:spec.width;
    std::int64_t num=std::int64_t(spec.sar_num)*height*spec.width,den=std::int64_t(spec.sar_den)*spec.height*width;
    if(spec.resize=="none")num=den=1;
    const auto divisor=std::gcd(num,den);
    num/=divisor;den/=divisor;
    if(num>std::numeric_limits<int>::max()||den>std::numeric_limits<int>::max())throw std::invalid_argument("Output SAR is too large");
    return {width,(spec.width-width)/2,height,spec.height-height,int(num),int(den)};
}
}
