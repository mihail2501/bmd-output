#include "diagnostic_view.hpp"
#include <iostream>
#include <stdexcept>
#include <cmath>
static int checks=0;
static void check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
int main(){try{
 for(int width:{100,241,728,1092,2200}){
  const int left=8,right=width-8;
  for(int percent:{0,10,25,50,75,90,100}){
   const int x=left+(right-left)*percent/100;
   int value=bmd::seek_bar_click(x,left,right);
   check(std::abs(value-percent*100)<=10000/(right-left)+1,"Absolute click missed its target");
   check(std::abs(bmd::seek_bar_time(value,600)-600.0*(x-left)/(right-left))<.031,"Click time differs from pointer");
   if(percent>=25)check(value>0,"Interior click jumped to frame one");
  }
  check(bmd::seek_bar_click(-100,left,right)==0&&bmd::seek_bar_click(width+100,left,right)==10000,"Capture outside channel did not clamp");
 }
 for(int viewport:{100,720,1920})for(int image:{160,720,3840}){
  check(bmd::diagnostic_pan(-10,image,viewport)==0,"Negative pan allowed");
  check(bmd::diagnostic_pan(100000,image,viewport)==std::max(0,image-viewport),"Pan escapes raster edge");
 }
 check(bmd::diagnostic_frame_estimate(1,25,1)==25,"CFR estimate off by one before UI numbering");
 check(bmd::diagnostic_frame_estimate(1001,30000,1001)==30000,"Fractional-rate estimate drifted");
 check(bmd::diagnostic_frame_estimate(1001,60000,1001)==60000,"Bob field-rate estimate wrong");
 check(bmd::diagnostic_frame_estimate(10,25,1,100)==99,"End estimate exceeds total");
 check(bmd::diagnostic_frame_estimate(2,0,1)==-1,"Unknown FPS shown as exact frame");
 check(bmd::diagnostic_frame_estimate(NAN,25,1)==-1,"Invalid time accepted");
 auto size=bmd::diagnostic_fit_client(1116,705,1092,357,4,4,720,576,810,405);
 check(size.width>=810&&size.height-(705-357)-4>=576,"Fit cannot contain raster plus table/controls");
 size=bmd::diagnostic_fit_client(1116,705,1092,357,4,4,2160,1728,810,405);
 check(size.width==2188&&size.height==2080,"Fit changes zoom or omits image borders");
 check(bmd::diagnostic_columns==std::array<int,7>{101,72,118,38,103,52,215},"Column widths changed");
 check(bmd::diagnostic_key_step(0x25)==-1&&bmd::diagnostic_key_step(0x27)==1&&bmd::diagnostic_key_step(0x28)==-10&&bmd::diagnostic_key_step(0x26)==10,"Frame arrow direction wrong");
 check(bmd::diagnostic_key_step(0x20)==0,"Non-arrow treated as navigation");
 for(int dx:{0,120,600})for(int dy:{-200,0,300}){
  auto image=bmd::diagnostic_control_rect(IDC_DIAG_IMAGE,{5,131,485,451},dx,dy);
  check(image.left==5&&image.top==131&&image.right==485+dx&&image.bottom==451+dy,"Image does not absorb resize");
  auto table=bmd::diagnostic_control_rect(IDC_DIAG_STAGES,{5,5,485,127},dx,dy);
  check(table.left==5&&table.top==5&&table.right==485+dx&&table.bottom==127,"Table moved vertically");
  auto bar=bmd::diagnostic_control_rect(IDC_DIAG_SEEK,{5,455,485,471},dx,dy);
  check(bar.left==5&&bar.top==455+dy&&bar.right==485+dx&&bar.bottom==471+dy,"Seek does not stretch");
  for(int id:{IDC_DIAG_FIT,IDC_DIAG_ZOOM,IDC_DIAG_ZOOM_LABEL}){auto r=bmd::diagnostic_control_rect(id,{400,475,435,489},dx,dy);check(r.left==400+dx&&r.top==475+dy&&r.right==435+dx,"Right anchors moved incorrectly");}
  for(int id:{IDC_DIAG_PREV,IDC_DIAG_NEXT,IDC_DIAG_FRAME,IDC_DIAG_FRAME_SPIN,IDC_DIAG_TIME,IDC_DIAG_BOB,IDC_DIAG_REFRESH}){auto r=bmd::diagnostic_control_rect(id,{100,475,140,489},dx,dy);check(r.left==100&&r.right==140&&r.top==475+dy&&r.bottom==489+dy,"Left/bottom control stretched");}
 }
 std::cout<<"PASS: "<<checks<<" diagnostic view checks: absolute clicks, time/rate estimates, pan bounds, explicit Fit geometry\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
