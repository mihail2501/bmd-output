#include <windows.h>
#include "decklink_win.hpp"
#include "media.hpp"
#include "subtitle_cache.hpp"
#include <iostream>
#include <vector>
static_assert(sizeof(void*) == 8, "bmd-output requires a 64-bit Windows build");

namespace {
struct ConsoleEncoding {
    UINT input = GetConsoleCP(), output = GetConsoleOutputCP();
    ConsoleEncoding() { if(input) SetConsoleCP(CP_UTF8); if(output) SetConsoleOutputCP(CP_UTF8); }
    ~ConsoleEncoding() { if(input) SetConsoleCP(input); if(output) SetConsoleOutputCP(output); }
};
}
extern "C" __declspec(dllexport) int bmd_main(int argc, wchar_t** argv) {
    struct CacheCleanup{~CacheCleanup(){bmd::subtitle_cache_shutdown();}}cacheCleanup;
    ConsoleEncoding encoding;
    try {
        std::vector<std::string> args;
        for(int i=1;i<argc;++i) args.push_back(bmd::utf8(argv[i]));
        bmd::Options options;
        try { options=bmd::parse_args(args); }
        catch(const std::invalid_argument& e) {
            std::cerr << "ARGUMENT ERROR: " << e.what() << "\nUse bmd-output --help\n";
            return 2;
        }
        if(options.command==bmd::Command::Help) { std::cout << bmd::help_text();return 0; }
        if(options.command==bmd::Command::Version) {
            std::cout << "bmd-output " << bmd::version << " (Windows x64)\nFFmpeg: " << bmd::media_version() << '\n'
                      << "Blackmagic SDK interface definitions: 12.0\n"
                         "Initial target: Intensity Shuttle USB 3.0 / Desktop Video 14.1\n";
            return 0;
        }
        if(options.command==bmd::Command::Inspect) {
            const auto info=bmd::inspect_media(options.file);
            std::cout << "File: " << options.file << "\nVideo: " << info.video_codec << ' ' << info.width << 'x' << info.height
                      << "\nAudio: " << info.audio_codec << "\nDuration (metadata): " << info.seconds << " s\n";
            return 0;
        }
        return bmd::run_decklink(options);
    } catch(const bmd::Error& e) { std::cerr << "ERROR: " << e.what() << '\n';return e.code(); }
      catch(const std::exception& e) { std::cerr << "ERROR: " << e.what() << '\n';return 5; }
}
