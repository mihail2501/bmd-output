// Runs the production GUI engine API with an unavailable hardware boundary.
// A virtual request that accidentally touches that boundary fails the test.
#include "gui_api.hpp"
#include "decklink_win.hpp"
#include "output_modes.hpp"
#include <chrono>
#include <atomic>
#include <fstream>
#include <iostream>
#include <sstream>
#include <functional>
#include <mutex>
#include <thread>
extern "C" {
#include <libavutil/log.h>
}
using J=nlohmann::json;
extern "C" const char* bmd_query(const char*);
extern "C" const char* bmd_query_cancelable(const char*,void*,int (*)(void*));
extern "C" int bmd_play(const char*,const BmdCallbacks*);
extern "C" const char* bmd_diagnostic(void**,const char*,const BmdDiagnosticCallbacks*);
static int hardware_calls=0;
namespace bmd {
std::string query_devices(){++hardware_calls;throw Error(4,"Desktop Video is not installed (test boundary)");}
std::string query_modes(int,const std::string&){++hardware_calls;throw Error(4,"Physical modes unavailable (test boundary)");}
std::string query_mode(int,const std::string&,std::uint32_t id){++hardware_calls;throw Error(4,unavailable_mode_message("",id));}
int run_decklink(const Options&){++hardware_calls;throw Error(4,"Physical playback unavailable (test boundary)");}
}
struct Capture {
 std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
 std::atomic<int> frames{0};
 int width=0,height=0,stride=0,stop_frames=0,cancel_ms=-1;
 double last_time=0,sar=0;std::uint64_t first_hash=14695981039346656037ULL;
 std::string log;std::vector<double> presented,positions;std::vector<std::string> hashes;bool repeat=false,capture_hashes=false;int disable_repeat_after=0;
 std::mutex log_mutex;
 std::function<void()> first_frame;
};
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("Usage: virtual-check request.json");
 std::ifstream in(argv[1]);J q;in>>q;J result;
 if(q.value("action","")=="query"){
  const auto request=q.at("request").dump();
  if(int remaining=q.value("cancel_after_checks",0);remaining>0){
   result=J::parse(bmd_query_cancelable(request.c_str(),&remaining,[](void* p){return int(--*static_cast<int*>(p)<=0);}));
   result["checks_remaining"]=remaining;
  }else result=J::parse(bmd_query(request.c_str()));
 }
 else if(q.value("action","")=="diagnostic"){
  struct Receiver{J meta;std::vector<unsigned char> pixels;int calls=0,stops=0,after=0;};Receiver r;r.after=q.value("cancel_after_checks",0);BmdDiagnosticCallbacks cb{};cb.context=&r;
  cb.stop=[](void* p){auto& r=*static_cast<Receiver*>(p);return int(r.after>0&&++r.stops>=r.after);};
  cb.image=[](void* p,const char* m,const unsigned char* pixels,int w,int h,int stride){auto& r=*static_cast<Receiver*>(p);r.meta=J::parse(m);r.pixels.assign(pixels,pixels+std::size_t(stride)*h);r.meta["width"]=w;r.meta["height"]=h;++r.calls;};
  void* handle=nullptr;result=J::parse(bmd_diagnostic(&handle,q.at("request").dump().c_str(),&cb));bmd_diagnostic(&handle,nullptr,nullptr);result["meta"]=r.meta;result["calls"]=r.calls;
  if(q.contains("bgra")&&!r.pixels.empty()){std::ofstream out(q["bgra"].get<std::string>(),std::ios::binary);out.write(reinterpret_cast<const char*>(r.pixels.data()),r.pixels.size());}
 }
 else{
  Capture c;c.repeat=q.value("repeat_still",false);c.capture_hashes=q.value("capture_hashes",false);c.disable_repeat_after=q.value("disable_repeat_after_frames",0);c.stop_frames=q.value("stop_after_frames",0);c.cancel_ms=q.value("cancel_ms",-1);
  std::thread queries;std::atomic<int> query_count{0},query_errors{0},live_queries{0};std::atomic<bool> playing{true};
  struct QueryGuard{std::thread& thread;~QueryGuard(){if(thread.joinable())thread.join();}}query_guard{queries};
  if(q.value("concurrent_queries",0)>0)c.first_frame=[&]{queries=std::thread([&]{
   for(int i=0;i<q.at("concurrent_queries").get<int>();++i)try{
    J request=i%2?J{{"op","probe"},{"file",q.at("query_file")}}:J{{"op","validate"},{"item",q.at("query_item")}};
    auto response=J::parse(bmd_query(request.dump().c_str()));if(!response.value("ok",false))++query_errors;
    av_log(nullptr,AV_LOG_WARNING,"Concurrent playlist query %d\n",i);
    ++query_count;if(playing.load())++live_queries;
   }catch(...){++query_errors;}
  });};
  BmdCallbacks cb{};cb.context=&c;
  cb.repeat_still=[](void* p){auto& c=*static_cast<Capture*>(p);return int(c.repeat&&(!c.disable_repeat_after||c.frames<c.disable_repeat_after));};
  cb.stop=[](void* p)->int{auto& c=*static_cast<Capture*>(p);return (c.stop_frames>0&&c.frames>=c.stop_frames)||(c.cancel_ms>=0&&std::chrono::steady_clock::now()-c.start>=std::chrono::milliseconds(c.cancel_ms));};
  cb.log=[](void* p,const char* line){auto& c=*static_cast<Capture*>(p);std::lock_guard<std::mutex> lock(c.log_mutex);c.log+=line;};
  cb.frame=[](void* p,const unsigned char* bytes,int w,int h,int stride,double time,double sar){
   auto& c=*static_cast<Capture*>(p);c.width=w;c.height=h;c.stride=stride;c.last_time=time;c.sar=sar;
   const double presented=std::chrono::duration<double>(std::chrono::steady_clock::now()-c.start).count();
   if(!c.frames){for(std::size_t k=0;k<static_cast<std::size_t>(stride)*h;++k){c.first_hash^=bytes[k];c.first_hash*=1099511628211ULL;}if(c.first_frame)c.first_frame();}
   if(c.capture_hashes){std::uint64_t hash=14695981039346656037ULL;for(std::size_t k=0;k<std::size_t(stride)*h;++k){hash^=bytes[k];hash*=1099511628211ULL;}c.hashes.push_back(std::to_string(hash));}
   ++c.frames;c.presented.push_back(presented);c.positions.push_back(time);
  };
  const int code=bmd_play(q.at("item").dump().c_str(),&cb);
  playing=false;if(queries.joinable())queries.join();
  result={{"code",code},{"frames",c.frames.load()},{"width",c.width},{"height",c.height},{"stride",c.stride},{"last_time",c.last_time},{"sar",c.sar},
   {"first_hash",std::to_string(c.first_hash)},{"elapsed",std::chrono::duration<double>(std::chrono::steady_clock::now()-c.start).count()},{"presented",c.presented},{"log",c.log}};
  result["positions"]=c.positions;if(c.capture_hashes)result["hashes"]=c.hashes;
  if(q.contains("concurrent_queries")){result["queries"]=query_count.load();result["query_errors"]=query_errors.load();result["live_queries"]=live_queries.load();}
 }
 result["hardware_calls"]=hardware_calls;std::cout<<result.dump()<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
