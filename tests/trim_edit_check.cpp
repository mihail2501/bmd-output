#include "media.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
int main(int argc,char** argv){try{
 if(argc!=5)throw std::runtime_error("trim-edit-check file value units end");
 bmd::VideoTrimPoint point;int calls=0;
 auto text=bmd::correct_video_trim_text(argv[2],static_cast<bmd::TrimUnit>(std::stoi(argv[3])),25,std::stoi(argv[4])!=0,[&](double at,bool end){++calls;point=bmd::resolve_video_trim_point(argv[1],at,end);return point;});
 std::cout<<nlohmann::json{{"text",text},{"time",point.seconds},{"previous",point.previous},{"resolved",point.resolved},{"queries",calls}}.dump()<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
