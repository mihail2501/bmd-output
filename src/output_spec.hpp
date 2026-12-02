#pragma once
#include "core.hpp"
#include "media.hpp"
#include "item_options.hpp"
#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace bmd {
// Shared by virtual and physical output so all media options reach the same
// MediaSource with the same raster, rate, aspect and bounded decode queue.
inline MediaSpec output_spec(int width,int height,std::int64_t duration,std::int64_t timescale,Scan scan,const Options& options) {
    if(width<2||(width&1)||height<1||width>8192||height>8192||duration<=0||timescale<=0)
        throw std::invalid_argument("Invalid output raster / frame rate");
    MediaSpec spec;spec.width=width;spec.height=height;spec.duration=duration;spec.timescale=timescale;spec.scan=scan;
    if(options.aspect=="4:3"||(options.aspect=="auto"&&width<=720&&height<=576)){spec.sar_num=4*height;spec.sar_den=3*width;}
    else if(options.aspect=="16:9"){spec.sar_num=16*height;spec.sar_den=9*width;}
    else {spec.sar_num=1;spec.sar_den=1;}
    const auto divisor=std::gcd(spec.sar_num,spec.sar_den);spec.sar_num/=divisor;spec.sar_den/=divisor;
    spec.audio=options.audio;spec.seconds=options.seconds;spec.master_volume_db=options.master_volume_db;
    const auto bytes=static_cast<std::size_t>(width)*height*2;
    spec.queue_frames=std::max(options.preroll+2,static_cast<unsigned>(std::min<std::size_t>(48,64ULL*1024*1024/bytes)));
    if(width<=720&&height<=576){spec.subtitle_sar_num=spec.sar_num;spec.subtitle_sar_den=spec.sar_den;}
    apply_item_options(spec,options.settings_json);return spec;
}
}
