#pragma once

#include "profile_settings.hpp"
#include <optional>
#include <utility>
#include <windows.h>

namespace bmd::win {
inline bool same_profile_name(std::wstring_view a,std::wstring_view b){
    if(a.empty()||b.empty())return a.empty()&&b.empty();
    return CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}

inline std::runtime_error profile_io_error(const char* action,const std::filesystem::path& path,DWORD code){
    std::wstring message;
    wchar_t* buffer=nullptr;
    const DWORD size=FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,code,0,reinterpret_cast<wchar_t*>(&buffer),0,nullptr);
    if(size){
        message.assign(buffer,size);LocalFree(buffer);
        while(!message.empty()&&(message.back()==L'\r'||message.back()==L'\n'))message.pop_back();
    }
    const int length=WideCharToMultiByte(CP_UTF8,0,message.data(),int(message.size()),nullptr,0,nullptr,nullptr);
    std::string utf8(length,0);
    if(length)WideCharToMultiByte(CP_UTF8,0,message.data(),int(message.size()),utf8.data(),length,nullptr,nullptr);
    return std::runtime_error(std::string(action)+"\n"+path.u8string()+"\n"+
                              (utf8.empty()?"Windows error "+std::to_string(code):utf8));
}

class ProfileHandle {
public:
    explicit ProfileHandle(HANDLE handle=INVALID_HANDLE_VALUE):handle_(handle){}
    ~ProfileHandle(){if(*this)CloseHandle(handle_);}
    ProfileHandle(const ProfileHandle&)=delete;
    ProfileHandle& operator=(const ProfileHandle&)=delete;
    ProfileHandle(ProfileHandle&& other) noexcept:handle_(std::exchange(other.handle_,INVALID_HANDLE_VALUE)){}
    ProfileHandle& operator=(ProfileHandle&& other) noexcept {
        if(this!=&other){ProfileHandle previous(std::move(*this));handle_=std::exchange(other.handle_,INVALID_HANDLE_VALUE);}
        return *this;
    }
    explicit operator bool() const {return handle_!=INVALID_HANDLE_VALUE;}
    HANDLE get() const {return handle_;}
private:
    HANDLE handle_;
};

struct Profile {
    std::wstring name;
    std::filesystem::path settings;
    ProfileHandle lock;
};

// Read a complete snapshot without holding up another process's atomic rename.
inline Json read_profile_settings(const std::filesystem::path& path,bool allow_missing=false){
    const ProfileHandle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file){
        const DWORD code=GetLastError();
        if(allow_missing&&code==ERROR_FILE_NOT_FOUND)return Json::object();
        throw profile_io_error("Cannot read profile settings.",path,code);
    }
    std::string contents;
    char buffer[8192];
    for(;;){
        DWORD read=0;
        if(!ReadFile(file.get(),buffer,sizeof(buffer),&read,nullptr))
            throw profile_io_error("Cannot read profile settings.",path,GetLastError());
        if(!read)break;
        contents.append(buffer,read);
    }
    try{
        auto result=Json::parse(contents);
        if(allow_missing&&result.is_object()&&result.empty())return result;
        validate_profile_settings(result);
        return result;
    }catch(const std::exception& e){
        throw std::runtime_error("Cannot load profile settings.\n"+path.u8string()+"\n"+e.what());
    }
}

class Profiles {
public:
    explicit Profiles(const std::filesystem::path& root):root_(root){}

    std::filesystem::path directory() const {return root_/L"profiles";}
    std::filesystem::path settings(std::wstring_view name) const {
        if(same_profile_name(name,default_profile))return root_/L"settings.json";
        return directory()/(std::wstring(name)+L".json");
    }

    bool is_storage_file(const std::filesystem::path& path) const {
        const auto folder=std::filesystem::weakly_canonical(path.parent_path().empty()?
                          std::filesystem::current_path():path.parent_path());
        auto base=path.filename().native();
        while(!base.empty()&&(base.back()==L' '||base.back()==L'.'))base.pop_back();
        if(same_profile_name(folder.native(),std::filesystem::weakly_canonical(root_).native()))
            return same_profile_name(base,L"settings.json")||same_profile_name(base,L"settings.json.tmp")||
                   same_profile_name(base,L"settings.lock");
        if(!same_profile_name(folder.native(),std::filesystem::weakly_canonical(directory()).native()))return false;
        const std::filesystem::path normalized(base);
        const auto suffix=normalized.extension().native();
        return same_profile_name(suffix,L".json")||same_profile_name(suffix,L".lock")||
            (same_profile_name(suffix,L".tmp")&&same_profile_name(normalized.stem().extension().native(),L".json"));
    }

    void ensure_directory() const {
        const auto path=directory();
        if(CreateDirectoryW(path.c_str(),nullptr))return;
        const DWORD code=GetLastError();
        const DWORD attributes=GetFileAttributesW(path.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))return;
        throw profile_io_error("Cannot create the profiles folder.",path,code);
    }

    std::vector<std::wstring> names() const {
        ensure_directory();
        std::vector<std::wstring> result;
        try{
            for(const auto& entry:std::filesystem::directory_iterator(directory())){
                const auto& path=entry.path();
                if(!same_profile_name(path.extension().native(),L".json")||!entry.is_regular_file())continue;
                auto name=path.stem().native();
                if(valid_profile_filename(name)&&!same_profile_name(name,default_profile))result.push_back(std::move(name));
            }
        }catch(const std::filesystem::filesystem_error& e){
            throw std::runtime_error("Cannot list profiles.\n"+directory().u8string()+"\n"+e.what());
        }
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){
            const int order=CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE);
            return order==CSTR_LESS_THAN||(order==CSTR_EQUAL&&a<b);
        });
        return result;
    }

    // Only share-violation means an active owner. Other I/O failures are errors.
    std::optional<Profile> try_lock(std::wstring_view name) const {
        auto path=settings(name);
        const auto lock_path=lock_file(name);
        ProfileHandle handle(CreateFileW(lock_path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
                                         FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!handle){
            const DWORD code=GetLastError();
            if(code==ERROR_SHARING_VIOLATION)return std::nullopt;
            throw profile_io_error("Cannot lock profile.",lock_path,code);
        }
        return Profile{std::wstring(name),std::move(path),std::move(handle)};
    }

    bool in_use(std::wstring_view name) const {
        const auto path=lock_file(name);
        const ProfileHandle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                             nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(file)return false;
        const DWORD code=GetLastError();
        if(code==ERROR_FILE_NOT_FOUND)return false;
        if(code==ERROR_SHARING_VIOLATION)return true;
        throw profile_io_error("Cannot check profile availability.",path,code);
    }

    std::wstring resolve(std::wstring_view name) const {
        if(same_profile_name(name,default_profile))return std::wstring(default_profile);
        validate_name(name);
        for(const auto& existing:names())if(same_profile_name(existing,name))return existing;
        throw std::runtime_error("Profile not found.\n"+settings(name).u8string());
    }

    Profile create(std::wstring_view name,const Json& data) const {
        validate_name(name);
        ensure_directory();
        auto lease=try_lock(name);
        const auto path=settings(name);
        if(!lease)throw std::runtime_error("That profile name is in use.\n"+path.u8string());
        const auto existing=names();
        if(std::any_of(existing.begin(),existing.end(),[&](const auto& value){return same_profile_name(name,value);})||
           std::filesystem::exists(path))
            throw std::runtime_error("A profile with that name already exists.\n"+path.u8string());
        write_json(path,data);
        return std::move(*lease);
    }

    void remove(std::wstring_view name) const {
        validate_name(name);
        const auto existing=resolve(name);
        auto lease=try_lock(existing);
        if(!lease)throw std::runtime_error("That profile is in use.\n"+settings(existing).u8string());
        if(!DeleteFileW(lease->settings.c_str()))
            throw profile_io_error("Cannot remove profile.",lease->settings,GetLastError());
        // Leave the lock file in place so another process can use the same
        // lock if the profile is created again.
    }

private:
    std::filesystem::path lock_file(std::wstring_view name) const {
        if(same_profile_name(name,default_profile))return root_/L"settings.lock";
        return directory()/(std::wstring(name)+L".lock");
    }

    static void validate_name(std::wstring_view name){
        if(same_profile_name(name,default_profile))throw std::runtime_error("Default is a reserved profile name.");
        if(!valid_profile_filename(name))throw std::runtime_error("Enter a valid Windows file name for the profile.");
    }
    std::filesystem::path root_;
};
}
