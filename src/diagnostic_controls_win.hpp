#pragma once
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <algorithm>
#include <stdexcept>
#include "diagnostic_view.hpp"
#include "diagnostic_keyboard_win.hpp"
#include <map>
#include <climits>
// Windows first aligns the resource buddy normally; freeze its rectangles before
// rebinding, otherwise every UDM_SETBUDDY shrinks the edit again.
inline void diagnostic_frame_buddy(HWND dialog){
 HWND spin=GetDlgItem(dialog,IDC_DIAG_FRAME_SPIN);
 SetWindowLongPtrW(spin,GWL_STYLE,GetWindowLongPtrW(spin,GWL_STYLE)&~LONG_PTR(UDS_ALIGNRIGHT|UDS_ALIGNLEFT));
 SendMessageW(spin,UDM_SETBUDDY,reinterpret_cast<WPARAM>(GetDlgItem(dialog,IDC_DIAG_FRAME)),0);
 SendMessageW(spin,UDM_SETRANGE32,1,INT_MAX);
}
inline void diagnostic_layout_controls(HWND dialog,const std::map<int,RECT>& controls,SIZE base){
 RECT client{};GetClientRect(dialog,&client);int dx=client.right-base.cx,dy=client.bottom-base.cy;
 for(auto [id,r]:controls){if(id==IDC_DIAG_STATUS)continue;
  auto b=bmd::diagnostic_control_rect(id,{int(r.left),int(r.top),int(r.right),int(r.bottom)},dx,dy);
  SetWindowPos(GetDlgItem(dialog,id),nullptr,b.left,b.top,std::max(1,b.right-b.left),std::max(1,b.bottom-b.top),SWP_NOZORDER|SWP_NOACTIVATE);
 }
 SendDlgItemMessageW(dialog,IDC_DIAG_STATUS,WM_SIZE,0,0);
 SetWindowPos(GetDlgItem(dialog,IDC_DIAG_FRAME_SPIN),HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
}
// The themed trackbar still draws itself. Mouse positioning belongs to this
// subclass, so native page-step/timers cannot overwrite an absolute click.
class DiagnosticSeekBar {
    bool dragging_=false;
    int grab_=0;
    static void notify(HWND h,UINT code){SendMessageW(GetParent(h),WM_HSCROLL,MAKEWPARAM(code,int(SendMessageW(h,TBM_GETPOS,0,0))),reinterpret_cast<LPARAM>(h));}
    void move(HWND h,int x){
        RECT channel{};SendMessageW(h,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channel));
        const int value=bmd::seek_bar_click(x-grab_,channel.left,channel.right);
        SendMessageW(h,TBM_SETPOS,TRUE,value);notify(h,TB_THUMBTRACK);
    }
    void finish(HWND h){dragging_=false;if(GetCapture()==h)ReleaseCapture();notify(h,TB_ENDTRACK);}
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
        auto& self=*reinterpret_cast<DiagnosticSeekBar*>(data);
        const bool arrow=wp==VK_LEFT||wp==VK_RIGHT||wp==VK_UP||wp==VK_DOWN;
        if(msg==WM_KEYDOWN&&arrow){int command=diagnostic_arrow_command(wp);SendMessageW(GetParent(h),WM_COMMAND,MAKEWPARAM(command,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(GetParent(h),command)));return 0;}
        if(msg==WM_KEYUP&&arrow)return 0;
        if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK){
            SetFocus(h);RECT thumb{};SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            self.grab_=PtInRect(&thumb,point)?point.x-(thumb.left+thumb.right)/2:0;
            self.dragging_=true;SetCapture(h);self.move(h,point.x);return 0;
        }
        if(msg==WM_MOUSEMOVE&&self.dragging_){self.move(h,GET_X_LPARAM(lp));return 0;}
        if(msg==WM_LBUTTONUP&&self.dragging_){self.move(h,GET_X_LPARAM(lp));self.finish(h);return 0;}
        if(msg==WM_CAPTURECHANGED&&self.dragging_){self.dragging_=false;notify(h,TB_ENDTRACK);return 0;}
        if(msg==WM_CANCELMODE&&self.dragging_){self.finish(h);return 0;}
        if(msg==WM_NCDESTROY){self.dragging_=false;RemoveWindowSubclass(h,proc,id);}
        return DefSubclassProc(h,msg,wp,lp);
    }
public:
    void attach(HWND h){if(!SetWindowSubclass(h,proc,1,reinterpret_cast<DWORD_PTR>(this)))throw std::runtime_error("Cannot install diagnostic seek control");}
};
