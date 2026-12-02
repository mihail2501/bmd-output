#include "playback_source.hpp"
#include "item_options.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <chrono>
static std::string hash(const unsigned char* p,std::size_t n){std::uint64_t v=14695981039346656037ULL;for(std::size_t i=0;i<n;++i){v^=p[i];v*=1099511628211ULL;}return std::to_string(v);}
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("Expected cycle request.json");
 nlohmann::json q;std::ifstream(argv[1])>>q;bmd::MediaSpec spec;spec.width=720;spec.height=576;spec.scan=bmd::Scan::Progressive;spec.duration=q.value("rate_den",1LL);spec.timescale=q.value("rate_num",50LL);spec.queue_frames=4;
 bmd::apply_item_options(spec,q.dump());std::uint64_t count=0;auto target=q.at("target_frames").get<std::uint64_t>();
 bmd::PlaybackSource source(q.at("file"),spec,{},[&]{return count<target;});source.start();
 nlohmann::json frames=nlohmann::json::array();auto start=std::chrono::steady_clock::now();
 for(;;){bmd::MediaFrame frame;if(source.pop(frame,100)){
  if(frame.index!=count)throw std::runtime_error("Cycle reset device frame indices");
  frames.push_back({{"samples",frame.audio.size()/2},{"position",frame.position},{"video",hash(frame.video.data(),frame.video.size())},{"audio",hash(reinterpret_cast<const unsigned char*>(frame.audio.data()),frame.audio.size()*sizeof(std::int16_t))}});++count;
 }else if(source.finished())break;
 if(std::chrono::steady_clock::now()-start>std::chrono::seconds(30))throw std::runtime_error("Cycle test timeout");}
 std::cout<<nlohmann::json{{"frames",frames},{"count",count},{"still",source.info().still}}.dump()<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
