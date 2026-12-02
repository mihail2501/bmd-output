#include "subtitle_fonts_win.hpp"
#include "resource.h"
#include <commctrl.h>
#include <iostream>
static INT_PTR CALLBACK proc(HWND,UINT,WPARAM,LPARAM){return FALSE;}
static SIZE dimensions(HWND h,int id){RECT r{};GetWindowRect(GetDlgItem(h,id),&r);return {r.right-r.left,r.bottom-r.top};}
int main(){INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_UPDOWN_CLASS|ICC_TAB_CLASSES};InitCommonControlsEx(&ic);auto parent=CreateWindowExW(0,L"STATIC",L"Subtitle control test",WS_OVERLAPPEDWINDOW,0,0,900,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);auto h=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_AUDIO_SUB_ITEM),parent,proc,0);if(!h)return 1;bool pass=true;
 for(auto ids:{std::vector<int>{IDC_ITEM_SUB1_FONT,IDC_ITEM_SUB1_FILE,IDC_ITEM_SUB1_BOLD,IDC_ITEM_SUB1_BROWSE},std::vector<int>{IDC_ITEM_SUB2_FONT,IDC_ITEM_SUB2_FILE,IDC_ITEM_SUB2_BOLD,IDC_ITEM_SUB2_BROWSE}}){
  pass&=dimensions(h,ids[0]).cx==dimensions(h,ids[1]).cx;auto b=dimensions(h,ids[2]),browse=dimensions(h,ids[3]);pass&=b.cx==browse.cx&&b.cy==browse.cy;
  auto button=GetDlgItem(h,ids[2]);pass&=(GetWindowLongPtrW(button,GWL_STYLE)&BS_PUSHLIKE)!=0;EnableWindow(button,TRUE);SendMessageW(button,BM_CLICK,0,0);pass&=SendMessageW(button,BM_GETCHECK,0,0)==BST_CHECKED;SendMessageW(button,BM_CLICK,0,0);pass&=SendMessageW(button,BM_GETCHECK,0,0)==BST_UNCHECKED;
 }
 pass&=!subtitle_real_bold(L"BMD Definitely Missing Font 7AC91");auto fonts=subtitle_fonts();pass&=!fonts.empty();int real=0;for(auto& f:fonts)if(f.bold){++real;pass&=subtitle_real_bold(f.family);if(real==3)break;}
 pass&=real>0;DestroyWindow(h);DestroyWindow(parent);std::cout<<(pass?"PASS":"FAIL")<<": font/path widths, Bold/Browse dimensions, toggle behavior, real Bold face enumeration\n";return pass?0:2;}
