#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace bmd {
// ETSI EN 300 294 V1.4.1, tables 2 and 4..10. Values describe the signal;
// they do not change video geometry, cadence, audio or subtitle rendering.
struct WssSettings {
    bool enabled=false;
    int aspect=0,open_subtitles=0;
    bool film=false,colour_plus=false,helper=false,teletext=false;
    bool surround=false,copyright_asserted=false,copy_restricted=false;
};
inline constexpr const char* wss_aspects[]={
    "4:3 Full format", "14:9 Letterbox, centre", "14:9 Letterbox, top",
    "16:9 Letterbox, centre", "16:9 Letterbox, top", ">16:9 Letterbox, centre",
    "4:3 Full format (protect 14:9 centre)", "16:9 Anamorphic"
};
inline constexpr const char* wss_open_subtitles[]={
    "None", "Inside active image", "Outside active image"
};
inline bool wss_supported(int width,int height,std::int64_t duration,std::int64_t timescale,bool interlaced) {
    return width==720&&height==576&&interlaced&&duration>0&&timescale>0&&
        timescale/duration==25&&timescale%duration==0;
}
inline bool wss_helper_allowed(int aspect){return aspect==3||aspect==5;}
inline std::uint16_t wss_word(const WssSettings& s) {
    if(s.aspect<0||s.aspect>7||s.open_subtitles<0||s.open_subtitles>2)
        throw std::invalid_argument("Invalid WSS aspect / open subtitles selection");
    if(s.helper&&!wss_helper_allowed(s.aspect))
        throw std::invalid_argument("WSS helper requires centred 16:9 or >16:9 letterbox");
    unsigned word=unsigned(s.aspect);
    // b3 gives ODD parity of b0..b3 only. b7 stays zero.
    if((((word>>0)^(word>>1)^(word>>2))&1)==0)word|=1U<<3;
    if(s.film)word|=1U<<4;
    if(s.colour_plus)word|=1U<<5;
    if(s.helper)word|=1U<<6;
    if(s.teletext)word|=1U<<8;
    if(s.open_subtitles)word|=1U<<(8+s.open_subtitles);
    if(s.surround)word|=1U<<11;
    if(s.copyright_asserted)word|=1U<<12;
    if(s.copy_restricted)word|=1U<<13;
    return std::uint16_t(word);
}
using WssLine=std::array<std::uint8_t,720*2>;
inline WssLine wss_line(const WssSettings& s) {
    const auto word=wss_word(s);
    // Table 1: 29 run-in elements, 24 start elements (MSB first), then
    // b0..b13 LSB first, each 0=000111 / 1=111000 at 5 MHz.
    std::array<int,137> chips{};int count=0;
    auto sequence=[&](std::uint32_t value,int bits){for(int n=bits-1;n>=0;--n)chips[count++]=(value>>n)&1;};
    sequence(0x1f1c71c7,29);sequence(0x1e3c1f,24);
    for(int n=0;n<14;++n){const int bit=(word>>n)&1;for(int k=0;k<6;++k)chips[count++]=k<3?bit:1-bit;}
    WssLine line{};
    auto chip=[&](int n){return n>=0&&n<int(chips.size())?chips[n]:0;};
    for(int x=0;x<720;++x){
        // BT.601-7 Annex 1 Appendix 1 fig.1: x=0 is 132/13.5 us
        // after 0H. EN 300 294: WSS begins at 11 us => x=16.5;
        // Ts=200 ns => 2.7 luma samples per element. Never round chip widths.
        const double t=(x+132)*(10.0/27.0)-55.0-.5;
        const int left=int(std::floor(t));const double phase=t-left;
        // Overlapping sine-squared pulses, centred in each element, with
        // support +/-Ts and FWHM Ts (4.1.3). Adjacent equal levels sum to 1.
        const double weight=.5-.5*std::cos(3.14159265358979323846*phase);
        const double signal=chip(left)*(1-weight)+chip(left+1)*weight;
        line[x*2]=128; // neutral Cb/Cr throughout this reserved raster row
        line[x*2+1]=std::uint8_t(std::lround(16+(235-16)*(500.0/700.0)*signal));
    }
    return line;
}
inline void write_wss_line(std::uint8_t* raster,const WssLine& line){std::memcpy(raster,line.data(),line.size());}
inline std::string wss_detail(const WssSettings& s){
    const auto word=wss_word(s);std::ostringstream out;out<<"PAL line 23 / raster y=0; "<<wss_aspects[s.aspect]
        <<"; WSS 0x"<<std::uppercase<<std::hex<<std::setfill('0')<<std::setw(4)<<word
        <<"; 13.5 MHz; 500 mV; after video filters";return out.str();
}
}
