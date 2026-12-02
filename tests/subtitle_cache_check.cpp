#include "subtitle_cache.hpp"
#include "subtitle_cache_ui.hpp"
#include "gui_api.hpp"
#include "decklink_win.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <thread>
using J=nlohmann::json;
extern "C" int bmd_play(const char*,const BmdCallbacks*);
namespace bmd {
std::string query_devices(){throw std::runtime_error("Unexpected hardware");}
std::string query_modes(int,const std::string&){throw std::runtime_error("Unexpected hardware");}
std::string query_mode(int,const std::string&,std::uint32_t){throw std::runtime_error("Unexpected hardware");}
int run_decklink(const Options&){throw std::runtime_error("Unexpected hardware");}
}
struct Capture {
    std::atomic<bool> stop{false},done{true},waiting{false};std::atomic<unsigned> frames{0};
    std::mutex mutex;J stages=J::array(),log=J::array();int code=-1;unsigned limit=3;
    J value(){std::lock_guard<std::mutex> lock(mutex);return J{{"done",done.load()},{"waiting",waiting.load()},{"frames",frames.load()},{"code",code},{"stages",stages},{"log",log}};}
};
int main(){std::thread player;Capture capture;
 try{std::string line;while(std::getline(std::cin,line)){
    J response;try{auto q=J::parse(line);auto action=q.at("action").get<std::string>();
        if(action=="cache")response=J::parse(bmd::subtitle_cache_query(q.at("request").dump()));
        else if(action=="probe")response=J::parse(bmd::probe_json(q.at("file")));
        else if(action=="play"){
            if(player.joinable())throw std::runtime_error("Join previous playback first");capture.stop=false;capture.done=false;capture.waiting=false;capture.frames=0;capture.code=-1;capture.stages=J::array();capture.log=J::array();capture.limit=q.value("limit",3U);auto item=q.at("item");
            player=std::thread([&capture,item]{BmdCallbacks cb{};cb.context=&capture;cb.stop=[](void* p){return static_cast<Capture*>(p)->stop.load()?1:0;};cb.log=[](void* p,const char* text){auto& c=*static_cast<Capture*>(p);std::lock_guard<std::mutex> lock(c.mutex);c.log.push_back(text);};
                cb.frame=[](void* p,const unsigned char*,int,int,int,double,double){auto& c=*static_cast<Capture*>(p);if(++c.frames>=c.limit)c.stop=true;};
                cb.preparation=[](void* p,int waiting){auto& c=*static_cast<Capture*>(p);c.waiting=waiting!=0;std::lock_guard<std::mutex> lock(c.mutex);c.stages.push_back(waiting);};
                int code=bmd_play(item.dump().c_str(),&cb);{std::lock_guard<std::mutex> lock(capture.mutex);capture.code=code;}capture.done=true;});response=true;
        }
        else if(action=="play_status")response=capture.value();
        else if(action=="stop"){capture.stop=true;response=true;}
        else if(action=="join"){if(player.joinable())player.join();response=capture.value();}
        else if(action=="ui_sources")response=bmd::subtitle_cache_sources(q.at("item"));
        else if(action=="ui_merge"){std::string state;for(auto& value:q.at("states"))state=bmd::merge_subtitle_preparation(state,value.get<std::string>());response=state;}
        else if(action=="ui_tracks")response=bmd::embedded_subtitle_tracks(q.at("item"));
        else if(action=="shutdown"){capture.stop=true;if(player.joinable())player.join();bmd::subtitle_cache_shutdown();response=true;}
        else throw std::runtime_error("Unknown checker action");
        response=J{{"ok",true},{"data",response}};
    }catch(const std::exception& e){response=J{{"ok",false},{"error",e.what()}};}
    auto text=response.dump();std::printf("%s\n",text.c_str());std::fflush(stdout);
 }
 capture.stop=true;if(player.joinable())player.join();bmd::subtitle_cache_shutdown();return 0;
 }catch(const std::exception& e){capture.stop=true;if(player.joinable())player.join();bmd::subtitle_cache_shutdown();std::fprintf(stderr,"%s\n",e.what());return 1;}
}
