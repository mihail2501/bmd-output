#include "trim_edit.hpp"
#include <iostream>
#include <stdexcept>
using U=bmd::TrimUnit;static int checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
int main(){try{
 check(bmd::video_trim_time_text(132.52,U::Seconds)=="132.52","Seconds example");
 check(bmd::video_trim_time_text(132.52,U::Timecode)=="00:02:12.520","Timecode example");
 for(double fps:{24.0,25.0,30.0,24000.0/1001,30000.0/1001,60000.0/1001,2000.0,3000.0})for(int n=1;n<=3000;++n){
  double at=n/fps,previous=(n-1)/fps;
  for(U unit:{U::Seconds,U::Timecode}){
   auto count=std::to_string(n);auto fromCount=bmd::video_trim_unit_text(count,U::Frames,unit,fps);
   check(bmd::video_trim_unit_text(fromCount,unit,U::Frames,fps)==count,"Frames/time/frames changed the selection");

   auto text=bmd::video_trim_time_text(at,unit,previous);
   double parsed=double(bmd::trim_detail::seconds(text,unit,fps,0));
   check(parsed<=at+1e-10&&parsed>previous,"Display selected another frame");
   check(at-parsed<.0010000001,"Display error exceeds 1ms");
   auto resolve=[&](double t,bool){auto frame=std::ceil(t*fps-1e-8);return bmd::VideoTrimPoint{frame/fps,(frame-1)/fps,true};};
   auto again=bmd::correct_video_trim_text(text,unit,fps,false,resolve);
   check(again==text,"Unchanged repeated blur moved Trim");
   U next=unit==U::Seconds?U::Timecode:U::Seconds;
   auto converted=bmd::video_trim_unit_text(text,unit,next,fps);
   double time=double(bmd::trim_detail::seconds(converted,next,fps,0));
   check(time<=at+1e-10&&time>previous,"Unit change selected another frame");
  }
 }
 int calls=0;auto resolver=[&](double,bool){++calls;return bmd::VideoTrimPoint{132.52,132.48,true};};
 check(bmd::correct_video_trim_text("132.5",U::Seconds,25,false,resolver)=="132.52","Blur correction");
 check(bmd::correct_video_trim_text("00:02:12.500",U::Timecode,25,false,resolver)=="00:02:12.520","Timecode blur");
 check(calls==2,"Point lookup count wrong");
 check(bmd::correct_video_trim_text("0",U::Seconds,25,true,resolver)=="0","EOF sentinel changed");
 check(bmd::correct_video_trim_text("3313",U::Frames,25,false,resolver)=="3313","Frame count changed");
 check(calls==2,"Defaults/frames triggered point lookup");
 auto unavailable=[](double t,bool){return bmd::VideoTrimPoint{t,-1,false};};
 check(bmd::correct_video_trim_text("132.5",U::Seconds,25,false,unavailable)=="132.5","Missing timestamp invented a boundary");
 std::cout<<"PASS: "<<checks<<" visible Trim formatting / stable frame selection checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
