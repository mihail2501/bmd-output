#include "gui_api.hpp"
#include "decklink_win.hpp"
#include "rate_policy.hpp"
#include "resource.h"
#include <iostream>
#include <thread>
#include <atomic>
using J=nlohmann::json;
extern "C" const char* bmd_diagnostic(void**,const char*,const BmdDiagnosticCallbacks*);
static std::atomic<int> hardware{0};
namespace bmd {
std::string query_devices(){++hardware;throw std::runtime_error("Unexpected hardware");}
std::string query_modes(int,const std::string&){++hardware;throw std::runtime_error("Unexpected hardware");}
std::string query_mode(int,const std::string&,std::uint32_t){++hardware;throw std::runtime_error("Unexpected hardware");}
int run_decklink(const Options&){++hardware;throw std::runtime_error("Unexpected hardware");}
}
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Receiver {bool cancel=false;int calls=0,stops=0,after=0;J meta;BmdDiagnosticCallbacks callbacks(){return {this,[](void* p){auto& r=*static_cast<Receiver*>(p);return int(r.cancel||(r.after&&++r.stops>=r.after));},[](void* p,const char* m,const unsigned char* pixels,int w,int h,int stride){auto& r=*static_cast<Receiver*>(p);r.meta=J::parse(m);++r.calls;check(pixels&&w>0&&h>0&&stride==w*4,"Invalid BGRA");}};}};
int main(int argc,char** argv){try{check(argc==2,"Need fixture");
 J probe={{"best_video",1},{"streams",J::array({J{{"index",0},{"type","audio"}},J{{"index",1},{"type","video"}}})}};
 for(auto scan:{"Prog.","TFF","BFF","?",""}){probe["streams"][1]["scan"]=scan;check(bmd::deinterlace_choice_enabled(0,probe)==(std::string(scan)!="Prog."),"Auto confuses Unknown and Progressive");check(!bmd::deinterlace_choice_enabled(1,probe),"Forced Progressive enabled");check(bmd::deinterlace_choice_enabled(2,probe)&&bmd::deinterlace_choice_enabled(3,probe),"TFF/BFF override ignored");}check(bmd::deinterlace_choice_enabled(0,J::object()),"Unknown disabled");
 J c={{std::to_string(IDC_ITEM_RESIZE_FILTER),6},{std::to_string(IDC_ITEM_DEINTERLACE_FILTER),11},{std::to_string(IDC_ITEM_AUDIO_EXTERNAL),true},{std::to_string(IDC_ITEM_AUDIO_FILE),"DOES_NOT_EXIST.wav"},{std::to_string(IDC_ITEM_AUDIO_DELAY),"unrelated invalid field"}};
 J item={{"file",argv[1]},{"controls",c},{"aspect","auto"},{"mode_spec",{{"width",160},{"height",120},{"duration",1},{"timescale",25},{"scan","interlaced-TFF"}}}};J q={{"item",item},{"frame",5},{"stage","output"}};Receiver r;auto cb=r.callbacks();void* handle=nullptr;auto call=[&]{return J::parse(bmd_diagnostic(&handle,q.dump().c_str(),&cb));};
 check(call().at("ok")&&r.calls==1&&r.meta["frame"]==5,"Raster preview depends on external audio");r.cancel=true;q["frame"]=20;auto reply=call();check(reply.value("cancelled",false)&&r.calls==1,"Cancelled image delivered");r.cancel=false;q["frame"]=2;check(call().at("ok")&&r.calls==2,"Cancellation recovery failed");
 r.after=12;r.stops=0;q["stage"]="source";q["frame"]=100000;reply=call();check(reply.value("cancelled",false),"In-flight cancellation failed");r.after=0;q["stage"]="output";q["frame"]=0;check(call().at("ok"),"In-flight cancellation recovery failed");
 q["item"]["controls"][std::to_string(IDC_ITEM_CROP)]=true;q["stage"]="crop";
 auto stage=[&](const char* id){for(auto& row:r.meta.at("stages"))if(row.at("id")==id)return row;throw std::runtime_error("Missing diagnostic stage");};
 q["item"]["controls"][std::to_string(IDC_ITEM_CROP_LEFT)]="3";
 check(call().at("ok")&&stage("crop").at("width")==156,"Default Crop must round upward");
 q["item"]["controls"][std::to_string(IDC_ITEM_CROP_PRECISE)]=true;
 for(int left:{1,2,3,4,5,6,7,9,15,21,31,47,61,79,95,127,155,156}){
  q["item"]["controls"][std::to_string(IDC_ITEM_CROP_LEFT)]=std::to_string(left);
  check(call().at("ok"),"Narrow/odd Crop failed");
  const auto row=stage("crop");check(row.at("width")==160-left,"Crop metadata incorrect");
  if(left%2)check(row.at("chroma")=="4:4:4"&&stage("output").at("chroma")=="4:2:2","Diagnostic chroma must follow the negotiated stage format");
 }
 q["item"]["controls"][std::to_string(IDC_ITEM_CROP_LEFT)]="999";check(!call().at("ok").get<bool>(),"Invalid Crop accepted");q["item"]["controls"][std::to_string(IDC_ITEM_CROP_LEFT)]="4";check(call().at("ok"),"Invalid-settings recovery failed");bmd_diagnostic(&handle,nullptr,nullptr);check(!handle,"Handle close failed");
 std::atomic<int> passed{0};auto parallel=[&]{try{void* h=nullptr;Receiver receive;auto callbacks=receive.callbacks();for(int i=0;i<20;++i){auto command=q;command["frame"]=i;check(J::parse(bmd_diagnostic(&h,command.dump().c_str(),&callbacks)).at("ok"),"Parallel session failed");}bmd_diagnostic(&h,nullptr,nullptr);++passed;}catch(...) {}};std::thread a(parallel),b(parallel);a.join();b.join();check(passed==2&&hardware==0,"Parallel session/hardware boundary failed");
 std::cout<<"PASS: scan availability, no audio/hardware, cancellation, narrow/odd Crop widths, invalid-settings recovery, concurrent sessions\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
