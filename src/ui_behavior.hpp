#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace bmd {
constexpr int seek_bar_max=10000;
inline double seek_step(double position,double duration,int direction) {
    if(!(duration>0)||!std::isfinite(duration))return 0;
    return std::clamp(position+(direction<0?-5.0:5.0),0.0,duration);
}
inline int seek_bar_position(double time,double duration) {
    if(!(duration>0)||!std::isfinite(duration)||!std::isfinite(time))return 0;
    return int(std::lround(std::clamp(time/duration,0.0,1.0)*seek_bar_max));
}
inline double seek_bar_time(int position,double duration) {
    if(!(duration>0)||!std::isfinite(duration))return 0;
    return double(std::clamp(position,0,seek_bar_max))/seek_bar_max*duration;
}
inline int seek_bar_click(int x,int left,int right) {
    if(right<=left)return 0;
    return int(std::lround(std::clamp(double(x-left)/(right-left),0.0,1.0)*seek_bar_max));
}
inline std::string output_mode_label(std::string name) {
    name.resize(name.find('/')==std::string::npos?name.size():name.find('/'));
    while(!name.empty()&&name.back()==' ')name.pop_back();
    return name;
}
inline bool zero_trim(const std::string& value) {
    // Only normalize empty/zero defaults when changing units, never a real edit.
    if(value.empty())return true;
    bool digit=false;
    for(char c:value){if(c=='0')digit=true;else if(c!=':'&&c!='.'&&c!=' ')return false;}
    return digit;
}
}
