#include "output_modes.hpp"
#include "device_details.hpp"
#include "output_spec.hpp"
#include "virtual_output.hpp"
#include <iostream>
#include <set>
#include <limits>
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
 using namespace bmd;using J=nlohmann::json;
 std::set<std::uint32_t> ids;int interlaced=0,uhd=0;
 for(const auto& m:virtual_output_modes){
  check(ids.insert(m.id).second,"Duplicate mode ID");
  check(m.duration>0&&m.timescale>0&&m.width>0&&m.height>0,"Invalid catalogue geometry/rate");
  check(virtual_mode(m.id)==&m,"Mode lookup changes identity");
  if(m.scan!=Scan::Progressive)++interlaced;
  if(m.width==3840){++uhd;check(m.height==2160&&m.timescale<=30*m.duration,"UHD catalogue exceeds Intensity Pro 4K");}
  Options o;o.aspect="auto";auto s=output_spec(m.width,m.height,m.duration,m.timescale,m.scan,o);
  check(s.width==m.width&&s.height==m.height&&s.duration==m.duration&&s.timescale==m.timescale&&s.scan==m.scan,"Shared output spec changes mode");
 }
 check(ids.size()==24&&interlaced==5&&uhd==5,"Intensity Pro 4K catalogue including Shuttle SD is incomplete");
 check(virtual_mode(parse_mode("ntsc"))->height==486&&virtual_mode(parse_mode("ntsc"))->scan==Scan::BFF,"NTSC raster/order is wrong");
 check(virtual_mode(parse_mode("pal"))->height==576,"PAL raster is wrong");
 check(virtual_mode(parse_mode("23ps"))->duration==1001&&virtual_mode(parse_mode("23ps"))->timescale==24000,"23.98 rounded instead of exact");
 check(virtual_mode(parse_mode("Hi59"))->duration==1001&&virtual_mode(parse_mode("Hi59"))->timescale==30000,"59.94i uses a field rate as a frame rate");
 for(auto id:{parse_mode("nt23"),parse_mode("ntsp"),parse_mode("palp")}){
  const auto* m=virtual_mode(id);check(m&&m->scan==Scan::Progressive,"Additional Shuttle SD mode is interlaced/missing");
 }
 check(virtual_mode(parse_mode("nt23"))->height==486&&virtual_mode(parse_mode("nt23"))->duration==1001&&virtual_mode(parse_mode("nt23"))->timescale==24000,"525p23.976 raster/rate wrong");
 check(virtual_mode(parse_mode("ntsp"))->height==486&&virtual_mode(parse_mode("ntsp"))->duration==1001&&virtual_mode(parse_mode("ntsp"))->timescale==60000,"525p59.94 raster/rate wrong");
 check(virtual_mode(parse_mode("palp"))->height==576&&virtual_mode(parse_mode("palp"))->duration==1000&&virtual_mode(parse_mode("palp"))->timescale==50000,"625p50 raster/rate wrong");
 check(!virtual_mode(parse_mode("4k60")),"Invented UHD 60 support");
 check(device_details_text(virtual_device_json()).find("Format catalogue")==std::string::npos,"Virtual details still show format catalogue");
 check(virtual_modes_json().size()==24&&virtual_device_json()["index"]==virtual_device_index,"Virtual query identity differs");
 check(device_label(virtual_device_json()).find("[-2]")==std::string::npos,"Virtual endpoint has a hardware index label");
 check(device_label(J{{"name","Intensity Shuttle"},{"index",0}})=="[0] Intensity Shuttle","Hardware index changed");
 J saved={{"file","clip.mpg"},{"mode",parse_mode("4k29")},{"mode_name","2160p29.97"}};
 auto only_pal=J::array({output_mode_json(*virtual_mode(parse_mode("pal")))});
 auto retained=retain_saved_mode(only_pal,saved);
 check(retained.size()==2&&retained[1]["id"]==saved["mode"]&&!retained[1]["available"].get<bool>(),"Missing mode silently replaced");
 check(mode_resolution(retained[1])=="3840 x 2160"&&retained[1]["duration"]==1001,"Unavailable mode loses its metadata");
 check(retain_saved_mode(retained,saved).size()==2,"Unavailable row duplicated");
 check(retain_saved_mode(virtual_modes_json(),saved).size()==24,"Restored available mode remains duplicated");
 saved["mode"]=parse_mode("foo ");saved["mode_name"]="Other board mode";
 retained=retain_saved_mode(only_pal,saved);
 check(retained[1]["id"]==saved["mode"]&&mode_resolution(retained[1])=="Saved mode (unavailable)","Unknown board mode lost");
 saved["mode_spec"]={{"width",2048},{"height",1080},{"duration",1000},{"timescale",24000},{"scan","progressive"}};
 check(mode_resolution(retain_saved_mode(only_pal,saved)[1])=="2048 x 1080","Other-board metadata discarded");
 check(unavailable_mode_message("2160p29.97",parse_mode("4k29")).find("2160p29.97")!=std::string::npos,"Mode error omits requested mode");
 check(virtual_frame_offset(60000,1001,60000)==std::chrono::seconds(1001),"59.94 clock accumulates rounding");
 check(virtual_frame_offset(24000,1001,24000)==std::chrono::seconds(1001),"23.976 clock accumulates rounding");
 check(virtual_frame_offset(50*3600,1000,50000)==std::chrono::hours(1),"Long playback clock drifts");
 check(virtual_frame_offset(1,1001,60000).count()==16683333,"Fractional frame deadline incorrect");
 check(parse_args({"play","--device","virtual","--mode","Hp59","--file","clip.mpg"}).device==virtual_device_index,"CLI cannot select virtual output");
 check(parse_args({"modes","--device","virtual"}).device==virtual_device_index,"CLI virtual mode query rejected");
 bool rejected=false;try{virtual_frame_offset(1,1001,0);}catch(const std::exception&){rejected=true;}check(rejected,"Invalid clock accepted");
 std::cout<<"PASS: 24 modes, exact clocks, shared specs, portable IDs and unavailable-mode preservation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
