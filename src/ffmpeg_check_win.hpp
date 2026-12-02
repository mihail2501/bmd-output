#pragma once

#include <windows.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace bmd::win {

inline constexpr wchar_t ffmpeg_check_option[]=L"--internal-check-ffmpeg";

// Only the mapping handle is passed to the child. It loads its own engine
// with the requested folder, independently of the running application.
struct FfmpegCheckData {
    wchar_t folder[32768];
    char result[4096];
};

struct FfmpegCheckUnmap {
    void operator()(FfmpegCheckData* data) const { UnmapViewOfFile(data); }
};
using FfmpegCheckView=std::unique_ptr<FfmpegCheckData,FfmpegCheckUnmap>;

template<class Check>
int run_ffmpeg_check(const wchar_t* argument,Check check) {
    wchar_t* end=nullptr;
    errno=0;
    const auto number=std::wcstoull(argument,&end,10);
    if(errno||end==argument||*end||!number||number>UINTPTR_MAX)return 1;
    const auto mapping=reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(number));
    FfmpegCheckView data(static_cast<FfmpegCheckData*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(FfmpegCheckData))));
    CloseHandle(mapping);
    if(!data||!std::wmemchr(data->folder,L'\0',std::size(data->folder)))return 1;
    try {
        const auto result=check(std::filesystem::path(data->folder));
        if(result.size()>=std::size(data->result))return 1;
        std::copy(result.cbegin(),result.cend(),data->result);
        data->result[result.size()]='\0';
        return 0;
    } catch(...) { return 1; }
}

class FfmpegCheck {
public:
    FfmpegCheck()=default;
    FfmpegCheck(const FfmpegCheck&)=delete;
    FfmpegCheck& operator=(const FfmpegCheck&)=delete;
    ~FfmpegCheck(){cancel();}

    void start(const std::filesystem::path& executable,const std::filesystem::path& folder) {
        cancel();
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
        const auto mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,&security,PAGE_READWRITE,0,sizeof(FfmpegCheckData),nullptr);
        if(!mapping)throw windows_error("Cannot allocate FFmpeg check");
        struct CloseMapping {HANDLE handle;~CloseMapping(){CloseHandle(handle);}} close{mapping};
        FfmpegCheckView data(static_cast<FfmpegCheckData*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(FfmpegCheckData))));
        if(!data)throw windows_error("Cannot open FFmpeg check data");
        if(folder.native().size()>=std::size(data->folder))throw std::runtime_error("FFmpeg folder path is too long.");
        std::copy(folder.native().cbegin(),folder.native().cend(),data->folder);
        data->folder[folder.native().size()]=L'\0';
        data->result[0]='\0';

        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        if(!size)throw windows_error("Cannot allocate FFmpeg check process attributes");
        std::vector<unsigned char> storage(size);
        const auto attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(attributes,1,0,&size))throw windows_error("Cannot prepare FFmpeg check process");
        struct DeleteAttributes {
            LPPROC_THREAD_ATTRIBUTE_LIST list;
            ~DeleteAttributes(){DeleteProcThreadAttributeList(list);}
        } release{attributes};
        HANDLE inherited=mapping;
        if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&inherited,sizeof(inherited),nullptr,nullptr))
            throw windows_error("Cannot pass data to FFmpeg check process");

        auto command=L"\""+executable.native()+L"\" "+ffmpeg_check_option+L" "+std::to_wstring(reinterpret_cast<UINT_PTR>(mapping));
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb=sizeof(startup);
        startup.lpAttributeList=attributes;
        PROCESS_INFORMATION child{};
        if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,
                           EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,nullptr,&startup.StartupInfo,&child))
            throw windows_error("Cannot start FFmpeg check");
        CloseHandle(child.hThread);
        process_=child.hProcess;
        data_=std::move(data);
        started_=GetTickCount64();
    }

    std::optional<std::string> poll() {
        if(!process_)return {};
        switch(WaitForSingleObject(process_,0)) {
        case WAIT_TIMEOUT:
            if(GetTickCount64()-started_<15000)return {};
            cancel();
            throw std::runtime_error("FFmpeg check timed out.");
        case WAIT_OBJECT_0: {
            DWORD code=0;
            if(!GetExitCodeProcess(process_,&code))throw windows_error("Cannot read FFmpeg check exit status");
            const auto end=std::end(data_->result);
            if(code||!data_->result[0]||std::find(std::begin(data_->result),end,'\0')==end)
                throw std::runtime_error("FFmpeg check exited without a result (code "+std::to_string(code)+").");
            std::string result(data_->result);
            cancel();
            return result;
        }
        default: throw windows_error("Cannot read FFmpeg check result");
        }
    }

    void cancel() {
        if(process_){
            if(WaitForSingleObject(process_,0)==WAIT_TIMEOUT)TerminateProcess(process_,1);
            CloseHandle(process_);
            process_=nullptr;
        }
        data_.reset();
    }

private:
    static std::runtime_error windows_error(const char* message) {
        const auto code=GetLastError();
        return std::runtime_error(std::string(message)+" (Windows error "+std::to_string(code)+").");
    }
    HANDLE process_=nullptr;
    FfmpegCheckView data_;
    ULONGLONG started_=0;
};

} // namespace bmd::win
