#pragma once

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <algorithm>
#include <stdexcept>
#include <utility>
#include "playlist_runtime.hpp"
#include "win_compat.hpp"

namespace bmd::win {
inline std::vector<int> selected_playlist_rows(HWND list){
    std::vector<int> rows;
    for(int row=ListView_GetNextItem(list,-1,LVNI_SELECTED);row>=0;row=ListView_GetNextItem(list,row,LVNI_SELECTED))
        rows.push_back(row);
    return rows;
}

class PlaylistDrag {
public:
    bool active() const { return list_!=nullptr; }
    int grabbed() const { return grabbed_; }
    const std::vector<int>& rows() const { return rows_; }

    void attach(HWND list){
        if(!SetWindowSubclass(list,subclass,1,reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Cannot install playlist drag handling");
    }

    void begin(HWND list,int grabbed){
        const int count=ListView_GetItemCount(list);
        if(grabbed<0||grabbed>=count||count<2)return;
        // Preserve an existing multi-selection when starting on one of its
        // rows, even if the native click changed selection before this notice.
        auto rows=pressed_row_==grabbed?std::move(pressed_rows_):selected_playlist_rows(list);
        pressed_row_=-1;
        pressed_rows_.clear();
        if(!std::binary_search(rows.begin(),rows.end(),grabbed))rows={grabbed};
        if(int(rows.size())==count)return;
        cancel();
        SetCapture(GetParent(list));
        if(GetCapture()!=GetParent(list))return;
        list_=list;
        grabbed_=grabbed;
        rows_=std::move(rows);
    }

    void cancel(){
        pressed_row_=-1;
        pressed_rows_.clear();
        if(!list_)return;
        HWND owner=GetParent(list_);
        set_marker({});
        list_=nullptr;
        grabbed_=-1;
        rows_.clear();
        if(GetCapture()==owner)ReleaseCapture();
    }

    // Point is in the coordinate space of the main dialog that has capture.
    int track(POINT point){
        MapWindowPoints(GetParent(list_),list_,&point,1);
        return track_in_list(point);
    }

    void update(){
        if(!list_)return;
        POINT point{};
        if(!GetCursorPos(&point)||!ScreenToClient(list_,&point))return;
        const RECT body=body_rect();
        const int top=ListView_GetTopIndex(list_);
        RECT first{};
        if(PtInRect(&body,point)&&ListView_GetItemRect(list_,top,&first,LVIR_BOUNDS)){
            const LONG height=first.bottom-first.top;
            const LONG edge=std::min(height,(body.bottom-body.top+1)/2);
            LONG delta=0;
            if(point.y<body.top+edge&&top>0)delta=-height;
            if(point.y>=body.bottom-edge){
                RECT last{};
                if(ListView_GetItemRect(list_,ListView_GetItemCount(list_)-1,&last,LVIR_BOUNDS)&&last.bottom>body.bottom)
                    delta=height;
            }
            if(delta){
                set_marker({});
                ListView_Scroll(list_,0,delta);
                InvalidateRect(list_,nullptr,FALSE);
            }
        }
        track_in_list(point);
    }

    void draw(HDC dc) const {
        if(!IsRectEmpty(&marker_))FillRect(dc,&marker_,GetSysColorBrush(COLOR_HOTLIGHT));
    }

private:
    static LRESULT CALLBACK subclass(HWND list,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
        auto& self=*reinterpret_cast<PlaylistDrag*>(data);
        if(message==WM_LBUTTONDOWN){
            self.pressed_row_=-1;
            self.pressed_rows_.clear();
            if(ListView_GetSelectedCount(list)>1){
                LVHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}};
                int row=ListView_SubItemHitTest(list,&hit);
                if(row>=0&&(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED)){
                    self.pressed_rows_=selected_playlist_rows(list);
                    self.pressed_row_=row;
                }
            }
        }
        if(message==WM_LBUTTONUP){self.pressed_row_=-1;self.pressed_rows_.clear();}
        if(message==WM_NCDESTROY){
            self.cancel();
            RemoveWindowSubclass(list,subclass,id);
        }
        return DefSubclassProc(list,message,wp,lp);
    }

    RECT body_rect() const {
        RECT body{},header{};
        GetClientRect(list_,&body);
        if(HWND window=ListView_GetHeader(list_);window&&IsWindowVisible(window)&&GetWindowRect(window,&header)){
            MapWindowPoints(nullptr,list_,reinterpret_cast<POINT*>(&header),2);
            body.top=std::clamp(header.bottom,body.top,body.bottom);
        }
        return body;
    }

    int track_in_list(POINT point){
        const RECT body=body_rect();
        const int count=ListView_GetItemCount(list_);
        const int top=ListView_GetTopIndex(list_);
        RECT first{};
        int drop=-1;
        RECT marker{};
        if(PtInRect(&body,point)&&ListView_GetItemRect(list_,top,&first,LVIR_BOUNDS)&&first.bottom>first.top){
            // Report view has fixed-height rows. Use their full width, and
            // map the empty area below the last row to the final boundary.
            const int height=first.bottom-first.top;
            const int boundary=std::clamp(top+(int(point.y-first.top)+height/2)/height,top,count);
            drop=boundary;
            RECT edge{};
            if(playlist_drop_changes(rows_,boundary,count)&&ListView_GetItemRect(list_,std::min(boundary,count-1),&edge,LVIR_BOUNDS)){
                const LONG thickness=std::min(body.bottom-body.top,std::max<LONG>(1,MulDiv(2,window_dpi(list_),96)));
                const LONG y=boundary==count?edge.bottom:edge.top;
                const LONG start=std::clamp(y-thickness/2,body.top,body.bottom-thickness);
                marker={body.left,start,body.right,start+thickness};
            }
        }
        set_marker(marker);
        return drop;
    }

    void set_marker(RECT next){
        if(EqualRect(&marker_,&next))return;
        if(!IsRectEmpty(&marker_))InvalidateRect(list_,&marker_,TRUE);
        marker_=next;
        if(!IsRectEmpty(&marker_))InvalidateRect(list_,&marker_,FALSE);
    }

    HWND list_=nullptr;
    int grabbed_=-1,pressed_row_=-1;
    std::vector<int> rows_,pressed_rows_;
    RECT marker_{};
};
}
