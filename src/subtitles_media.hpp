#pragma once
// Internal to media.cpp; FFmpeg types and ownership helpers are already in scope.
struct SubtitleNode {std::string url,fonts,original;};
struct SubtitleAssets {std::array<SubtitleNode,2> nodes;};
struct SubtitleEvent {std::int64_t begin,end;std::string text;};
struct SubtitleMux {
    AVFormatContext* context=nullptr;
    ~SubtitleMux(){if(context){if(context->pb){uint8_t* bytes=nullptr;avio_close_dyn_buf(context->pb,&bytes);av_free(bytes);}avformat_free_context(context);}}
};
std::string subtitle_codec(AVCodecID id){return id==AV_CODEC_ID_ASS||id==AV_CODEC_ID_SSA?"ASS":id==AV_CODEC_ID_SUBRIP?"SRT":"";}
FormatPtr open_subtitle_input(const std::string& file,AVIOInterruptCB interrupt={},bool probe=true){
    std::error_code ec;
    if(file.empty()||file.find("://")!=std::string::npos||!std::filesystem::is_regular_file(std::filesystem::u8path(file),ec))throw std::runtime_error("Subtitle source is unavailable: "+file);
    std::string url=file;bool normalized=false;{
        std::ifstream text(std::filesystem::u8path(file),std::ios::binary);std::string prefix(4,0);text.read(prefix.data(),4);prefix.resize(std::size_t(text.gcount()));
        if(subtitle_bom_text(prefix)){
            text.clear();text.seekg(0,std::ios::end);auto size=text.tellg();if(size<0||size>64*1024*1024)throw std::runtime_error("Unicode subtitle file exceeds 64 MiB");text.seekg(0);std::string source(std::size_t(size),0);text.read(source.data(),size);if(!text)throw std::runtime_error("Cannot read Unicode subtitle file");auto utf8=subtitle_bom_utf8(source);std::string encoded(AV_BASE64_SIZE(int(utf8.size())),0);av_base64_encode(encoded.data(),int(encoded.size()),reinterpret_cast<const uint8_t*>(utf8.data()),int(utf8.size()));encoded.resize(std::strlen(encoded.c_str()));url="data:text/plain;base64,"+encoded;normalized=true;
        }
    }
    AVFormatContext* raw=avformat_alloc_context();if(!raw)throw std::bad_alloc();raw->interrupt_callback=interrupt;
    AVDictionary* options=nullptr;av_dict_set(&options,"protocol_whitelist",normalized?"data":"file",0);int code=avformat_open_input(&raw,url.c_str(),nullptr,&options);av_dict_free(&options);
    FormatPtr format(raw);av_check(code,"Open subtitle source");if(probe)av_check(avformat_find_stream_info(format.get(),nullptr),"Read subtitle streams");if(normalized)av_dict_set(&format->metadata,"bmd_unicode_normalized","1",0);return format;
}
int subtitle_stream(AVFormatContext* f,SubtitleSpec& sub,int layer){
    int index=sub.stream;
    if(index==-1){for(unsigned i=0;i<f->nb_streams;++i){auto kind=subtitle_codec(f->streams[i]->codecpar->codec_id);if(kind=="SRT"||(!layer&&kind=="ASS")){index=int(i);break;}}}
    if(index<0||index>=int(f->nb_streams)||f->streams[index]->codecpar->codec_type!=AVMEDIA_TYPE_SUBTITLE)throw std::runtime_error("Selected subtitle track is unavailable");
    auto kind=subtitle_codec(f->streams[index]->codecpar->codec_id);
    if(kind.empty()||(layer&&kind!="SRT"))throw std::runtime_error(layer?"Secondary subtitles support SRT only":"Primary subtitles support ASS and SRT only");
    sub.ass=kind=="ASS";sub.stream=index;
#ifdef _WIN32
    if(!sub.ass&&sub.bold){int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,sub.font.c_str(),-1,nullptr,0);std::wstring font(std::max(1,n),0);if(n)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,sub.font.c_str(),-1,font.data(),n);if(n)font.resize(n-1);
        if(!n||!subtitle_real_bold(font))throw std::runtime_error("The selected subtitle font has no installed Bold face: "+sub.font);}
#endif
    return index;
}
std::unique_ptr<AVCodecContext,DecoderDeleter> subtitle_decoder(AVFormatContext* f,int index,const SubtitleSpec& sub){
    auto* parameters=f->streams[index]->codecpar;auto* codec=avcodec_find_decoder(parameters->codec_id);if(!codec)throw std::runtime_error("Required subtitle decoder is unavailable");
    std::unique_ptr<AVCodecContext,DecoderDeleter> decoder(avcodec_alloc_context3(codec));if(!decoder)throw std::bad_alloc();
    av_check(avcodec_parameters_to_context(decoder.get(),parameters),"Copy subtitle decoder parameters");decoder->pkt_timebase=f->streams[index]->time_base;
    AVDictionary* options=nullptr;if(!sub.encoding.empty()&&!av_dict_get(f->metadata,"bmd_unicode_normalized",nullptr,0))av_dict_set(&options,"sub_charenc",sub.encoding.c_str(),0);
    int code=avcodec_open2(decoder.get(),codec,&options);av_dict_free(&options);av_check(code,"Open subtitle decoder");return decoder;
}
std::string plain_srt(std::string text){
    // SRT geometry, color and weight belong to our controls. Preserve text and
    // decoded line breaks; discard ASS overrides emitted by the SRT decoder.
    for(std::size_t i=0;(i=text.find("{\\",i))!=std::string::npos;){auto end=text.find('}',i+2);if(end==std::string::npos){text.erase(i);break;}text.erase(i,end-i+1);}return text;
}
std::string srt_header(const SubtitleSpec& sub,int width,int height,int sn,int sd,int layer){
    if(sub.font.find_first_of(",\r\n")!=std::string::npos)throw std::runtime_error("Unsupported character in subtitle font family");
    int play_width=std::max(1,int(std::lround(double(width)*sn/sd/height*subtitle_reference_height)));
    int mv=int(std::lround(subtitle_vertical_margin*subtitle_reference_height));
    int mh=int(std::lround(subtitle_horizontal_margin*play_width));
    std::ostringstream s;s.imbue(std::locale::classic());s<<"[Script Info]\nScriptType: v4.00+\nPlayResX: "<<play_width<<"\nPlayResY: "<<subtitle_reference_height<<"\nScaledBorderAndShadow: yes\nWrapStyle: 0\nYCbCr Matrix: None\n\n[V4+ Styles]\n"
     <<"Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
     <<"Style: Default,"<<sub.font<<','<<sub.size<<",&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,"<<(sub.bold?-1:0)<<",0,0,0,100,100,0,0,1,2,0,"<<(layer?8:2)<<','<<mh<<','<<mh<<','<<mv<<",1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";return s.str();
}
void prepare_subtitle_nodes(const std::string& video,MediaSpec& spec,std::int64_t video_origin,int width,int height,int sn,int sd,SubtitleAssets& assets,AVIOInterruptCB interrupt){
    auto cancelled=[interrupt]{return interrupt.callback&&interrupt.callback(interrupt.opaque);};
    prepare_cached_subtitles(video,spec,cancelled);
    for(int layer=0;layer<2;++layer){auto& sub=spec.subtitles[layer];if(sub.stream==-2)continue;
        if(!avfilter_get_by_name("subtitles"))throw std::runtime_error("Required FFmpeg subtitles/libass filter is unavailable");
        const auto file=sub.file.empty()?video:sub.file;
        auto cached=subtitle_cache_wait(file,{sub.stream},cancelled);
        FormatPtr external;if(!cached)external=open_subtitle_input(file,interrupt);auto* input=cached?cached->format.get():external.get();
        int index=subtitle_stream(input,sub,layer);auto decoder=subtitle_decoder(input,index,sub);
        std::ifstream cached_packets;if(cached){auto path=cached->packets.find(index);if(path==cached->packets.end())throw std::runtime_error("Selected embedded subtitle cache is unavailable");cached_packets.open(std::filesystem::u8path(path->second),std::ios::binary);if(!cached_packets)throw std::runtime_error("Cannot open embedded subtitle cache");}
        std::int64_t origin=sub.file.empty()?video_origin:input->start_time==AV_NOPTS_VALUE?0:input->start_time;
        // External text files use their explicit timestamps from zero; a
        // container may have a nonzero timestamp origin just like the video.
        if(!sub.file.empty()&&input->iformat&&(std::string(input->iformat->name)=="srt"||std::string(input->iformat->name)=="ass"))origin=0;
        std::string text;
        if(sub.ass){if(!decoder->subtitle_header||decoder->subtitle_header_size<=0)throw std::runtime_error("ASS subtitle styles are missing");text.assign(reinterpret_cast<char*>(decoder->subtitle_header),decoder->subtitle_header_size);while(!text.empty()&&text.back()=='\0')text.pop_back();text+='\n';}
        else text=srt_header(sub,width,height,sn,sd,layer);
        SubtitleMux mux;av_check(avformat_alloc_output_context2(&mux.context,nullptr,"matroska",nullptr),"Allocate subtitle memory container");
        mux.context->avoid_negative_ts=AVFMT_AVOID_NEG_TS_DISABLED;
        auto* output=avformat_new_stream(mux.context,nullptr);if(!output)throw std::bad_alloc();output->time_base={1,1000};output->codecpar->codec_type=AVMEDIA_TYPE_SUBTITLE;output->codecpar->codec_id=AV_CODEC_ID_ASS;
        output->codecpar->extradata=static_cast<uint8_t*>(av_mallocz(text.size()+AV_INPUT_BUFFER_PADDING_SIZE));if(!output->codecpar->extradata)throw std::bad_alloc();std::memcpy(output->codecpar->extradata,text.data(),text.size());output->codecpar->extradata_size=int(text.size());
        std::size_t font_bytes=0;
        for(unsigned i=0;i<input->nb_streams;++i){auto* p=input->streams[i]->codecpar;
            if(sub.ass&&p->codec_type==AVMEDIA_TYPE_ATTACHMENT&&(p->codec_id==AV_CODEC_ID_TTF||p->codec_id==AV_CODEC_ID_OTF)&&(p->extradata_size>0||(cached&&cached->fonts.count(int(i))))){
                std::vector<uint8_t> font;const uint8_t* font_data=p->extradata;std::size_t font_size=std::max(0,p->extradata_size);
                if(cached&&cached->fonts.count(int(i))){auto path=std::filesystem::u8path(cached->fonts.at(int(i)));auto size=std::filesystem::file_size(path);if(size>128*1024*1024)throw std::runtime_error("Embedded subtitle fonts exceed 128 MiB");font.resize(size);std::ifstream in(path,std::ios::binary);in.read(reinterpret_cast<char*>(font.data()),std::streamsize(size));if(!in)throw std::runtime_error("Cannot read cached subtitle font");font_data=font.data();font_size=font.size();}
                font_bytes+=font_size;if(font_bytes>128*1024*1024)throw std::runtime_error("Embedded subtitle fonts exceed 128 MiB");
                auto* attachment=avformat_new_stream(mux.context,nullptr);if(!attachment)throw std::bad_alloc();av_check(avcodec_parameters_copy(attachment->codecpar,p),"Copy embedded subtitle font");
                if(!font.empty()){av_freep(&attachment->codecpar->extradata);attachment->codecpar->extradata=static_cast<uint8_t*>(av_mallocz(font_size+AV_INPUT_BUFFER_PADDING_SIZE));if(!attachment->codecpar->extradata)throw std::bad_alloc();std::memcpy(attachment->codecpar->extradata,font_data,font_size);attachment->codecpar->extradata_size=int(font_size);}
                av_dict_copy(&attachment->metadata,input->streams[i]->metadata,0);
                if(!av_dict_get(attachment->metadata,"filename",nullptr,0))av_dict_set(&attachment->metadata,"filename",("font-"+std::to_string(i)+".ttf").c_str(),0);
                if(!av_dict_get(attachment->metadata,"mimetype",nullptr,0))av_dict_set(&attachment->metadata,"mimetype",p->codec_id==AV_CODEC_ID_OTF?"application/vnd.ms-opentype":"application/x-truetype-font",0);
            }
        }
        PacketPtr packet(av_packet_alloc());if(!packet)throw std::bad_alloc();std::vector<SubtitleEvent> events;std::size_t text_bytes=text.size();
        for(;;){if(interrupt.callback&&interrupt.callback(interrupt.opaque))throw std::runtime_error("Subtitle loading cancelled");
            int code=cached?(read_subtitle_cache_packet(cached_packets,packet.get(),index)?0:AVERROR_EOF):av_read_frame(input,packet.get());if(code==AVERROR_EOF)break;av_check(code,"Read subtitle packets");
            if(packet->stream_index==index){AVSubtitle decoded{};struct Guard{AVSubtitle& s;~Guard(){avsubtitle_free(&s);}}guard{decoded};int got=0;
                av_check(avcodec_decode_subtitle2(decoder.get(),&decoded,&got,packet.get()),"Decode subtitles (check Encoding)");
                if(got){auto pts=decoded.pts;if(pts==AV_NOPTS_VALUE)pts=packet->pts==AV_NOPTS_VALUE?0:av_rescale_q(packet->pts,input->streams[index]->time_base,AV_TIME_BASE_Q);
                    auto begin=pts-origin+std::int64_t(decoded.start_display_time)*1000;
                    auto end=pts-origin+std::int64_t(decoded.end_display_time)*1000;
                    if(end<=begin&&packet->duration>0)end=pts-origin+av_rescale_q(packet->duration,input->streams[index]->time_base,AV_TIME_BASE_Q);
                    if(end>begin)for(unsigned n=0;n<decoded.num_rects;++n){auto* line=decoded.rects[n]->ass;if(!line)throw std::runtime_error("Subtitle decoder did not return text");std::string event=line;
                        auto first=event.find(','),second=first==std::string::npos?first:event.find(',',first+1);if(second==std::string::npos)throw std::runtime_error("Invalid decoded subtitle event");
                        std::string body=event.substr(second+1),track_layer=event.substr(first+1,second-first-1);
                        if(!sub.ass){std::size_t pos=0;for(int field=0;field<6;++field){pos=body.find(',',pos);if(pos==std::string::npos)throw std::runtime_error("Invalid SRT subtitle event");++pos;}body="Default,,0,0,0,,"+plain_srt(body.substr(pos));track_layer="0";}
                        auto chunk=event.substr(0,first+1)+track_layer+","+body;text_bytes+=chunk.size();events.push_back({begin,end,std::move(chunk)});
                        if(events.size()>1000000||text_bytes>64*1024*1024)throw std::runtime_error("Subtitle track exceeds the 64 MiB / one million event limit");
                    }
                }
            }av_packet_unref(packet.get());
        }
        std::stable_sort(events.begin(),events.end(),[](const SubtitleEvent& a,const SubtitleEvent& b){return a.begin<b.begin;});
        std::int64_t shift=events.empty()?0:std::max<std::int64_t>(0,-events.front().begin);sub.time_shift=double(shift)/AV_TIME_BASE;
        av_check(avio_open_dyn_buf(&mux.context->pb),"Open subtitle memory container");av_check(avformat_write_header(mux.context,nullptr),"Write subtitle memory header");
        for(const auto& event:events){if(interrupt.callback&&interrupt.callback(interrupt.opaque))throw std::runtime_error("Subtitle loading cancelled");av_check(av_new_packet(packet.get(),int(event.text.size())),"Allocate subtitle event");std::memcpy(packet->data,event.text.data(),event.text.size());packet->stream_index=0;packet->pts=packet->dts=av_rescale_q(event.begin+shift,AV_TIME_BASE_Q,output->time_base);packet->duration=av_rescale_q(event.end-event.begin,AV_TIME_BASE_Q,output->time_base);av_check(av_write_frame(mux.context,packet.get()),"Write subtitle event");av_packet_unref(packet.get());}
        av_check(av_write_trailer(mux.context),"Finish subtitle memory container");uint8_t* bytes=nullptr;int length=avio_close_dyn_buf(mux.context->pb,&bytes);mux.context->pb=nullptr;std::unique_ptr<uint8_t,decltype(&av_free)> owned(bytes,av_free);av_check(length,"Read subtitle memory container");
        auto& node=assets.nodes[layer];std::string base64(AV_BASE64_SIZE(length),0);if(!av_base64_encode(base64.data(),int(base64.size()),bytes,length))throw std::runtime_error("Cannot prepare subtitle text");base64.resize(std::strlen(base64.c_str()));node.url="data:application/octet-stream;base64,"+base64;
        if(!sub.ass){int dw=0,dh=0;av_reduce(&dw,&dh,std::int64_t(width)*sn,std::int64_t(height)*sd,INT_MAX);node.original=std::to_string(dw)+"x"+std::to_string(dh);}

    }
}
