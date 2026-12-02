#include "diagnostic_controls_win.hpp"
#include "resource.h"
#include <iostream>
static int track=0,commits=0,lastCommand=0;
static INT_PTR CALLBACK dialog(HWND,UINT msg,WPARAM wp,LPARAM){if(msg==WM_COMMAND){lastCommand=LOWORD(wp);return TRUE;}if(msg==WM_HSCROLL){if(LOWORD(wp)==TB_THUMBTRACK)++track;if(LOWORD(wp)==TB_ENDTRACK)++commits;return TRUE;}return FALSE;}
static bool intersects(RECT a,RECT b){RECT overlap{};return IntersectRect(&overlap,&a,&b)!=FALSE;}
int main(){
 INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_UPDOWN_CLASS};InitCommonControlsEx(&init);
 HWND h=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_DIAGNOSTIC),nullptr,dialog,0);if(!h)return 1;
 DiagnosticSeekBar seek;auto bar=GetDlgItem(h,IDC_DIAG_SEEK);auto spin=GetDlgItem(h,IDC_DIAG_FRAME_SPIN);auto edit=GetDlgItem(h,IDC_DIAG_FRAME);
 diagnostic_frame_buddy(h);
 SendMessageW(bar,TBM_SETRANGE,TRUE,MAKELPARAM(0,10000));seek.attach(bar);ShowWindow(h,SW_SHOW);UpdateWindow(h);
 bool pass=true;RECT a{},b{};GetWindowRect(edit,&a);GetWindowRect(spin,&b);pass&=!intersects(a,b)&&b.right>b.left;
 pass&=(GetWindowLongPtrW(GetDlgItem(h,IDC_DIAG_IMAGE),GWL_STYLE)&(WS_HSCROLL|WS_VSCROLL))==0;
 RECT image{},table{};GetWindowRect(GetDlgItem(h,IDC_DIAG_IMAGE),&image);GetWindowRect(GetDlgItem(h,IDC_DIAG_STAGES),&table);pass&=table.bottom<image.top;
 for(int percent:{25,50,75}){
  RECT channel{};SendMessageW(bar,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channel));int x=channel.left+(channel.right-channel.left)*percent/100;int y=(channel.top+channel.bottom)/2;
  int before=commits;SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));pass&=commits==before&&track>0;
  int pos=int(SendMessageW(bar,TBM_GETPOS,0,0));pass&=std::abs(pos-percent*100)<40;
  SendMessageW(bar,WM_LBUTTONUP,0,MAKELPARAM(x,y));pass&=commits==before+1;
 }
 RECT editBefore{},spinBefore{};GetWindowRect(edit,&editBefore);GetWindowRect(spin,&spinBefore);
 for(int i=0;i<3;++i)diagnostic_frame_buddy(h);
 GetWindowRect(edit,&a);GetWindowRect(spin,&b);pass&=EqualRect(&a,&editBefore)&&EqualRect(&b,&spinBefore);
 pass&=(GetWindowLongPtrW(GetDlgItem(h,IDC_DIAG_IMAGE),GWL_EXSTYLE)&WS_EX_STATICEDGE)!=0;
 pass&=!GetDlgItem(h,IDCANCEL);
 for(UINT key:{VK_LEFT,VK_RIGHT,VK_DOWN,VK_UP}){lastCommand=0;SendMessageW(bar,WM_KEYDOWN,key,0);pass&=lastCommand==diagnostic_arrow_command(key);}
 RECT client{};GetClientRect(h,&client);SIZE base{client.right,client.bottom};std::map<int,RECT> original;
 for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);original[GetDlgCtrlID(child)]=r;}
 RECT outer{};GetWindowRect(h,&outer);SetWindowPos(h,nullptr,0,0,outer.right-outer.left+120,outer.bottom-outer.top-80,SWP_NOMOVE|SWP_NOZORDER);diagnostic_layout_controls(h,original,base);
 GetClientRect(h,&client);RECT status{};GetWindowRect(GetDlgItem(h,IDC_DIAG_STATUS),&status);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&status),2);pass&=status.left==0&&status.right==client.right&&status.bottom==client.bottom;
 for(auto [id,r]:original){if(id==IDC_DIAG_STATUS)continue;auto expected=bmd::diagnostic_control_rect(id,{int(r.left),int(r.top),int(r.right),int(r.bottom)},client.right-base.cx,client.bottom-base.cy);RECT actual{};GetWindowRect(GetDlgItem(h,id),&actual);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&actual),2);pass&=actual.left==expected.left&&actual.top==expected.top;}
 DestroyWindow(h);std::cout<<(pass?"PASS":"FAIL")<<": real trackbar absolute clicks/live notifications/deferred commit; explicit spinner rectangles; table above image; no image scrollbars\n";return pass?0:2;
}
