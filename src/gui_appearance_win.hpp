#pragma once
#include <windows.h>
#include "win_compat.hpp"
#include <commctrl.h>
#include <set>
#include <string>
#include "resource.h"
#include "source_info.hpp"
#include "hover_tips_win.hpp"

class GuiAppearance {
public:
    ~GuiAppearance(){for(auto font:{icons_,large_,solid_stop_,marker_})if(font)DeleteObject(font);}
    void init(HWND main,HINSTANCE instance) {
        main_=main;instance_=instance;dpi_=bmd::win::window_dpi(main);
        auto make=[&](int tenths){return CreateFontW(-MulDiv(tenths,dpi_,720),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe MDL2 Assets");};
        icons_=make(120);large_=make(160);solid_stop_=make(105);
        HWND list=GetDlgItem(main,IDC_MAIN_PLAYLIST);HFONT base=reinterpret_cast<HFONT>(SendMessageW(list,WM_GETFONT,0,0));
        LOGFONTW font{};if(!GetObjectW(base,sizeof(font),&font))font.lfHeight=-MulDiv(8,dpi_,72);
        int height=std::max(1,int(std::abs(font.lfHeight))-MulDiv(2,dpi_,72));
        marker_=CreateFontW(-height,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe MDL2 Assets");
        for(int id:{IDC_MAIN_PREVIOUS,IDC_MAIN_NEXT,IDC_MAIN_REPEAT})SendDlgItemMessageW(main,id,WM_SETFONT,reinterpret_cast<WPARAM>(icons_),TRUE);
        SendDlgItemMessageW(main,IDC_MAIN_PLAY_PAUSE,WM_SETFONT,reinterpret_cast<WPARAM>(large_),TRUE);
        tips_.init(main,instance);
        tips_.add(bmd::win::tooltip_bindings::main);
        tips_.set(IDC_MAIN_STOP,IDS_TIP_STOP);
        tips_.set(IDC_MAIN_PREVIOUS,IDS_TIP_PREVIOUS);
        tips_.set(IDC_MAIN_NEXT,IDS_TIP_NEXT);
        auxiliary_windows(false,false);
        button_style(false);
    }
    void auxiliary_windows(bool log,bool preview) {
        tips_.set(IDC_MAIN_LOG,log?IDS_TIP_MAIN_LOG_HIDE:IDS_TIP_MAIN_LOG_SHOW);
        tips_.set(IDC_MAIN_PREVIEW,preview?IDS_TIP_MAIN_PREVIEW_HIDE:IDS_TIP_MAIN_PREVIEW_SHOW);
    }
    bmd::win::HoverTips& hover_tips() { return tips_; }
    void button_style(bool solid) {
        solid_=solid;if(!main_)return;
        SendDlgItemMessageW(main_,IDC_MAIN_STOP,WM_SETFONT,reinterpret_cast<WPARAM>(solid_?solid_stop_:icons_),TRUE);
        set_icon(IDC_MAIN_STOP,solid_?IDS_ICON_SOLID_STOP:IDS_ICON_STOP);
        set_icon(IDC_MAIN_PREVIOUS,solid_?IDS_ICON_SOLID_PREVIOUS:IDS_ICON_PREVIOUS);
        set_icon(IDC_MAIN_NEXT,solid_?IDS_ICON_SOLID_NEXT:IDS_ICON_NEXT);
        transport(playing_,repeat_);
    }
    void transport(bool playing,int repeat) {
        if(!main_)return;
        playing_=playing;repeat_=repeat;
        const bool active=playing&&!preparing_&&!seeking_;
        const int playGlyph=solid_?IDS_ICON_SOLID_PLAY:IDS_ICON_PLAY,pauseGlyph=solid_?IDS_ICON_SOLID_PAUSE:IDS_ICON_PAUSE;
        set_icon(IDC_MAIN_PLAY_PAUSE,active?pauseGlyph:(waiting_||preparing_||seeking_)?IDS_ICON_SUB_WAIT:playGlyph);
        set_icon(IDC_MAIN_REPEAT,repeat==0?IDS_ICON_REPEAT_OFF:repeat==1?IDS_ICON_REPEAT_PLAYLIST:IDS_ICON_REPEAT_CURRENT);
        tips_.set(IDC_MAIN_PLAY_PAUSE,seeking_?IDS_TIP_SEEKING:active?IDS_TIP_PAUSE:(waiting_||preparing_)?IDS_TIP_SUB_WAIT:IDS_TIP_PLAY);
        tips_.set(IDC_MAIN_REPEAT,repeat==0?IDS_TIP_REPEAT_OFF:repeat==1?IDS_TIP_REPEAT_PLAYLIST:IDS_TIP_REPEAT_CURRENT);
        InvalidateRect(GetDlgItem(main_,IDC_MAIN_PLAYLIST),nullptr,FALSE);
    }
    void preparing_play(bool waiting,bool preparing=false,bool seeking=false){
        if(waiting_==waiting&&preparing_==preparing&&seeking_==seeking)return;
        waiting_=waiting;preparing_=preparing;seeking_=seeking;
        transport(playing_,repeat_);
    }
    void preparing_rows(std::set<int> rows){if(rows_!=rows){rows_=std::move(rows);if(main_)InvalidateRect(GetDlgItem(main_,IDC_MAIN_PLAYLIST),nullptr,FALSE);}}
    void columns() {
        HWND list=GetDlgItem(main_,IDC_MAIN_PLAYLIST);RECT rect{};GetWindowRect(list,&rect);
        auto widths=bmd::playlist_widths(rect.right-rect.left,dpi_);
        for(int i=0;i<5;++i)ListView_SetColumnWidth(list,i,widths[i]);
    }
    LRESULT draw(NMLVCUSTOMDRAW* event,int active,bool playing) {
        switch(event->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_ITEMPREPAINT|CDDS_SUBITEM:break;
        default:return CDRF_DODEFAULT;
        }
        if(event->iSubItem!=0)return CDRF_DODEFAULT;
        HWND list=event->nmcd.hdr.hwndFrom;const int row=static_cast<int>(event->nmcd.dwItemSpec);
        RECT rect{};if(!ListView_GetSubItemRect(list,row,0,LVIR_BOUNDS,&rect))return CDRF_DODEFAULT;
        rect.right=rect.left+ListView_GetColumnWidth(list,0);
        HDC dc=event->nmcd.hdc;int saved=SaveDC(dc);IntersectClipRect(dc,rect.left,rect.top,rect.right,rect.bottom);
        bool selected=(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED)!=0,focused=GetFocus()==list;
        COLORREF bg=GetSysColor(selected?(focused?COLOR_HIGHLIGHT:COLOR_BTNFACE):COLOR_WINDOW);
        COLORREF fg=GetSysColor(selected&&focused?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);
        RECT inside=rect;HBRUSH brush=CreateSolidBrush(bg);FillRect(dc,&inside,brush);DeleteObject(brush);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,fg);
        HFONT base=reinterpret_cast<HFONT>(SendMessageW(list,WM_GETFONT,0,0));SelectObject(dc,base);
        std::wstring number=std::to_wstring(row+1);SIZE extent{};GetTextExtentPoint32W(dc,number.c_str(),int(number.size()),&extent);
        RECT digits=rect;digits.right-=MulDiv(3,dpi_,96);DrawTextW(dc,number.c_str(),int(number.size()),&digits,DT_RIGHT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        if(((playing&&row==active)||rows_.count(row))&&marker_) {
            SelectObject(dc,marker_);const wchar_t play=playing&&row==active?L'\xF5B0':L'\xE823';SIZE size{};GetTextExtentPoint32W(dc,&play,1,&size);
            RECT mark=rect;mark.right=digits.right-extent.cx-MulDiv(2,dpi_,96);mark.left=std::max(rect.left+1,mark.right-size.cx);
            if(mark.right>mark.left)DrawTextW(dc,&play,1,&mark,DT_RIGHT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        }
        RestoreDC(dc,saved);return CDRF_SKIPDEFAULT;
    }
private:
    std::wstring string(int id)const {wchar_t value[256]{};LoadStringW(instance_,id,value,256);return value;}
    void set_icon(int id,int resource){auto value=string(resource);SetDlgItemTextW(main_,id,value.c_str());}
    HWND main_=nullptr;HINSTANCE instance_=nullptr;int dpi_=96;
    HFONT icons_=nullptr,large_=nullptr,solid_stop_=nullptr,marker_=nullptr;
    bmd::win::HoverTips tips_;
    bool playing_=false,waiting_=false,preparing_=false,seeking_=false,solid_=false;int repeat_=0;std::set<int> rows_;
};
