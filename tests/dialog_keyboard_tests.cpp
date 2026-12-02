#include "dialog_keyboard.hpp"
#include <functional>
#include <iostream>
#include <stdexcept>
static unsigned checks=0;
static void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
int main(){try{
 bmd::DialogKeyboardRouter router;int calls=0;
 // Painting, timers, worker completion, mouse and scrollbar traffic must go
 // straight through the normal modal loop, without IsDialogMessage in the hook.
 for(unsigned msg:{0x000fU,0x0085U,0x0014U,0x0005U,0x0200U,0x0201U,0x0202U,0x00a1U,0x0113U,0x0114U,0x0115U,0x0111U,0x8028U})
  check(!router.process(0,msg,true,[&]{++calls;return true;}),"Non-keyboard message intercepted");
 check(calls==0,"Non-keyboard message reached dialog translation");
 for(int code:{-1,1,2,3,4,5,6,7,8})check(!router.process(code,0x100,true,[&]{++calls;return true;}),"Other modal loop intercepted");
 check(!router.process(0,0x100,false,[&]{++calls;return true;}),"Foreign window intercepted");check(calls==0,"Foreign traffic dispatched");
 // Reproduce the OS call chain: IsDialogMessage -> CallMsgFilter -> this hook.
 // A consumed key is translated/dispatched exactly once, at bounded depth.
 unsigned dispatches=0,maxDepth=0,depth=0;std::function<bool()> hook;
 hook=[&]{++depth;check(depth<=3,"Recursive routing was not bounded");if(depth>maxDepth)maxDepth=depth;
  bool handled=router.process(0,0x100,true,[&]{++calls;bool recursive=hook();check(!recursive,"Reentered IsDialogMessage");++dispatches;return true;});--depth;return handled;};
 for(int n=0;n<10000;++n)check(hook(),"Keyboard navigation stopped working after a previous message");
 check(maxDepth==2&&dispatches==10000&&calls==10000,"Message was recursively/doubly dispatched");
 check(!router.process(0,0x100,true,[]{return false;}),"Unconsumed key swallowed");
 check(router.process(0,0x106,true,[]{return true;}),"System key/accelerator not routed");
 try{router.process(0,0x100,true,[]{throw std::runtime_error("test");return false;});}catch(const std::runtime_error&){}
 check(router.process(0,0x100,true,[]{return true;}),"Router guard remained locked after exception");
 std::cout<<"PASS: "<<checks<<" keyboard hook checks; paint/mouse bypass; 10000 recursive OS-call simulations; bounded depth=2\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
