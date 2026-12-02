#include <windows.h>
#include "portable.hpp"
#include "win_compat.hpp"
#include <cstdio>
#include <cstring>
#include <string>

// FFmpeg imports belong to the engine DLL. This executable must load without
// them so it can configure the DLL search directory before loading the engine.
int wmain(int argc,wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    wchar_t filename[32768]={};
    const DWORD size=GetModuleFileNameW(nullptr,filename,32768);
    if(!size || size>=32768) {
        std::fwprintf(stderr,L"ERROR: Cannot determine application directory (Windows error %lu).\n",GetLastError());
        return 5;
    }
    const std::wstring full(filename,size);
    const auto separator=full.find_last_of(L"\\/");
    if(separator==std::wstring::npos)return 5;
    const std::wstring root=full.substr(0,separator);
    std::wstring ffmpeg;
    try {auto cfg=bmd::read_json(std::filesystem::path(root)/L"settings.json");auto path=std::filesystem::u8path(cfg.value("ffmpeg_folder","ffmpeg"));if(path.is_relative())path=std::filesystem::path(root)/path;ffmpeg=path.lexically_normal().native();}
    catch(const std::exception& e){std::fprintf(stderr,"Settings error: %s\n",e.what());return 5;}
    const std::wstring engine=root+L"\\app\\bmd-output-engine.dll";
    const DWORD attributes=GetFileAttributesW(ffmpeg.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
        std::fwprintf(stderr,L"ERROR: Missing ffmpeg directory beside bmd-output.exe.\nPlace your FFmpeg 6.1.1 shared x64 DLLs there.\n");
        return 5;
    }
    if(GetFileAttributesW(engine.c_str())==INVALID_FILE_ATTRIBUTES) {
        std::fwprintf(stderr,L"ERROR: Missing app\\bmd-output-engine.dll. Extract the complete application archive.\n");
        return 5;
    }
    const auto& search=bmd::win::dll_search();
    if(!search) {
        std::fprintf(stderr,"ERROR: %s\n",bmd::win::dll_search_error);
        return 5;
    }
    if(!search.set_default(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
        std::fwprintf(stderr,L"ERROR: Cannot configure DLL search (Windows error %lu).\n",GetLastError());
        return 5;
    }
    const auto cookie=search.add_directory(ffmpeg.c_str());
    if(!cookie) {
        std::fwprintf(stderr,L"ERROR: Cannot add ffmpeg directory (Windows error %lu).\n",GetLastError());
        return 5;
    }
    const HMODULE module=LoadLibraryExW(engine.c_str(),nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module) {
        const DWORD error=GetLastError();
        std::fwprintf(stderr,L"ERROR: Cannot load application engine or its dependencies (Windows error %lu).\n"
            L"Check ffmpeg\\ for a complete FFmpeg 6.1.1 shared x64 set:\n"
            L"avcodec-60.dll, avfilter-9.dll, avformat-60.dll, avutil-58.dll,\n"
            L"swresample-4.dll, swscale-7.dll; Gyan full shared also needs postproc-57.dll.\n",error);
        search.remove_directory(cookie);
        return 5;
    }
    using Entry=int (*)(int,wchar_t**);
    const FARPROC symbol=GetProcAddress(module,"bmd_main");
    Entry entry=nullptr;
    static_assert(sizeof(entry)==sizeof(symbol),"Unexpected Windows function pointer size");
    std::memcpy(&entry,&symbol,sizeof(entry));
    if(!entry) {
        std::fwprintf(stderr,L"ERROR: Incompatible application engine: missing bmd_main entry.\n");
        FreeLibrary(module);search.remove_directory(cookie);return 5;
    }
    const int result=entry(argc,argv);
    FreeLibrary(module);search.remove_directory(cookie);
    return result;
}
