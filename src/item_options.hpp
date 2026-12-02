#pragma once
#include "media.hpp"
#include "deinterlace.hpp"
#include "resource.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <algorithm>
namespace bmd {
inline void apply_item_options(MediaSpec& s,const std::string& text){
 if(text.empty())return;
 using J=nlohmann::json;const auto item=J::parse(text);auto c=item.value("controls",J::object());
 s.still_seconds=item.value("still_seconds",10.0);s.hold_last=item.value("hold_last",true);
 s.sd_active_pixels=item.value("sd_active_pixels",720)==704?704:720;
 if(!std::isfinite(s.still_seconds)||s.still_seconds<=0||s.still_seconds>86400)throw std::runtime_error("Still image duration must be above zero and at most 86400 seconds");
 s.still=item.value("still",item.value("probe",J::object()).value("still",false));
 s.presentation_seconds=item.value("presentation_seconds",-1.0);
 auto value=[&](int id)->J{auto k=std::to_string(id);return c.contains(k)?c[k]:J();};
 auto choice=[&](int id,int def=0){auto v=value(id);return v.is_number_integer()?v.get<int>():def;};
 auto flag=[&](int id){auto v=value(id);return v.is_boolean()&&v.get<bool>();};
 auto number=[&](int id,double def=0.0){auto v=value(id);if(v.is_null())return def;if(v.is_number())return v.get<double>();
  auto t=v.get<std::string>();if(t.empty())return def;std::size_t used=0;double n=std::stod(t,&used);if(used!=t.size()||!std::isfinite(n))throw std::runtime_error("Invalid numeric field: "+std::to_string(id));return n;};
 auto select=[&](int id,const std::vector<std::string>& values,int def=0){auto n=choice(id,def);if(n<0||n>=int(values.size()))throw std::runtime_error("Invalid selection: "+std::to_string(id));return values[n];};
 s.wss=WssSettings{};
 if(flag(IDC_ITEM_WSS_ENABLE)&&wss_supported(s.width,s.height,s.duration,s.timescale,s.scan!=Scan::Progressive)){
  s.wss.enabled=true;s.wss.aspect=choice(IDC_ITEM_WSS_ASPECT);s.wss.open_subtitles=choice(IDC_ITEM_WSS_OPEN_SUBTITLES);
  s.wss.film=flag(IDC_ITEM_WSS_FILM);s.wss.colour_plus=flag(IDC_ITEM_WSS_COLOUR_PLUS);s.wss.helper=flag(IDC_ITEM_WSS_HELPER);
  s.wss.teletext=flag(IDC_ITEM_WSS_TELETEXT);s.wss.surround=flag(IDC_ITEM_WSS_SURROUND);
  s.wss.copyright_asserted=flag(IDC_ITEM_WSS_COPYRIGHT);s.wss.copy_restricted=flag(IDC_ITEM_WSS_COPY_RESTRICTED);
  wss_word(s.wss);
 }
 s.resize=select(IDC_ITEM_RESIZE_FILTER,{"lanczos","bicubic","bilinear","spline","area","neighbor","none"});
 const bool native=s.resize=="none";
 s.fit=native?"letterbox":select(IDC_ITEM_FIT,{"letterbox","stretch","crop"});
 s.deinterlace=deinterlace_value(choice(IDC_ITEM_DEINTERLACE_FILTER));
 const int interlace=choice(IDC_ITEM_INTERLACE_FILTER);
 if(interlace<0||interlace>4)throw std::runtime_error("Invalid interlace filter selection");
 s.interlace_filter=static_cast<InterlaceFilter>(interlace);
 s.input_scan=select(IDC_ITEM_INPUT_SCAN,{"auto","prog","tff","bff"});
 s.input_dar.clear();
 if(native){s.sar_num=1;s.sar_den=1;}
 else {int dar=choice(IDC_ITEM_INPUT_DAR_MODE);if(dar==1)s.input_dar="square";
  else if(dar==2){auto a=number(IDC_ITEM_INPUT_DAR_NUM,16),b=number(IDC_ITEM_INPUT_DAR_DEN,9);if(a<1||b<1||a>10000||b>10000)throw std::runtime_error("Invalid custom DAR");s.input_dar=std::to_string(a)+"/"+std::to_string(b);}}
 s.input_color=select(IDC_ITEM_INPUT_COLOR,{"","colorspace=bt709:range=limited","colorspace=bt709:range=full","colorspace=bt470bg:range=limited","colorspace=bt470bg:range=full","colorspace=smpte170m:range=limited","colorspace=smpte170m:range=full"});
 if(flag(IDC_ITEM_CROP)){
  s.precise_crop=flag(IDC_ITEM_CROP_PRECISE);
  auto crop=[&](int id){double n=number(id);if(n< -8192||n>8192||std::floor(n)!=n)throw std::runtime_error("Crop / Pad values must be integers between -8192 and 8192");return int(n);};
  s.crop_left=crop(IDC_ITEM_CROP_LEFT);s.crop_top=crop(IDC_ITEM_CROP_TOP);s.crop_right=crop(IDC_ITEM_CROP_RIGHT);s.crop_bottom=crop(IDC_ITEM_CROP_BOTTOM);
 }
 s.mixing=select(IDC_ITEM_AUDIO_MIXING,{"stereo","front","mono","dolby","dplii"});
 s.audio_delay=number(IDC_ITEM_AUDIO_DELAY)/1000.0;if(std::abs(s.audio_delay)>60)throw std::runtime_error("Audio delay must be within +/-60000 ms");
 s.audio_volume_db=number(IDC_ITEM_AUDIO_VOLUME);
 if(!std::isfinite(s.audio_volume_db)||s.audio_volume_db<min_volume_db||s.audio_volume_db>max_item_volume_db)
  throw std::runtime_error("Volume must be between -96 and +12 dB");
 s.track_replaygain=flag(IDC_ITEM_AUDIO_REPLAYGAIN);
 s.audio_stream=item.value("audio_index",-1);
 auto trim=[&](int id,int unit){auto v=value(id);std::string t=v.is_string()?v.get<std::string>():"";if(t.empty()&& !v.is_number())return 0.0;
  if(t.find(':')!=std::string::npos){if(unit==3)throw std::runtime_error("Audio sample Trim must use whole source samples");int h=0,m=0;double sec=0;int used=0;if(std::sscanf(t.c_str(),"%d:%d:%lf%n",&h,&m,&sec,&used)!=3||used!=int(t.size())||h<0||m<0||m>=60||sec<0||sec>=60)throw std::runtime_error("Use HH:MM:SS.mmm");return h*3600.0+m*60+sec;}
  double n=number(id);if(n<0)throw std::runtime_error("Negative trim time");
  if(unit==2&&n!=0){double fps=item.value("source_fps",0.0);if(!std::isfinite(fps)||fps<=0)throw std::runtime_error("Frame trim needs a known source video frame rate");n/=fps;}return n;};
 if(!s.still&&flag(IDC_ITEM_VIDEO_TRIM)){int unit=choice(IDC_ITEM_VIDEO_TRIM_UNIT);if(unit<0||unit>2)throw std::runtime_error("Invalid video Trim units");s.start=trim(IDC_ITEM_VIDEO_FROM,unit);s.end=trim(IDC_ITEM_VIDEO_TO,unit);}
 if(!std::isfinite(s.start)||!std::isfinite(s.end)||s.start<0||s.end<0||(s.end>0&&s.end<=s.start))throw std::runtime_error("Video Trim To must be after From, or zero for end of file");
 s.clip_start=s.start;
 auto seek=item.value("seek",0.0);if(!std::isfinite(seek)||seek<0)throw std::runtime_error("Invalid seek time");
 s.seek_position=seek;s.start=std::max(s.start,seek);
 s.seek_to_end=item.value("seek_to_end",false);
 s.audio_file.clear();s.audio_from=s.audio_to=0;s.audio_trim_samples=false;
 if(flag(IDC_ITEM_AUDIO_EXTERNAL)){
  auto file=value(IDC_ITEM_AUDIO_FILE);if(!file.is_string()||file.get_ref<const std::string&>().empty())throw std::runtime_error("Choose an external audio file");s.audio_file=file.get<std::string>();
  if(flag(IDC_ITEM_AUDIO_TRIM)){
   int unit=choice(IDC_ITEM_AUDIO_TRIM_UNIT);if(unit<0||unit>3)throw std::runtime_error("Invalid audio Trim units");
   s.audio_from=trim(IDC_ITEM_AUDIO_FROM,unit);s.audio_to=trim(IDC_ITEM_AUDIO_TO,unit);s.audio_trim_samples=unit==3;
   if(!std::isfinite(s.audio_from)||!std::isfinite(s.audio_to)||(s.audio_to>0&&s.audio_to<=s.audio_from))throw std::runtime_error("Audio Trim To must be after From, or zero for end of file");
   if(unit==3&&(std::floor(s.audio_from)!=s.audio_from||std::floor(s.audio_to)!=s.audio_to))throw std::runtime_error("Audio sample Trim must use whole source samples");
  }
 }
 s.logo_file.clear();s.logo_x=s.logo_y=0;
 if(flag(IDC_ITEM_LOGO)){
  auto file=value(IDC_ITEM_LOGO_FILE);if(!file.is_string()||file.get<std::string>().empty())throw std::runtime_error("Choose a PNG file for Logo");
  s.logo_file=file.get<std::string>();
  auto coordinate=[&](int id){double n=number(id);if(!std::isfinite(n)||n<0||n>8192||std::floor(n)!=n)throw std::runtime_error("Logo X/Y must be whole pixels between 0 and 8192");return int(n);};
  s.logo_x=coordinate(IDC_ITEM_LOGO_X);s.logo_y=coordinate(IDC_ITEM_LOGO_Y);
 }
 for(int i=0;i<2;++i){
  auto& sub=s.subtitles[i];sub=SubtitleSpec{};
  sub.stream=item.value(i?"subtitle2_index":"subtitle1_index",-2);
  if(sub.stream==-2)continue;
  if(sub.stream< -2)throw std::runtime_error("Invalid subtitle track");
  if(flag(i?IDC_ITEM_SUB2_EXTERNAL:IDC_ITEM_SUB1_EXTERNAL)){
   auto file=value(i?IDC_ITEM_SUB2_FILE:IDC_ITEM_SUB1_FILE);
   if(!file.is_string()||file.get_ref<const std::string&>().empty())throw std::runtime_error("Choose an external subtitle file");
   sub.file=file.get<std::string>();
  }
  auto font=value(i?IDC_ITEM_SUB2_FONT:IDC_ITEM_SUB1_FONT);if(font.is_string()&&!font.get_ref<const std::string&>().empty())sub.font=font.get<std::string>();
  auto size=number(i?IDC_ITEM_SUB2_SIZE:IDC_ITEM_SUB1_SIZE,48);if(size<1||size>200||std::floor(size)!=size)throw std::runtime_error("Subtitle Size must be between 1 and 200");sub.size=int(size);
  sub.bold=flag(i?IDC_ITEM_SUB2_BOLD:IDC_ITEM_SUB1_BOLD);
  sub.encoding=sub.file.empty()?"":select(i?IDC_ITEM_SUB2_ENCODING:IDC_ITEM_SUB1_ENCODING,{"","WINDOWS-1251","WINDOWS-1252"});
  sub.delay=number(i?IDC_ITEM_SUB2_DELAY:IDC_ITEM_SUB1_DELAY)/1000.0;if(std::abs(sub.delay)>60)throw std::runtime_error("Subtitle delay must be within +/-60000 ms");
 }
}
}
