#pragma once
#include "resource.h"
#include <nlohmann/json.hpp>
#include <set>
#include <map>
#include <string>
namespace bmd {
// Call with resolved paths. Track indices belong to their source, not the video row.
inline std::map<std::string,std::set<int>> subtitle_cache_sources(const nlohmann::json& item,bool active_only=true){
    std::map<std::string,std::set<int>> result;auto controls=item.value("controls",nlohmann::json::object());
    const int external[]={IDC_ITEM_SUB1_EXTERNAL,IDC_ITEM_SUB2_EXTERNAL},files[]={IDC_ITEM_SUB1_FILE,IDC_ITEM_SUB2_FILE};
    for(int i=0;i<2;++i){bool outside=controls.value(std::to_string(external[i]),false);int stream=item.value("subtitle"+std::to_string(i+1)+"_index",-2);
        auto path=outside?controls.value(std::to_string(files[i]),std::string()):item.value("file",std::string());
        if(!path.empty()&&(!active_only||stream!=-2)){auto& tracks=result[path];if(stream!=-2)tracks.insert(stream);}
        if(!active_only){auto path=controls.value(std::to_string(files[i]),std::string());if(!path.empty())result[path];}
    }return result;
}
inline std::set<int> embedded_subtitle_tracks(const nlohmann::json& item){
    std::set<int> result;auto controls=item.value("controls",nlohmann::json::object());
    const int external[]={IDC_ITEM_SUB1_EXTERNAL,IDC_ITEM_SUB2_EXTERNAL};
    for(int i=0;i<2;++i){auto key=std::to_string(external[i]);bool outside=controls.contains(key)&&controls[key].is_boolean()&&controls[key].get<bool>();
        int stream=item.value("subtitle"+std::to_string(i+1)+"_index",-2);if(!outside&&stream!=-2)result.insert(stream);
    }return result;
}
inline bool subtitle_preparation_pending(const std::string& state){return state=="missing"||state=="queued"||state=="extracting"||state=="paused";}
inline std::string merge_subtitle_preparation(const std::string& a,const std::string& b){
    auto rank=[](const std::string& s){return s=="failed"?6:s=="extracting"?5:s=="queued"?4:s=="paused"?3:s=="missing"?2:s=="cancelled"?1:0;};
    return rank(b)>rank(a)?b:a;
}
}
