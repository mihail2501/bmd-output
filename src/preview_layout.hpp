#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bmd {
enum class PreviewSizeMode { Half, Original, Double, Free };
inline PreviewSizeMode preview_size_mode(int index) {
    return index>=0&&index<=3?static_cast<PreviewSizeMode>(index):PreviewSizeMode::Free;
}
struct PreviewDimensions {int width=0,height=0;};
// A zero target means the window is freely sized, independently of the raster.
inline PreviewDimensions preview_target_size(PreviewSizeMode mode,int width,int height) {
    if(width<=0||height<=0)return {};
    switch(mode) {
    case PreviewSizeMode::Half:return {std::max(1,width/2),std::max(1,height/2)};
    case PreviewSizeMode::Original:return {width,height};
    case PreviewSizeMode::Double:return {width*2,height*2};
    default:return {};
    }
}
struct PreviewPictureRect {int x=0,y=0,width=0,height=0;};
inline PreviewPictureRect preview_picture_rect(int width,int height,int source_width,int source_height,double sar,bool keep,int aspect) {
    if(width<=0||height<=0||source_width<=0||source_height<=0)return {};
    PreviewPictureRect result{0,0,width,height};
    if(keep) {
        // Exact integer ratios avoid losing a row to floating-point rounding
        // at 1:1 / integral zoom with square pixels or the two explicit DARs.
        std::int64_t num=aspect==1?4:aspect==2?16:source_width;
        std::int64_t den=aspect==1?3:aspect==2?9:source_height;
        if(aspect==1||aspect==2||sar==1.0) {
            if(std::int64_t(width)*den>std::int64_t(height)*num)result.width=std::max(1,int(std::int64_t(height)*num/den));
            else result.height=std::max(1,int(std::int64_t(width)*den/num));
        } else {
            const double ratio=double(source_width)*sar/source_height;
            if(std::isfinite(ratio)&&ratio>0) {
                if(double(width)/height>ratio)result.width=std::clamp(int(std::floor(height*ratio+1e-9)),1,width);
                else result.height=std::clamp(int(std::floor(width/ratio+1e-9)),1,height);
            }
        }
        result.x=(width-result.width)/2;result.y=(height-result.height)/2;
    }
    return result;
}
// Test the actual picture rectangle AFTER DAR fitting, not the window/menu.
// Each axis must be unchanged or enlarged by an exact positive integer.
inline bool preview_smoothing(int source_width,int source_height,int width,int height) {
    return source_width<=0||source_height<=0||width<source_width||height<source_height||
        width%source_width!=0||height%source_height!=0;
}
}
