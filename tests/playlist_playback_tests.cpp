#include "playlist_playback.hpp"
#include <iostream>
#include <stdexcept>
using P=bmd::PlaylistRuntime;
static int checks=0;
static void check(bool good,const char* message){++checks;if(!good)throw std::runtime_error(message);}
static std::vector<bool> all(const P& p){return std::vector<bool>(p.size(),false);}
int main(){try{
    P p;bmd::PlaylistFailures failures;p.reset(3);p.play(0);
    check(failures.next(p,all(p),0,false)==-1,"Stop-on-error advances the playlist");
    failures.clear();
    check(failures.next(p,all(p),0,true)==1,"Startup error does not skip to next row");
    p.play(1);check(failures.next(p,all(p),0,true)==2,"Decoder error does not skip to next row");
    p.play(2);check(failures.next(p,all(p),0,true)==-1,"Non-repeating errors wrap the list");
    for(int repeat:{0,1,2}){
        p.reset(5000);failures.clear();p.play(2500);int attempts=0;
        for(;;){
            ++attempts;const int next=failures.next(p,all(p),repeat,true);
            if(next<0)break;
            check(attempts<=p.size(),"All-failed playback repeats indefinitely");p.play(next);
        }
        check(attempts==(repeat==1?5000:2500),"Failure sequence has wrong traversal bounds");
    }
    p.reset(1);p.play(0);failures.clear();
    check(failures.next(p,all(p),1,true)==-1,"Repeat All retries one failed file");
    failures.clear();check(failures.next(p,all(p),2,true)==-1,"Repeat One retries failed file");
    p.reset(4);p.play(1);failures.clear();auto skip=all(p);skip[2]=true;
    check(failures.next(p,skip,1,true)==3,"Failure ignores user Skip");
    check(skip[2]&&!skip[1]&&!skip[3],"Failure modifies persistent Skip flags");
    const auto failed=p.current_id();p.move(1,3);p.play(0);
    check(failures.next(p,all(p),1,true)==1,"Reordering changes failure identity");
    p.play(2);check(failures.next(p,all(p),1,true)==1,"Wrapped traversal retries reordered failure");
    check(p.id(3)==failed,"Test lost failed identity");
    p.erase(3);p.append();p.play(1);
    check(failures.next(p,all(p),1,true)==3,"New entry inherits a deleted row's failure");
    failures.clear();check(failures.next(p,all(p),1,true)==2,"Successful completion/manual request does not reset failures");
    p.reset(3);failures.clear();p.play(1);p.erase(1);
    check(failures.next(p,all(p),0,true)==1,"Deleted failing row skips its successor gap");
    p.clear();check(failures.next(p,{},1,true)==-1,"Failure after Clear loops or accesses a missing row");
    p.append(2);check(failures.next(p,all(p),0,true)==0,"Rows appended after Clear cannot be tried");
    p.reset(3);failures.clear();p.play(2);
    check(failures.next(p,all(p),2,true)==-1,"Repeat One wraps on error");
    check(bmd::playlist_failure_message(4,"same.mpg","ERROR: Playlist row 1: decoder failed\n")==
          "Playlist row 5: same.mpg\ndecoder failed","Failure shows stale startup row after reorder");
    check(bmd::playlist_failure_message(-1,"removed.mpg","no video frames")==
          "Removed playlist item: removed.mpg\nno video frames","Deleted failure is attributed to another row");
    check(bmd::playlist_failure_message(1,"Бейби.mpg","Output mode is not set.")==
          "Playlist row 2: Бейби.mpg\nOutput mode is not set.","Unset-mode error lacks target path/reason");
    std::cout<<"PASS: "<<checks<<" playback error-policy checks; bounded all-failed traversal, Repeat/Skip, mutations and error attribution\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
