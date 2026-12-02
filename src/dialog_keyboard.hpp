#pragma once
namespace bmd {
// IsDialogMessage invokes MSGF_DIALOGBOX filters itself. Keep this guard alive
// across that call so the same hook cannot route the message recursively.
class DialogKeyboardRouter {
    bool processing_=false;
public:
    static constexpr int dialog_code=0;
    static constexpr unsigned key_first=0x0100,key_last=0x0109;
    template<class Handler>
    bool process(int code,unsigned message,bool belongs,Handler&& handler) {
        if(code!=dialog_code||message<key_first||message>key_last||!belongs||processing_)return false;
        processing_=true;
        struct Reset {bool& value;~Reset(){value=false;}}reset{processing_};
        return handler();
    }
};
}
