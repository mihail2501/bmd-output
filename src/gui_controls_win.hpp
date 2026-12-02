#pragma once
#include <windows.h>
#include "win_compat.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include "ui_behavior.hpp"
#include "hover_tips_win.hpp"

// Keep the standard trackbar's theme, drag handling, focus and accessibility.
// A channel click first places the thumb at that pixel, then starts a normal drag.
// Arrow keys notify the application directly: the step is seconds, not a rounded
// fraction of the file duration (which could be very large).
inline LRESULT CALLBACK playerBarProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    const auto volume=reinterpret_cast<HWND>(data);
    const bool seek=h!=volume,vertical=wp==VK_UP||wp==VK_DOWN;
    const bool seek_arrow=seek&&(wp==VK_LEFT||wp==VK_RIGHT);
    if(msg==WM_KEYDOWN&&vertical){
        const int current=int(SendMessageW(volume,TBM_GETPOS,0,0));
        const int low=int(SendMessageW(volume,TBM_GETRANGEMIN,0,0)),high=int(SendMessageW(volume,TBM_GETRANGEMAX,0,0));
        SendMessageW(volume,TBM_SETPOS,TRUE,std::clamp(current+(wp==VK_UP?1:-1),low,high));
        SendMessageW(GetParent(volume),WM_HSCROLL,TB_THUMBTRACK,reinterpret_cast<LPARAM>(volume));
        return 0;
    }
    if(msg==WM_KEYDOWN&&seek_arrow){
        SendMessageW(GetParent(h),WM_HSCROLL,wp==VK_LEFT?TB_LINEUP:TB_LINEDOWN,reinterpret_cast<LPARAM>(h));
        return 0;
    }
    if(msg==WM_KEYUP&&(vertical||seek_arrow))return 0;
    if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK) {
        RECT thumb{};SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(!PtInRect(&thumb,point)) {
            const int low=int(SendMessageW(h,TBM_GETRANGEMIN,0,0)),high=int(SendMessageW(h,TBM_GETRANGEMAX,0,0));
            SendMessageW(h,TBM_SETPOS,FALSE,low);RECT start{};SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&start));
            SendMessageW(h,TBM_SETPOS,FALSE,high);RECT end{};SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&end));
            const int part=bmd::seek_bar_click(point.x,(start.left+start.right)/2,(end.left+end.right)/2);
            const int position=low+MulDiv(part,high-low,bmd::seek_bar_max);
            SendMessageW(h,TBM_SETPOS,TRUE,position);
            InvalidateRect(h,nullptr,FALSE);
            SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
            lp=MAKELPARAM((thumb.left+thumb.right)/2,(thumb.top+thumb.bottom)/2);
        }
        const auto result=DefSubclassProc(h,WM_LBUTTONDOWN,wp,lp);
        if(GetCapture()==h)SendMessageW(GetParent(h),WM_HSCROLL,TB_THUMBTRACK,reinterpret_cast<LPARAM>(h));
        return result;
    }
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,playerBarProc,id);
    return DefSubclassProc(h,msg,wp,lp);
}
inline void installPlayerBars(HWND seek,HWND volume) {
    for(auto h:{seek,volume})if(!SetWindowSubclass(h,playerBarProc,1,reinterpret_cast<DWORD_PTR>(volume)))
        throw std::runtime_error("Cannot install playback trackbar");
}

class TrackbarValueTip {
public:
    void attach(HWND bar,bmd::win::HoverTips& hover) {
        bar_=bar;
        hover_=&hover;
        tip_=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,
                            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,GetParent(bar),nullptr,nullptr,nullptr);
        if(!tip_)return;
        auto info=tool();
        SendMessageW(tip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&info));
    }
    void show(std::wstring value) {
        if(!tip_)return;
        value_=std::move(value);
        auto info=tool();
        SendMessageW(tip_,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&info));
        RECT thumb{};
        SendMessageW(bar_,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
        POINT point{(thumb.left+thumb.right)/2,thumb.top-MulDiv(24,bmd::win::window_dpi(bar_),96)};
        ClientToScreen(bar_,&point);
        SendMessageW(tip_,TTM_TRACKPOSITION,0,MAKELPARAM(point.x,point.y));
        if(!visible_){
            hover_->activate(false);
            SendMessageW(tip_,TTM_TRACKACTIVATE,TRUE,reinterpret_cast<LPARAM>(&info));
            visible_=true;
        }
    }
    void hide() {
        if(!visible_)return;
        auto info=tool();
        SendMessageW(tip_,TTM_TRACKACTIVATE,FALSE,reinterpret_cast<LPARAM>(&info));
        hover_->activate(true);
        visible_=false;
    }
private:
    TOOLINFOW tool() {
        TOOLINFOW info{};
        info.cbSize=sizeof(info);
        info.uFlags=TTF_IDISHWND|TTF_TRACK|TTF_ABSOLUTE;
        info.hwnd=GetParent(bar_);
        info.uId=reinterpret_cast<UINT_PTR>(bar_);
        info.lpszText=value_.data();
        return info;
    }
    HWND bar_=nullptr,tip_=nullptr;
    bmd::win::HoverTips* hover_=nullptr;
    std::wstring value_;
    bool visible_=false;
};

// Native tab layout/input is retained. The selected header is drawn completely
// by the Windows theme (normally white); only the pane fill uses COLOR_BTNFACE.
// Sizing margins describe the theme image's border, unlike text/content margins.
class DialogTabs {
public:
    void attach(HWND h) {
        if(!SetWindowSubclass(h,proc,1,reinterpret_cast<DWORD_PTR>(this)))throw std::runtime_error("Cannot install tab appearance");
    }
private:
    static void themedFace(HTHEME theme,HDC dc,int part,int state,const RECT& rect) {
        FillRect(dc,&rect,GetSysColorBrush(COLOR_BTNFACE));
        int type=BT_IMAGEFILE;
        GetThemeEnumValue(theme,part,state,TMT_BGTYPE,&type);
        if(type==BT_BORDERFILL) {
            DTBGOPTS options{sizeof(options),DTBG_OMITCONTENT,{}};
            DrawThemeBackgroundEx(theme,dc,part,state,&rect,&options);
            return;
        }
        RECT inside=rect,bounds=rect;MARGINS margins{};
        if(SUCCEEDED(GetThemeMargins(theme,dc,part,state,TMT_SIZINGMARGINS,&bounds,&margins))&&
           (margins.cxLeftWidth||margins.cxRightWidth||margins.cyTopHeight||margins.cyBottomHeight)) {
            inside.left+=margins.cxLeftWidth;inside.right-=margins.cxRightWidth;
            inside.top+=margins.cyTopHeight;inside.bottom-=margins.cyBottomHeight;
        }else if(FAILED(GetThemeBackgroundContentRect(theme,dc,part,state,&rect,&inside))) {
            InflateRect(&inside,-1,-1);
        }
        const int saved=SaveDC(dc);
        ExcludeClipRect(dc,inside.left,inside.top,inside.right,inside.bottom);
        DrawThemeBackground(theme,dc,part,state,&rect,nullptr);
        RestoreDC(dc,saved);
    }
    void draw(HWND h,HDC dc,HTHEME theme) const {
        RECT client{};GetClientRect(h,&client);FillRect(dc,&client,GetSysColorBrush(COLOR_BTNFACE));
        const int count=TabCtrl_GetItemCount(h),selected=TabCtrl_GetCurSel(h);
        RECT first{};if(count)TabCtrl_GetItemRect(h,0,&first);
        RECT pane=client;pane.top=count?first.bottom-1:0;
        themedFace(theme,dc,TABP_PANE,0,pane);
        const int saved=SaveDC(dc);SetBkMode(dc,TRANSPARENT);
        SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0)));
        const int edge=bmd::win::system_metric(SM_CXEDGE,bmd::win::window_dpi(h));
        auto tab=[&](int index) {
            RECT rect{};TabCtrl_GetItemRect(h,index,&rect);RECT label=rect;
            const bool current=index==selected;
            int state=!IsWindowEnabled(h)?TIS_DISABLED:current?TIS_SELECTED:index==hot_?TIS_HOT:TIS_NORMAL;
            int part=index==0?TABP_TABITEMLEFTEDGE:TABP_TABITEM;
            if(current) {
                rect.left-=edge;rect.right+=edge;rect.top-=edge;rect.bottom+=1;
            }
            DrawThemeBackground(theme,dc,part,state,&rect,nullptr);
            wchar_t title[256]{};TCITEMW item{};item.mask=TCIF_TEXT;item.pszText=title;item.cchTextMax=256;
            TabCtrl_GetItem(h,index,&item);
            if(FAILED(DrawThemeText(theme,dc,part,state,title,-1,DT_CENTER|DT_VCENTER|DT_SINGLELINE,0,&label))) {
                SetTextColor(dc,GetSysColor(state==TIS_DISABLED?COLOR_GRAYTEXT:COLOR_BTNTEXT));
                DrawTextW(dc,title,-1,&label,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            }
            if(GetFocus()==h&&TabCtrl_GetCurFocus(h)==index&&!(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) {
                RECT focus=label;InflateRect(&focus,-edge,-edge);DrawFocusRect(dc,&focus);
            }
        };
        for(int i=0;i<count;++i)if(i!=selected)tab(i);
        if(selected>=0&&selected<count)tab(selected);
        RestoreDC(dc,saved);
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
        auto self=reinterpret_cast<DialogTabs*>(data);
        if(msg==WM_ERASEBKGND&&IsAppThemed())return 1;
        if(msg==WM_PAINT||msg==WM_PRINTCLIENT) {
            HTHEME theme=OpenThemeData(h,L"Tab");
            if(theme) {
                PAINTSTRUCT paint{};HDC target=wp?reinterpret_cast<HDC>(wp):BeginPaint(h,&paint);
                RECT client{};GetClientRect(h,&client);
                HDC buffer=CreateCompatibleDC(target);HBITMAP bitmap=CreateCompatibleBitmap(target,std::max(1L,client.right),std::max(1L,client.bottom));
                if(buffer&&bitmap) {
                    auto old=SelectObject(buffer,bitmap);self->draw(h,buffer,theme);
                    BitBlt(target,0,0,client.right,client.bottom,buffer,0,0,SRCCOPY);SelectObject(buffer,old);
                }else self->draw(h,target,theme);
                if(bitmap)DeleteObject(bitmap);
                if(buffer)DeleteDC(buffer);
                if(!wp)EndPaint(h,&paint);
                CloseThemeData(theme);return 0;
            }
        }
        if(msg==WM_MOUSEMOVE) {
            TCHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},0};
            const int hot=TabCtrl_HitTest(h,&hit);
            if(hot!=self->hot_){self->hot_=hot;InvalidateRect(h,nullptr,FALSE);}
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};TrackMouseEvent(&track);
        }else if(msg==WM_MOUSELEAVE){self->hot_=-1;InvalidateRect(h,nullptr,FALSE);}
        if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,proc,id);
        const LRESULT result=DefSubclassProc(h,msg,wp,lp);
        switch(msg) {
        case TCM_SETCURSEL:case TCM_SETCURFOCUS:case WM_SETFOCUS:case WM_KILLFOCUS:
        case WM_LBUTTONDOWN:case WM_KEYDOWN:case WM_ENABLE:case WM_UPDATEUISTATE:
        case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:case WM_SETFONT:
            InvalidateRect(h,nullptr,FALSE);break;
        }
        return result;
    }
    int hot_=-1;
};
