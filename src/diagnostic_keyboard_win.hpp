#pragma once
#include "dialog_keyboard_win.hpp"
#include "diagnostic_view.hpp"
#include <commctrl.h>
inline int diagnostic_arrow_command(WPARAM key){switch(bmd::diagnostic_key_step(unsigned(key))){case -1:return IDC_DIAG_PREV;case 1:return IDC_DIAG_NEXT;case -10:return IDC_DIAG_PREV10;case 10:return IDC_DIAG_NEXT10;default:return 0;}}
inline bool diagnostic_arrow_message(HWND dialog,const MSG& msg){
 if(msg.message!=WM_KEYDOWN&&msg.message!=WM_KEYUP)return false;
 const int command=diagnostic_arrow_command(msg.wParam);if(!command)return false;
 if((GetKeyState(VK_CONTROL)|GetKeyState(VK_SHIFT)|GetKeyState(VK_MENU))&0x8000)return false;
 if(SendDlgItemMessageW(dialog,IDC_DIAG_ZOOM,CB_GETDROPPEDSTATE,0,0))return false;
 if(msg.message==WM_KEYDOWN)SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(command,BN_CLICKED),reinterpret_cast<LPARAM>(GetDlgItem(dialog,command)));
 return true;
}
inline bool diagnostic_dialog_keyboard(bmd::DialogKeyboardRouter& router,HWND dialog,int code,LPARAM raw){
 if(code!=MSGF_DIALOGBOX||!dialog||!raw)return false;auto* msg=reinterpret_cast<MSG*>(raw);
 return router.process(code,msg->message,msg->hwnd==dialog||IsChild(dialog,msg->hwnd),[&]{return diagnostic_arrow_message(dialog,*msg)||IsDialogMessageW(dialog,msg)!=FALSE;});
}
