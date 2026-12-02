#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
namespace bmd {
// FFmpeg 6.1's UTF-16 SRT reader can lose a UTF-8 continuation byte. Normalize
// BOM text before demuxing; encoding guesses remain deliberately unsupported.
inline bool subtitle_bom_text(const std::string& s){if(s.size()<2)return false;auto b=[&](int i){return static_cast<unsigned char>(s[i]);};return (b(0)==0xff&&b(1)==0xfe)||(b(0)==0xfe&&b(1)==0xff)||(s.size()>=3&&b(0)==0xef&&b(1)==0xbb&&b(2)==0xbf)||(s.size()>=4&&b(0)==0&&b(1)==0&&b(2)==0xfe&&b(3)==0xff);}
inline std::string subtitle_bom_utf8(const std::string& source){
 if(!subtitle_bom_text(source))return source;
 auto b=[&](std::size_t i){return std::uint32_t(static_cast<unsigned char>(source[i]));};
 if(source.size()>=3&&b(0)==0xef&&b(1)==0xbb&&b(2)==0xbf)return source.substr(3);
 bool little=b(0)==0xff;int width=2;std::size_t pos=2;
 if(source.size()>=4&&((little&&b(2)==0&&b(3)==0)||(!little&&b(0)==0&&b(1)==0))){width=4;pos=4;}
 if((source.size()-pos)%width)throw std::runtime_error("Truncated Unicode subtitle text");
 auto unit=[&](std::size_t at){std::uint32_t n=0;for(int i=0;i<width;++i)n|=b(at+i)<<(8*(little?i:width-1-i));return n;};
 std::string out;out.reserve(source.size());for(;pos<source.size();pos+=width){auto cp=unit(pos);
  if(width==2&&cp>=0xd800&&cp<=0xdbff){if(pos+4>source.size())throw std::runtime_error("Invalid UTF-16 subtitle surrogate");auto low=unit(pos+2);if(low<0xdc00||low>0xdfff)throw std::runtime_error("Invalid UTF-16 subtitle surrogate");cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);pos+=2;}
  if(cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))throw std::runtime_error("Invalid Unicode subtitle character");
  if(cp<0x80)out+=char(cp);else if(cp<0x800){out+=char(0xc0|(cp>>6));out+=char(0x80|(cp&63));}
  else if(cp<0x10000){out+=char(0xe0|(cp>>12));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63));}
  else{out+=char(0xf0|(cp>>18));out+=char(0x80|((cp>>12)&63));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63));}
 }return out;
}
}
