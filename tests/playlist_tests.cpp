#include "playlist_runtime.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
using P=bmd::PlaylistRuntime;
static int checks=0;
static void check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
static std::vector<bool> play_all(const P& p){return std::vector<bool>(p.size(),false);}
int main(){try{
 P p;p.reset(4);auto a=p.id(0),b=p.id(1),c=p.id(2),d=p.id(3);p.play(1);
 check(!p.editable(1,true)&&p.editable(0,true)&&p.editable(2,true),"Settings availability follows selected/current identity");
 check(p.editable(1,false)&&!p.editable(-1,false),"Paused/empty Settings availability is wrong");
 p.append();check(p.current_id()==b&&p.current_row()==1,"Adding resets the playing row");
 p.move(1,3);check(p.current_row()==3&&p.id(3)==b,"Moving current loses its marker/Settings protection");
 check(!p.editable(3,true)&&p.editable(1,true),"Settings protection stays at the old row number");
 check(p.finished(play_all(p),0)==4,"EOF ignores current order after a move");
 p.erase(0);check(p.current_row()==2&&p.id(0)==c,"Deleting an earlier row changes current identity");
 p.target(3);auto requested=p.id(3);p.move(3,0);check(p.pending(play_all(p),1,false)==0&&p.id(0)==requested,"Pending Next uses stale row number");
 p.erase(0);check(p.pending(play_all(p),1,false)==0,"Deleted pending Next target does not follow its gap");
 p.erase(p.current_row());check(p.has_current()&&p.current_row()==-1,"Deleting current stops its session or marks another row");
 check(p.finished(play_all(p),0)==-1,"Deleted last current repeats a preceding row");
 p.append();check(p.finished(play_all(p),0)==2,"Appending after deleting last current misses the new successor");
 check(p.finished(play_all(p),2)==2,"Repeat One resurrects deleted current");
 check(p.adjacent(play_all(p),-1,false)==1,"Previous after deletion uses the wrong gap side");
 p.clear();check(p.has_current()&&p.current_row()==-1&&p.finished({},1)==-1,"Clear stops current or wraps an empty list");
 p.append(2);check(p.finished(play_all(p),0)==0,"New list after Clear does not follow the playing snapshot");
 p.stop();check(!p.has_current()&&p.current_row()==-1,"Stop keeps a stale playing identity");
 p.reset(4);p.play(1);p.erase(1);
 check(p.finished(play_all(p),0)==1,"Deleting current skips the immediate successor");
 p.erase(0);check(p.finished(play_all(p),0)==0,"Deleting before removed current fails to move its gap");
 p.move(0,1);check(p.finished(play_all(p),0)==0,"Moving a successor across the gap chooses stale identity");
 p.play(1);check(p.finished(play_all(p),2)==1,"Repeat One does not repeat existing current");
 auto skip=play_all(p);skip[1]=true;check(p.finished(skip,2)==-1,"Skip current is ignored by Repeat One");
 check(p.finished(skip,1)==0,"Repeat All does not wrap to a non-skipped row");
 skip[0]=true;check(p.finished(skip,1)==-1,"All-skipped playlist loops indefinitely");
 p.reset(3);p.play(0);p.erase(0);skip=play_all(p);skip[0]=true;
 check(p.finished(skip,0)==1,"Deleted current successor ignores Skip");
 p.target(1);p.erase(1);check(p.pending(play_all(p),-1,false)==0,"Deleted Previous target chooses wrong direction");
 const auto old=p.id(0);p.reset(1);check(p.id(0)!=old,"Replacing a playlist reuses session identities");
 // Two entries may refer to the same file but have independent settings.
 using J=nlohmann::json;J rows=J::array({J{{"file","same.mpg"},{"mix","stereo"}},J{{"file","same.mpg"},{"mix","mono"}},J{{"file","next.mpg"},{"mix","stereo"}}});
 p.reset(3);p.play(0);const auto playing=p.current_id();const J snapshot=rows[0];
 check(p.editable(1,true),"Duplicate filename mistaken for the playing record");
 rows[1]["mix"]="dolby";check(snapshot["mix"]=="stereo","Editing another row changes playing settings");
 std::swap(rows[0],rows[1]);p.move(0,1);check(p.current_id()==playing&&rows[p.current_row()]["mix"]=="stereo","Moving duplicate files confuses playing record");
 rows.erase(1);p.erase(1);check(snapshot["file"]=="same.mpg"&&p.finished(play_all(p),0)==1&&rows[1]["file"]=="next.mpg","Deleted record snapshot or next item changed");
 p.target(1);const auto pending=p.id(1);std::swap(rows[0],rows[1]);p.move(1,0);
 check(p.id(p.pending(play_all(p),1,false))==pending,"Queued navigation changes target after reorder");
 const std::vector<int> scattered{1,4,5};
 auto group=bmd::plan_playlist_move(scattered,3,6);
 check(group.order==std::vector<int>({0,2,1,4,5,3})&&group.first==2&&group.count==3,
       "Disjoint drag selection does not form an ordered block at the drop boundary");
 check(bmd::plan_playlist_move(scattered,bmd::playlist_step_boundary(1,5,6,true),6).order==
       std::vector<int>({1,4,5,0,2,3}),"Up does not use the first selected row");
 check(bmd::playlist_step_boundary(1,5,6,false)==-1&&bmd::playlist_step_boundary(0,3,6,true)==-1,
       "A step is allowed past the first or last row");
 check(bmd::plan_playlist_move({0,2,4},bmd::playlist_step_boundary(0,4,6,false),6).order==
       std::vector<int>({1,3,5,0,2,4}),"Down does not use the last selected row");
 check(bmd::plan_playlist_move({1,2},bmd::playlist_step_boundary(1,2,6,false),6).order==
       std::vector<int>({0,3,1,2,4,5}),"Down does not shift a contiguous block by one row");
 check(bmd::plan_playlist_move({1,2},bmd::playlist_step_boundary(1,2,6,true),6).order==
       std::vector<int>({1,2,0,3,4,5}),"Up does not shift a contiguous block by one row");
 for(int boundary:{1,2,3})
  check(bmd::plan_playlist_move({1,2},boundary,6).order.empty(),"Drop onto a contiguous selection changes its order");
 check(bmd::plan_playlist_move({0,1},6,6).first==4&&bmd::plan_playlist_move({4,5},0,6).first==0,
       "Drop at the list boundaries is incorrect");
 check(bmd::plan_playlist_move({0},-1,6).order.empty()&&bmd::plan_playlist_move({0},7,6).order.empty()&&
       bmd::plan_playlist_move({6},1,6).order.empty()&&bmd::plan_playlist_move({},1,6).order.empty(),
       "Invalid drag can reorder the list");
 p.reset(6);p.play(4);p.target(3);
 const auto playingGroup=p.current_id(),queued=p.id(3);
 p.move(group);
 check(p.id(3)==playingGroup&&p.current_row()==3&&p.id(5)==queued&&p.pending(play_all(p),1,false)==5,
       "Moving a group changes a playing or queued identity");
 check(p.finished(play_all(p),0)==4,"Autoplay ignores the new order after moving a group");
 p.reset(8);p.play(3);p.target(5);
 const auto nextAfterGap=p.id(1),previousBeforeTarget=p.id(4);
 p.erase(5);p.erase(3);p.move(group);
 check(p.has_current()&&p.current_row()==-1&&p.id(p.finished(play_all(p),0))==nextAfterGap,
       "Moving a group changes which row follows a removed playing item");
 check(p.pending(play_all(p),1,false)==-1&&p.id(p.pending(play_all(p),-1,false))==previousBeforeTarget,
       "Moving a group loses the position of a deleted target");
 p.reset(6);p.play(2);p.target(4);
 const auto remainingFirst=p.id(0),remainingNext=p.id(3),remainingLast=p.id(5);
 for(int selected:{4,2,1})p.erase(selected);
 check(p.size()==3&&p.id(0)==remainingFirst&&p.id(1)==remainingNext&&p.id(2)==remainingLast,"Deleting disjoint selected rows changes survivor order");
 check(p.has_current()&&p.current_row()==-1&&p.finished(play_all(p),0)==1,"Multi-remove loses the playing snapshot or next row");
 check(p.pending(play_all(p),1,false)==2,"Multi-remove leaves the pending target at the wrong position");
 // Stress real identity invariants through thousands of edits while a session
 // and an asynchronous requested target remain active. No random sleeps.
 std::mt19937 rng(42);int operations=0;
 for(int round=0;round<40;++round){
  p.reset(7);p.play(3);p.target(5);const auto current=p.current_id();
  for(int step=0;step<100;++step){
   const auto before=p.current_row();auto action=rng()%3;
   if(action==0||p.size()<2)p.append();
   else if(action==1){int n=int(rng()%p.size());p.erase(n);}
   else{int from=int(rng()%p.size()),to=int(rng()%p.size());p.move(from,to);}
   ++operations;check(p.current_id()==current,"Mutation changes session identity");
   int now=p.current_row();check(now<0||p.id(now)==current,"Marker points to another record");
   for(int n=0;n<p.size();++n)check(p.editable(n,true)==(p.id(n)!=current),"Settings lock points to another record");
   int next=p.finished(play_all(p),1);check(next>=0&&next<p.size(),"Wrap transition leaves nonempty playlist bounds");
   int pending_row=p.pending(play_all(p),1,true);check(pending_row>=0&&pending_row<p.size(),"Pending navigation leaves playlist bounds");
   (void)before;
  }
 }
 std::cout<<"PASS: "<<checks<<" playlist checks; "<<operations<<" mutations, identity/selection, duplicate paths, snapshot, gaps, Skip/Repeat and queued navigation\n";
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
