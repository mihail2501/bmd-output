#pragma once
#include "ui_behavior.hpp"
#include <cstdint>
#include <limits>
#include <array>
#include "resource.h"
namespace bmd {
inline constexpr std::array<int,7> diagnostic_columns={101,72,118,38,103,52,215};
inline int diagnostic_key_step(unsigned key){switch(key){case 0x25:return -1;case 0x27:return 1;case 0x28:return -10;case 0x26:return 10;default:return 0;}}
struct DiagnosticRect {int left,top,right,bottom;};
inline DiagnosticRect diagnostic_control_rect(int id,DiagnosticRect r,int dx,int dy){
 if(id==IDC_DIAG_IMAGE){r.right+=dx;r.bottom+=dy;}
 else if(id==IDC_DIAG_STAGES)r.right+=dx;
 else {r.top+=dy;r.bottom+=dy;
  if(id==IDC_DIAG_SEEK)r.right+=dx;
  if(id==IDC_DIAG_FIT||id==IDC_DIAG_ZOOM||id==IDC_DIAG_ZOOM_LABEL){r.left+=dx;r.right+=dx;}
 }
 return r;
}

inline int diagnostic_pan(int position,int image,int viewport){return std::clamp(position,0,std::max(0,image-viewport));}
// This is a displayed estimate only. VFR/temporal filters retain exact frame
// indices from the decoder; no seek is performed by multiplying average FPS.
inline std::int64_t diagnostic_frame_estimate(double time,int num,int den,std::uint64_t total=0){
    if(!std::isfinite(time)||time<0||num<=0||den<=0)return -1;
    const long double value=std::round(static_cast<long double>(time)*num/den);
    const auto maximum=std::numeric_limits<std::int64_t>::max()-1;
    auto frame=static_cast<std::int64_t>(std::min(value,static_cast<long double>(maximum)));
    if(total)frame=std::min(frame,static_cast<std::int64_t>(std::min<std::uint64_t>(total-1,maximum)));
    return frame;
}
struct DiagnosticClientSize {int width,height;};
inline DiagnosticClientSize diagnostic_fit_client(int base_w,int base_h,int image_w,int image_h,int edge_w,int edge_h,int raster_w,int raster_h,int min_w,int min_h){
    return {std::max(min_w,base_w-image_w+raster_w+edge_w),std::max(min_h,base_h-image_h+raster_h+edge_h)};
}
}
