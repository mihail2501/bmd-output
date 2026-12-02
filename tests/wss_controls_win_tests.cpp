#include "wss_controls_win.hpp"
#include <iostream>
static INT_PTR CALLBACK proc(HWND,UINT,WPARAM,LPARAM){return FALSE;}
int main(){INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_TAB_CLASSES};InitCommonControlsEx(&cc);auto app=GetModuleHandleW(nullptr);HWND host=CreateDialogParamW(app,MAKEINTRESOURCEW(IDD_PLAYLIST_ITEM),nullptr,proc,0);if(!host)return 1;
    HWND video=CreateDialogParamW(app,MAKEINTRESOURCEW(IDD_VIDEO_ITEM),host,proc,0),audio=CreateDialogParamW(app,MAKEINTRESOURCEW(IDD_AUDIO_SUB_ITEM),host,proc,0),page=CreateDialogParamW(app,MAKEINTRESOURCEW(IDD_WSS_ITEM),host,proc,0),tab=GetDlgItem(host,IDC_ITEM_TABS);bool ok=video&&audio&&page;
    for(auto label:{L"Video",L"Audio / Subtitles"}){TCITEMW t{};t.mask=TCIF_TEXT;t.pszText=const_cast<wchar_t*>(label);TabCtrl_InsertItem(tab,TabCtrl_GetItemCount(tab),&t);}TabCtrl_SetCurSel(tab,0);
    for(auto label:bmd::wss_aspects){std::wstring w;for(const char* p=label;*p;++p)w+=wchar_t(*p);SendDlgItemMessageW(page,IDC_ITEM_WSS_ASPECT,CB_ADDSTRING,0,LPARAM(w.c_str()));}SendDlgItemMessageW(page,IDC_ITEM_WSS_ASPECT,CB_SETCURSEL,0,0);
    int groups=0,checks=0,combos=0,radios=0;RECT bounds{};GetClientRect(page,&bounds);
    for(HWND child=GetWindow(page,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){wchar_t name[40]{};GetClassNameW(child,name,40);auto style=GetWindowLongPtrW(child,GWL_STYLE);if(std::wstring(name)==L"Button"){groups+=(style&BS_TYPEMASK)==BS_GROUPBOX;checks+=(style&BS_TYPEMASK)==BS_AUTOCHECKBOX;radios+=(style&BS_TYPEMASK)==BS_AUTORADIOBUTTON;}combos+=std::wstring(name)==L"ComboBox";RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,page,reinterpret_cast<POINT*>(&r),2);ok&=r.left>=0&&r.top>=-4&&r.right<=bounds.right;}
    ok&=groups==5&&checks==7&&combos==2&&radios==2;
    wss_tab(tab,video,audio,page,false);ok&=TabCtrl_GetItemCount(tab)==2&&!IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_ASPECT));
    CheckDlgButton(page,IDC_ITEM_WSS_ENABLE,BST_CHECKED);wss_tab(tab,video,audio,page,true);ok&=TabCtrl_GetItemCount(tab)==3&&IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_ASPECT))&&!IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_HELPER));
    TabCtrl_SetCurSel(tab,2);show_item_page(tab,video,audio,page);ok&=(GetWindowLongPtrW(page,GWL_STYLE)&WS_VISIBLE)!=0;
    SendDlgItemMessageW(page,IDC_ITEM_WSS_ASPECT,CB_SETCURSEL,3,0);wss_controls(page);ok&=IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_HELPER));CheckDlgButton(page,IDC_ITEM_WSS_HELPER,BST_CHECKED);
    wss_tab(tab,video,audio,page,false);ok&=TabCtrl_GetItemCount(tab)==2&&TabCtrl_GetCurSel(tab)==0&&IsDlgButtonChecked(page,IDC_ITEM_WSS_HELPER)==BST_CHECKED;
    wss_tab(tab,video,audio,page,true);ok&=IsDlgButtonChecked(page,IDC_ITEM_WSS_ENABLE)==BST_CHECKED&&IsDlgButtonChecked(page,IDC_ITEM_WSS_HELPER)==BST_CHECKED;
    SendDlgItemMessageW(page,IDC_ITEM_WSS_ASPECT,CB_SETCURSEL,7,0);wss_controls(page);ok&=!IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_HELPER))&&IsDlgButtonChecked(page,IDC_ITEM_WSS_HELPER)==BST_UNCHECKED;
    CheckDlgButton(page,IDC_ITEM_WSS_FILM,BST_CHECKED);wss_controls(page);
    ok&=IsDlgButtonChecked(page,IDC_ITEM_WSS_CAMERA)==BST_UNCHECKED;
    CheckRadioButton(page,IDC_ITEM_WSS_FILM,IDC_ITEM_WSS_CAMERA,IDC_ITEM_WSS_CAMERA);wss_controls(page);
    ok&=IsDlgButtonChecked(page,IDC_ITEM_WSS_FILM)==BST_UNCHECKED&&IsDlgButtonChecked(page,IDC_ITEM_WSS_CAMERA)==BST_CHECKED;
    ok&=IsWindowEnabled(GetDlgItem(page,IDC_ITEM_WSS_COLOUR_PLUS));
    ok&=(GetWindowLongPtrW(GetDlgItem(page,IDC_ITEM_WSS_HELPER_GROUP),GWL_STYLE)&WS_GROUP)!=0;
    DestroyWindow(host);std::cout<<(ok?"PASS":"FAIL")<<": WSS resource layout / controls / conditional tab / settings retention / helper constraints\n";return ok?0:2;
}
