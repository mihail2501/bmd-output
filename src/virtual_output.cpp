#include "virtual_output.hpp"
#include "playback_source.hpp"
#include "output_modes.hpp"
#include "output_spec.hpp"
#include "video_layout.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <thread>

namespace bmd {
std::chrono::nanoseconds virtual_frame_offset(std::uint64_t frame,std::int64_t duration,std::int64_t timescale) {
    if(timescale<=0)throw std::invalid_argument("Invalid virtual output timescale");
    const auto ticks=frame_time(frame,duration),whole=ticks/timescale,rem=ticks%timescale;
    constexpr std::int64_t billion=1000000000;
    if(whole>std::numeric_limits<std::int64_t>::max()/billion||rem>std::numeric_limits<std::int64_t>::max()/billion)
        throw std::overflow_error("Virtual output clock overflow");
    const auto a=whole*billion,b=rem*billion/timescale;
    if(a>std::numeric_limits<std::int64_t>::max()-b)throw std::overflow_error("Virtual output clock overflow");
    return std::chrono::nanoseconds(a+b);
}
int play_virtual(const Options& options) {
    const auto mode=virtual_mode(options.mode);
    if(!mode)throw std::runtime_error(unavailable_mode_message("",options.mode));
    auto spec=output_spec(mode->width,mode->height,mode->duration,mode->timescale,mode->scan,options);
    auto cancelled=[&]{return options.cancel&&options.cancel();};
    if(cancelled())return 0;
    PlaybackSource source(options.file,spec,cancelled,options.repeat_still);
    if(spec.wss.enabled)std::cout<<"Raster overlay: "<<wss_detail(spec.wss)<<'\n';
    const auto& info=source.info();spec.start=info.effective_start;spec.clip_start=info.effective_clip_start;const auto layout=video_layout(spec,info.height);
    if(options.timeline)options.timeline(info.effective_clip_start,info.playback_seconds);
    std::cout<<"bmd-output "<<version<<" | Virtual output (Preview only)\n"
        <<"File: "<<options.file<<"\nInput: "<<info.video_codec<<' '<<info.width<<'x'<<info.height
        <<"\nOutput: "<<mode->name<<" | "<<mode->width<<'x'<<mode->height<<" | UYVY 8-bit SDR\n"
        <<"Connection: Driver default (virtual output)\nAudio: PCM processed, no computer audio playback\n"
        <<"Video filters: "<<info.video_filter<<'\n';
    if(layout.top||layout.left)std::cout<<"Picture canvas: "<<layout.width<<'x'<<layout.height<<"; "<<layout.top<<" black rows above; "<<layout.left<<" black pixels per side\n";
    if(!spec.audio_file.empty())std::cout<<"External audio: "<<spec.audio_file<<" | track "<<info.audio_stream<<" | "<<info.audio_codec<<" | "<<info.audio_channels<<" ch, "<<info.audio_sample_rate<<" Hz | mixing="<<spec.mixing<<" | delay="<<spec.audio_delay*1000<<" ms\n";
    if(!spec.logo_file.empty())std::cout<<"Logo PNG: "<<spec.logo_file<<" | "<<info.logo_width<<'x'<<info.logo_height<<" | output X="<<spec.logo_x<<", Y="<<spec.logo_y<<" | 1:1, straight alpha\n";
    if(!info.telecine_pattern.empty())std::cout<<"Cadence: FFmpeg telecine, pattern="<<info.telecine_pattern<<'\n';
    std::cout<<std::flush;
    using Clock=std::chrono::steady_clock;
    auto wait=[&](Clock::time_point due){
        while(!cancelled()){
            const auto now=Clock::now();if(now>=due)return true;
            std::this_thread::sleep_until(std::min(due,now+std::chrono::milliseconds(10)));
        }return false;
    };
    source.start();MediaFrame frame;std::uint64_t count=0,samples=0;
    Clock::time_point start{},last_progress=Clock::now();
    while(!cancelled()) {
        if(!source.pop(frame,10)) {
            if(source.finished())break;
            if(Clock::now()-last_progress>std::chrono::seconds(30))throw std::runtime_error("Virtual output decoder made no frame progress for 30 seconds");
            continue;
        }
        if(frame.index!=count)throw std::runtime_error("Virtual output frame sequence is not contiguous");
        if(frame.video.size()!=static_cast<std::size_t>(spec.width)*spec.height*2)throw std::runtime_error("Invalid virtual output video buffer");
        if(!count)start=Clock::now();
        if(!wait(start+virtual_frame_offset(count,spec.duration,spec.timescale)))break;
        const auto begin=audio_boundary(count,spec.duration,spec.timescale),end=audio_boundary(count+1,spec.duration,spec.timescale);
        if(spec.audio&&frame.audio.size()!=static_cast<std::size_t>(end-begin)*2)throw std::runtime_error("Invalid virtual output PCM interval");
        samples+=frame.audio.size()/2;++count;last_progress=Clock::now();
        if(options.preview)options.preview(frame.video.data(),spec.width,spec.height,spec.width*2,
            frame.position,double(layout.sar_num)/layout.sar_den);
    }
    // Hold the final frame for its interval; a one-second clip takes one second.
    if(count&&!cancelled())wait(start+virtual_frame_offset(count,spec.duration,spec.timescale));
    source.cancel();
    std::cout<<"Virtual playback "<<(cancelled()?"stopped":"completed")<<": frames="<<count<<", audio-samples="<<samples<<'\n'<<std::flush;
    return 0;
}
}
