#pragma once
#include <windows.h>
#include "dialog_keyboard.hpp"
static_assert(MSGF_DIALOGBOX==bmd::DialogKeyboardRouter::dialog_code);
static_assert(WM_KEYFIRST==bmd::DialogKeyboardRouter::key_first);
static_assert(WM_KEYLAST==bmd::DialogKeyboardRouter::key_last);
inline bool modeless_dialog_keyboard(bmd::DialogKeyboardRouter& router,HWND dialog,int code,LPARAM raw) {
    if(code!=MSGF_DIALOGBOX||!dialog||!raw)return false;
    auto* msg=reinterpret_cast<MSG*>(raw);
    if(msg->message<WM_KEYFIRST||msg->message>WM_KEYLAST)return false;
    return router.process(code,msg->message,msg->hwnd==dialog||IsChild(dialog,msg->hwnd),
        [&]{return IsDialogMessageW(dialog,msg)!=FALSE;});
}
