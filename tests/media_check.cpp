#include "media.hpp"
#include "item_options.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
int check_main(int argc,char** argv) {
    try {
        if(argc==3 && std::string(argv[1])=="--probe"){std::cout<<bmd::probe_json(argv[2])<<"\n";return 0;}
        if(argc!=11 && argc!=12)throw std::runtime_error("Usage: media-check input prefix width height duration timescale scan sar_num sar_den seconds [cancel|audio-off]");
        bmd::MediaSpec spec;spec.width=std::stoi(argv[3]);spec.height=std::stoi(argv[4]);
        spec.duration=std::stoll(argv[5]);spec.timescale=std::stoll(argv[6]);
        spec.scan=std::string(argv[7])=="tff"?bmd::Scan::TFF:std::string(argv[7])=="bff"?bmd::Scan::BFF:bmd::Scan::Progressive;
        spec.sar_num=std::stoi(argv[8]);spec.sar_den=std::stoi(argv[9]);spec.seconds=static_cast<unsigned>(std::stoul(argv[10]));spec.queue_frames=3;
        const std::string extra=argc==12?argv[11]:"";
        bool dump_all=false;
        std::uint64_t frames=0,samples=0,nonzero=0;
        if(extra=="audio-off")spec.audio=false;
        if(spec.width<=720&&spec.height<=576){spec.subtitle_sar_num=spec.sar_num;spec.subtitle_sar_den=spec.sar_den;}
        if(extra.rfind("@",0)==0){
            std::ifstream f(extra.substr(1));std::string config((std::istreambuf_iterator<char>(f)),{});
            bmd::apply_item_options(spec,config);const auto item=nlohmann::json::parse(config);
            dump_all=item.value("test_dump_all_frames",false);
            if(item.contains("test_master_db")){
                const int db=item.at("test_master_db");
                const auto after=item.value("test_master_after_frames",std::uint64_t(0));
                spec.master_volume_db=[&,db,after]{return frames>=after?db:0;};
            }
        }
        bmd::MediaSource source(argv[1],spec);source.start();
        const std::string prefix=argv[2];std::ofstream pcm(prefix+".s16",std::ios::binary);
        std::ofstream video(prefix+".uyvy",std::ios::binary);
        const auto start=std::chrono::steady_clock::now();
        for(;;) {
            bmd::MediaFrame f;
            if(source.pop(f,100)) {
                if(f.index!=frames)throw std::runtime_error("Frame sequence is not contiguous");
                if(dump_all||!frames)video.write(reinterpret_cast<const char*>(f.video.data()),static_cast<std::streamsize>(f.video.size()));
                pcm.write(reinterpret_cast<const char*>(f.audio.data()),static_cast<std::streamsize>(f.audio.size()*sizeof(std::int16_t)));
                samples+=f.audio.size()/2;nonzero+=static_cast<std::uint64_t>(std::count_if(f.audio.begin(),f.audio.end(),[](auto v){return v!=0;}));++frames;
                if(extra=="cancel") {std::this_thread::sleep_for(std::chrono::milliseconds(100));source.cancel();break;}
            } else if(source.finished())break;
            if(std::chrono::steady_clock::now()-start>std::chrono::seconds(45))throw std::runtime_error("Media test timed out");
        }
        pcm.close();video.close();
        if(!pcm||!video)throw std::runtime_error("Cannot finish media-check output files");
        std::cout << nlohmann::json{{"frames",frames},{"audio_sample_frames",samples},{"nonzero_samples",nonzero},{"filter",source.info().video_filter},{"telecine",source.info().telecine_pattern},{"requested_start",source.info().requested_start},{"effective_start",source.info().effective_start},{"effective_clip_start",source.info().effective_clip_start}}.dump() << '\n';
        return 0;
    }catch(const std::exception& e){std::cerr << e.what() << '\n';return 1;}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    std::vector<std::string> arguments;
    for(int i=0;i<argc;++i) {
        const int length=static_cast<int>(wcslen(argv[i]));
        const int bytes=length?WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,argv[i],length,nullptr,0,nullptr,nullptr):0;
        if(length && !bytes)return 1;
        std::string value(static_cast<std::size_t>(bytes),'\0');
        if(bytes)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,argv[i],length,value.data(),bytes,nullptr,nullptr);
        arguments.push_back(std::move(value));
    }
    std::vector<char*> pointers;for(auto& value:arguments)pointers.push_back(value.data());
    return check_main(argc,pointers.data());
}
#else
int main(int argc,char** argv){return check_main(argc,argv);}
#endif
