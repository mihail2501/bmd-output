#pragma once
#include "playlist_runtime.hpp"
#include <set>
#include <string>

namespace bmd {
// Failures belong to row identities, not filenames or current row numbers.
// A completed item or a new manual request starts a fresh attempt sequence.
class PlaylistFailures {
public:
    void clear(){failed_.clear();}
    int next(const PlaylistRuntime& playlist,std::vector<bool> skip,int repeat,bool skip_errors){
        failed_.insert(playlist.current_id());
        if(!skip_errors)return -1;
        for(int row=0;row<playlist.size();++row)
            if(failed_.count(playlist.id(row)))skip.at(row)=true;
        // Repeat One never retries the failed item. Repeat All may wrap, but
        // no failed identity can be retried until an item completes normally.
        return playlist.adjacent(skip,1,repeat==1);
    }
private:
    std::set<PlaylistRuntime::Id> failed_;
};
inline std::string playlist_failure_message(int row,const std::string& file,std::string reason){
    if(reason.rfind("ERROR: ",0)==0)reason.erase(0,7);
    // The engine knows the launch-time row. Use the live identity's row after
    // playlist edits, and avoid showing two contradictory row numbers.
    constexpr const char* prefix="Playlist row ";
    if(reason.rfind(prefix,0)==0){
        const auto end=reason.find(':',13);
        if(end!=std::string::npos)reason.erase(0,end+1);
    }
    while(!reason.empty()&&(reason.front()==' '||reason.front()=='\r'||reason.front()=='\n'))reason.erase(0,1);
    while(!reason.empty()&&(reason.back()=='\r'||reason.back()=='\n'))reason.pop_back();
    return (row>=0?"Playlist row "+std::to_string(row+1):"Removed playlist item")+
        ": "+file+"\n"+reason;
}
}
