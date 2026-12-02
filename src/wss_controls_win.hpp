#pragma once
#include <windows.h>
#include <commctrl.h>
#include "resource.h"
#include "wss.hpp"

inline void wss_controls(HWND page){
    CheckDlgButton(page,IDC_ITEM_WSS_CAMERA,IsDlgButtonChecked(page,IDC_ITEM_WSS_FILM)==BST_CHECKED?BST_UNCHECKED:BST_CHECKED);
    const bool enabled=IsDlgButtonChecked(page,IDC_ITEM_WSS_ENABLE)==BST_CHECKED;
    for(HWND h=GetWindow(page,GW_CHILD);h;h=GetWindow(h,GW_HWNDNEXT))
        if(GetDlgCtrlID(h)!=IDC_ITEM_WSS_ENABLE)EnableWindow(h,enabled);
    const bool helper=bmd::wss_helper_allowed(int(SendDlgItemMessageW(page,IDC_ITEM_WSS_ASPECT,CB_GETCURSEL,0,0)));
    if(!helper)CheckDlgButton(page,IDC_ITEM_WSS_HELPER,BST_UNCHECKED);
    EnableWindow(GetDlgItem(page,IDC_ITEM_WSS_HELPER),enabled&&helper);
}
inline void show_item_page(HWND tab,HWND video,HWND audio,HWND wss){
    const int selected=TabCtrl_GetCurSel(tab);
    ShowWindow(video,selected==0?SW_SHOW:SW_HIDE);
    ShowWindow(audio,selected==1?SW_SHOW:SW_HIDE);
    ShowWindow(wss,selected==2?SW_SHOW:SW_HIDE);
}
inline void wss_tab(HWND tab,HWND video,HWND audio,HWND wss,bool available){
    const int count=TabCtrl_GetItemCount(tab);
    if(available&&count==2){TCITEMW item{};item.mask=TCIF_TEXT;item.pszText=const_cast<wchar_t*>(L"WSS");TabCtrl_InsertItem(tab,2,&item);}
    else if(!available&&count==3){
        if(TabCtrl_GetCurSel(tab)==2){TabCtrl_SetCurSel(tab,0);if(IsChild(wss,GetFocus()))SetFocus(GetDlgItem(video,IDC_ITEM_OUTPUT_RATE));}
        TabCtrl_DeleteItem(tab,2);
    }
    show_item_page(tab,video,audio,wss);
    wss_controls(wss);
}
