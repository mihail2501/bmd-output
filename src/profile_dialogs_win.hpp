#pragma once

#include "profiles_win.hpp"
#include "resource.h"
#include <commctrl.h>

namespace bmd::win {
struct CreatedProfile {
    Profile profile;
    bool switch_now;
};

struct NewProfileDialog {
    const Profiles& profiles;
    const Json& data;
    bool (*can_switch)();
    std::optional<CreatedProfile> result;
};

inline void profile_dialog_error(HWND dialog,const std::exception& e){
    const int length=MultiByteToWideChar(CP_UTF8,0,e.what(),-1,nullptr,0);
    std::wstring message(length,0);
    if(length)MultiByteToWideChar(CP_UTF8,0,e.what(),-1,message.data(),length);
    MessageBoxW(dialog,message.c_str(),L"BMD Output",MB_OK|MB_ICONERROR);
}

inline INT_PTR CALLBACK new_profile_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    auto* state=reinterpret_cast<NewProfileDialog*>(GetWindowLongPtrW(dialog,GWLP_USERDATA));
    if(message==WM_INITDIALOG){
        state=reinterpret_cast<NewProfileDialog*>(lp);
        SetWindowLongPtrW(dialog,GWLP_USERDATA,lp);
        const auto button=GetDlgItem(dialog,IDC_PROFILE_CREATE_SWITCH);
        if(state->can_switch){
            SetWindowTextW(dialog,L"Save as New Profile");
            EnableWindow(button,state->can_switch());
            SetTimer(dialog,1,250,nullptr);
        }else ShowWindow(button,SW_HIDE);
        SendDlgItemMessageW(dialog,IDC_PROFILE_NAME,EM_SETLIMITTEXT,246,0);
        return TRUE;
    }
    if(message==WM_TIMER&&wp==1&&state&&state->can_switch){
        EnableWindow(GetDlgItem(dialog,IDC_PROFILE_CREATE_SWITCH),state->can_switch());
        return TRUE;
    }
    if(message==WM_DESTROY)KillTimer(dialog,1);
    if(message==WM_CLOSE||(message==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(dialog,IDCANCEL);return TRUE;}
    const bool switch_now=message==WM_COMMAND&&LOWORD(wp)==IDC_PROFILE_CREATE_SWITCH;
    if(message==WM_COMMAND&&state&&(LOWORD(wp)==IDOK||switch_now)){
        if(switch_now&&(!state->can_switch||!state->can_switch()))return TRUE;
        try{
            wchar_t name[247]{};
            GetDlgItemTextW(dialog,IDC_PROFILE_NAME,name,247);
            state->result=CreatedProfile{state->profiles.create(name,state->data),switch_now};
            EndDialog(dialog,IDOK);
        }catch(const std::exception& e){
            profile_dialog_error(dialog,e);
            const auto edit=GetDlgItem(dialog,IDC_PROFILE_NAME);
            SetFocus(edit);
            SendMessageW(edit,EM_SETSEL,0,-1);
        }
        return TRUE;
    }
    return FALSE;
}

inline std::optional<CreatedProfile> new_profile(HWND owner,HINSTANCE instance,const Profiles& profiles,const Json& data,
                                                bool (*can_switch)()=nullptr){
    profiles.ensure_directory();
    NewProfileDialog state{profiles,data,can_switch,{}};
    if(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_PROFILE_NEW),owner,new_profile_proc,LPARAM(&state))==-1)
        throw std::runtime_error("Cannot open the New Profile dialog.");
    return std::move(state.result);
}

struct SelectProfileDialog {
    const Profiles& profiles;
    HINSTANCE instance;
    const Json& defaults;
    std::wstring_view current;
    std::vector<std::wstring> names;
    std::vector<std::wstring> labels;
    std::optional<Profile> result;
};

inline bool profile_can_open(const SelectProfileDialog& state,int index){
    if(index<0||index>=int(state.names.size()))return false;
    const auto& name=state.names[index];
    return !same_profile_name(name,state.current)&&!state.profiles.in_use(name);
}

inline bool profile_can_remove(const SelectProfileDialog& state,int index){
    return index>=0&&index<int(state.names.size())&&!same_profile_name(state.names[index],default_profile)&&
           profile_can_open(state,index);
}

inline void update_profile_buttons(HWND dialog,const SelectProfileDialog& state,int pick){
    const bool open=profile_can_open(state,pick);
    EnableWindow(GetDlgItem(dialog,IDOK),open);
    EnableWindow(GetDlgItem(dialog,IDC_PROFILE_REMOVE),open&&!same_profile_name(state.names[pick],default_profile));
}

inline void show_profile_choices(HWND dialog,SelectProfileDialog& state,bool reload=false){
    const auto list=GetDlgItem(dialog,IDC_PROFILE_LIST);
    int pick=int(SendMessageW(list,LB_GETCURSEL,0,0));
    bool names_changed=false;
    if(reload){
        auto names=state.profiles.names();
        names.insert(names.begin(),std::wstring(default_profile));
        names_changed=names!=state.names;
        if(names_changed&&pick>=0&&pick<int(state.names.size())){
            const auto& name=state.names[pick];
            const auto match=std::find_if(names.begin(),names.end(),[&](const auto& item){return same_profile_name(item,name);});
            pick=match==names.end()?std::min(pick,int(names.size())-1):int(match-names.begin());
        }
        state.names=std::move(names);
    }
    std::vector<std::wstring> labels;
    labels.reserve(state.names.size());
    for(const auto& name:state.names){
        auto label=name;
        if(same_profile_name(name,state.current))label+=L"  (Current)";
        else if(state.profiles.in_use(name))label+=L"  (In use)";
        labels.push_back(std::move(label));
    }
    if(!names_changed&&labels==state.labels){
        update_profile_buttons(dialog,state,pick);
        return;
    }
    state.labels=std::move(labels);
    const int top=int(SendMessageW(list,LB_GETTOPINDEX,0,0));
    SendMessageW(list,LB_RESETCONTENT,0,0);
    const auto font=reinterpret_cast<HFONT>(SendMessageW(list,WM_GETFONT,0,0));
    const auto dc=GetDC(list);
    const auto old=dc&&font?SelectObject(dc,font):nullptr;
    int extent=0;
    for(const auto& label:state.labels){
        SendMessageW(list,LB_ADDSTRING,0,LPARAM(label.c_str()));
        SIZE size{};
        if(dc&&GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&size))extent=std::max(extent,int(size.cx)+12);
    }
    if(old)SelectObject(dc,old);
    if(dc)ReleaseDC(list,dc);
    SendMessageW(list,LB_SETHORIZONTALEXTENT,extent,0);
    if(pick<0){
        for(int index=0;index<int(state.names.size());++index){
            if(profile_can_open(state,index)){pick=index;break;}
        }
    }
    if(pick<0&&!state.names.empty())pick=0;
    SendMessageW(list,LB_SETCURSEL,pick,0);
    if(top>0)SendMessageW(list,LB_SETTOPINDEX,top,0);
    update_profile_buttons(dialog,state,pick);
}

inline INT_PTR CALLBACK select_profile_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    auto* state=reinterpret_cast<SelectProfileDialog*>(GetWindowLongPtrW(dialog,GWLP_USERDATA));
    try{
        if(message==WM_INITDIALOG){
            state=reinterpret_cast<SelectProfileDialog*>(lp);
            SetWindowLongPtrW(dialog,GWLP_USERDATA,lp);
            show_profile_choices(dialog,*state);
            SetTimer(dialog,1,1000,nullptr);
            return TRUE;
        }
        if(message==WM_TIMER&&wp==1&&state){
            show_profile_choices(dialog,*state,true);
            return TRUE;
        }
        if(message==WM_DESTROY)KillTimer(dialog,1);
        if(message==WM_CLOSE||(message==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(dialog,IDCANCEL);return TRUE;}
        if(message==WM_COMMAND&&state){
            const int command=LOWORD(wp),notification=HIWORD(wp);
            const int pick=int(SendDlgItemMessageW(dialog,IDC_PROFILE_LIST,LB_GETCURSEL,0,0));
            if(command==IDC_PROFILE_CREATE){
                if(auto created=new_profile(dialog,state->instance,state->profiles,state->defaults)){
                    state->result=std::move(created->profile);
                    EndDialog(dialog,IDOK);
                }else show_profile_choices(dialog,*state,true);
                return TRUE;
            }
            if(command==IDC_PROFILE_REMOVE){
                if(!profile_can_remove(*state,pick)){show_profile_choices(dialog,*state,true);return TRUE;}
                // The parent dialog's timer can refresh names while the prompt is open.
                const auto name=state->names[pick];
                const auto prompt=L"Remove profile \""+name+L"\"?\n\nThis deletes its saved settings and playlist.";
                if(MessageBoxW(dialog,prompt.c_str(),L"Remove Profile",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES){
                    state->profiles.remove(name);
                    show_profile_choices(dialog,*state,true);
                }
                return TRUE;
            }
            if(command==IDC_PROFILE_LIST&&notification==LBN_SELCHANGE){
                update_profile_buttons(dialog,*state,pick);
                return TRUE;
            }
            if(command==IDOK||(command==IDC_PROFILE_LIST&&notification==LBN_DBLCLK)){
                if(pick<0||pick>=int(state->names.size())||same_profile_name(state->names[pick],state->current))return TRUE;
                auto candidate=state->profiles.try_lock(state->names[pick]);
                if(!candidate||(!same_profile_name(candidate->name,default_profile)&&
                                !std::filesystem::is_regular_file(candidate->settings))){
                    candidate.reset();
                    show_profile_choices(dialog,*state,true);
                    return TRUE;
                }
                state->result=std::move(candidate);
                EndDialog(dialog,IDOK);
                return TRUE;
            }
        }
    }catch(const std::exception& e){
        profile_dialog_error(dialog,e);
        if(message==WM_TIMER)KillTimer(dialog,1);
        if(message==WM_INITDIALOG)EndDialog(dialog,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

inline std::optional<Profile> select_profile(HWND owner,HINSTANCE instance,const Profiles& profiles,
                                            const Json& defaults,std::wstring_view current={}){
    auto names=profiles.names();
    if(names.empty()&&current.empty()){
        if(auto created=new_profile(owner,instance,profiles,defaults))return std::move(created->profile);
        return std::nullopt;
    }
    names.insert(names.begin(),std::wstring(default_profile));
    SelectProfileDialog state{profiles,instance,defaults,current,std::move(names),{},{}};
    if(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_PROFILE_SELECT),owner,select_profile_proc,LPARAM(&state))==-1)
        throw std::runtime_error("Cannot open the Select Profile dialog.");
    return std::move(state.result);
}
}
