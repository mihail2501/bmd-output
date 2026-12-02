// Real Win32 regression, build/run on Windows (no engine, FFmpeg or card).
#include "dialog_keyboard_win.hpp"
#include <iostream>
static HWND target;static bmd::DialogKeyboardRouter router;
static int depth=0,maxDepth=0,commands=0;static bool overflow=false;
static LRESULT CALLBACK hook(int code,WPARAM wp,LPARAM lp){
 ++depth;if(depth>maxDepth)maxDepth=depth;
 if(depth>8){overflow=true;--depth;return 0;}
 bool handled=modeless_dialog_keyboard(router,target,code,lp);--depth;
 return handled?1:CallNextHookEx(nullptr,code,wp,lp);
}
static INT_PTR CALLBACK dialog(HWND,UINT m,WPARAM wp,LPARAM){if(m==WM_COMMAND&&LOWORD(wp)==100)++commands;return FALSE;}
int main(){
 struct {DLGTEMPLATE dlg;WORD menu,klass,title;} layout{};
 layout.dlg.style=WS_POPUP|WS_CAPTION|WS_SYSMENU;layout.dlg.cx=200;layout.dlg.cy=100;
 target=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&layout.dlg,nullptr,dialog,0);
 if(!target)return 1;
 auto edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,5,5,100,20,target,reinterpret_cast<HMENU>(99),nullptr,nullptr);
 auto button=CreateWindowExW(0,L"BUTTON",L"Run",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,5,30,100,20,target,reinterpret_cast<HMENU>(100),nullptr,nullptr);
 auto filter=SetWindowsHookExW(WH_MSGFILTER,hook,nullptr,GetCurrentThreadId());
 if(!edit||!button||!filter)return 2;
 SendMessageW(target,DM_SETDEFID,100,0);ShowWindow(target,SW_SHOW);SetActiveWindow(target);SetFocus(edit);
 MSG msg{};msg.hwnd=edit;msg.message=WM_KEYDOWN;msg.wParam=VK_TAB;
 bool tab=IsDialogMessageW(target,&msg)&&GetFocus()==button;
 msg.hwnd=button;msg.wParam=VK_RETURN;bool enter=IsDialogMessageW(target,&msg)&&commands==1;
 msg.hwnd=target;msg.message=WM_PAINT;
 bool paint=!modeless_dialog_keyboard(router,target,MSGF_DIALOGBOX,reinterpret_cast<LPARAM>(&msg));
 msg.message=WM_LBUTTONDOWN;
 bool mouse=!modeless_dialog_keyboard(router,target,MSGF_DIALOGBOX,reinterpret_cast<LPARAM>(&msg));
 UnhookWindowsHookEx(filter);DestroyWindow(target);
 bool pass=tab&&enter&&paint&&mouse&&!overflow&&maxDepth<=2;
 std::cout<<(pass?"PASS":"FAIL")<<": real Win32 dialog filter, Tab="<<tab<<", Enter="<<enter<<", paint="<<paint<<", mouse="<<mouse<<", max_depth="<<maxDepth<<'\n';return pass?0:3;
}
