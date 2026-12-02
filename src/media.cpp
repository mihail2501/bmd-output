#include "media.hpp"
#include "subtitle_cache.hpp"
#include "diagnostic.hpp"
#include "core.hpp"
#include "source_info.hpp"
#include "video_layout.hpp"
#include "rate_policy.hpp"
#include "subtitle_choices.hpp"
#include "subtitle_text.hpp"
#include "subtitle_fonts_win.hpp"
#include <climits>
#include <cctype>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <cmath>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersrc.h>
#include <libavfilter/buffersink.h>
#include <libavutil/avutil.h>
#include <libavutil/base64.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/imgutils.h>
#include <libavutil/parseutils.h>
#include <libavutil/replaygain.h>
#include <libswscale/swscale.h>
}
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <mutex>
#include <numeric>
#include <optional>
#include <sstream>
#include <string_view>
#include <stdexcept>
#include <thread>
#include "lanczos_vlpf.hpp"

namespace bmd {
struct StaticImageCache {bool checked=false,still=false;std::shared_ptr<AVFrame> frame,logo;std::shared_ptr<AVFormatContext> input;};
std::shared_ptr<StaticImageCache> make_static_image_cache(){return std::make_shared<StaticImageCache>();}
namespace {
constexpr double seek_preroll_seconds=1.0;
std::string av_error(int err) {char text[AV_ERROR_MAX_STRING_SIZE]={};av_strerror(err,text,sizeof(text));return text;}
void av_check(int code,const char* action) {if(code<0)throw std::runtime_error(std::string(action)+": "+av_error(code));}
AVIOInterruptCB cancellation_callback(const std::function<bool()>& cancel) {
    return {[](void* p){const auto& stop=*static_cast<const std::function<bool()>*>(p);return int(stop&&stop());},
            const_cast<std::function<bool()>*>(&cancel)};
}
struct FrameDeleter {void operator()(AVFrame* p)const {av_frame_free(&p);}};
struct PacketDeleter {void operator()(AVPacket* p)const {av_packet_free(&p);}};
using FramePtr=std::unique_ptr<AVFrame,FrameDeleter>;
using PacketPtr=std::unique_ptr<AVPacket,PacketDeleter>;
FramePtr make_frame(){FramePtr f(av_frame_alloc());if(!f)throw std::bad_alloc();return f;}

std::optional<double> replaygain_tag(const AVDictionary* metadata) {
    const auto* tag=av_dict_get(metadata,"REPLAYGAIN_TRACK_GAIN",nullptr,0);
    if(!tag)return {};
    char* end=nullptr;
    const auto gain=std::strtod(tag->value,&end);
    if(end==tag->value||!std::isfinite(gain))return {};
    std::string_view suffix(end);
    while(!suffix.empty()&&std::isspace(static_cast<unsigned char>(suffix.front())))suffix.remove_prefix(1);
    while(!suffix.empty()&&std::isspace(static_cast<unsigned char>(suffix.back())))suffix.remove_suffix(1);
    if(suffix.empty()||(suffix.size()==2&&(suffix[0]=='d'||suffix[0]=='D')&&(suffix[1]=='b'||suffix[1]=='B')))return gain;
    return {};
}

std::optional<double> track_replaygain(const AVFormatContext* input,int index) {
    const auto* stream=input->streams[index];
    if(auto gain=replaygain_tag(stream->metadata))return gain;
    const auto* params=stream->codecpar;
    const auto* data=av_packet_side_data_get(params->coded_side_data,params->nb_coded_side_data,AV_PKT_DATA_REPLAYGAIN);
    if(data&&data->size>=sizeof(AVReplayGain)){
        AVReplayGain gain{};std::memcpy(&gain,data->data,sizeof(gain));
        if(gain.track_gain!=INT32_MIN)return gain.track_gain/100000.0;
    }
    int audio_streams=0;
    for(unsigned i=0;i<input->nb_streams;++i)audio_streams+=input->streams[i]->codecpar->codec_type==AVMEDIA_TYPE_AUDIO;
    return audio_streams==1?replaygain_tag(input->metadata):std::nullopt;
}
bool complete_mp3_frame(const AVPacket& packet,int sample_rate) {
    if(packet.size<4 || packet.data[0]!=0xff || (packet.data[1]&0xe6)!=0xe2)return false;
    const unsigned version=(packet.data[1]>>3)&3;
    const unsigned rate_index=(packet.data[2]>>2)&3;
    const unsigned bitrate_index=packet.data[2]>>4;
    if(version==1 || rate_index==3 || bitrate_index==0 || bitrate_index==15)return false;
    constexpr int rates[]={44100,48000,32000};
    constexpr int mpeg1_rates[]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
    constexpr int lower_rates[]={0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
    const int rate=rates[rate_index]>>(version==3?0:version==2?1:2);
    const int bytes=version==3?144000*mpeg1_rates[bitrate_index]/rate:72000*lower_rates[bitrate_index]/rate;
    return (sample_rate<=0 || rate==sample_rate) && packet.size==bytes+int((packet.data[2]>>1)&1);
}
struct DecoderDeleter {void operator()(AVCodecContext* p)const {avcodec_free_context(&p);}};
struct FormatDeleter {void operator()(AVFormatContext* p)const {avformat_close_input(&p);}};
using FormatPtr=std::unique_ptr<AVFormatContext,FormatDeleter>;
FormatPtr open_external_input(const std::string& file,AVIOInterruptCB interrupt={}) {
    std::error_code error;
    if(file.empty()||file.find("://")!=std::string::npos||file.rfind("pipe:",0)==0||
       !std::filesystem::is_regular_file(std::filesystem::u8path(file),error))
        throw std::runtime_error("External audio file is unavailable: "+file);
    AVFormatContext* raw=avformat_alloc_context();if(!raw)throw std::bad_alloc();
    raw->interrupt_callback=interrupt;
    AVDictionary* options=nullptr;av_dict_set(&options,"protocol_whitelist","file",0);
    const int result=avformat_open_input(&raw,file.c_str(),nullptr,&options);av_dict_free(&options);
    FormatPtr input(raw);av_check(result,"Open external audio file");
    av_check(avformat_find_stream_info(input.get(),nullptr),"Read external audio streams");return input;
}
// At most two decoded frames, including the decoder's EOF flush. Container
// frame counts are only hints; zero means unknown, and pictures often use zero.
void inspect_static(const std::string& file,int stream,StaticImageCache& cache,AVIOInterruptCB interrupt={}){
    if(cache.checked)return;
    auto f=open_external_input(file,interrupt);auto* st=f->streams[stream];
    if(st->nb_frames>1||(st->disposition&AV_DISPOSITION_ATTACHED_PIC)){cache.checked=true;return;}
    const auto* codec=avcodec_find_decoder(st->codecpar->codec_id);if(!codec)throw std::runtime_error("No video decoder for still-image detection");
    std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));if(!decoder)throw std::bad_alloc();
    av_check(avcodec_parameters_to_context(decoder.get(),st->codecpar),"Copy still-image parameters");decoder->thread_count=2;decoder->pkt_timebase=st->time_base;
    av_check(avcodec_open2(decoder.get(),codec,nullptr),"Open still-image probe");
    auto frame=make_frame();PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();int count=0;bool eof=false;
    auto receive=[&]{for(;;){int e=avcodec_receive_frame(decoder.get(),frame.get());if(e==AVERROR(EAGAIN)||e==AVERROR_EOF)return;av_check(e,"Decode still-image probe");
        if(++count==1){cache.frame=std::shared_ptr<AVFrame>(av_frame_clone(frame.get()),[](AVFrame* p){av_frame_free(&p);});if(!cache.frame)throw std::bad_alloc();}
        av_frame_unref(frame.get());if(count>=2)return;}};
    while(count<2){
        int e=av_read_frame(f.get(),packet.get());
        if(e==AVERROR_EOF){av_check(avcodec_send_packet(decoder.get(),nullptr),"Flush still-image probe");receive();eof=true;break;}
        av_check(e,"Read still-image probe");
        if(packet->stream_index==stream){e=avcodec_send_packet(decoder.get(),packet.get());if(e==AVERROR(EAGAIN)){receive();if(count<2)e=avcodec_send_packet(decoder.get(),packet.get());else e=0;}av_check(e,"Feed still-image probe");if(count<2)receive();}
        av_packet_unref(packet.get());
    }
    cache.still=eof&&count==1;cache.checked=true;if(!cache.still)cache.frame.reset();
}
double stream_end(AVFormatContext* f,int index,std::int64_t origin){
    if(index<0)return 0;
    auto* st=f->streams[index];double start=st->start_time==AV_NOPTS_VALUE?0:st->start_time*av_q2d(st->time_base)-double(origin)/AV_TIME_BASE;
    if(st->duration!=AV_NOPTS_VALUE&&st->duration>0)return std::max(0.0,start+st->duration*av_q2d(st->time_base));
    if(auto* tag=av_dict_get(st->metadata,"DURATION",nullptr,0)){std::int64_t t=0;if(av_parse_time(&t,tag->value,1)>=0)return std::max(0.0,double(t)/AV_TIME_BASE-double(origin)/AV_TIME_BASE);}
    return f->duration==AV_NOPTS_VALUE?0:double(f->duration)/AV_TIME_BASE;
}
struct ResolvedFrameStart {std::int64_t pts;double seconds,read_start;double previous=-1;};
// Resolve against decoded timestamps, not a nominal/average frame rate. Keep
// this short video-only probe separate from the playback demux/decoder so audio
// packets, preroll and decoder state are not consumed before the common anchor
// is known. All I/O observes the caller's cancellation callback.
std::optional<ResolvedFrameStart> resolve_frame_start(const std::string& file,int stream,std::int64_t origin,AVRational video_tb,double target,AVIOInterruptCB interrupt,bool end_boundary=false,bool need_previous=false) {
    double lead=seek_preroll_seconds;
    for(;;){
        AVFormatContext* raw=avformat_alloc_context();if(!raw)throw std::bad_alloc();raw->interrupt_callback=interrupt;
        AVDictionary* options=nullptr;av_dict_set(&options,"protocol_whitelist","file",0);
        int code=avformat_open_input(&raw,file.c_str(),nullptr,&options);av_dict_free(&options);
        FormatPtr input(raw);av_check(code,"Open Trim timestamp probe");
        av_check(avformat_find_stream_info(input.get(),nullptr),"Read Trim timestamp streams");
        if(stream<0||unsigned(stream)>=input->nb_streams)throw std::runtime_error("Video stream changed while resolving Trim");
        auto* st=input->streams[stream];const auto* codec=avcodec_find_decoder(st->codecpar->codec_id);
        if(!codec)throw std::runtime_error("No video decoder for Trim timestamp probe");
        std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));if(!decoder)throw std::bad_alloc();
        av_check(avcodec_parameters_to_context(decoder.get(),st->codecpar),"Copy Trim video parameters");
        decoder->pkt_timebase=st->time_base;decoder->thread_count=2;
        av_check(avcodec_open2(decoder.get(),codec,nullptr),"Open Trim video decoder");
        const bool seek=target>lead;
        if(seek){
            auto at=origin+static_cast<std::int64_t>((target-lead)*AV_TIME_BASE);
            if(std::string_view(input->iformat->name)=="matroska,webm")
                code=av_seek_frame(input.get(),stream,av_rescale_q(at,AV_TIME_BASE_Q,st->time_base),AVSEEK_FLAG_BACKWARD);
            else code=av_seek_frame(input.get(),-1,at,AVSEEK_FLAG_BACKWARD);
            if(code<0){if(code==AVERROR_EXIT)av_check(code,"Seek Trim timestamp probe");lead=target;continue;}
        }
        auto frame=make_frame();PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();
        bool before=false,missing=false,retry_seek=false;
        unsigned packets_fed=0;
        std::optional<ResolvedFrameStart> found;double previous=-1,last_end=-1;
        const double slack=8*std::numeric_limits<double>::epsilon()*std::max(1.0,std::abs(target));
        auto cancelled=[&]{if(interrupt.callback&&interrupt.callback(interrupt.opaque))av_check(AVERROR_EXIT,"Resolve Trim start");};
        auto receive=[&]{
            for(;;){
                cancelled();int result=avcodec_receive_frame(decoder.get(),frame.get());
                if(result==AVERROR(EAGAIN)||result==AVERROR_EOF)return;
                av_check(result,"Decode Trim timestamp frame");
                auto pts=frame->best_effort_timestamp;if(pts==AV_NOPTS_VALUE)pts=frame->pts;
                if(pts==AV_NOPTS_VALUE){missing=true;return;}
                pts-=av_rescale_q(origin,AV_TIME_BASE_Q,st->time_base);
                auto normalized=av_rescale_q(pts,st->time_base,video_tb);double time=normalized*av_q2d(video_tb);
                double step=frame->duration>0?frame->duration*av_q2d(st->time_base):previous>=0?time-previous:0;
                if(step<=0){auto rate=av_guess_frame_rate(input.get(),st,nullptr);if(rate.num>0&&rate.den>0)step=av_q2d(av_inv_q(rate));}
                av_frame_unref(frame.get());
                if(time+slack>=target){found=ResolvedFrameStart{normalized,time,seek?target-lead:0,previous};return;}
                previous=time;last_end=time+step;before=true;
            }
        };
        for(;;){
            cancelled();code=av_read_frame(input.get(),packet.get());
            if(code==AVERROR_EOF){av_check(avcodec_send_packet(decoder.get(),nullptr),"Flush Trim video decoder");receive();break;}
            av_check(code,"Read Trim timestamp packet");
            if(packet->stream_index==stream){
                ++packets_fed;
                code=avcodec_send_packet(decoder.get(),packet.get());
                if(code==AVERROR(EAGAIN)){receive();if(!found&&!missing)code=avcodec_send_packet(decoder.get(),packet.get());else code=0;}
                // An MPEG-PS seek can start with a picture before the next
                // sequence header. Reopen with more lead-in; do not skip
                // damaged packets encountered during a normal decode.
                if(seek&&packets_fed<=8&&!before&&!found&&code==AVERROR_INVALIDDATA&&
                   std::string_view(input->iformat->name)=="mpeg"&&
                   (codec->id==AV_CODEC_ID_MPEG1VIDEO||codec->id==AV_CODEC_ID_MPEG2VIDEO)){
                    retry_seek=true;break;
                }
                av_check(code,"Feed Trim video decoder");if(!found&&!missing)receive();
            }
            av_packet_unref(packet.get());if(found||missing)break;
        }
        // A coarse container index can land past the requested frame. Widen
        // the lead-in; after 16 seconds fall back to sequential decoding.
        if(retry_seek||(seek&&!before&&!missing&&(need_previous||!found||found->seconds>target+slack))){
            lead=lead<16?std::min(target,lead*2):target;continue;
        }
        if(end_boundary&&!found&&!missing&&last_end>previous){
            found=ResolvedFrameStart{av_rescale_q(std::llround(last_end*AV_TIME_BASE),AV_TIME_BASE_Q,video_tb),last_end,seek?target-lead:0,previous};
        }
        if(missing)av_log(nullptr,AV_LOG_WARNING,"Trim alignment unavailable: video timestamps are missing; retaining requested start\n");
        return found;
    }
}
int select_audio_stream(AVFormatContext* input,int requested,int related,bool required) {
    int index=av_find_best_stream(input,AVMEDIA_TYPE_AUDIO,-1,related,nullptr,0);
    if(required&&index<0)throw std::runtime_error("External file contains no decodable audio track");
    if(requested==-2)return -1;
    if(requested>=0){
        if(requested>=static_cast<int>(input->nb_streams)||input->streams[requested]->codecpar->codec_type!=AVMEDIA_TYPE_AUDIO)
            throw std::runtime_error("Selected audio track no longer exists");
        index=requested;
    }
    return index;
}
void check_audio_decoder(AVFormatContext* input,int index) {
    if(index<0)return;
    auto* parameters=input->streams[index]->codecpar;
    const auto* codec=avcodec_find_decoder(parameters->codec_id);
    if(!codec)throw std::runtime_error("FFmpeg has no decoder for the selected audio track");
    std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));if(!decoder)throw std::bad_alloc();
    av_check(avcodec_parameters_to_context(decoder.get(),parameters),"Copy external audio parameters");
    av_check(avcodec_open2(decoder.get(),codec,nullptr),"Open external audio decoder");
}
FramePtr load_png_logo(const std::string& file) {
    // Read a literal filesystem path, never an FFmpeg movie-filter expression.
    // This also handles Windows Unicode, apostrophes, commas and brackets.
    const auto path=std::filesystem::u8path(file);
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input)throw std::runtime_error("Cannot open Logo PNG: "+file);
    const auto size=input.tellg();
    if(size<24||size>128*1024*1024)throw std::runtime_error("Invalid Logo PNG size (maximum 128 MiB)");
    input.seekg(0);unsigned char header[24]{};input.read(reinterpret_cast<char*>(header),24);
    const unsigned char signature[]={137,80,78,71,13,10,26,10};
    if(!input||std::memcmp(header,signature,8)||std::memcmp(header+12,"IHDR",4))throw std::runtime_error("Logo must be a PNG image: "+file);
    auto dimension=[&](int at){return (std::uint32_t(header[at])<<24)|(std::uint32_t(header[at+1])<<16)|(std::uint32_t(header[at+2])<<8)|header[at+3];};
    const auto width=dimension(16),height=dimension(20);
    if(!width||!height||width>8192||height>8192)throw std::runtime_error("Logo PNG dimensions must be within 1..8192 pixels");
    const auto* codec=avcodec_find_decoder(AV_CODEC_ID_PNG);
    if(!codec)throw std::runtime_error("Required FFmpeg PNG decoder is unavailable");
    std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));
    if(!decoder)throw std::bad_alloc();
    decoder->thread_count=1;decoder->max_pixels=8192LL*8192;
    decoder->err_recognition=AV_EF_CRCCHECK|AV_EF_EXPLODE;
    av_check(avcodec_open2(decoder.get(),codec,nullptr),"Open Logo PNG decoder");
    PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();
    av_check(av_new_packet(packet.get(),int(size)),"Allocate Logo PNG packet");
    input.seekg(0);input.read(reinterpret_cast<char*>(packet->data),std::streamsize(size));
    if(!input)throw std::runtime_error("Cannot read Logo PNG: "+file);
    av_check(avcodec_send_packet(decoder.get(),packet.get()),"Decode Logo PNG");
    auto frame=make_frame();av_check(avcodec_receive_frame(decoder.get(),frame.get()),"Read Logo PNG image");
    if(frame->width!=int(width)||frame->height!=int(height))throw std::runtime_error("Logo PNG decoded dimensions differ from IHDR");
    frame->pts=0;frame->sample_aspect_ratio={1,1};return frame;
}
std::string logo_buffer_args(const AVFrame* frame) {
    std::ostringstream args;args<<"video_size="<<frame->width<<'x'<<frame->height<<":pix_fmt="<<frame->format<<":time_base=1/25:pixel_aspect=1/1";
    return args.str();
}
std::string logo_overlay_chain(const MediaSpec& spec,int top) {
    const int shift=spec.logo_x&1;
    std::ostringstream f;
    // overlay's YUV422 X is chroma-aligned. A transparent left column lets its
    // LUMA/ALPHA start at an odd output X without moving or scaling the PNG.
    f<<"[logo]format=rgba,pad=w='ceil((iw+"<<shift<<")/2)*2':h=ih:x="<<shift<<":y=0:color=black@0,"
     <<"scale=iw:ih:out_color_matrix="<<(spec.width<=720&&spec.height<=576?"bt601":"bt709")
     <<":out_range=tv,format=yuva422p,setsar=1[watermark];"
     <<"[base][watermark]overlay=x="<<(spec.logo_x-shift)<<":y="<<(spec.logo_y-top)
     <<":format=yuv422:alpha=straight:eval=init:eof_action=repeat:repeatlast=1:shortest=0,";
    return f.str();
}
struct CadenceProbe {FrameCadence cadence;int decoded=0;};
CadenceProbe confirm_frame_cadence(const std::string& file,int stream) {
    CadenceProbe result;
    // MPEG-PS timestamp seeking may land on the second GOP even when seeking
    // backward to stream.start_time. Reopen to include the actual first frames.
    AVFormatContext* raw=nullptr;AVDictionary* opts=nullptr;
    av_dict_set(&opts,"protocol_whitelist","file",0);
    int opened=avformat_open_input(&raw,file.c_str(),nullptr,&opts);av_dict_free(&opts);
    std::unique_ptr<AVFormatContext,FormatDeleter> format(raw);
    if(opened<0||avformat_find_stream_info(format.get(),nullptr)<0)return result;
    if(stream<0||static_cast<unsigned>(stream)>=format->nb_streams)return result;
    auto* st=format->streams[stream];const auto* codec=avcodec_find_decoder(st->codecpar->codec_id);
    if(!codec)return result;
    std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));
    if(!decoder)return result;
    if(avcodec_parameters_to_context(decoder.get(),st->codecpar)<0)return result;
    decoder->pkt_timebase=st->time_base;decoder->thread_count=2;
    if(avcodec_open2(decoder.get(),codec,nullptr)<0)return result;
    PacketPtr packet(av_packet_alloc());auto frame=make_frame();
    if(!packet)throw std::bad_alloc();
    std::vector<FrameTimestamp> timestamps;timestamps.reserve(256);
    std::int64_t units=0;
    auto receive=[&]() {
        while(result.decoded<256){
            int code=avcodec_receive_frame(decoder.get(),frame.get());
            if(code==AVERROR(EAGAIN)||code==AVERROR_EOF)return true;
            if(code<0)return false;
            auto pts=frame->best_effort_timestamp;
            if(pts==AV_NOPTS_VALUE)pts=frame->pts;
            if(pts!=AV_NOPTS_VALUE)timestamps.push_back({pts,result.decoded,units});
            units+=2+std::max(0,frame->repeat_pict);++result.decoded;
            av_frame_unref(frame.get());
        }
        return true;
    };
    for(int count=0;count<4096&&result.decoded<256;++count){
        int code=av_read_frame(format.get(),packet.get());
        if(code<0){if(code!=AVERROR_EOF)return {};if(avcodec_send_packet(decoder.get(),nullptr)>=0&&!receive())return {};break;}
        if(packet->stream_index==stream){
            code=avcodec_send_packet(decoder.get(),packet.get());
            if(code==AVERROR(EAGAIN)){if(!receive())return {};code=avcodec_send_packet(decoder.get(),packet.get());}
            if(code<0||!receive())return {};
        }
        av_packet_unref(packet.get());
    }
    result.cadence=decoded_cadence(timestamps);
    return result;
}

#include "subtitles_media.hpp"

// Full-height planar chroma at the source component depth. RGB/gray/4:2:2/
// 4:4:4 need no vertical chroma reconstruction and keep their native format.
std::string psf_chroma_format(AVPixelFormat format){
    const auto* d=av_pix_fmt_desc_get(format);
    if(!d||!d->log2_chroma_h)return {};
    const std::string family=d->flags&AV_PIX_FMT_FLAG_ALPHA?"yuva":"yuv";
    const std::string grid=d->log2_chroma_w==0?"444":d->log2_chroma_w==2?"411":"422";
    const int depth=d->comp[0].depth;
    const std::string suffix=depth>8?std::to_string(depth)+(d->flags&AV_PIX_FMT_FLAG_BE?"be":"le"):"";
    auto name=family+grid+"p"+suffix;
    // Some uncommon deep 4:1:1 formats have no planar counterpart. Increase
    // horizontal chroma resolution rather than reducing component precision.
    if(av_get_pix_fmt(name.c_str())==AV_PIX_FMT_NONE)name=family+"444p"+suffix;
    if(av_get_pix_fmt(name.c_str())==AV_PIX_FMT_NONE)throw std::runtime_error("Unsupported Weave (PsF) chroma format");
    return name;
}

ChromaGrid pixel_grid(AVPixelFormat format){
    const auto* d=av_pix_fmt_desc_get(format);
    if(!d||d->nb_components<3||(d->flags&(AV_PIX_FMT_FLAG_RGB|AV_PIX_FMT_FLAG_PAL)))return {};
    return {1<<d->log2_chroma_w,1<<d->log2_chroma_h};
}

const char* pixel_chroma(AVPixelFormat format){
    const auto* d=av_pix_fmt_desc_get(format);
    if(!d||(d->flags&(AV_PIX_FMT_FLAG_HWACCEL|AV_PIX_FMT_FLAG_BAYER)))return "";
    if(d->flags&(AV_PIX_FMT_FLAG_RGB|AV_PIX_FMT_FLAG_PAL))return "RGB";
    if(d->nb_components<3)return "Gray";
    return chroma_label(pixel_grid(format));
}

AVPixelFormat crop_input_format(AVPixelFormat format,const MediaSpec& spec,const VideoRatePlan& plan){
    if(spec.still_alpha)return spec.still_alpha_high?AV_PIX_FMT_GBRP16LE:AV_PIX_FMT_GBRP;
    if(plan.preserve_interlaced||(plan.source_interlaced&&(half_height_deinterlace(spec.deinterlace)||spec.deinterlace=="bob")))return AV_PIX_FMT_YUV422P;
    if(spec.deinterlace=="weave-psf"&&spec.input_scan!="prog"){
        const auto psf=psf_chroma_format(format);
        if(!psf.empty())return av_get_pix_fmt(psf.c_str());
    }
    return format;
}

std::string planar_crop_format(AVPixelFormat format,ChromaGrid grid){
    const auto* d=av_pix_fmt_desc_get(format);
    const auto depth=d?std::clamp(d->comp[0].depth,8,16):8;
    const auto suffix=depth>8?std::to_string(depth)+(d->flags&AV_PIX_FMT_FLAG_BE?"be":"le"):"";
    if(d&&(d->flags&(AV_PIX_FMT_FLAG_RGB|AV_PIX_FMT_FLAG_PAL)))return "gbrp"+suffix;
    if(d&&d->nb_components<3)return depth>8?"gray"+suffix:"gray";
    const char* label=chroma_label(grid);
    std::string family;
    for(;*label;++label)if(*label!=':')family+=*label;
    auto name="yuv"+family+"p"+suffix;
    if(av_get_pix_fmt(name.c_str())!=AV_PIX_FMT_NONE)return name;
    name="yuv444p"+suffix;
    return av_get_pix_fmt(name.c_str())==AV_PIX_FMT_NONE?"yuv444p16le":name;
}

struct Filter {
    AVFilterGraph* graph=nullptr;
    AVFilterContext* input=nullptr;
    AVFilterContext* output=nullptr;
    AVFilterContext* logo_input=nullptr;
    std::vector<AVFilterContext*> taps;
    ~Filter(){avfilter_graph_free(&graph);}
    void create(const char* source,const char* sink,const std::string& args,const std::string& chain,const std::string& logo_args={},const std::vector<VideoStage>& stages={},const std::array<SubtitleNode,2>& subtitles={}) {
        graph=avfilter_graph_alloc();if(!graph)throw std::bad_alloc();
        graph->nb_threads=2;
        av_check(avfilter_graph_create_filter(&input,avfilter_get_by_name(source),"in",args.c_str(),nullptr,graph),"Create FFmpeg buffer source");
        av_check(avfilter_graph_create_filter(&output,avfilter_get_by_name(sink),"out",nullptr,nullptr,graph),"Create FFmpeg buffer sink");
        if(!logo_args.empty())av_check(avfilter_graph_create_filter(&logo_input,avfilter_get_by_name("buffer"),"logo",logo_args.c_str(),nullptr,graph),"Create Logo PNG buffer source");
        AVFilterInOut* inputs=avfilter_inout_alloc();AVFilterInOut* outputs=avfilter_inout_alloc();
        if(!inputs||!outputs){avfilter_inout_free(&inputs);avfilter_inout_free(&outputs);throw std::bad_alloc();}
        outputs->name=av_strdup("in");outputs->filter_ctx=input;outputs->pad_idx=0;outputs->next=nullptr;
        if(logo_input){
            outputs->next=avfilter_inout_alloc();if(!outputs->next){avfilter_inout_free(&inputs);avfilter_inout_free(&outputs);throw std::bad_alloc();}
            outputs->next->name=av_strdup("logo");outputs->next->filter_ctx=logo_input;outputs->next->pad_idx=0;
        }
        inputs->name=av_strdup("out");inputs->filter_ctx=output;inputs->pad_idx=0;inputs->next=nullptr;
        for(int i=0;i<2;++i)if(!subtitles[i].url.empty()){
            auto name="subtitle"+std::to_string(i);auto* filter=avfilter_graph_alloc_filter(graph,avfilter_get_by_name("subtitles"),name.c_str());if(!filter)throw std::runtime_error("Cannot allocate subtitle filter");
            av_check(av_opt_set(filter->priv,"filename",subtitles[i].url.c_str(),0),"Set subtitle text");
            if(!subtitles[i].original.empty()){
                av_check(av_opt_set(filter->priv,"original_size",subtitles[i].original.c_str(),0),"Set subtitle aspect correction");
                if(av_opt_find(filter->priv,"wrap_unicode",nullptr,0,0))av_check(av_opt_set_int(filter->priv,"wrap_unicode",1,0),"Set Unicode subtitle wrapping");
            }
            if(!subtitles[i].fonts.empty())av_check(av_opt_set(filter->priv,"fontsdir",subtitles[i].fonts.c_str(),0),"Set embedded subtitle fonts");
            av_check(avfilter_init_str(filter,nullptr),"Initialize subtitle renderer");
            auto* in=avfilter_inout_alloc();auto* out=avfilter_inout_alloc();if(!in||!out){avfilter_inout_free(&in);avfilter_inout_free(&out);throw std::bad_alloc();}
            in->name=av_strdup((name+"-in").c_str());in->filter_ctx=filter;in->pad_idx=0;in->next=inputs;inputs=in;
            out->name=av_strdup((name+"-out").c_str());out->filter_ctx=filter;out->pad_idx=0;out->next=outputs;outputs=out;
        }
        std::string tapped=chain;
        for(std::size_t i=stages.size();i>0;--i){auto n=i-1;auto name="diag"+std::to_string(n),next="continue"+std::to_string(n);tapped.insert(stages[n].offset,"split=2["+name+"]["+next+"];["+next+"]");}
        for(std::size_t i=0;i<stages.size();++i){
            auto name="diag"+std::to_string(i);AVFilterContext* tap=nullptr;
            av_check(avfilter_graph_create_filter(&tap,avfilter_get_by_name("buffersink"),name.c_str(),nullptr,nullptr,graph),"Create diagnostic checkpoint");taps.push_back(tap);
            auto* endpoint=avfilter_inout_alloc();if(!endpoint)throw std::bad_alloc();endpoint->name=av_strdup(name.c_str());endpoint->filter_ctx=tap;endpoint->pad_idx=0;endpoint->next=inputs;inputs=endpoint;
        }
        const int result=avfilter_graph_parse_ptr(graph,tapped.c_str(),&inputs,&outputs,nullptr);
        avfilter_inout_free(&inputs);avfilter_inout_free(&outputs);
        av_check(result,"Parse FFmpeg filter graph");av_check(avfilter_graph_config(graph,nullptr),"Configure FFmpeg filter graph");
    }
};
}
void validate_png_logo(const std::string& file){load_png_logo(file);}
static std::string video_filter_chain(const MediaSpec& input,int source_height,int source_width,const VideoRatePlan& plan,std::vector<VideoStage>* stages,int source_format,bool source_full_range,std::int64_t rate_start) {
    auto s=input;
    const auto source_pixel=AVPixelFormat(source_format);
    const auto crop_pixel=crop_input_format(source_pixel,s,plan);
    const auto grid=pixel_grid(crop_pixel);
    align_crop(s,grid);
    const auto& telecine=plan.telecine;
    if(s.width<2 || s.width>8192 || s.width%2 || s.height<2 || s.height>8192 ||
       s.duration<=0 || s.timescale<=0 || s.sar_num<=0 || s.sar_den<=0)
        throw std::invalid_argument("Invalid output geometry or time base");
    if(s.scan!=Scan::Progressive && s.height%2)throw std::invalid_argument("Interlaced output requires even height");
    if(s.wss.enabled){if(!wss_supported(s.width,s.height,s.duration,s.timescale,s.scan!=Scan::Progressive))throw std::invalid_argument("WSS requires 720x576 625i50 output");wss_word(s.wss);}
    const bool interlaced=s.scan!=Scan::Progressive,native=s.resize=="none";
    if(s.timescale>std::numeric_limits<std::int64_t>::max()/2)throw std::overflow_error("Invalid field rate");
    const auto rate=s.timescale*(interlaced&&!plan.preserve_interlaced?2:1),gcd=std::gcd(rate,s.duration);
    const int input_height=deinterlaced_height(s,source_height,plan.source_interlaced);
    validate_crop(s,source_width,input_height);
    const auto layout=video_layout(s,input_height);
    const std::string sar="("+std::to_string(layout.sar_num)+"/"+std::to_string(layout.sar_den)+")";
    const std::string w=std::to_string(layout.width),h=std::to_string(layout.height);
    const std::string alignment=interlaced?"2":"1";
    const int crop_left=std::max(0,s.crop_left),crop_right=std::max(0,s.crop_right);
    const int crop_top=std::max(0,s.crop_top),crop_bottom=std::max(0,s.crop_bottom);
    const int pad_left=std::max(0,-s.crop_left),pad_right=std::max(0,-s.crop_right);
    const int pad_top=std::max(0,-s.crop_top),pad_bottom=std::max(0,-s.crop_bottom);
    const bool cropped=crop_left||crop_right||crop_top||crop_bottom;
    const bool padded=pad_left||pad_right||pad_top||pad_bottom;
    const int cropped_width=source_width-s.crop_left-s.crop_right;
    // FFmpeg pad rounds its copied input width down to the chroma grid. For an
    // odd-width image smaller than the canvas, use 4:4:4 during placement so its
    // last luma column survives; convert to packed 4:2:2 only at the final size.
    const bool odd_padding=native&&cropped_width>0&&cropped_width<layout.width&&(cropped_width&1);
    std::ostringstream f;f<<std::setprecision(17);
    auto mark=[&](const char* id,const char* name,const std::string& detail,int rate_kind){if(stages)stages->push_back({id,name,detail,static_cast<std::size_t>(f.tellp()),rate_kind});};
    if(stages)stages->clear();
    auto subtitle=[&](int i){const auto& sub=s.subtitles[i];if(sub.stream==-2)return;auto name="subtitle"+std::to_string(i);// FFmpeg 6.1 truncates a double timestamp to integer milliseconds in
        // libass. A 1 us render-only bias prevents exact cue boundaries such
        // as 0.400 s becoming 399 ms. It is undone before downstream filters.
        auto offset=std::llround((s.start-sub.delay+sub.time_shift)*AV_TIME_BASE)+1;
        f<<"settb=AVTB,setpts=PTS+("<<offset<<")["<<name<<"-in];["<<name<<"-out]setpts=PTS-("<<offset<<"),";
        mark(i?"secondary-srt":sub.ass?"primary-ass":"primary-srt",i?"Secondary SRT":sub.ass?"Primary ASS":"Primary SRT",sub.ass?"Author styles; before Crop":std::string(i?"Top":"Bottom")+" center; white / black outline; margin "+std::to_string(subtitle_vertical_margin_percent)+"%; delay "+std::to_string(sub.delay)+" s",sub.ass?1:2);
    };
    const bool auxiliary=!s.logo_file.empty()||s.subtitles[0].stream!=-2||s.subtitles[1].stream!=-2;
    if(auxiliary)f<<"[in]";
    if(!s.logo_file.empty()){
        if(s.logo_x<0||s.logo_x>8192||s.logo_y<0||s.logo_y>8192)throw std::invalid_argument("Logo X/Y must be whole pixels between 0 and 8192");
    }
    if(s.start<0 || s.end<0 || (!s.extend_video&&s.end>0 && s.end<=s.start))throw std::invalid_argument("Invalid trim interval");
    f << "trim=";
    if(s.video_start_pts>=0)f<<"start_pts="<<s.video_start_pts;else f<<"start="<<s.start;
    if(s.end>0)f << ":end=" << s.end;
    if(s.video_start_pts>=0)f<<",setpts=PTS-"<<s.video_start_pts<<',';
    else f<<",setpts=PTS-"<<s.start<<"/TB,";
    mark("source","Source",s.still?"Still image; generated time base":s.start>0||s.end>0?"Decoded raster; Video Trim applied":"Decoded raster",0);
    if(s.still_alpha)f<<"format="<<(s.still_alpha_high?"gbrap16le":"gbrap")<<",premultiply=inplace=1,format="<<(s.still_alpha_high?"gbrp16le":"gbrp")<<',';
    if(s.input_scan!="auto")f << "setfield=" << s.input_scan << ',';
    if(!native&&!s.input_dar.empty()){if(s.input_dar=="square")f<<"setsar=1,";else f<<"setdar="<<s.input_dar<<',';}
    if(!s.input_color.empty())f << "setparams=" << s.input_color << ',';
    if(s.input_scan!="auto"||(!native&&!s.input_dar.empty())||!s.input_color.empty())mark("input","Input overrides","Scan / DAR / color",0);
    const auto* source_desc=av_pix_fmt_desc_get(source_pixel);
    const int source_chroma_vsub=source_desc?source_desc->log2_chroma_h:1;
    if(plan.preserve_interlaced){
        f<<field_color_422(source_height,source_chroma_vsub);
        mark("field-chroma","Field chroma","4:2:2; reconstruct within each field",0);
    }
    const auto psf=s.deinterlace=="weave-psf"&&s.input_scan!="prog"?psf_chroma_format(source_pixel):"yuv422p";
    const bool full=s.input_color.find("range=full")!=std::string::npos||(s.input_color.empty()&&source_full_range);
    auto deint=deinterlace_chain(s,plan.source_interlaced,source_height,source_chroma_vsub,psf,full);f<<deint;
    if(!s.frozen_deinterlace.empty())mark("deinterlace","Deinterlace",s.frozen_deinterlace+"; held result",1);
    else if(!deint.empty()&&plan.source_interlaced)mark("deinterlace","Deinterlace",s.deinterlace=="weave-psf"?"Weave (PsF); field chroma -> progressive frame":s.deinterlace,1);
    if(s.subtitles[0].stream!=-2&&s.subtitles[0].ass)subtitle(0);
    if(native)f << "setsar=1,";
    const int before_pad_width=source_width-crop_left-crop_right,before_pad_height=input_height-crop_top-crop_bottom;
    const bool fine_x=crop_left%grid.x||(padded&&(before_pad_width%grid.x||pad_left%grid.x||cropped_width%grid.x));
    const bool fine_y=crop_top%grid.y||(padded&&(before_pad_height%grid.y||pad_top%grid.y||(before_pad_height+pad_top+pad_bottom)%grid.y));
    if(padded||fine_x||fine_y){
        const auto chosen=planar_crop_format(crop_pixel,fine_x?ChromaGrid{}:ChromaGrid{grid.x,fine_y?1:grid.y});
        const bool yuv=chosen.rfind("yuv",0)==0||chosen.rfind("gray",0)==0;
        if((padded&&yuv&&full)||fine_x||fine_y){
            f<<"scale=iw:ih:flags=bilinear";
            if(padded&&yuv&&full)f<<":in_range=pc:out_range=tv";
            f<<",format="<<chosen<<',';
            if(padded&&yuv&&full)f<<"setparams=range=limited,";
            if(fine_x||fine_y)mark("crop-chroma","Crop chroma","Resample chroma for exact placement",1);
        }else{
            f<<"format=";
            const auto* existing=av_get_pix_fmt_name(crop_pixel);
            if(existing&&chosen!=existing&&std::string_view(existing).rfind("yuvj",0)!=0)f<<existing<<'|';
            f<<chosen<<',';
        }
    }
    if(cropped)
        f << "crop=iw-" << crop_left+crop_right << ":ih-" << crop_top+crop_bottom << ':' << crop_left << ':' << crop_top << ":exact=1,";
    if(padded)
        f<<"pad=iw+"<<pad_left+pad_right<<":ih+"<<pad_top+pad_bottom<<':'<<pad_left<<':'<<pad_top<<":color=black,";
    if(plan.preserve_interlaced&&((crop_top+pad_top)&1))f << "setfield=" << (plan.top_first?"bff":"tff") << ',';
    if(cropped||padded)mark("crop",padded?(cropped?"Crop / Pad":"Pad"):"Crop","L="+std::to_string(s.crop_left)+" T="+std::to_string(s.crop_top)+" R="+std::to_string(s.crop_right)+" B="+std::to_string(s.crop_bottom),1);
    if(telecine.empty())f << "fps=fps=" << rate/gcd << '/' << s.duration/gcd;
    else {
        if(plan.input_num<=0||plan.input_den<=0)throw std::invalid_argument("Telecine requires a known constant source rate");
        // bwdif/yadif send_field advertise doubled frame_rate even when they
        // pass progressive frames through. Normalize CFR at its effective
        // SOURCE rate, not at the destination field rate, before telecine.
        const auto source_gcd=std::gcd(plan.input_num,plan.input_den);
        f << "fps=fps=" << plan.input_num/source_gcd << '/' << plan.input_den/source_gcd;
    }
    if(rate_start<0)f << ":start_time=0:round=near,";
    // Keep the timestamp grid without generating the missing prefix. Warm up
    // before starting a complete output frame or a complete telecine cycle.
    else f << ":round=near,trim=start_pts=" << rate_start << ',';
    mark("rate","Frame rate",telecine.empty()?(plan.preserve_interlaced?"fps: repeat/drop whole interlaced frames":"fps: repeat/drop by timestamps"):("Normalize source CFR before telecine "+telecine),2);
    if(native)f << "scale=w=iw:h=ih"; // Color/pixel-format conversion only; raster stays unchanged.
    else if(s.fit=="stretch")f << "scale=w=" << w << ":h=" << h;
    else {
        const char* bound=s.fit=="crop"?"max":"min";
        f << "scale=w='max(2,trunc(" << bound << '(' << w << ',' << h << "*dar/" << sar << ")/2)*2)'"
          << ":h='max(" << alignment << ",trunc(" << bound << '(' << h << ',' << w << '*' << sar << "/dar)/" << alignment << ")*" << alignment << ")'";
    }
    f << ":flags=" << (native?"bilinear":s.resize);
    if(plan.preserve_interlaced)f << ":interl=1";
    f << ":out_color_matrix=" << (s.width<=720&&s.height<=576?"bt601":"bt709") << ":out_range=tv,"
      << "format=" << (odd_padding?"yuv444p":"yuv422p") << ",setsar=" << layout.sar_num << '/' << layout.sar_den << ',';
    mark("resize",native?"Color / pixel format":"Resize",native?"None (1:1); no spatial scaling":s.resize,2);
    if(native)f << "crop=w='min(iw," << w << ")':h='min(ih," << h << ")'"
                << ":x='trunc((iw-ow)/4)*2':y='trunc((ih-oh)/" << (interlaced?"4":"2") << ")*" << alignment << "':exact=1,";
    if(!native&&s.fit=="crop")f << "crop=" << w << ':' << h << ":(iw-ow)/2:(ih-oh)/2,";
    else f << "pad=" << w << ':' << h << ":trunc((ow-iw)/4)*2:"
           << (interlaced?"trunc((oh-ih)/4)*2":"(oh-ih)/2") << ":color=black,";
    mark("fit","Fit / canvas",native?"Center crop/pad, 1:1":s.fit,2);
    const bool srt_overlay=(s.subtitles[0].stream!=-2&&!s.subtitles[0].ass)||s.subtitles[1].stream!=-2;
    if(interlaced&&plan.preserve_interlaced&&(srt_overlay||!s.logo_file.empty())){f<<"fieldorder="<<(s.scan==Scan::TFF?"tff":"bff")<<',';mark("fieldorder","Field order","Align source fields before output overlays",2);}
    if(s.subtitles[0].stream!=-2&&!s.subtitles[0].ass)subtitle(0);
    if(s.subtitles[1].stream!=-2)subtitle(1);
    if(layout.left){
        f<<"pad="<<s.width<<":ih:"<<layout.left<<":0:color=black,";
        mark("sd-border","SD borders","704 active pixels; 8 black pixels on each side",2);
    }
    // Field-order correction belongs to the source picture; a static overlay
    // stays at the requested output coordinates when TFF/BFF differ.
    if(!s.logo_file.empty()){
        f<<"format=yuv422p[base];"<<logo_overlay_chain(s,layout.top);
        mark("logo","Logo","PNG 1:1 at "+std::to_string(s.logo_x)+", "+std::to_string(s.logo_y)+" in output raster",2);
    }
    if(interlaced) {
        if(plan.preserve_interlaced){if(s.logo_file.empty()&&!srt_overlay)f << "fieldorder=" << (s.scan==Scan::TFF?"tff":"bff") << ',';}
        else if(!telecine.empty())f << "telecine=first_field=" << (s.scan==Scan::TFF?"top":"bottom") << ":pattern=" << telecine << ',';
        else if(!packed_interlace(s.interlace_filter))
            // Force the assembly path even if IVTC left a combed-frame flag:
            // FFmpeg's automatic interlaced bypass otherwise doubles the count.
            f << "setfield=prog,interlace=scan=" << (s.scan==Scan::TFF?"tff":"bff") << ":lowpass="
              << (s.interlace_filter==InterlaceFilter::Linear?"linear":s.interlace_filter==InterlaceFilter::Complex?"complex":"off") << ',';
    }
    if(interlaced){
        if(plan.preserve_interlaced){if(s.logo_file.empty()&&!srt_overlay)mark("fieldorder","Field order","Preserve woven frames; align field order",3);}
        else if(!telecine.empty())mark("telecine","Telecine","pattern="+telecine,3);
        else if(!packed_interlace(s.interlace_filter))mark("interlace","Interlace",interlace_name(s.interlace_filter),3);
    }
    f << "format=uyvy422";
    if(auxiliary)f<<"[out]";
    return f.str();
}

std::string video_filter(const MediaSpec& spec,int height,int width,const VideoRatePlan& plan,std::vector<VideoStage>* stages,int format,bool full_range){
    return video_filter_chain(spec,height,width,plan,stages,format,full_range,-1);
}

VideoTrimPoint resolve_video_trim_point(const std::string& file,double time,bool end,int audio_stream,bool external_audio,std::function<bool()> cancel){
    if(!std::isfinite(time)||time<0||time>double(std::numeric_limits<std::int64_t>::max())/AV_TIME_BASE-1)throw std::runtime_error("Invalid Trim timestamp");
    if(time==0)return {0,-1,true}; // From zero / To zero (EOF) are stable defaults.
    if(file.empty()||file.find("://")!=std::string::npos||file.rfind("pipe:",0)==0)throw std::runtime_error("Trim accepts a local video file");
    const auto interrupt=cancellation_callback(cancel);
    if(interrupt.callback(interrupt.opaque))av_check(AVERROR_EXIT,"Resolve video Trim");
    AVFormatContext* raw=avformat_alloc_context();if(!raw)throw std::bad_alloc();
    raw->interrupt_callback=interrupt;
    AVDictionary* options=nullptr;av_dict_set(&options,"protocol_whitelist","file",0);
    int opened=avformat_open_input(&raw,file.c_str(),nullptr,&options);av_dict_free(&options);FormatPtr input(raw);av_check(opened,"Open video Trim source");
    av_check(avformat_find_stream_info(input.get(),nullptr),"Read video Trim source");
    int vi=av_find_best_stream(input.get(),AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);av_check(vi,"Find Trim video stream");
    int ai=external_audio?-1:select_audio_stream(input.get(),audio_stream,vi,false);
    std::int64_t origin=0;
    if(input->start_time!=AV_NOPTS_VALUE)origin=input->start_time;
    else {auto first=std::numeric_limits<std::int64_t>::max();for(int index:{vi,ai})if(index>=0&&input->streams[index]->start_time!=AV_NOPTS_VALUE)first=std::min(first,av_rescale_q(input->streams[index]->start_time,input->streams[index]->time_base,AV_TIME_BASE_Q));if(first!=std::numeric_limits<std::int64_t>::max())origin=first;}
    auto point=resolve_frame_start(file,vi,origin,input->streams[vi]->time_base,time,interrupt,end,true);
    return point?VideoTrimPoint{point->seconds,point->previous,true}:VideoTrimPoint{time,-1,false};
}

// Checkpoint metadata and bounded native-frame cache; the playback graph remains
// unchanged when no diagnostic observer is present.
struct DiagnosticData {
 struct Row {VideoStage stage;std::uint64_t count=0;int width=0,height=0;AVRational rate{0,1},sar{1,1};const char* chroma="";double first_time=0;bool interlaced=false,top=true,variable=false,seen=false,eof=false;};
 struct Image {FramePtr frame;double time=0;std::uint64_t index=0;std::size_t bytes=0;};
 struct SourceFrame {
  int width,height,format,flags;AVRational sar;AVColorRange range;AVColorSpace matrix;
  explicit SourceFrame(const AVFrame& f):width(f.width),height(f.height),format(f.format),
   flags(f.flags&(AV_FRAME_FLAG_INTERLACED|AV_FRAME_FLAG_TOP_FIELD_FIRST)),sar(f.sample_aspect_ratio),range(f.color_range),matrix(f.colorspace){}
  bool matches(const AVFrame& f)const{
   const SourceFrame other(f);
   return width==other.width&&height==other.height&&format==other.format&&flags==other.flags&&
       sar.num==other.sar.num&&sar.den==other.sar.den&&range==other.range&&matrix==other.matrix;
  }
 };
 struct Seek {
  const std::vector<Row>* reference;
  SourceFrame frame;
  SourceCadence cadence;
  double read_time,gate_time;
  std::int64_t rate_start,output_start;
 };
 std::vector<VideoStage> checkpoints;std::vector<Row> rows;std::deque<Image> cache;
 std::size_t packed_alt=0,packed_wss=0,packed_output=0;
 std::string selected="output";double duration=0,cutoff=0,source_end=0,time_offset=0;std::size_t bytes=0;DiagnosticRequest request;
 std::optional<Seek> seek;
 std::optional<SourceFrame> first_source;
 std::optional<std::int64_t> last_source_index;
 double first_source_time=0;
 std::int64_t source_count=0;
 bool stable_source=true;

 static std::optional<std::int64_t> clock_index(double time,double start,AVRational rate,AVRational tb){
  const double fps=av_q2d(rate),tick=av_q2d(tb),elapsed=time-start,index=std::round(elapsed*fps);
  // Container PTS can be rounded (e.g. milliseconds in Matroska). The grid
  // still needs to distinguish adjacent frames, and every local index must exist.
  if(!(fps>0&&tick>0&&std::abs(index)<double(1ULL<<52))||
     std::abs(elapsed-index/fps)>std::min(tick,.24/fps)+1e-6)return std::nullopt;
  return static_cast<std::int64_t>(index);
 }
 void observe_source(const AVFrame& frame,AVRational tb,AVRational rate,double trim_time,bool has_pts){
  const double time=frame.pts*av_q2d(tb);
  if(!first_source){first_source.emplace(frame);first_source_time=time;}
  const bool clean=has_pts&&frame.repeat_pict==0&&!(frame.flags&AV_FRAME_FLAG_CORRUPT)&&!frame.decode_error_flags;
  if(!seek){
   if(stable_source)stable_source=clean&&first_source->matches(frame)&&clock_index(time,first_source_time,rate,tb)==source_count;
   ++source_count;
   return;
  }
  if(!clean||!seek->frame.matches(frame))throw std::runtime_error("Unstable diagnostic source after seek");
  const auto index=clock_index(time,trim_time+seek->reference->front().first_time,rate,tb);
  if(!index)throw std::runtime_error("Uncertain diagnostic frame grid");
  if(last_source_index){
   if(*index!=*last_source_index+1)throw std::runtime_error("Discontinuous diagnostic source after seek");
  }else if(time<seek->read_time-30||time>trim_time+seek->gate_time-4/av_q2d(rate)){
   throw std::runtime_error("Diagnostic seek did not provide enough lead-in");
  }
  last_source_index=index;
 }
 void configure(const MediaSpec& spec,const SourceCadence& source,const Filter& filter,int top,bool alt){
  auto effective=effective_cadence(source,spec);auto old=std::move(rows);rows.clear();
  for(std::size_t i=0;i<checkpoints.size();++i){Row r;r.stage=checkpoints[i];auto* sink=filter.taps[i];r.width=av_buffersink_get_w(sink);r.height=av_buffersink_get_h(sink);r.sar=av_buffersink_get_sample_aspect_ratio(sink);r.rate=av_buffersink_get_frame_rate(sink);r.chroma=pixel_chroma(AVPixelFormat(av_buffersink_get_format(sink)));r.variable=r.stage.rate_kind<2&&source.vfr;
   if(r.stage.rate_kind<2){auto c=r.stage.rate_kind?effective:source;r.rate={int(c.num),int(c.den)};}rows.push_back(std::move(r));}
  if(alt){packed_alt=rows.size();Row r;r.stage={"interlace","Interlace",std::string(interlace_name(spec.interlace_filter))+(spec.interlace_filter==InterlaceFilter::Lanczos?"; phase-aligned Lanczos3 2:1 fields":"; C++ field assembly"),0,3};r.width=spec.width;r.height=spec.height-top;r.rate={int(spec.timescale),int(spec.duration)};r.sar={spec.sar_num,spec.sar_den};rows.push_back(std::move(r));}
  if(spec.wss.enabled){packed_wss=rows.size();Row r;r.stage={"wss","WSS",wss_detail(spec.wss),0,3};r.width=spec.width;r.height=spec.height;r.rate={int(spec.timescale),int(spec.duration)};r.sar={spec.sar_num,spec.sar_den};rows.push_back(std::move(r));}
  packed_output=rows.size();
  Row r;r.stage={"output","Output raster",top?"UYVY; 6 upper rows + static logo portion":"UYVY; complete raster for output",0,3};r.width=spec.width;r.height=spec.height;r.rate={int(spec.timescale),int(spec.duration)};r.sar={spec.sar_num,spec.sar_den};rows.push_back(std::move(r));
  for(std::size_t i=checkpoints.size();i<rows.size();++i)rows[i].chroma="4:2:2";
  for(auto& row:rows)for(const auto& before:old)if(row.stage.id==before.stage.id){row.count=before.count;row.seen=before.seen;row.interlaced=before.interlaced;row.top=before.top;row.first_time=before.first_time;break;}
  if(seek&&old.empty())for(std::size_t i=checkpoints.size();i<rows.size();++i)rows[i].count=seek->output_start;
  for(auto& row:rows)if(row.stage.id=="telecine"){
   row.top=spec.scan==Scan::TFF;
   if(seek&&old.empty())row.count=seek->output_start;
  }
  if(std::none_of(rows.begin(),rows.end(),[&](const Row& row){return row.stage.id==selected;}))selected="output";
 }
 void restore_telecine_pts(AVFrame& frame,std::uint64_t index,AVRational tb) const {
  // FFmpeg's restarted filter counts from its first input PTS. Rebuild the
  // original output clock, also for fractional ticks after subtitle overlays.
  frame.pts=av_rescale_q(static_cast<std::int64_t>(index),av_inv_q(rows[packed_output].rate),tb);
 }
 void accept(std::size_t n,AVFrame* frame,AVRational tb){
  auto& r=rows.at(n);
  if(r.stage.id=="telecine"){
   if(seek&&time_offset==0)restore_telecine_pts(*frame,r.count,tb);
   // The diagnostic view steps through transmitted fields, including pairs
   // formed from a single progressive picture.
   frame->flags|=AV_FRAME_FLAG_INTERLACED;
   if(r.top)frame->flags|=AV_FRAME_FLAG_TOP_FIELD_FIRST;
   else frame->flags&=~AV_FRAME_FLAG_TOP_FIELD_FIRST;
  }
  double time=frame->pts==AV_NOPTS_VALUE?(r.rate.num>0?r.count*av_q2d(av_inv_q(r.rate)):0):frame->pts*av_q2d(tb);
  if(n<checkpoints.size())time+=time_offset;
  if(time<-.000001||(cutoff>0&&time>=cutoff-0.0000001))return;
  if(seek&&time_offset==0){
   const auto& reference=*seek->reference;
   if(n>=reference.size()||r.stage.id!=reference[n].stage.id||
      av_cmp_q(r.rate,reference[n].rate)!=0||frame->pts==AV_NOPTS_VALUE)
    throw std::runtime_error("Diagnostic graph changed after seek");
   const auto index=clock_index(time,reference[n].first_time,r.rate,tb);
   if(!index||*index<0||(r.seen&&std::uint64_t(*index)!=r.count)||
      (!r.seen&&r.stage.id=="rate"&&*index!=seek->rate_start))
    throw std::runtime_error("Discontinuous diagnostic stage after seek");
   r.count=static_cast<std::uint64_t>(*index);
  }
  if(!r.seen)r.first_time=time;
  r.width=frame->width;r.height=frame->height;r.sar=frame->sample_aspect_ratio;r.chroma=pixel_chroma(AVPixelFormat(frame->format));r.interlaced=bool(frame->flags&AV_FRAME_FLAG_INTERLACED);r.top=bool(frame->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST);r.seen=true;auto index=r.count++;
  if(r.stage.id!=selected)return;
  FramePtr clone(av_frame_clone(frame));if(!clone)throw std::bad_alloc();int size=av_image_get_buffer_size(AVPixelFormat(frame->format),frame->width,frame->height,1);av_check(size,"Measure diagnostic frame");cache.push_back({std::move(clone),time,index,std::size_t(size)});bytes+=size;
  while(cache.size()>2&&(cache.size()>24||bytes>128ULL*1024*1024)){
   bool bob=request.bob&&(cache.front().frame->flags&AV_FRAME_FLAG_INTERLACED);
   auto next=std::find_if(cache.begin(),cache.end(),[&](const Image& im){return request.frame>=0?im.index>=std::uint64_t(request.frame/(bob?2:1)):im.time>=request.time;});
   auto prev=next==cache.begin()?cache.end():std::prev(next);auto victim=cache.begin();while(victim==next||victim==prev)++victim;bytes-=victim->bytes;cache.erase(victim);
  }
 }
 void packed(const MediaSpec& spec,const std::vector<std::uint8_t>& pixels,int top,AVRational sar,bool alt,const WssLine& wss){
  auto im=make_frame();im->format=AV_PIX_FMT_UYVY422;im->width=spec.width;im->height=spec.height;im->pts=std::int64_t(rows.back().count);im->sample_aspect_ratio=sar;im->color_range=AVCOL_RANGE_MPEG;im->colorspace=spec.width<=720&&spec.height<=576?AVCOL_SPC_BT470BG:AVCOL_SPC_BT709;
  if(spec.scan!=Scan::Progressive)im->flags|=AV_FRAME_FLAG_INTERLACED;
  if(spec.scan==Scan::TFF)im->flags|=AV_FRAME_FLAG_TOP_FIELD_FIRST;
  av_check(av_frame_get_buffer(im.get(),32),"Allocate diagnostic output raster");for(int y=0;y<spec.height;++y)std::memcpy(im->data[0]+y*im->linesize[0],pixels.data()+std::size_t(y)*spec.width*2,spec.width*2);
  AVRational tb{int(spec.duration),int(spec.timescale)};
  if(alt){auto field=make_frame();av_check(av_frame_ref(field.get(),im.get()),"Reference field assembly");field->height-=top;field->data[0]+=top*field->linesize[0];accept(packed_alt,field.get(),tb);}
  if(spec.wss.enabled){av_check(av_frame_make_writable(im.get()),"Prepare WSS raster row");write_wss_line(im->data[0],wss);accept(packed_wss,im.get(),tb);}
  accept(packed_output,im.get(),tb);
 }
 void finish(){for(auto& r:rows)r.eof=true;}
};

struct MediaSource::Impl {
    DiagnosticData* diagnostic=nullptr;bool diagnostic_eof=false;
    MediaSpec spec;
    MediaInfo info;
    std::function<bool()> external_cancel;
    AVFormatContext* format=nullptr;
    FormatPtr external_format,internal_audio_format;
    AVCodecContext* vdec=nullptr;
    AVCodecContext* adec=nullptr;
    int vi=-1,ai=-1;
    std::int64_t origin=0,audio_origin=0,video_fallback=0,audio_fallback=0;
    SubtitleAssets subtitle_assets;
    Filter vf,af;
    FramePtr logo_frame,last_video_frame,held_deinterlaced;AVRational held_rate{0,1};int held_tap=-1;
    struct HeldImage {FramePtr frame;std::int64_t tick;};std::deque<HeldImage> held_history;
    std::vector<std::uint8_t> logo_prefix;
    WssLine wss{};
    int video_height=0,video_top=0;
    SourceCadence cadence;
    VideoRatePlan rate_plan;
    bool cpp_fields=false,cadence_probed=false;
    std::string source_file;
    std::atomic<bool> stopped{false};
    std::thread worker;
    mutable std::mutex mutex;
    std::condition_variable changed;
    struct QueuedFrame {MediaFrame frame;std::vector<float> float_audio;};
    std::deque<QueuedFrame> ready;
    bool done=false,started=false;
    std::string error;
    std::uint64_t emitted=0;
    std::deque<std::vector<std::uint8_t>> videos;
    std::vector<std::uint8_t> field_pair; // full-sized frame holding the first temporal field

    struct Audio {std::int64_t start;FramePtr frame;std::int64_t end()const{return start+frame->nb_samples;}};
    std::deque<Audio> audios;
    bool adjust_audio=false;
    double item_gain_db=0,output_gain=1;
    std::optional<int> last_master_db;
    std::int64_t audio_through=0;
    bool video_eof=false,audio_eof=false,limited=false;
    bool filling_external_audio=false,external_trim_reached=false;
    bool audio_seek_boundary=false;
    std::deque<PacketPtr> audio_seek_packets;
    double resolved_video_read_start=-1;
    std::uint64_t limit=0;
    std::size_t pending_video_bytes=0;
    bool video_trim_reached=false,demux_eof=false,selected_video_frame=false;
    double video_content_end=0,padding_time=0,tail_anchor=0;
    bool video_flushed=false,tail_mode=false;std::uint64_t content_frames=0;
    std::uint64_t padding_index=0;

    static int interrupt(void* opaque) {
        auto* self=static_cast<Impl*>(opaque);
        return self->stopped.load() || (self->external_cancel && self->external_cancel());
    }
    Impl(const std::string& file,const MediaSpec& s,std::function<bool()> cancel,DiagnosticData* trace=nullptr):diagnostic(trace),spec(s),external_cancel(std::move(cancel)),source_file(file) {
        spec.extend_video=true;info.video_filter=video_filter(spec);
        if(spec.wss.enabled)wss=wss_line(spec.wss);
        // LGPL builds omit some filters. Report a missing dependency explicitly.
        for(const char* name:{"buffer","buffersink","fps","scale","format","setsar","pad","crop"})
            if(!avfilter_get_by_name(name))throw std::runtime_error(std::string("Required FFmpeg filter is unavailable: ")+name);
        if(s.audio)for(const char* name:{"abuffer","abuffersink","aresample","aformat"})
            if(!avfilter_get_by_name(name))throw std::runtime_error(std::string("Required FFmpeg filter is unavailable: ")+name);
        if(!s.queue_frames)throw std::invalid_argument("Media queue must not be empty");
        if(file.empty() || file.find("://")!=std::string::npos || file.rfind("pipe:",0)==0)
            throw std::invalid_argument("Only local media files are supported");
        try {
            if(!spec.logo_file.empty()){
                if(!avfilter_get_by_name("overlay"))throw std::runtime_error("Required FFmpeg filter is unavailable: overlay");
                logo_frame=spec.static_cache&&spec.static_cache->logo?FramePtr(av_frame_clone(spec.static_cache->logo.get())):load_png_logo(spec.logo_file);if(!logo_frame)throw std::bad_alloc();info.logo_width=logo_frame->width;info.logo_height=logo_frame->height;
            }
            if(spec.static_cache&&spec.static_cache->input)format=spec.static_cache->input.get();
            else{
            format=avformat_alloc_context();if(!format)throw std::bad_alloc();
            format->interrupt_callback={interrupt,this};
            AVDictionary* open_options=nullptr;
            av_dict_set(&open_options,"protocol_whitelist","file",0);
            const int opened=avformat_open_input(&format,file.c_str(),nullptr,&open_options);
            av_dict_free(&open_options);
            av_check(opened,"Open media file");
            av_check(avformat_find_stream_info(format,nullptr),"Read stream information");
            }
            format->interrupt_callback={interrupt,this};
            for(unsigned n=0;n<format->nb_streams;++n)format->streams[n]->discard=AVDISCARD_DEFAULT;
            vi=av_find_best_stream(format,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);
            av_check(vi,"Find video stream");
            if(spec.audio&&!spec.audio_file.empty())external_format=open_external_input(spec.audio_file,{interrupt,this});
            ai=spec.audio?select_audio_stream(audio_format(),spec.audio_stream,external_format?-1:vi,bool(external_format)):-1;
            auto open_decoder=[&](AVFormatContext* input,int i,AVCodecContext*& decoder) {
                const auto* codec=avcodec_find_decoder(input->streams[i]->codecpar->codec_id);
                if(!codec)throw std::runtime_error("FFmpeg has no decoder for the selected stream");
                decoder=avcodec_alloc_context3(codec);if(!decoder)throw std::bad_alloc();
                av_check(avcodec_parameters_to_context(decoder,input->streams[i]->codecpar),"Copy decoder parameters");
                decoder->pkt_timebase=input->streams[i]->time_base;
                decoder->thread_count=4;
                av_check(avcodec_open2(decoder,codec,nullptr),"Open decoder");
            };
            if(!spec.static_cache)spec.static_cache=make_static_image_cache();
            inspect_static(file,vi,*spec.static_cache,{interrupt,this});spec.still=spec.static_cache->still;info.still=spec.still;
            if(spec.still&&spec.static_cache->frame->format==AV_PIX_FMT_PAL8){
                const auto* input=spec.static_cache->frame.get();auto converted=make_frame();av_check(av_frame_copy_props(converted.get(),input),"Copy image properties");
                converted->format=AV_PIX_FMT_BGRA;converted->width=input->width;converted->height=input->height;converted->color_range=AVCOL_RANGE_JPEG;av_check(av_frame_get_buffer(converted.get(),32),"Allocate palette conversion");
                auto* scaler=sws_getContext(input->width,input->height,AV_PIX_FMT_PAL8,input->width,input->height,AV_PIX_FMT_BGRA,SWS_POINT,nullptr,nullptr,nullptr);
                if(!scaler)throw std::runtime_error("Cannot convert palette image");
                int rows=sws_scale(scaler,input->data,input->linesize,0,input->height,converted->data,converted->linesize);sws_freeContext(scaler);if(rows!=input->height)throw std::runtime_error("Incomplete palette image conversion");
                spec.static_cache->frame=std::shared_ptr<AVFrame>(converted.release(),[](AVFrame* p){av_frame_free(&p);});
            }
            if(spec.still){spec.start=spec.seek_position;spec.clip_start=0;spec.end=0;}
            if(spec.still){
                if(!spec.static_cache->input){
                    // The cached picture needs metadata, not a live demuxer or
                    // an interrupt callback referring to an expired cycle.
                    av_check(avio_closep(&format->pb),"Close cached still input");format->interrupt_callback={};
                    spec.static_cache->input=std::shared_ptr<AVFormatContext>(format,[](AVFormatContext* p){p->interrupt_callback={};avformat_close_input(&p);});
                }
                if(logo_frame&&!spec.static_cache->logo)spec.static_cache->logo=std::shared_ptr<AVFrame>(av_frame_clone(logo_frame.get()),[](AVFrame* p){av_frame_free(&p);});
            }
            if(!spec.timeline_only){
                if(ai>=0&&!external_format)internal_audio_format=open_external_input(file,{interrupt,this});
                for(unsigned n=0;n<format->nb_streams;++n)if(int(n)!=vi)format->streams[n]->discard=AVDISCARD_ALL;
                if(ai>=0)for(unsigned n=0;n<audio_format()->nb_streams;++n)if(int(n)!=ai)audio_format()->streams[n]->discard=AVDISCARD_ALL;
                if(!spec.still)open_decoder(format,vi,vdec);
                if(ai>=0)open_decoder(audio_format(),ai,adec);
            }
            if(external_format&&spec.audio_trim_samples&&ai>=0){
                const int rate=adec?adec->sample_rate:audio_format()->streams[ai]->codecpar->sample_rate;
                if(rate<=0)throw std::runtime_error("Sample Trim needs a known external audio sample rate");
                spec.audio_from/=rate;spec.audio_to/=rate;spec.audio_trim_samples=false;
            }
            const auto* vp=format->streams[vi]->codecpar;
            if(vp->color_trc==AVCOL_TRC_SMPTE2084 || vp->color_trc==AVCOL_TRC_ARIB_STD_B67)
                throw std::runtime_error("HDR input requires tone mapping. BMD Output produces SDR video.");
            info.width=vp->width;info.height=vp->height;info.video_codec=avcodec_get_name(vp->codec_id);
            const auto guessed=av_guess_frame_rate(format,format->streams[vi],nullptr);
            cadence={guessed.num,guessed.den,false,vp->field_order!=AV_FIELD_PROGRESSIVE&&vp->field_order!=AV_FIELD_UNKNOWN,vp->field_order!=AV_FIELD_BB&&vp->field_order!=AV_FIELD_TB};
            // The bounded packet probe is needed only for a potential telecine
            // source. Other rates always follow timestamp-based fps conversion.
            const auto* diagnostic_seek=diagnostic&&diagnostic->seek?&*diagnostic->seek:nullptr;
            if(diagnostic_seek){cadence=diagnostic_seek->cadence;cadence_probed=true;}
            else if(!spec.timeline_only&&!spec.still&&(diagnostic||!telecine_pattern(spec,cadence).empty())){cadence=source_cadence(nlohmann::json::parse(probe_json(file)));cadence_probed=true;}
            configure_video_policy();
            if(spec.still)format->streams[vi]->time_base={int(cadence.den),int(cadence.num)};
            const int declared_pixel=spec.still?spec.static_cache->frame->format:vp->format;
            const auto declared_range=spec.still?spec.static_cache->frame->color_range:vp->color_range;
            const auto* declared_name=av_get_pix_fmt_name(AVPixelFormat(declared_pixel));
            const bool declared_full=declared_range==AVCOL_RANGE_JPEG||(declared_range==AVCOL_RANGE_UNSPECIFIED&&declared_name&&std::string_view(declared_name).rfind("yuvj",0)==0);
            info.has_audio=ai>=0;info.audio_codec=ai>=0?avcodec_get_name(audio_format()->streams[ai]->codecpar->codec_id):"none";
            info.audio_stream=ai;
            if(ai>=0){
                const auto* audio=audio_format()->streams[ai]->codecpar;
                info.audio_channels=adec?adec->ch_layout.nb_channels:audio->ch_layout.nb_channels;
                info.audio_sample_rate=adec?adec->sample_rate:audio->sample_rate;
                const auto replay=spec.track_replaygain?track_replaygain(audio_format(),ai):std::nullopt;
                item_gain_db=spec.audio_volume_db+replay.value_or(0);
                adjust_audio=item_gain_db!=0||bool(spec.master_volume_db);
                if(replay&&!spec.timeline_only)av_log(audio_format(),AV_LOG_VERBOSE,"Track ReplayGain: %+.2f dB\n",*replay);
            }
            info.seconds=format->duration==AV_NOPTS_VALUE?0:static_cast<double>(format->duration)/AV_TIME_BASE;
            if(format->start_time!=AV_NOPTS_VALUE)origin=format->start_time;
            else {
                std::int64_t first=std::numeric_limits<std::int64_t>::max();
                for(int index:{vi,external_format?-1:ai}) if(index>=0 && format->streams[index]->start_time!=AV_NOPTS_VALUE)
                    first=std::min(first,av_rescale_q(format->streams[index]->start_time,format->streams[index]->time_base,AV_TIME_BASE_Q));
                if(first!=std::numeric_limits<std::int64_t>::max())origin=first;
            }
            audio_origin=origin;
            if(external_format){
                audio_origin=external_format->start_time==AV_NOPTS_VALUE?0:external_format->start_time;
                if(external_format->start_time==AV_NOPTS_VALUE&&ai>=0&&external_format->streams[ai]->start_time!=AV_NOPTS_VALUE)
                    audio_origin=av_rescale_q(external_format->streams[ai]->start_time,external_format->streams[ai]->time_base,AV_TIME_BASE_Q);
            }
            info.requested_start=spec.start;
            info.video_seconds=spec.still?spec.still_seconds:stream_end(format,vi,origin);
            const double video_end=spec.end>0?std::min(info.video_seconds,spec.end):info.video_seconds;
            std::optional<ResolvedFrameStart> aligned;
            if(!diagnostic_seek&&!spec.timeline_only&&!spec.still&&spec.clip_start>0){
                aligned=resolve_frame_start(file,vi,origin,format->streams[vi]->time_base,spec.clip_start,{interrupt,this});
                if(aligned&&(spec.end<=0||aligned->seconds<spec.end))spec.clip_start=aligned->seconds;
            }
            double audio_end=0;
            if(ai>=0){
                double end=stream_end(audio_format(),ai,audio_origin);
                if(external_format){if(spec.audio_to>0)end=std::min(end,spec.audio_to);double length=std::max(0.0,end-spec.audio_from);audio_end=spec.clip_start+(length>0?std::max(0.0,length+spec.audio_delay):0);}
                else{if(spec.end>0)end=std::min(end,spec.end);double length=std::max(0.0,end-spec.clip_start);audio_end=spec.clip_start+(length>0?std::max(0.0,length+spec.audio_delay):0);}
            }
            info.playback_seconds=std::max(0.0,std::max(video_end,audio_end)-spec.clip_start);
            info.audio_seconds=std::max(0.0,audio_end-spec.clip_start);
            if(spec.presentation_seconds>=0)info.playback_seconds=std::max(info.playback_seconds,spec.presentation_seconds);
            if(spec.seek_to_end){
                // Decode a small tail with the real graph. PlaybackSource will
                // retain the last complete output frame, including audio padding.
                const double lead=std::max(1.0,4.0*spec.duration/spec.timescale);
                spec.start=spec.clip_start+std::max(0.0,info.playback_seconds-lead);
            }
            if(!diagnostic_seek&&!spec.timeline_only&&!spec.still&&spec.start>0&&(spec.end<=0||spec.start<spec.end)&&
               (!spec.seek_to_end||video_end<=0||spec.start<video_end)){
                const double slack=8*std::numeric_limits<double>::epsilon()*std::max(1.0,std::abs(spec.start));
                if(!aligned||aligned->seconds+slack<spec.start)aligned=resolve_frame_start(file,vi,origin,format->streams[vi]->time_base,spec.start,{interrupt,this});
                if(aligned&&(spec.end<=0||aligned->seconds<spec.end)){
                    spec.start=aligned->seconds;spec.video_start_pts=aligned->pts;resolved_video_read_start=aligned->read_start;
                }
            }
            info.effective_start=spec.start;info.effective_clip_start=spec.clip_start;
            info.video_filter=video_filter(spec,info.height,info.width,rate_plan,nullptr,declared_pixel,declared_full);
            if(spec.timeline_only)return;
            const auto first_pts=[&](AVFormatContext* input,int i,std::int64_t base) {
                return input->streams[i]->start_time==AV_NOPTS_VALUE?
                    av_rescale_q(base,AV_TIME_BASE_Q,input->streams[i]->time_base):input->streams[i]->start_time;
            };
            video_fallback=first_pts(format,vi,origin);if(ai>=0)audio_fallback=first_pts(audio_format(),ai,audio_origin);
            audio_eof=ai<0;
            if(spec.still){video_content_end=spec.still_seconds;video_eof=true;}
            // Decode a short lead-in. MPEG-PS timestamp seeking can land after
            // an early requested frame even with BACKWARD. Near the beginning,
            // retain the initial packets instead of seeking away from them.
            const double source_start=external_format?spec.start:std::max(0.0,spec.start-std::max(0.0,spec.audio_delay));
            double read_start=std::max(0.0,source_start-seek_preroll_seconds);
            // Use the lead-in verified by the timestamp probe, including its
            // sequential fallback for coarse indexes. Audio may need an even
            // earlier start because of its configured Delay.
            if(resolved_video_read_start>=0)read_start=std::min(read_start,resolved_video_read_start);
            if(info.video_seconds>0)read_start=std::min(read_start,std::max(0.0,std::min(info.video_seconds,spec.end>0?spec.end:info.video_seconds)-seek_preroll_seconds));
            if(diagnostic_seek){
                const auto ts=origin+std::llround(diagnostic_seek->read_time*AV_TIME_BASE);
                av_check(av_seek_frame(format,vi,av_rescale_q(ts,AV_TIME_BASE_Q,format->streams[vi]->time_base),AVSEEK_FLAG_BACKWARD),"Seek diagnostic video");
            }else if(!spec.still&&read_start>0){
                const auto seek=origin+static_cast<std::int64_t>(read_start*AV_TIME_BASE);
                av_check(av_seek_frame(format,-1,seek,AVSEEK_FLAG_BACKWARD),"Seek source");

            }
            if(ai>=0){
                const double audio_start=external_format?std::max(spec.audio_from,external_audio_base()-spec.audio_delay):std::max(spec.clip_start,spec.start-spec.audio_delay);
                const double total=stream_end(audio_format(),ai,audio_origin);
                if((total>0&&audio_start>=total)||((external_format?spec.audio_to:spec.end)>0&&audio_start>=(external_format?spec.audio_to:spec.end)))audio_eof=true;
                else if(audio_start>seek_preroll_seconds){
                    const auto seek=audio_origin+static_cast<std::int64_t>((audio_start-seek_preroll_seconds)*AV_TIME_BASE);
                    auto* input=audio_format();
                    int result=AVERROR(ENOSYS);
                    // Matroska Cues frequently index video only. Use that
                    // index to reach the same time in the audio demuxer.
                    if(internal_audio_format&&std::string_view(input->iformat->name)=="matroska,webm"&&
                       unsigned(vi)<input->nb_streams&&input->streams[vi]->codecpar->codec_type==AVMEDIA_TYPE_VIDEO){
                        auto* video=input->streams[vi];
                        const auto discard=video->discard;
                        video->discard=AVDISCARD_DEFAULT;
                        result=av_seek_frame(input,vi,av_rescale_q(seek,AV_TIME_BASE_Q,video->time_base),AVSEEK_FLAG_BACKWARD);
                        video->discard=discard;
                        if(result>=0)av_log(input,AV_LOG_DEBUG,"Embedded audio seek: video stream %d at %.3f seconds\n",vi,double(seek-audio_origin)/AV_TIME_BASE);
                    }
                    if(result<0&&result!=AVERROR_EXIT&&!interrupt(this))result=av_seek_frame(input,-1,seek,AVSEEK_FLAG_BACKWARD);
                    av_check(result,"Seek audio");
                    if(adec->codec_id==AV_CODEC_ID_MP3&&std::string_view(input->iformat->name)=="avi")
                        sync_avi_mp3(audio_start);
                    else audio_seek_boundary=true;
                }
            }
            if(spec.seconds)limit=frame_count(spec.seconds,spec.duration,spec.timescale);
            if(diagnostic){diagnostic->duration=std::max(0.0,info.playback_seconds-(spec.start-spec.clip_start));diagnostic->cutoff=spec.still?diagnostic->duration:0;limit=0;}
        }catch(...) {cleanup();throw;}
    }
    ~Impl(){cancel();if(worker.joinable())worker.join();cleanup();}
    AVFormatContext* audio_format()const{return external_format?external_format.get():internal_audio_format?internal_audio_format.get():format;}
    double external_audio_base()const{return spec.audio_from+std::max(0.0,spec.start-spec.clip_start);}
    void cleanup(){avcodec_free_context(&vdec);avcodec_free_context(&adec);if(spec.static_cache&&spec.static_cache->input.get()==format)format=nullptr;else avformat_close_input(&format);external_format.reset();internal_audio_format.reset();}
    void cancel(){stopped=true;changed.notify_all();}
    void normalize(AVFrame* frame,bool video) {
        if(video) {
            if(frame->color_trc==AVCOL_TRC_SMPTE2084 || frame->color_trc==AVCOL_TRC_ARIB_STD_B67)
                throw std::runtime_error("HDR input requires tone mapping");
            if(frame->colorspace==AVCOL_SPC_UNSPECIFIED) {
                const auto declared=format->streams[vi]->codecpar->color_space;
                frame->colorspace=declared!=AVCOL_SPC_UNSPECIFIED?declared:
                    frame->width<=720&&frame->height<=576?AVCOL_SPC_BT470BG:AVCOL_SPC_BT709;
            }
        }
        const int stream=video?vi:ai;
        auto* input=video?format:audio_format();
        auto& fallback=video?video_fallback:audio_fallback;
        auto pts=frame->best_effort_timestamp;
        if(pts==AV_NOPTS_VALUE)pts=frame->pts;
        const bool has_pts=pts!=AV_NOPTS_VALUE;
        if(!has_pts)pts=fallback;
        auto step=std::int64_t(1);
        if(video) {
            const auto rate=av_guess_frame_rate(format,format->streams[vi],nullptr);
            if(rate.num>0 && rate.den>0)step=av_rescale_q(1,av_inv_q(rate),format->streams[vi]->time_base);
        } else if(frame->sample_rate>0)
            step=av_rescale_q(frame->nb_samples,AVRational{1,frame->sample_rate},input->streams[ai]->time_base);
        fallback=pts+std::max<std::int64_t>(1,step);
        const auto offset=av_rescale_q(video?origin:audio_origin,AV_TIME_BASE_Q,input->streams[stream]->time_base);
        frame->pts=pts-offset;
        if(video&&diagnostic){
            const auto tb=input->streams[stream]->time_base;
            // The decoder may flush a reference frame beyond Trim To while
            // B-frames outside the interval were never read from the demuxer.
            if(spec.end<=0||frame->pts*av_q2d(tb)<spec.end-1e-9)
                diagnostic->observe_source(*frame,tb,{int(cadence.num),int(cadence.den)},spec.start,has_pts);
            double end=(frame->pts+(frame->duration>0?frame->duration:std::max<std::int64_t>(1,step)))*av_q2d(tb)-spec.start;diagnostic->source_end=std::max(diagnostic->source_end,end);
        }
    }
    void configure_video_policy() {
        if(spec.still){
            const bool source_i=spec.static_cache&&spec.static_cache->frame&&(spec.static_cache->frame->flags&AV_FRAME_FLAG_INTERLACED);
            cadence={spec.timescale*(spec.scan!=Scan::Progressive&&!source_i?2:1),spec.duration,false,source_i,!source_i||bool(spec.static_cache->frame->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST)};
        }
        rate_plan=video_rate_plan(spec,cadence);if(spec.still)rate_plan.telecine.clear();if(!tail_mode)info.telecine_pattern=rate_plan.telecine;
        cpp_fields=spec.scan!=Scan::Progressive&&!rate_plan.preserve_interlaced&&info.telecine_pattern.empty()&&packed_interlace(spec.interlace_filter);
        const char* required=spec.scan!=Scan::Progressive&&rate_plan.preserve_interlaced?"fieldorder":!info.telecine_pattern.empty()?"telecine":spec.scan!=Scan::Progressive&&!cpp_fields?"interlace":nullptr;
        if(required&&!avfilter_get_by_name(required))throw std::runtime_error(std::string("Required FFmpeg filter is unavailable: ")+required+". Use a complete FFmpeg 6.1.1 build containing this filter.");
        if(rate_plan.source_interlaced||spec.deinterlace=="bwdif"||spec.deinterlace=="yadif"||spec.deinterlace=="estdif"||spec.deinterlace=="w3fdif-simple"||spec.deinterlace=="w3fdif-complex"||spec.deinterlace=="weave-psf")
            for(auto name:deinterlace_dependencies(spec))if(!avfilter_get_by_name(name))throw std::runtime_error(std::string("Required FFmpeg filter is unavailable: ")+name);
    }
    void init_video(AVFrame* frame) {
        auto video_spec=spec;if(tail_mode){video_spec.start=tail_anchor;video_spec.end=0;video_spec.video_start_pts=std::llround(tail_anchor*AV_TIME_BASE);}
        const bool frozen=tail_mode&&bool(held_deinterlaced);
        if(frozen){video_spec.frozen_deinterlace=spec.deinterlace;video_spec.deinterlace="off";video_spec.input_scan=spec.input_scan=="auto"?"auto":"prog";}

        // An actual interlaced frame must not be mistaken for progressive film.
        if(frame->flags&AV_FRAME_FLAG_INTERLACED){
            cadence.interlaced=true;cadence.top_first=bool(frame->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST);
            if(!cadence_probed&&!telecine_pattern(spec,cadence).empty()){
                cadence=source_cadence(nlohmann::json::parse(probe_json(source_file)));cadence.interlaced=true;cadence_probed=true;
            }
        }
        configure_video_policy();
        auto graph_plan=rate_plan;auto graph_source=cadence;
        if(frozen){graph_plan.source_interlaced=graph_plan.preserve_interlaced=false;graph_source=effective_cadence(cadence,spec);graph_source.interlaced=false;}
        const auto pixel=AVPixelFormat(frame->format);
        const auto* input_pixel=av_pix_fmt_desc_get(pixel);
        video_spec.still_alpha=spec.still&&input_pixel&&(input_pixel->flags&AV_PIX_FMT_FLAG_ALPHA);
        video_spec.still_alpha_high=input_pixel&&input_pixel->comp[0].depth>8;
        if(has_crop(video_spec))align_crop(video_spec,pixel_grid(crop_input_format(pixel,video_spec,graph_plan)));
        const auto input_height=deinterlaced_height(video_spec,frame->height,graph_plan.source_interlaced);
        const auto layout=video_layout(video_spec,input_height);video_height=layout.height;video_top=layout.top;
        auto subtitle_layout=layout;
        if(video_spec.subtitle_sar_num>0){
            auto subtitle_spec=video_spec;subtitle_spec.resize="lanczos";
            subtitle_spec.sar_num=video_spec.subtitle_sar_num;subtitle_spec.sar_den=video_spec.subtitle_sar_den;
            subtitle_layout=video_layout(subtitle_spec,input_height);
        }
        prepare_subtitle_nodes(source_file,video_spec,origin,layout.width,layout.height,subtitle_layout.sar_num,subtitle_layout.sar_den,subtitle_assets,{interrupt,this});
        if(video_spec.still_alpha&&!avfilter_get_by_name("premultiply"))throw std::runtime_error("Required FFmpeg filter is unavailable: premultiply");
        const auto* pixel_name=av_get_pix_fmt_name(AVPixelFormat(frame->format));
        const bool full_range=frame->color_range==AVCOL_RANGE_JPEG||(frame->color_range==AVCOL_RANGE_UNSPECIFIED&&pixel_name&&std::string(pixel_name).rfind("yuvj",0)==0);
        std::vector<VideoStage> capture_stages;auto* stages=diagnostic?&diagnostic->checkpoints:&capture_stages;
        const bool capture=!spec.still&&!tail_mode&&rate_plan.source_interlaced&&spec.deinterlace!="off";
        const auto rate_start=diagnostic&&diagnostic->seek&&!tail_mode?diagnostic->seek->rate_start:-1;
        auto chain=video_filter_chain(video_spec,frame->height,frame->width,graph_plan,diagnostic||capture?stages:nullptr,frame->format,full_range,rate_start);
        const auto tb=tail_mode?AV_TIME_BASE_Q:format->streams[vi]->time_base;
        auto sar=frame->sample_aspect_ratio;
        if(sar.num<=0 || sar.den<=0)sar=av_guess_sample_aspect_ratio(format,format->streams[vi],frame);
        if(sar.num<=0 || sar.den<=0)sar=AVRational{1,1};
        const auto rate=spec.still?AVRational{int(cadence.num),int(cadence.den)}:av_guess_frame_rate(format,format->streams[vi],nullptr);
        std::ostringstream args;
        args << "video_size=" << frame->width << 'x' << frame->height << ":pix_fmt=" << frame->format
             << ":time_base=" << tb.num << '/' << tb.den << ":pixel_aspect=" << sar.num << '/' << sar.den;
        if(rate.num>0 && rate.den>0)args << ":frame_rate=" << rate.num << '/' << rate.den;
        // Newer libavfilter versions negotiate color metadata on the buffer source.
        // Set it before graph configuration when those options are available.
        // FFmpeg 6.1.1 has no such source options and needs no extra arguments.
        const AVClass* buffer_class=avfilter_get_by_name("buffer")->priv_class;
        if(buffer_class && av_opt_find(&buffer_class,"colorspace",nullptr,0,AV_OPT_SEARCH_FAKE_OBJ))
            args << ":colorspace=" << static_cast<int>(frame->colorspace);
        if(buffer_class && av_opt_find(&buffer_class,"range",nullptr,0,AV_OPT_SEARCH_FAKE_OBJ))
            args << ":range=" << static_cast<int>(frame->color_range);
        if(!tail_mode)info.video_filter=chain;
        std::vector<VideoStage> taps=diagnostic?diagnostic->checkpoints:std::vector<VideoStage>{};held_tap=-1;
        if(capture)for(std::size_t i=0;i<stages->size();++i)if((*stages)[i].id=="deinterlace"){
            if(diagnostic)held_tap=int(i);else{taps.push_back((*stages)[i]);held_tap=0;}break;
        }
        vf.create("buffer","buffersink",args.str(),chain,logo_frame?logo_buffer_args(logo_frame.get()):std::string(),taps,subtitle_assets.nodes);
        if(diagnostic)diagnostic->configure(video_spec,graph_source,vf,video_top,cpp_fields);
        if(logo_frame){
            av_check(av_buffersrc_add_frame_flags(vf.logo_input,logo_frame.get(),AV_BUFFERSRC_FLAG_KEEP_REF),"Feed static Logo PNG");
            av_check(av_buffersrc_add_frame_flags(vf.logo_input,nullptr,0),"Finish static Logo PNG");
            init_logo_prefix();
        }
    }
    void init_logo_prefix() {
        if(!video_top||spec.logo_y>=video_top)return;
        // The reserved six NTSC lines are appended after field filtering, as
        // before. Render their static PNG portion once over legal-range black.
        // Coordinates still refer to the FULL output raster, including row 0.
        Filter header;std::ostringstream args;
        args<<"video_size="<<spec.width<<'x'<<video_top<<":pix_fmt="<<AV_PIX_FMT_UYVY422<<":time_base=1/25:pixel_aspect=1/1";
        header.create("buffer","buffersink",args.str(),"[in]format=yuv422p[base];"+logo_overlay_chain(spec,0)+"format=uyvy422[out]",logo_buffer_args(logo_frame.get()));
        av_check(av_buffersrc_add_frame_flags(header.logo_input,logo_frame.get(),AV_BUFFERSRC_FLAG_KEEP_REF),"Feed NTSC header Logo PNG");
        av_check(av_buffersrc_add_frame_flags(header.logo_input,nullptr,0),"Finish NTSC header Logo PNG");
        auto black=make_frame();black->format=AV_PIX_FMT_UYVY422;black->width=spec.width;black->height=video_top;black->pts=0;
        av_check(av_frame_get_buffer(black.get(),32),"Allocate NTSC logo header");
        for(int y=0;y<video_top;++y)for(int x=0;x<spec.width*2;x+=4){auto* row=black->data[0]+y*black->linesize[0];row[x]=128;row[x+1]=16;row[x+2]=128;row[x+3]=16;}
        av_check(av_buffersrc_add_frame_flags(header.input,black.get(),AV_BUFFERSRC_FLAG_KEEP_REF),"Feed NTSC logo header");
        av_check(av_buffersrc_add_frame_flags(header.input,nullptr,0),"Finish NTSC logo header");
        auto result=make_frame();av_check(av_buffersink_get_frame(header.output,result.get()),"Render NTSC logo header");
        const auto row_bytes=static_cast<std::size_t>(spec.width)*2;logo_prefix.resize(row_bytes*video_top);
        for(int y=0;y<video_top;++y)std::memcpy(logo_prefix.data()+y*row_bytes,result->data[0]+y*result->linesize[0],row_bytes);
    }
    void init_audio(AVFrame* frame) {
        if(frame->ch_layout.nb_channels<=0)throw std::runtime_error("Missing audio channel layout");
        if(frame->ch_layout.order==AV_CHANNEL_ORDER_UNSPEC) {
            const int channels=frame->ch_layout.nb_channels;
            av_channel_layout_uninit(&frame->ch_layout);av_channel_layout_default(&frame->ch_layout,channels);
        }
        char layout[256]={};av_check(av_channel_layout_describe(&frame->ch_layout,layout,sizeof(layout)),"Describe audio layout");
        const auto tb=audio_format()->streams[ai]->time_base;
        std::ostringstream args;
        args << "time_base=" << tb.num << '/' << tb.den << ":sample_rate=" << frame->sample_rate
             << ":sample_fmt=" << av_get_sample_fmt_name(static_cast<AVSampleFormat>(frame->format)) << ":channel_layout=" << layout;
        std::ostringstream chain;chain<<std::setprecision(17);
        const double base=external_format?external_audio_base():spec.start;
        chain << "atrim=start=" << (external_format?std::max(spec.audio_from,base-spec.audio_delay):std::max(spec.clip_start,spec.start-spec.audio_delay));
        if(external_format){if(spec.audio_to>0)chain<<":end="<<spec.audio_to;}
        else if(spec.end>0)chain << ":end=" << spec.end;
        chain << ",asetpts=PTS-" << base << "/TB+" << spec.audio_delay << "/TB,";
        if(adjust_audio)chain << "aformat=sample_fmts=flt,";
        if(frame->ch_layout.nb_channels==1)chain << "pan=stereo|c0=c0|c1=c0,";
        else if(spec.mixing=="mono")chain << "aresample=out_chlayout=mono,pan=stereo|c0=c0|c1=c0,";
        else if(spec.mixing=="front")chain << "pan=stereo|FL=FL|FR=FR,";
        chain << "aresample=48000:async=1:first_pts=0:out_chlayout=stereo";
        if(spec.mixing=="dolby"||spec.mixing=="dplii")chain << ":matrix_encoding=" << spec.mixing;
        chain << ",aformat=sample_fmts=" << (adjust_audio?"flt":"s16") << ":sample_rates=48000:channel_layouts=stereo";
        af.create("abuffer","abuffersink",args.str(),chain.str());
    }
    bool enqueue(QueuedFrame frame,bool last) {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock,[&]{return stopped.load() || ready.size()<spec.queue_frames;});
        if(stopped)return false;
        ready.push_back(std::move(frame));++emitted;
        if(last)done=true;
        lock.unlock();changed.notify_all();return true;
    }
    std::int64_t sample_boundary(std::uint64_t frame)const{
        if(frame>std::numeric_limits<std::uint64_t>::max()-spec.output_frame_base)throw std::overflow_error("Audio frame index overflow");
        return audio_boundary(spec.output_frame_base+frame,spec.duration,spec.timescale)-audio_boundary(spec.output_frame_base,spec.duration,spec.timescale);
    }
    void emit() {
        if(filling_external_audio)return;
        while(!videos.empty() && !stopped && !limited) {
            std::uint64_t index;
            {std::lock_guard<std::mutex> lock(mutex);index=emitted;}
            const auto begin=sample_boundary(index);
            const auto end=sample_boundary(index+1);
            if(info.has_audio&&!audio_eof&&audio_through<end)fill_external_audio(end);
            if(video_eof&&audio_eof){
                double final_time=std::max(spec.still?std::max(0.0,video_content_end-spec.start):double(content_frames)*spec.duration/spec.timescale,double(audio_through)/48000);

                // A coarse (e.g. 1 ms Matroska) timestamp grid can shift the
                // resampler's last sample fractionally past an exact boundary.
                // Do not add a whole output frame solely for sub-tick noise.
                const double epsilon=ai>=0?std::max(1e-9,std::min(.001,av_q2d(audio_format()->streams[ai]->time_base))):1e-9;
                if(double(index)*spec.duration/spec.timescale>=final_time-epsilon){limited=true;return;}
            }
            if(stopped||limited)return;
            if(info.has_audio && !audio_eof && audio_through<end)return;
            QueuedFrame queued;
            auto& out=queued.frame;out.index=index;out.position=spec.start+double(index+1)*spec.duration/spec.timescale;out.video=std::move(videos.front());videos.pop_front();pending_video_bytes-=out.video.size();
            if(spec.audio) {
                const auto count=static_cast<std::size_t>(end-begin)*2;
                const std::size_t stride=2*(adjust_audio?sizeof(float):sizeof(std::int16_t));
                if(adjust_audio)queued.float_audio.resize(count);else out.audio.resize(count);
                auto* dest=adjust_audio?reinterpret_cast<unsigned char*>(queued.float_audio.data()):reinterpret_cast<unsigned char*>(out.audio.data());
                for(const auto& audio:audios) {
                    const auto a=std::max(begin,audio.start),b=std::min(end,audio.end());
                    if(b>a)std::memcpy(dest+static_cast<std::size_t>(a-begin)*stride,
                        audio.frame->data[0]+static_cast<std::size_t>(a-audio.start)*stride,static_cast<std::size_t>(b-a)*stride);
                }
                while(!audios.empty()&&audios.front().end()<=end)audios.pop_front();
            }
            limited=limit && index+1>=limit;
            const bool last=limited;
            if(!enqueue(std::move(queued),last))return;
        }
    }

    void render_gain(const std::vector<float>& samples,std::vector<std::int16_t>& pcm) {
        if(samples.empty())return;
        const int master=spec.master_volume_db?std::clamp(spec.master_volume_db(),min_volume_db,0):0;
        const double previous=output_gain;
        const bool changed=last_master_db&&*last_master_db!=master;
        if(!last_master_db||changed){
            // Bound the exponent for malformed/extreme tags, keeping ordinary gains unchanged.
            output_gain=std::pow(10.0,std::clamp((item_gain_db+master)/20.0,-100.0,100.0));
            last_master_db=master;
        }
        // At 48 kHz, a 240-sample ramp smooths a live change over at most 5 ms.
        const auto ramp=changed?std::min<std::size_t>(240,samples.size()/2):0;
        pcm.resize(samples.size());
        for(std::size_t i=0;i<samples.size()/2;++i){
            const double gain=(i<ramp?previous+(output_gain-previous)*double(i+1)/ramp:output_gain)*32768.0;
            for(std::size_t c=0;c<2;++c){
                const double sample=double(samples[i*2+c])*gain;
                pcm[i*2+c]=static_cast<std::int16_t>(std::lrint(std::clamp(std::isnan(sample)?0.0:sample,-32768.0,32767.0)));
            }
        }
    }
    void black_prefix(std::vector<std::uint8_t>& pixels,std::size_t row_bytes) const {
        // Added after filtering/field assembly: the six reserved rows must stay
        // legal-range black, including their boundary with the picture.
        for(std::size_t x=0;x<row_bytes*video_top;x+=4){pixels[x]=128;pixels[x+1]=16;pixels[x+2]=128;pixels[x+3]=16;}
        if(!logo_prefix.empty())std::memcpy(pixels.data(),logo_prefix.data(),logo_prefix.size());
    }
    void cache_deinterlaced(AVFrame* frame,AVFilterContext* sink){
        const AVRational clock{int(spec.duration),int(spec.timescale*(spec.scan==Scan::Progressive?1:2))};
        auto copy=FramePtr(av_frame_clone(frame));if(!copy)throw std::bad_alloc();
        held_rate=av_buffersink_get_frame_rate(sink);
        held_history.push_back({std::move(copy),av_rescale_q(frame->pts,av_buffersink_get_time_base(sink),clock)});
        while(held_history.size()>8)held_history.pop_front();
    }
    void select_held(AVFrame* output){
        if(tail_mode||held_history.empty())return;
        const AVRational clock{int(spec.duration),int(spec.timescale*(spec.scan==Scan::Progressive?1:2))};
        auto tick=av_rescale_q(output->pts,av_buffersink_get_time_base(vf.output),clock);
        if(spec.scan!=Scan::Progressive&&!cpp_fields)++tick;
        for(auto it=held_history.rbegin();it!=held_history.rend();++it)if(it->tick<=tick){
            held_deinterlaced=FramePtr(av_frame_clone(it->frame.get()));if(!held_deinterlaced)throw std::bad_alloc();break;
        }
    }
    void drain_filter(bool video) {
        if(video&&diagnostic){auto tap=make_frame();for(std::size_t i=0;i<vf.taps.size();++i)for(;;){
            int code=av_buffersink_get_frame(vf.taps[i],tap.get());if(code==AVERROR_EOF){diagnostic->rows[i].eof=true;break;}if(code==AVERROR(EAGAIN))break;
            av_check(code,"Receive diagnostic checkpoint");if(int(i)==held_tap)cache_deinterlaced(tap.get(),vf.taps[i]);diagnostic->accept(i,tap.get(),av_buffersink_get_time_base(vf.taps[i]));av_frame_unref(tap.get());}}
        if(video&&!diagnostic&&held_tap>=0){
            auto tap=make_frame();for(;;){int code=av_buffersink_get_frame(vf.taps[held_tap],tap.get());if(code==AVERROR_EOF||code==AVERROR(EAGAIN))break;av_check(code,"Receive held deinterlace picture");
                cache_deinterlaced(tap.get(),vf.taps[held_tap]);av_frame_unref(tap.get());}
        }
        auto& filter=video?vf:af;
        auto frame=make_frame();
        for(;;) {
            const int result=av_buffersink_get_frame(filter.output,frame.get());
            if(result==AVERROR(EAGAIN)||result==AVERROR_EOF){if(video&&diagnostic&&result==AVERROR_EOF){diagnostic_eof=true;diagnostic->finish();}return;}
            av_check(result,"Receive filtered frame");
            if(video) {
                if(diagnostic&&diagnostic->seek&&!tail_mode&&!rate_plan.telecine.empty())
                    diagnostic->restore_telecine_pts(*frame,diagnostic->rows[diagnostic->packed_output].count,av_buffersink_get_time_base(filter.output));
                select_held(frame.get());
                if(frame->format!=AV_PIX_FMT_UYVY422 || frame->width!=spec.width || frame->height!=video_height)
                    throw std::runtime_error("Unexpected filtered video format");
                const std::size_t row_bytes=static_cast<std::size_t>(spec.width)*2;
                std::vector<std::uint8_t> pixels;
                if(!cpp_fields) {
                    pixels.resize(row_bytes*spec.height);
                    black_prefix(pixels,row_bytes);
                    for(int y=0;y<video_height;++y)std::memcpy(pixels.data()+static_cast<std::size_t>(y+video_top)*row_bytes,
                        frame->data[0]+static_cast<std::ptrdiff_t>(y)*frame->linesize[0],row_bytes);
                } else {
                    // FFmpeg supplies full-height progressive samples at the field rate.
                    // Select alternating rows from two consecutive temporal samples.
                    const bool first=field_pair.empty();
                    if(first){field_pair.resize(row_bytes*spec.height);black_prefix(field_pair,row_bytes);}
                    const int first_parity=spec.scan==Scan::TFF?0:1;
                    const int parity=first?first_parity:1-first_parity;
                    for(int y=parity;y<video_height;y+=2) {
                        if(spec.interlace_filter==InterlaceFilter::Lanczos){
                            lanczos_vlpf_row(field_pair.data()+std::size_t(y+video_top)*row_bytes,
                                             frame->data[0],frame->linesize[0],video_height,y,row_bytes);
                            continue;
                        }
                        const auto* current=frame->data[0]+static_cast<std::ptrdiff_t>(y)*frame->linesize[0];
                        const auto* above=frame->data[0]+static_cast<std::ptrdiff_t>(std::max(0,y-1))*frame->linesize[0];
                        const auto* below=frame->data[0]+static_cast<std::ptrdiff_t>(std::min(video_height-1,y+1))*frame->linesize[0];
                        auto* out=field_pair.data()+static_cast<std::size_t>(y+video_top)*row_bytes;
                        // Vertical [1,2,1]/4 low-pass suppresses single-line twitter.
                        // UYVY is 4:2:2: each byte column has the same component on adjacent rows.
                        for(std::size_t x=0;x<row_bytes;++x)
                            out[x]=static_cast<std::uint8_t>((above[x]+2U*current[x]+below[x]+2U)/4U);
                    }
                    if(first){av_frame_unref(frame.get());continue;}
                    pixels.swap(field_pair);
                }
                if(diagnostic){diagnostic->packed(spec,pixels,video_top,frame->sample_aspect_ratio,cpp_fields,wss);av_frame_unref(frame.get());continue;}
                if(spec.wss.enabled)write_wss_line(pixels.data(),wss);
                pending_video_bytes+=pixels.size();
                if(pending_video_bytes>256ULL*1024*1024)throw std::runtime_error("Audio/video packet separation exceeds the pending-video buffer limit");
                videos.push_back(std::move(pixels));
            } else {
                if(frame->format!=(adjust_audio?AV_SAMPLE_FMT_FLT:AV_SAMPLE_FMT_S16)||frame->ch_layout.nb_channels!=2||frame->sample_rate!=48000)
                    throw std::runtime_error("Unexpected filtered audio format");
                auto pts=frame->pts;
                if(pts==AV_NOPTS_VALUE)pts=audio_through;
                else pts=av_rescale_q(pts,av_buffersink_get_time_base(filter.output),AVRational{1,48000});
                auto samples=make_frame();av_frame_move_ref(samples.get(),frame.get());
                audio_through=std::max(audio_through,pts+samples->nb_samples);
                audios.push_back({pts,std::move(samples)});
                std::int64_t consumed;
                {std::lock_guard<std::mutex> lock(mutex);consumed=sample_boundary(emitted);}
                // The first external packet may make aresample materialize the
                // configured leading silence. Keep that bounded delay separate
                // from the usual packet-separation allowance.
                const auto allowance=static_cast<std::int64_t>((60.0+std::max(0.0,spec.audio_delay))*48000);
                if(audio_through-consumed>allowance)throw std::runtime_error("Audio/video packet separation exceeds the pending-audio buffer limit");
            }
            av_frame_unref(frame.get());emit();
            if(stopped || limited)return;
        }
    }
    void drain_decoder(bool video) {
        auto* decoder=video?vdec:adec;
        auto frame=make_frame();
        for(;;) {
            const int result=avcodec_receive_frame(decoder,frame.get());
            if(result==AVERROR(EAGAIN) || result==AVERROR_EOF)return;
            av_check(result,"Decode media frame");normalize(frame.get(),video);
            if(!video&&(external_format?spec.audio_to:spec.end)>0&&frame->sample_rate>0){
                const auto time=frame->pts*av_q2d(audio_format()->streams[ai]->time_base)+double(frame->nb_samples)/frame->sample_rate;
                if(time>=(external_format?spec.audio_to:spec.end))external_trim_reached=true;
            }
            if(video){
                const auto tb=format->streams[vi]->time_base;const double time=frame->pts*av_q2d(tb);
                if(spec.end>0&&time>=spec.end-1e-9){video_trim_reached=true;av_frame_unref(frame.get());continue;}
                if(time>=spec.start-1e-9)selected_video_frame=true;
                const auto guessed=av_guess_frame_rate(format,format->streams[vi],nullptr);
                const double step=frame->duration>0?frame->duration*av_q2d(tb):guessed.num>0?av_q2d(av_inv_q(guessed)):double(spec.duration)/spec.timescale;
                video_content_end=std::max(video_content_end,spec.end>0?std::min(spec.end,time+step):time+step);
                last_video_frame=FramePtr(av_frame_clone(frame.get()));if(!last_video_frame)throw std::bad_alloc();
            }
            auto& filter=video?vf:af;
            if(!filter.graph) {if(video)init_video(frame.get());else init_audio(frame.get());}
            av_check(av_buffersrc_add_frame_flags(filter.input,frame.get(),AV_BUFFERSRC_FLAG_KEEP_REF),"Feed FFmpeg filters");
            av_frame_unref(frame.get());drain_filter(video);
            if(stopped||limited||(external_cancel&&external_cancel()))return;
        }
    }
    void send(AVPacket* packet,bool video) {
        auto* decoder=video?vdec:adec;
        const bool boundary=!video&&packet&&audio_seek_boundary;
        if(!video&&packet)audio_seek_boundary=false;
        int result=avcodec_send_packet(decoder,packet);
        if(result==AVERROR(EAGAIN)){drain_decoder(video);result=avcodec_send_packet(decoder,packet);}
        // The demux parser may expose a tail of an AC-3/MP2 frame as its first
        // packet after timestamp seeking. It is consumed but not decodable.
        // Tolerate only INVALIDDATA on that single audio packet, not subsequent
        // corruption, video errors, failed seeks or decoder/resource failures.
        if(boundary&&result==AVERROR_INVALIDDATA){
            av_log(decoder,AV_LOG_WARNING,"Skipping incomplete first audio packet after seek (%s, %d bytes)\n",avcodec_get_name(decoder->codec_id),packet->size);
            return;
        }
        if(result!=AVERROR_EOF)av_check(result,video?"Feed video decoder":"Feed audio decoder");
        drain_decoder(video);
    }
    void sync_avi_mp3(double audio_start) {
        auto* input=audio_format();
        const auto time_base=input->streams[ai]->time_base;
        const auto target=av_rescale_q(audio_origin+std::llround(audio_start*AV_TIME_BASE),AV_TIME_BASE_Q,time_base);
        int discarded=0;
        bool synchronized=false;
        for(int i=0;i<128;++i) {
            PacketPtr packet(av_packet_alloc());
            if(!packet)throw std::bad_alloc();
            const int result=av_read_frame(input,packet.get());
            if(result==AVERROR_EOF){
                synchronized=!discarded||!audio_seek_packets.empty();
                break;
            }
            av_check(result,"Read AVI MP3 seek preroll");
            if(packet->stream_index!=ai)continue;
            if(complete_mp3_frame(*packet,adec->sample_rate)) {
                audio_seek_packets.push_back(std::move(packet));
                if(audio_seek_packets.size()==2){
                    synchronized=true;
                    break;
                }
                continue;
            }
            // AVI index entries can point inside a frame. Drop only the
            // unsynchronized prefix before the requested audio position.
            const auto pts=packet->pts!=AV_NOPTS_VALUE?packet->pts:packet->dts;
            if(pts==AV_NOPTS_VALUE||pts>=target)
                throw std::runtime_error("Cannot synchronize AVI MP3 audio before the requested position");
            discarded+=1+static_cast<int>(audio_seek_packets.size());
            audio_seek_packets.clear();
        }
        if(!synchronized)throw std::runtime_error("Cannot synchronize AVI MP3 audio after seek");
        if(discarded)av_log(input,AV_LOG_WARNING,"AVI MP3 seek: resynchronized after discarding %d preroll packet(s)\n",discarded);
    }
    void fill_external_audio(std::int64_t through) {
        // Pull only as far as the pending video interval. Independent demuxing
        // cannot make video pile up while waiting for a packet in another file.
        filling_external_audio=true;
        struct Guard{bool& value;~Guard(){value=false;}}guard{filling_external_audio};
        PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();
        while(!stopped&&!limited&&!audio_eof&&audio_through<through){
            int result=0;
            if(external_trim_reached)result=AVERROR_EOF;
            else if(audio_seek_packets.empty())result=av_read_frame(audio_format(),packet.get());
            else {
                av_packet_move_ref(packet.get(),audio_seek_packets.front().get());
                audio_seek_packets.pop_front();
            }
            if(result==AVERROR_EOF){
                send(nullptr,false);
                if(af.graph){av_check(av_buffersrc_add_frame_flags(af.input,nullptr,0),"Flush external audio filters");drain_filter(false);}
                audio_eof=true;break;
            }
            av_check(result,"Read external audio packet");
            if(packet->stream_index==ai)send(packet.get(),false);
            av_packet_unref(packet.get());
        }
    }
    void finish_video(){
        if(video_flushed||spec.still)return;
        send(nullptr,true);
        if(vf.graph){av_check(av_buffersrc_add_frame_flags(vf.input,nullptr,0),"Flush finite video filters");drain_filter(true);}
        field_pair.clear();video_flushed=true;video_eof=true;
        if(!held_deinterlaced&&!held_history.empty()){held_deinterlaced=FramePtr(av_frame_clone(held_history.back().frame.get()));if(!held_deinterlaced)throw std::bad_alloc();}
        content_frames=diagnostic&&!diagnostic->rows.empty()?diagnostic->rows.back().count:emitted;
        tail_anchor=spec.start+double(content_frames)*spec.duration/spec.timescale;
        if(diagnostic){
            const double audio=std::max(0.0,spec.presentation_seconds-(spec.start-spec.clip_start));
            diagnostic->duration=std::max(double(content_frames)*spec.duration/spec.timescale,audio);diagnostic->cutoff=diagnostic->duration;
        }
    }
    bool tail_needed(){
        if(diagnostic)return tail_anchor<spec.start+diagnostic->duration-1e-9;
        const auto through=sample_boundary(emitted+1);
        if(info.has_audio&&!audio_eof&&audio_through<through)fill_external_audio(through);
        const double end=std::max(double(content_frames)*spec.duration/spec.timescale,double(audio_through)/48000);
        const double epsilon=ai>=0?std::max(1e-9,std::min(.001,av_q2d(audio_format()->streams[ai]->time_base))):1e-9;
        return !audio_eof||double(emitted)*spec.duration/spec.timescale<end-epsilon;
    }
    void recover_held_picture(){
        if(held_deinterlaced||!spec.recover_frozen||!spec.hold_last||held_tap<0||!last_video_frame||video_content_end<=spec.clip_start)return;
        // Seeking past video EOF trims every decoded frame out of the main
        // graph. Recover the final deinterlaced picture with its EOF context,
        // before ASS/crop/overlays, rather than bobbing the last raw pair again.
        auto recovery=spec;recovery.recover_frozen=false;recovery.audio=false;recovery.audio_file.clear();recovery.audio_stream=-2;
        recovery.seconds=0;recovery.seek_position=0;recovery.output_frame_base=0;recovery.queue_frames=2;
        recovery.start=recovery.clip_start=std::max(spec.clip_start,video_content_end-1.0);recovery.end=video_content_end;recovery.video_start_pts=-1;
        recovery.presentation_seconds=-1;recovery.logo_file.clear();recovery.wss.enabled=false;
        for(auto& subtitle:recovery.subtitles)subtitle.stream=-2;
        MediaSource helper(source_file,recovery,[this]{return stopped||(external_cancel&&external_cancel());});helper.start();
        while(!stopped&&!(external_cancel&&external_cancel())){MediaFrame ignored;if(!helper.pop(ignored,50)&&helper.finished())break;}
        if(stopped||(external_cancel&&external_cancel())){helper.cancel();return;}
        if(helper.impl_->held_deinterlaced){
            held_deinterlaced=FramePtr(av_frame_clone(helper.impl_->held_deinterlaced.get()));if(!held_deinterlaced)throw std::bad_alloc();
            held_rate=helper.impl_->held_rate;
        }
    }
    void open_tail(){
        if(tail_mode||spec.still)return;
        recover_held_picture();
        avfilter_graph_free(&vf.graph);vf.input=vf.output=vf.logo_input=nullptr;vf.taps.clear();held_tap=-1;held_history.clear();
        tail_mode=true;
        if(diagnostic){diagnostic_eof=false;diagnostic->time_offset=tail_anchor-spec.start;for(auto& row:diagnostic->rows)row.eof=false;}
    }
    void pad_video(){
        const AVFrame* original=spec.still&&spec.static_cache?spec.static_cache->frame.get():held_deinterlaced?held_deinterlaced.get():last_video_frame.get();
        if(!original){limited=true;return;}
        auto frame=make_frame();av_check(av_frame_ref(frame.get(),original),"Reference held picture");
        const auto tb=tail_mode?AV_TIME_BASE_Q:format->streams[vi]->time_base;
        AVRational rate=spec.still?AVRational{int(cadence.num),int(cadence.den)}:av_guess_frame_rate(format,format->streams[vi],nullptr);
        if(tail_mode&&held_deinterlaced&&held_rate.num>0)rate=held_rate;
        if(rate.num<=0||rate.den<=0)rate={int(spec.timescale),int(spec.duration)};
        const double base=spec.still?spec.start:tail_anchor;
        if(!padding_index)padding_time=base;
        const double time=base+double(padding_index++)*av_q2d(av_inv_q(rate));padding_time=time;
        if(tail_mode&&held_deinterlaced)frame->flags&=~AV_FRAME_FLAG_INTERLACED;
        frame->pts=av_rescale_q(std::llround(time*AV_TIME_BASE),AV_TIME_BASE_Q,tb);
        frame->duration=std::max<std::int64_t>(1,av_rescale_q(1,av_inv_q(rate),tb));
        if(!spec.hold_last&&(tail_mode||time>=video_content_end-1e-9)){
            if(frame->format==AV_PIX_FMT_PAL8){
                auto black=make_frame();av_check(av_frame_copy_props(black.get(),frame.get()),"Copy palette tail properties");
                black->format=AV_PIX_FMT_BGRA;black->width=frame->width;black->height=frame->height;black->color_range=AVCOL_RANGE_JPEG;
                av_check(av_frame_get_buffer(black.get(),32),"Allocate palette black tail");frame.swap(black);
            }
            av_check(av_frame_make_writable(frame.get()),"Prepare black video tail");
            std::ptrdiff_t lines[4];for(int i=0;i<4;++i)lines[i]=frame->linesize[i];
            av_check(av_image_fill_black(frame->data,lines,AVPixelFormat(frame->format),frame->color_range,frame->width,frame->height),"Fill black video tail");
        }
        if(!vf.graph)init_video(frame.get());
        av_check(av_buffersrc_add_frame_flags(vf.input,frame.get(),AV_BUFFERSRC_FLAG_KEEP_REF),"Feed still/held video");drain_filter(true);
    }
    void diagnostic_step(){
        if(diagnostic_eof)return;
        if(spec.still||demux_eof||video_trim_reached){
            if(!spec.still){finish_video();if(!tail_needed()){diagnostic_eof=true;diagnostic->finish();return;}open_tail();}
            demux_eof=true;video_eof=true;
            const double end=spec.start+diagnostic->duration;
            if(!last_video_frame&&!spec.still){diagnostic_eof=true;diagnostic->finish();return;}
            if(padding_index&&padding_time>=end+2){
                if(vf.graph){av_check(av_buffersrc_add_frame_flags(vf.input,nullptr,0),"Flush diagnostic filters");drain_filter(true);}
                diagnostic_eof=true;diagnostic->finish();return;
            }
            pad_video();return;
        }
        PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();int result=av_read_frame(format,packet.get());
        if(result==AVERROR_EOF){demux_eof=true;return;}
        av_check(result,"Read diagnostic video");if(packet->stream_index==vi)send(packet.get(),true);
    }
    void run() {
        try {
            PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();
            while(!stopped && !limited&&!spec.still&&!video_trim_reached) {
                const int result=av_read_frame(format,packet.get());
                if(result==AVERROR_EOF)break;
                av_check(result,"Read media packet");
                if(packet->stream_index==vi)send(packet.get(),true);

                av_packet_unref(packet.get());
            }
            if(!stopped&&!limited){
                if(!spec.still){finish_video();if(!limited){if(!tail_needed())limited=true;else open_tail();}}
                video_eof=true;
                while(!stopped&&!limited){
                    if(external_cancel&&external_cancel())break;
                    pad_video();
                }
            }
        }catch(const std::exception& e) {
            std::lock_guard<std::mutex> lock(mutex);
            if(!stopped && !(external_cancel && external_cancel()))error=e.what();
        }
        {std::lock_guard<std::mutex> lock(mutex);done=true;}
        changed.notify_all();
    }
};
struct DiagnosticSession::Impl {
 static constexpr double seek_distance=5;
 std::vector<DiagnosticData::Row> reference;
 std::optional<DiagnosticData::SourceFrame> reference_frame;
 bool indexed_seek_disabled=false;
 std::string file;MediaSpec spec;DiagnosticData trace;std::unique_ptr<MediaSource::Impl> source;std::function<bool()> cancelled;
 Impl(std::string path,MediaSpec settings):file(std::move(path)),spec(std::move(settings)){spec.audio=false;spec.audio_file.clear();spec.audio_stream=-2;}
 bool stop()const{return cancelled&&cancelled();}
 void reset(const std::string& stage){source.reset();trace=DiagnosticData{};trace.selected=stage;source=std::make_unique<MediaSource::Impl>(file,spec,[this]{return stop();},&trace);}
 bool needs_rewind(const DiagnosticRequest& request)const{
  if(trace.cache.empty())return false;
  const auto& first=trace.cache.front();
  const auto step=request.bob&&(first.frame->flags&AV_FRAME_FLAG_INTERLACED)?2:1;
  if(request.frame>=0?std::uint64_t(request.frame/step)<first.index:request.time+.0000001<first.time)return true;
  const auto next=std::find_if(trace.cache.begin(),trace.cache.end(),[&](const DiagnosticData::Image& im){return request.frame>=0?im.index>=std::uint64_t(request.frame/step):im.time>=request.time;});
  if(next==trace.cache.end()||next==trace.cache.begin()||next->index==std::prev(next)->index+1)return false;
  return request.frame>=0?next->index!=std::uint64_t(request.frame/step):std::abs(next->time-request.time)>.0000001;
 }
 void step(){
  if(stop())throw std::runtime_error("Diagnostic request cancelled");
  source->diagnostic_step();
 }
 bool start_indexed_seek(const DiagnosticRequest& request,bool restart){
  if(indexed_seek_disabled||source->spec.still||!trace.stable_source||source->cadence.vfr||source->cadence.num<=0||
     source->cadence.den<=0||(source->rate_plan.source_interlaced&&is_ivtc(spec.deinterlace)))return false;
  const double input_rate=double(source->cadence.num)/source->cadence.den;
  const double output_rate=double(spec.timescale)/spec.duration;
  if(!(input_rate>0&&output_rate>0))return false;
  if(request.frame<0?request.time<seek_distance:request.frame<seek_distance*std::min(input_rate,output_rate))return false;
  // When the container provides a count, reject a nominal CFR grid whose
  // total cannot account for all frames, even if the target GOP looks regular.
  const auto* stream=source->format->streams[source->vi];
  const AVRational input_period{int(source->cadence.den),int(source->cadence.num)};
  if(stream->nb_frames>0&&stream->duration>0&&
     av_rescale_q(stream->duration,stream->time_base,input_period)!=stream->nb_frames)return false;

  if(reference.empty()){
   // Probe the actual Trim origin with the unmodified graph. This also records
   // each stage's first timestamp (e.g. when the container starts on audio).
   const auto ready=[&]{return !trace.rows.empty()&&std::all_of(trace.rows.begin(),trace.rows.end(),[](const auto& row){return row.seen;});};
   for(int i=0;i<512&&!source->diagnostic_eof&&!ready();++i)step();
   if(!ready()||!trace.stable_source||!trace.first_source||
      (source->rate_plan.source_interlaced&&is_ivtc(spec.deinterlace)))return false;
   reference=trace.rows;
   reference_frame=trace.first_source;
  }
  auto selected=std::find_if(reference.begin(),reference.end(),[&](const auto& row){return row.stage.id==request.stage;});
  if(selected==reference.end())selected=std::prev(reference.end());
  const double rate=av_q2d(selected->rate);
  if(!(rate>0)||!std::isfinite(rate))return false;
  const int bob=request.bob&&selected->interlaced?2:1;
  const double target=request.frame<0?request.time:selected->first_time+double(request.frame)/bob/rate;
  const double end=source->spec.end>0?std::min(source->info.video_seconds,source->spec.end):source->info.video_seconds;
  if(end<=source->spec.start||target<seek_distance||
     (!restart&&!trace.cache.empty()&&target<=trace.cache.back().time+seek_distance))return false;
  const double warmup=std::max(1.0,8/input_rate);
  const double video_target=std::min(target,end-source->spec.start);
  if(video_target<=2*warmup||source->spec.start+video_target>=double(INT64_MAX)/AV_TIME_BASE||
     video_target*output_rate>=double(INT64_MAX)/2)return false;

  const auto aligned=source->spec;
  auto output_start=static_cast<std::int64_t>(std::floor((video_target-warmup)*output_rate));
  double gate_time=output_start/output_rate;
  const bool assemble_fields=aligned.scan!=Scan::Progressive&&!source->rate_plan.preserve_interlaced;
  auto rate_start=output_start*(assemble_fields?2:1);
  double read_time=video_target-2*warmup;
  const auto& pattern=source->info.telecine_pattern;
  if(!pattern.empty()){
   const auto telecine=std::find_if(reference.begin(),reference.end(),[](const auto& row){return row.stage.id=="telecine";});
   if(telecine==reference.end()||telecine->first_time!=0||av_cmp_q(telecine->rate,{int(aligned.timescale),int(aligned.duration)})!=0)return false;
   const int fields=std::accumulate(pattern.begin(),pattern.end(),0,[](int total,char digit){return total+(digit-'0');});
   const int repeats=fields%2?2:1;
   const auto input_per_cycle=static_cast<std::int64_t>(pattern.size())*repeats;
   const auto output_per_cycle=fields*repeats/2;
   const double rate_before_telecine=double(source->rate_plan.input_num)/source->rate_plan.input_den;
   if(!(rate_before_telecine>0&&std::isfinite(rate_before_telecine)))return false;
   const double input_ticks=(video_target-warmup)*rate_before_telecine;
   if(input_ticks>=double(INT64_MAX))return false;
   const auto cycles=static_cast<std::int64_t>(input_ticks)/input_per_cycle;
   rate_start=cycles*input_per_cycle;
   output_start=cycles*output_per_cycle;
   gate_time=rate_start/rate_before_telecine;
   read_time=gate_time-warmup;
   if(read_time<=0)return false;
  }
  const DiagnosticData::Seek seek{&reference,*reference_frame,source->cadence,
   aligned.start+read_time,gate_time,rate_start,output_start};
  source.reset();trace=DiagnosticData{};trace.selected=request.stage;trace.seek.emplace(seek);
  source=std::make_unique<MediaSource::Impl>(file,aligned,[this]{return stop();},&trace);
  source->info.requested_start=spec.start;
  return true;
 }
 void read(const DiagnosticRequest& request){
  trace.request=request;
  auto enough=[&]{if(trace.cache.empty())return false;auto& last=trace.cache.back();bool bob=request.bob&&(last.frame->flags&AV_FRAME_FLAG_INTERLACED);return request.frame>=0?last.index>=std::uint64_t(request.frame/(bob?2:1)):last.time>request.time+.0000001;};
  while(!source->diagnostic_eof&&!enough())step();
  if(stop())throw std::runtime_error("Diagnostic request cancelled");
 }
 DiagnosticImage render(const DiagnosticRequest& request,std::function<bool()> cancel){
  cancelled=std::move(cancel);if(!std::isfinite(request.time)||request.time<0||request.frame< -1)throw std::invalid_argument("Invalid diagnostic position");
  if(!source)reset(request.stage);
  const bool restart=trace.selected!=request.stage||needs_rewind(request);
  try{
   if(!start_indexed_seek(request,restart)&&restart)reset(request.stage);
   read(request);
   if(trace.seek&&(trace.cache.empty()||needs_rewind(request)))throw std::runtime_error("Diagnostic seek missed the requested position");
  }catch(const std::runtime_error& error){
   if(!trace.seek||stop())throw;
   av_log(nullptr,AV_LOG_DEBUG,"Diagnostic indexed seek fallback: %s\n",error.what());
   indexed_seek_disabled=true;
   reset(request.stage);
   read(request);
  }
  if(trace.cache.empty())throw std::runtime_error("No video frames in the selected Trim interval");
  auto rowIt=std::find_if(trace.rows.begin(),trace.rows.end(),[&](const DiagnosticData::Row& row){return row.stage.id==trace.selected;});if(rowIt==trace.rows.end())throw std::logic_error("Missing diagnostic checkpoint");auto& row=*rowIt;
  bool bob=request.bob&&(trace.cache.front().frame->flags&AV_FRAME_FLAG_INTERLACED);std::size_t pick=0;int field=0;double distance=std::numeric_limits<double>::infinity();
  auto halfInterval=[&](std::size_t i){if(i+1<trace.cache.size()&&trace.cache[i+1].index==trace.cache[i].index+1){double gap=trace.cache[i+1].time-trace.cache[i].time;if(gap>0)return gap/2;}return row.rate.num>0?.5/av_q2d(row.rate):0.0;};
  for(std::size_t i=0;i<trace.cache.size();++i)for(int f=0;f<(bob?2:1);++f){auto& im=trace.cache[i];double d=request.frame>=0?std::abs(double(im.index*(bob?2:1)+f)-double(request.frame)):std::abs(im.time+f*halfInterval(i)-request.time);if(d<distance){distance=d;pick=i;field=f;}}
  auto& im=trace.cache[pick];auto* original=im.frame.get();bob=request.bob&&(original->flags&AV_FRAME_FLAG_INTERLACED);if(!bob)field=0;bool top=bool(original->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST);int parity=field?(top?1:0):(top?0:1);
  DiagnosticImage result;result.width=original->width;result.height=original->height;result.bgra.resize(std::size_t(result.width)*result.height*4);
  // swscale SIMD can write into line padding. Use an aligned, padded AVFrame,
  // then copy tight rows for the GUI callback (including odd/narrow Crop sizes).
  auto rgb=make_frame();
  const auto* pixel=av_pix_fmt_desc_get(AVPixelFormat(original->format));
  if(bob&&pixel&&pixel->log2_chroma_h){
   // Recover vertically subsampled chroma per field before converting to RGB.
   // Converting the full interlaced image progressively first mixes field times;
   // choosing/doubling RGB rows afterwards cannot undo that contamination.
   Filter conversion;std::ostringstream args,chain;
   args<<"video_size="<<result.width<<'x'<<result.height<<":pix_fmt="<<original->format<<":time_base=1/1000000:pixel_aspect=1/1";
   auto edge=field_color_edges(result.height,pixel->log2_chroma_h);
   chain<<edge.before<<"scale=iw:ih:interl=1:flags=bilinear:in_color_matrix="<<(original->colorspace==AVCOL_SPC_BT709?"bt709":original->colorspace==AVCOL_SPC_BT2020_NCL?"bt2020":"bt601")
        <<":in_range="<<(original->color_range==AVCOL_RANGE_JPEG?"full":"limited")<<":out_range=full,format=bgra,"<<edge.after;
   auto conversion_chain=chain.str();if(conversion_chain.back()==',')conversion_chain.pop_back();
   conversion.create("buffer","buffersink",args.str(),conversion_chain);
   av_check(av_buffersrc_add_frame_flags(conversion.input,original,AV_BUFFERSRC_FLAG_KEEP_REF),"Convert diagnostic fields to RGB");
   av_check(av_buffersink_get_frame(conversion.output,rgb.get()),"Receive diagnostic field RGB");
  }else{
   rgb->format=AV_PIX_FMT_BGRA;rgb->width=result.width;rgb->height=result.height;av_check(av_frame_get_buffer(rgb.get(),64),"Allocate padded diagnostic RGB");
   SwsContext* scaler=sws_getContext(result.width,result.height,AVPixelFormat(original->format),result.width,result.height,AV_PIX_FMT_BGRA,SWS_BILINEAR,nullptr,nullptr,nullptr);if(!scaler)throw std::runtime_error("Cannot convert diagnostic image to BGRA");
   struct Guard{SwsContext* p;~Guard(){sws_freeContext(p);}}guard{scaler};int matrix=original->colorspace==AVCOL_SPC_BT709?SWS_CS_ITU709:original->colorspace==AVCOL_SPC_BT2020_NCL?SWS_CS_BT2020:SWS_CS_ITU601;auto* coefficients=sws_getCoefficients(matrix);
   sws_setColorspaceDetails(scaler,coefficients,original->color_range==AVCOL_RANGE_JPEG,coefficients,1,0,1<<16,1<<16);
   if(sws_scale(scaler,original->data,original->linesize,0,result.height,rgb->data,rgb->linesize)!=result.height)throw std::runtime_error("Incomplete RGB conversion");
  }
  int last=std::max(parity,((result.height-1-parity)/2)*2+parity);
  for(int y=0;y<result.height;++y){int from=bob?std::min(last,(y/2)*2+parity):y;std::memcpy(result.bgra.data()+std::size_t(y)*result.width*4,rgb->data[0]+from*rgb->linesize[0],result.width*4);}
  if(trace.selected=="output"&&!bob){int size=av_image_get_buffer_size(AVPixelFormat(original->format),original->width,original->height,1);av_check(size,"Measure prepared raster");result.raster.resize(size);av_check(av_image_copy_to_buffer(result.raster.data(),size,original->data,original->linesize,AVPixelFormat(original->format),original->width,original->height,1),"Copy prepared raster");}
  using J=nlohmann::json;J table=J::array();
  for(auto& r:trace.rows)table.push_back({{"id",r.stage.id},{"name",r.stage.name},{"detail",r.stage.detail},{"width",r.width},{"height",r.height},{"fps_num",r.rate.num},{"fps_den",r.rate.den},{"vfr",r.variable},{"sar_num",r.sar.num},{"sar_den",r.sar.den},{"chroma",r.chroma},{"scan",r.seen?(r.interlaced?(r.top?"TFF":"BFF"):"Prog."):"?"}});
  double time=im.time+(bob?field*halfInterval(pick):0);auto index=im.index*(bob?2:1)+(bob?field:0);auto total=row.eof?row.count*(bob?2:1):trace.duration>0&&row.rate.num>0?std::uint64_t(std::ceil(trace.duration*av_q2d(row.rate)*(bob?2:1))):0;
  J meta={{"stages",table},{"stage",trace.selected},{"frame",index},{"time",time},{"anchor",request.frame>=0?time:std::min(request.time,trace.duration>0?trace.duration:request.time)},{"duration",trace.duration},{"total",total},{"total_exact",row.eof},{"bob",bob},{"bob_available",bool(original->flags&AV_FRAME_FLAG_INTERLACED)},{"field",bob?(parity?"Bottom":"Top"):""},{"fps_num",row.rate.num*(bob?2:1)},{"fps_den",row.rate.den},{"vfr",row.variable},{"cache_frames",trace.cache.size()},{"cache_bytes",trace.bytes}};
  if(bob)meta["stages"].push_back({{"id","preview-bob"},{"name","Bob (preview)"},{"detail","Diagnostic only; line doubling after selected stage"},{"width",result.width},{"height",result.height},{"fps_num",row.rate.num*2},{"fps_den",row.rate.den},{"vfr",row.variable},{"sar_num",original->sample_aspect_ratio.num},{"sar_den",original->sample_aspect_ratio.den},{"scan","Prog."}});
  meta["indexed_seek"]=trace.seek.has_value();
  meta["requested_start"]=source->info.requested_start;meta["effective_start"]=source->info.effective_start;meta["effective_clip_start"]=source->info.effective_clip_start;  result.metadata=meta.dump();return result;
 }
};
DiagnosticSession::DiagnosticSession(const std::string& file,const MediaSpec& spec):impl_(std::make_unique<Impl>(file,spec)){}
DiagnosticSession::~DiagnosticSession()=default;
DiagnosticImage DiagnosticSession::render(const DiagnosticRequest& request,std::function<bool()> cancel){try{return impl_->render(request,std::move(cancel));}catch(...){impl_->source.reset();throw;}}

void validate_subtitles(const std::string& video,MediaSpec& spec,const std::function<bool()>& cancel){
    for(int i=0;i<2;++i){auto& sub=spec.subtitles[i];if(sub.stream==-2)continue;
        if(!avfilter_get_by_name("subtitles"))throw std::runtime_error("Required FFmpeg subtitles/libass filter is unavailable");
        auto f=open_subtitle_input(sub.file.empty()?video:sub.file,cancellation_callback(cancel));int n=subtitle_stream(f.get(),sub,i);subtitle_decoder(f.get(),n,sub);
    }
}
bool subtitle_source_is_text(const std::string& file,std::function<bool()> cancel){
    AVIOInterruptCB interrupt{[](void* p){auto& fn=*static_cast<std::function<bool()>*>(p);return fn&&fn()?1:0;},&cancel};
    auto input=open_subtitle_input(file,interrupt,false);
    const std::string name=input->iformat->name;return name=="srt"||name=="ass";
}
void validate_external_audio(const MediaSpec& spec,const std::function<bool()>& cancel){
    if(spec.audio_file.empty())return;
    auto input=open_external_input(spec.audio_file,cancellation_callback(cancel));
    const int index=select_audio_stream(input.get(),spec.audio_stream,-1,true);
    check_audio_decoder(input.get(),index);
    if(index>=0&&spec.audio_trim_samples&&input->streams[index]->codecpar->sample_rate<=0)
        throw std::runtime_error("Sample Trim needs a known external audio sample rate");
}
MediaSource::MediaSource(const std::string& file,const MediaSpec& spec,std::function<bool()> cancel)
    :impl_(std::make_unique<Impl>(file,spec,std::move(cancel))){}
MediaSource::~MediaSource()=default;
const MediaInfo& MediaSource::info()const{return impl_->info;}
void MediaSource::start(){if(impl_->started)throw std::logic_error("Media worker already started");prepare_cached_subtitles(impl_->source_file,impl_->spec,[this]{return impl_->stopped||(impl_->external_cancel&&impl_->external_cancel());});impl_->started=true;impl_->worker=std::thread([this]{impl_->run();});}
bool MediaSource::pop(MediaFrame& out,unsigned timeout) {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->changed.wait_for(lock,std::chrono::milliseconds(timeout),[&]{return !impl_->ready.empty() || impl_->done || impl_->stopped;});
    if(!impl_->error.empty())throw std::runtime_error(impl_->error);
    if(impl_->ready.empty())return false;
    auto next=std::move(impl_->ready.front());impl_->ready.pop_front();
    impl_->render_gain(next.float_audio,next.frame.audio);out=std::move(next.frame);
    lock.unlock();impl_->changed.notify_all();return true;
}
bool MediaSource::finished()const {std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->done && impl_->ready.empty();}
std::uint64_t MediaSource::produced()const {std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->emitted;}
void MediaSource::cancel(){impl_->cancel();}
MediaInfo inspect_media(const std::string& file){MediaSpec spec;MediaSource source(file,spec);return source.info();}
std::string media_version(){return av_version_info();}
std::string probe_json(const std::string& file) {
    using J=nlohmann::json;
    AVFormatContext* raw=nullptr;
    AVDictionary* opts=nullptr;av_dict_set(&opts,"protocol_whitelist","file",0);
    int e=avformat_open_input(&raw,file.c_str(),nullptr,&opts);av_dict_free(&opts);
    av_check(e,"Open media");
    struct Guard{AVFormatContext*& p;~Guard(){avformat_close_input(&p);}}guard{raw};
    av_check(avformat_find_stream_info(raw,nullptr),"Probe media");
    J result={{"seconds",raw->duration==AV_NOPTS_VALUE?-1.0:double(raw->duration)/AV_TIME_BASE},{"streams",J::array()}};
    const int primary=av_find_best_stream(raw,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);result["best_video"]=primary;
    result["best_audio"]=select_audio_stream(raw,-1,-1,false);
    result["best_audio_for_video"]=select_audio_stream(raw,-1,primary,false);
    AVPixelFormat still_format=AV_PIX_FMT_NONE;
    result["still"]=false;if(primary>=0){StaticImageCache cache;inspect_static(file,primary,cache);result["still"]=cache.still;result["still_interlaced"]=cache.still&&cache.frame&&bool(cache.frame->flags&AV_FRAME_FLAG_INTERLACED);result["still_top_first"]=cache.still&&cache.frame&&bool(cache.frame->flags&AV_FRAME_FLAG_TOP_FIELD_FIRST);if(cache.still&&cache.frame)still_format=AVPixelFormat(cache.frame->format);}
    for(unsigned i=0;i<raw->nb_streams;++i){
        auto* st=raw->streams[i];auto* c=st->codecpar;
        const char* type=av_get_media_type_string(c->codec_type);
        J v={{"index",i},{"type",type?type:"unknown"},{"codec",avcodec_get_name(c->codec_id)},
             {"width",c->width},{"height",c->height},{"sample_rate",c->sample_rate},{"channels",c->ch_layout.nb_channels}};
        v["seconds"]=stream_end(raw,int(i),raw->start_time==AV_NOPTS_VALUE?0:raw->start_time);
        if(c->codec_type==AVMEDIA_TYPE_AUDIO){
            if(auto gain=track_replaygain(raw,int(i)))v["replaygain_track_db"]=*gain;
        }
        if(c->codec_type==AVMEDIA_TYPE_VIDEO){
            const auto pixel=int(i)==primary&&still_format!=AV_PIX_FMT_NONE?still_format:AVPixelFormat(c->format);
            const auto grid=pixel_grid(pixel);
            v["chroma"]=pixel_chroma(pixel);v["chroma_x"]=grid.x;v["chroma_y"]=grid.y;
            auto fps=av_guess_frame_rate(raw,st,nullptr);v["fps"]=fps.den?av_q2d(fps):0;v["fps_num"]=fps.num;v["fps_den"]=fps.den;
            v["fps_avg"]=st->avg_frame_rate.num>0&&st->avg_frame_rate.den>0?av_q2d(st->avg_frame_rate):v["fps"].get<double>();
            auto sar=av_guess_sample_aspect_ratio(raw,st,nullptr);int sn=0,sd=0,dn=0,dd=0;
            if(sar.num>0&&sar.den>0){av_reduce(&sn,&sd,sar.num,sar.den,INT_MAX);av_reduce(&dn,&dd,static_cast<std::int64_t>(c->width)*sn,static_cast<std::int64_t>(c->height)*sd,INT_MAX);}
            v["sar_num"]=sn;v["sar_den"]=sd;v["dar_num"]=dn;v["dar_den"]=dd;
            std::string scan="?";
            switch(c->field_order){case AV_FIELD_PROGRESSIVE:scan="Prog.";break;case AV_FIELD_TT:case AV_FIELD_BT:scan="TFF";break;case AV_FIELD_BB:case AV_FIELD_TB:scan="BFF";break;default:break;}
            if(result.value("still",false))scan=result.value("still_interlaced",false)?(result.value("still_top_first",true)?"TFF":"BFF"):"Prog.";
            v["scan"]=scan;v["vfr"]=false;
        }
        for(const auto* key:{"language","title"}){auto* tag=av_dict_get(st->metadata,key,nullptr,0);if(tag)v[key]=tag->value;}
        result["streams"].push_back(v);
    }
    if(primary>=0){
        PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();
        std::vector<std::int64_t> timestamps;timestamps.reserve(256);
        for(int packets=0;packets<4096&&timestamps.size()<256;++packets){
            int code=av_read_frame(raw,packet.get());if(code<0)break;
            if(packet->stream_index==primary&&packet->pts!=AV_NOPTS_VALUE){
                timestamps.push_back(packet->pts);
            }
            av_packet_unref(packet.get());
        }
        const bool candidate=variable_cadence(timestamps);
        CadenceProbe confirmation;if(candidate)confirmation=confirm_frame_cadence(file,primary);
        for(auto& stream:result["streams"])if(stream["index"]==primary){
            const bool vfr=confirmation.cadence.sufficient&&confirmation.cadence.variable;
            stream["vfr"]=vfr;stream["cadence_sample_packets"]=timestamps.size();
            stream["cadence_sample_frames"]=confirmation.decoded;
            stream["cadence_confirmation"]=!candidate?"packet-check-regular":confirmation.cadence.sufficient?"decoded-frames":"inconclusive";
            if(vfr&&confirmation.cadence.frames_per_tick>0){
                stream["fps_avg"]=confirmation.cadence.frames_per_tick/av_q2d(raw->streams[primary]->time_base);
                stream["fps_avg_estimated"]=true;
            }
        }
    }
    return result.dump();
}

}
