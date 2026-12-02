#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace bmd {
// Selection indices are sorted and unique. Boundaries refer to the original list.
inline bool playlist_drop_changes(const std::vector<int>& selected,int boundary,int count){
    if(selected.empty()||selected.front()<0||selected.back()>=count||boundary<0||boundary>count)return false;
    const bool contiguous=selected.back()-selected.front()+1==int(selected.size());
    return !contiguous||boundary<selected.front()||boundary>selected.back()+1;
}

inline int playlist_step_boundary(int first,int last,int count,bool up){
    if(first<0||last<first||last>=count)return -1;
    if(up)return first>0?first-1:-1;
    return last+1<count?last+2:-1;
}

struct PlaylistMove {
    std::vector<int> order;
    int first=0;
    int count=0;
};

inline PlaylistMove plan_playlist_move(const std::vector<int>& selected,int boundary,int count){
    if(!playlist_drop_changes(selected,boundary,count))return {};
    PlaylistMove move;
    move.count=int(selected.size());
    move.first=boundary-int(std::lower_bound(selected.begin(),selected.end(),boundary)-selected.begin());
    move.order.reserve(count);
    auto next=selected.begin();
    for(int row=0;row<count;++row){
        if(next!=selected.end()&&row==*next)++next;
        else move.order.push_back(row);
    }
    move.order.insert(move.order.begin()+move.first,selected.begin(),selected.end());
    return move;
}

// Session-only identities. Neither these IDs nor deletion gaps go into JSON.
// A removed anchor keeps a gap where its next row used to be. Mutations before
// that gap move it as if the removed row still occupied its former position.
class PlaylistRuntime {
public:
    using Id=std::uint64_t;
    struct Anchor {Id id=0;int gap=0;};
    void reset(int count){rows_.clear();current_={};target_={};append(count);}
    void append(int count=1){for(int i=0;i<count;++i)rows_.push_back(next_++);}
    int size()const{return int(rows_.size());}
    Id id(int row)const{return row>=0&&row<size()?rows_[row]:0;}
    int row(Id id)const {
        if(!id)return -1;
        auto found=std::find(rows_.begin(),rows_.end(),id);
        return found==rows_.end()?-1:int(found-rows_.begin());
    }
    void play(int row){if(!id(row))throw std::out_of_range("Invalid playlist row");current_={id(row),row};}
    void stop(){current_={};target_={};}
    bool has_current()const{return current_.id!=0;}
    int current_row()const{return row(current_.id);}
    Id current_id()const{return current_.id;}
    bool editable(int index,bool busy)const{return id(index)&&(!busy||id(index)!=current_.id);}
    void target(int index){target_={id(index),std::clamp(index,0,size())};}
    void erase(int index){
        if(index<0||index>=size())return;
        for(auto anchor:{&current_,&target_}){
            if(anchor->id==id(index))anchor->gap=index;
            else if(anchor->id&&row(anchor->id)<0&&index<anchor->gap)--anchor->gap;
        }
        rows_.erase(rows_.begin()+index);
    }
    void move(int from,int to){
        if(to<0||to>=size())return;
        move(plan_playlist_move({from},to+(from<to?1:0),size()));
    }
    void move(const PlaylistMove& move){
        if(move.order.empty())return;
        std::vector<Id> reordered;
        reordered.reserve(rows_.size());
        for(int old:move.order)reordered.push_back(rows_[old]);
        const auto first=move.order.begin()+move.first;
        const auto last=first+move.count;
        for(auto anchor:{&current_,&target_})if(anchor->id&&row(anchor->id)<0){
            anchor->gap-=int(std::lower_bound(first,last,anchor->gap)-first);
            if(move.first<anchor->gap)anchor->gap+=move.count;
        }
        rows_.swap(reordered);
    }
    void clear(){rows_.clear();current_.gap=target_.gap=0;}
    int adjacent(const std::vector<bool>& skip,int direction,bool wrap)const{return find(current_,skip,direction,wrap,false);}
    int pending(const std::vector<bool>& skip,int direction,bool wrap,bool explicit_play=false)const{
        check_size(skip);const int selected=row(target_.id);
        if(explicit_play&&selected>=0)return selected;
        return find(target_,skip,direction,wrap,true);
    }
    int finished(const std::vector<bool>& skip,int repeat)const {
        check_size(skip);const int current=current_row();
        if(repeat==2&&current>=0&&!skip[current])return current;
        return adjacent(skip,1,repeat==1);
    }
private:
    void check_size(const std::vector<bool>& skip)const{if(int(skip.size())!=size())throw std::logic_error("Playlist identities and rows differ");}
    int find(Anchor anchor,const std::vector<bool>& skip,int direction,bool wrap,bool include)const {
        check_size(skip);if(!anchor.id||!size())return -1;
        const int step=direction<0?-1:1;int at=row(anchor.id);
        if(at>=0){if(!include)at+=step;}
        else at=anchor.gap+(step<0?-1:0);
        for(int checked=0;checked<size();++checked,at+=step){
            if(at<0||at>=size()){if(!wrap)return -1;at=at<0?size()-1:0;}
            if(!skip[at])return at;
        }
        return -1;
    }
    std::vector<Id> rows_;
    Id next_=1;
    Anchor current_,target_;
};
enum class StopAction {Stop,Pause,Seek,Jump};
}
