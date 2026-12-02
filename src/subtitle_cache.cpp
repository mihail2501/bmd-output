#include "subtitle_cache.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
}
namespace bmd { namespace {
namespace fs=std::filesystem;using J=nlohmann::json;using Clock=std::chrono::steady_clock;
void checked(int code,const char* operation){if(code<0){char text[AV_ERROR_MAX_STRING_SIZE];av_strerror(code,text,sizeof(text));throw std::runtime_error(std::string(operation)+": "+text);}}
bool supported(AVCodecParameters* p){return p->codec_type==AVMEDIA_TYPE_SUBTITLE&&(p->codec_id==AV_CODEC_ID_SUBRIP||p->codec_id==AV_CODEC_ID_ASS||p->codec_id==AV_CODEC_ID_SSA);}
std::string canonical(const std::string& file){std::error_code ec;auto path=fs::weakly_canonical(fs::absolute(fs::u8path(file)),ec);if(ec)path=fs::absolute(fs::u8path(file)).lexically_normal();auto value=path.u8string();
    return value;
}
std::string lexical(const std::string& file){return fs::absolute(fs::u8path(file)).lexically_normal().u8string();}
std::string fingerprint(const std::string& path){auto p=fs::u8path(path);return std::to_string(fs::file_size(p))+":"+std::to_string(fs::last_write_time(p).time_since_epoch().count());}
fs::path executable_folder(){
#ifdef _WIN32
    std::wstring p(32768,0);auto n=GetModuleFileNameW(nullptr,p.data(),DWORD(p.size()));if(!n||n==p.size())throw std::runtime_error("Cannot locate subtitle cache beside executable");p.resize(n);return fs::path(p).parent_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}
std::uint64_t process_id(){
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return getpid();
#endif
}
template<class T>void write_value(std::ofstream& out,T value){out.write(reinterpret_cast<const char*>(&value),sizeof(value));}
template<class T>void read_value(std::ifstream& in,T& value){in.read(reinterpret_cast<char*>(&value),sizeof(value));if(!in)throw std::runtime_error("Incomplete subtitle cache packet");}
struct PacketFree{void operator()(AVPacket* p)const{av_packet_free(&p);}};
struct Runner {
    AVFormatContext* input=nullptr;std::unique_ptr<AVPacket,PacketFree> packet;
    std::map<int,std::ofstream> outputs;std::map<int,fs::path> paths;
    std::set<int> tracks;std::shared_ptr<SubtitleCacheData> metadata;
    bool published=false;
    ~Runner(){avformat_close_input(&input);for(auto& out:outputs)out.second.close();if(!published)for(auto& p:paths){std::error_code ec;fs::remove(p.second,ec);}}
};
struct Job {
    std::string file,stamp,error,state="queued";fs::path directory;
    std::set<int> wanted;bool all=false,retained=true,started=false;unsigned waiters=0;
    std::uint64_t order=0,priority=0,passes=0,packets=0;double progress=0,seconds=0;
    std::atomic<bool> cancelled{false};std::atomic<bool>* stopping=nullptr;
    std::shared_ptr<SubtitleCacheData> data=std::make_shared<SubtitleCacheData>();std::unique_ptr<Runner> runner;
};
bool ready(const Job& job,const std::set<int>& requested){
    if(!job.data->format)return false;
    for(int i:requested){if(i==-1){if(job.data->packets.empty())return false;}else if(!job.data->packets.count(i))return false;}
    return true;
}
int interrupted(void* pointer){auto& j=*static_cast<Job*>(pointer);return j.cancelled||j.stopping->load();}
class Manager {
    struct SourceKind {std::string stamp;bool text=false;};
    std::mutex mutex_;std::condition_variable changed_;std::map<std::string,std::shared_ptr<Job>> jobs_;std::map<std::string,std::string> aliases_;
    std::map<std::string,SourceKind> kinds_;
    std::deque<std::string> logs_;std::thread worker_;std::atomic<bool> stopping_{false};
    fs::path parent_,session_;bool all_=true;std::uint64_t order_=0,priority_=0;
#ifndef _WIN32
    unsigned test_delay_=0;
#endif
    void message(const std::string& value){logs_.push_back(value);while(logs_.size()>2048)logs_.pop_front();}
    bool direct(const std::string& path,const std::function<bool()>& cancel={}){
        auto file=canonical(path),stamp=fingerprint(file);
        {std::lock_guard<std::mutex> lock(mutex_);auto it=kinds_.find(file);if(it!=kinds_.end()&&it->second.stamp==stamp){aliases_[lexical(path)]=file;return it->second.text;}}
        // Header detection can do I/O. Never hold the status/worker mutex here.
        bool text=subtitle_source_is_text(file,cancel);
        if(fingerprint(file)!=stamp)throw std::runtime_error("Subtitle source changed during format detection");
        std::lock_guard<std::mutex> lock(mutex_);kinds_[file]={stamp,text};aliases_[lexical(path)]=file;aliases_[lexical(file)]=file;
        auto old=jobs_.find(file);if(old!=jobs_.end()&&old->second->stamp!=stamp){old->second->cancelled=true;if(text)jobs_.erase(old);changed_.notify_all();}
        return text;
    }
    void session(){if(!session_.empty())return;if(parent_.empty())parent_=executable_folder()/"temp"/"subtitles";
        auto path=parent_/("session-"+std::to_string(process_id())+"-"+std::to_string(Clock::now().time_since_epoch().count()));fs::create_directories(path);session_=std::move(path);
    }
    std::shared_ptr<Job> request_locked(const std::string& path,const std::set<int>& tracks,bool all,bool keep){
        auto file=canonical(path),stamp=fingerprint(file);aliases_[lexical(path)]=file;aliases_[lexical(file)]=file;auto it=jobs_.find(file);std::shared_ptr<Job> job;
        if(it!=jobs_.end()&&it->second->stamp==stamp)job=it->second;
        else{if(it!=jobs_.end())it->second->cancelled=true;session();job=std::make_shared<Job>();job->file=file;job->stamp=stamp;job->order=++order_;job->directory=session_/std::to_string(job->order);job->stopping=&stopping_;jobs_[file]=job;}
        job->wanted.insert(tracks.begin(),tracks.end());job->all|=all;job->retained|=keep;
        bool need=!ready(*job,tracks)||(all&&job->data->format&&[&]{for(unsigned i=0;i<job->data->format->nb_streams;++i)if(supported(job->data->format->streams[i]->codecpar)&&!job->data->packets.count(int(i)))return true;return false;}());
        if(need&&(job->state=="ready"||job->state=="failed"||job->state=="cancelled")){
            job->error.clear();job->state="queued";if(!job->runner)job->cancelled=false;
        }
        if(!worker_.joinable()){stopping_=false;worker_=std::thread([this]{run();});}changed_.notify_all();return job;
    }
    bool owned(const std::shared_ptr<Job>& job)const{auto found=jobs_.find(job->file);return found!=jobs_.end()&&found->second==job;}
    std::shared_ptr<Job> choose(){std::shared_ptr<Job> selected;for(auto& item:jobs_){auto& j=item.second;
        if(j->cancelled){if(j->runner)return j;continue;}
        if(j->state!="queued"&&j->state!="extracting"&&j->state!="paused")continue;
        if(!selected||j->priority>selected->priority||(j->priority==selected->priority&&j->order<selected->order))selected=j;
    }return selected;}
    void begin(Job& job){
        auto r=std::make_unique<Runner>();r->input=avformat_alloc_context();if(!r->input)throw std::bad_alloc();r->input->interrupt_callback={interrupted,&job};
        AVDictionary* options=nullptr;av_dict_set(&options,"protocol_whitelist","file",0);int code=avformat_open_input(&r->input,job.file.c_str(),nullptr,&options);av_dict_free(&options);checked(code,"Open embedded subtitle source");checked(avformat_find_stream_info(r->input,nullptr),"Read embedded subtitle metadata");
        fs::create_directories(job.directory);r->metadata=std::make_shared<SubtitleCacheData>(*job.data);
        auto* raw=avformat_alloc_context();if(!raw)throw std::bad_alloc();r->metadata->format=std::shared_ptr<AVFormatContext>(raw,[](AVFormatContext* p){avformat_free_context(p);});raw->start_time=r->input->start_time;raw->duration=r->input->duration;
        for(unsigned i=0;i<r->input->nb_streams;++i){auto* source=r->input->streams[i];auto* st=avformat_new_stream(raw,nullptr);if(!st)throw std::bad_alloc();checked(avcodec_parameters_copy(st->codecpar,source->codecpar),"Copy subtitle cache metadata");st->time_base=source->time_base;st->start_time=source->start_time;st->duration=source->duration;st->disposition=source->disposition;av_dict_copy(&st->metadata,source->metadata,0);
            auto* p=source->codecpar;if(p->codec_type==AVMEDIA_TYPE_ATTACHMENT&&(p->codec_id==AV_CODEC_ID_TTF||p->codec_id==AV_CODEC_ID_OTF)&&p->extradata_size>0){
                auto path=job.directory/("font-"+std::to_string(i)+".bin");std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(p->extradata),p->extradata_size);out.close();if(!out)throw std::runtime_error("Cannot write subtitle font cache");r->metadata->fonts[int(i)]=path.u8string();av_freep(&st->codecpar->extradata);st->codecpar->extradata_size=0;av_freep(&p->extradata);p->extradata_size=0;
            }
        }
        std::set<int> wanted;bool all;
        {std::lock_guard<std::mutex> lock(mutex_);wanted=job.wanted;all=job.all||wanted.count(-1);}
        for(unsigned i=0;i<r->input->nb_streams;++i)if(supported(r->input->streams[i]->codecpar)&&(all||wanted.count(int(i)))&&!job.data->packets.count(int(i))){
            auto p=job.directory/("track-"+std::to_string(i)+".partial");r->paths[int(i)]=p;r->outputs[int(i)].open(p,std::ios::binary|std::ios::trunc);if(!r->outputs[int(i)])throw std::runtime_error("Cannot write subtitle cache beside executable");r->tracks.insert(int(i));
        }
        r->packet.reset(av_packet_alloc());if(!r->packet)throw std::bad_alloc();
        {std::lock_guard<std::mutex> lock(mutex_);job.data=r->metadata;job.runner=std::move(r);++job.passes;}
    }
    bool step(Job& job){auto& r=*job.runner;if(r.tracks.empty())return true;
        for(int n=0;n<64;++n){if(interrupted(&job))return false;int code=av_read_frame(r.input,r.packet.get());if(code==AVERROR_EOF)return true;checked(code,"Extract embedded subtitle packets");auto* p=r.packet.get();
            auto out=r.outputs.find(p->stream_index);if(out!=r.outputs.end()){
                if(p->size<0||p->size>64*1024*1024)throw std::runtime_error("Invalid embedded subtitle packet size");
                write_value(out->second,p->pts);write_value(out->second,p->dts);write_value(out->second,p->duration);write_value(out->second,std::int32_t(p->flags));write_value(out->second,std::uint32_t(p->size));out->second.write(reinterpret_cast<const char*>(p->data),p->size);
                write_value(out->second,std::uint32_t(p->side_data_elems));for(int s=0;s<p->side_data_elems;++s){auto& side=p->side_data[s];if(side.size>64*1024*1024)throw std::runtime_error("Invalid subtitle side data");write_value(out->second,std::uint32_t(side.type));write_value(out->second,std::uint32_t(side.size));out->second.write(reinterpret_cast<const char*>(side.data),std::streamsize(side.size));}if(!out->second)throw std::runtime_error("Cannot finish subtitle cache packet");
            }
            av_packet_unref(p);
        }
        {std::lock_guard<std::mutex> lock(mutex_);job.packets+=64;if(r.input->pb){std::error_code ec;auto size=fs::file_size(fs::u8path(job.file),ec);if(!ec&&size)job.progress=std::clamp(double(avio_tell(r.input->pb))/double(size),0.0,.999);}}
        return false;
    }
    void finish(Job& job){auto& r=*job.runner;if(fingerprint(job.file)!=job.stamp)throw std::runtime_error("Source file changed during subtitle extraction");
        auto result=std::make_shared<SubtitleCacheData>(*r.metadata);for(auto& output:r.outputs){output.second.close();if(!output.second)throw std::runtime_error("Cannot finish subtitle cache file");auto part=r.paths.at(output.first),dest=part;dest.replace_extension("packets");std::error_code ec;fs::remove(dest,ec);fs::rename(part,dest);result->packets[output.first]=dest.u8string();}r.published=true;
        std::lock_guard<std::mutex> lock(mutex_);job.data=std::move(result);job.runner.reset();job.progress=1;
        bool complete=ready(job,job.wanted);if(job.all)for(unsigned i=0;i<job.data->format->nb_streams;++i)if(supported(job.data->format->streams[i]->codecpar)&&!job.data->packets.count(int(i)))complete=false;
        // Invalid/unsupported requested streams must fail instead of re-reading forever.
        for(int i:job.wanted)if(i>=0&&(unsigned(i)>=job.data->format->nb_streams||!supported(job.data->format->streams[i]->codecpar)))throw std::runtime_error("Selected embedded subtitle track is unavailable");
        if(job.wanted.count(-1)&&job.data->packets.empty())throw std::runtime_error("No supported embedded subtitles");
        job.state=complete?"ready":"queued";std::ostringstream line;line<<"Subtitles: ready: "<<job.file<<" | "<<job.data->packets.size()<<" track(s), "<<job.seconds<<" s";message(line.str());changed_.notify_all();
    }
    void run(){std::shared_ptr<Job> previous;
#ifdef _WIN32
        bool background=false;
#endif
        for(;;){std::shared_ptr<Job> job;
            bool urgent=false;
            {std::unique_lock<std::mutex> lock(mutex_);changed_.wait(lock,[&]{return stopping_||bool(choose());});if(stopping_)break;job=choose();
                if(previous&&previous!=job&&previous->state=="extracting"){previous->state="paused";message("Subtitles: paused: "+previous->file);}
                if(!job->cancelled){if(!job->runner)message("Subtitles: extracting: "+job->file);else if(previous!=job)message("Subtitles: resumed: "+job->file);job->state="extracting";}previous=job;urgent=job->priority!=0;
            }
#ifdef _WIN32
            // Background mode also lowers I/O priority. A requested Play wait
            // returns to normal priority until its extraction completes.
            if(background==urgent&&SetThreadPriority(GetCurrentThread(),urgent?THREAD_MODE_BACKGROUND_END:THREAD_MODE_BACKGROUND_BEGIN))background=!urgent;
#else
            (void)urgent;
#endif
            auto began=Clock::now();try{
                if(job->cancelled){std::unique_ptr<Runner> old;{std::lock_guard<std::mutex> lock(mutex_);old=std::move(job->runner);}old.reset();std::lock_guard<std::mutex> lock(mutex_);job->state="cancelled";message("Subtitles: cancelled: "+job->file);if(owned(job)&&(job->retained||job->waiters)){job->cancelled=false;job->state="queued";}changed_.notify_all();continue;}
                if(!job->runner)begin(*job);
                bool eof=step(*job);
                {std::lock_guard<std::mutex> lock(mutex_);job->seconds+=std::chrono::duration<double>(Clock::now()-began).count();}
                if(eof&&!job->cancelled)finish(*job);
#ifndef _WIN32
                unsigned delay;{std::lock_guard<std::mutex> lock(mutex_);delay=test_delay_;}if(delay)std::this_thread::sleep_for(std::chrono::milliseconds(delay));
#endif
            }catch(const std::exception& e){std::unique_ptr<Runner> old;{std::lock_guard<std::mutex> lock(mutex_);old=std::move(job->runner);}old.reset();std::lock_guard<std::mutex> lock(mutex_);job->state=job->cancelled||stopping_?"cancelled":"failed";job->error=e.what();message("Subtitles: "+job->state+": "+job->file+" | "+job->error);if(job->cancelled&&owned(job)&&(job->retained||job->waiters)&&!stopping_){job->cancelled=false;job->state="queued";}changed_.notify_all();}
        }
    }
public:
    ~Manager(){shutdown();}
    void shutdown(){
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;for(auto& j:jobs_)j.second->cancelled=true;changed_.notify_all();}
        if(worker_.joinable())worker_.join();
        std::lock_guard<std::mutex> lock(mutex_);jobs_.clear();aliases_.clear();kinds_.clear();std::error_code ec;if(!session_.empty())fs::remove_all(session_,ec);session_.clear();stopping_=false;
    }
    J query(const J& q){auto action=q.at("action").get<std::string>();
        if(action=="shutdown"){shutdown();return true;}
        if(action=="configure"){
            auto parent=q.contains("directory")?fs::absolute(fs::u8path(q.at("directory").get<std::string>())).lexically_normal():executable_folder()/"temp"/"subtitles";
            bool reset;{std::lock_guard<std::mutex> lock(mutex_);reset=!parent_.empty()&&parent_!=parent;}if(reset)shutdown();std::lock_guard<std::mutex> lock(mutex_);parent_=parent;all_=q.value("all",true);
#ifndef _WIN32
            test_delay_=q.value("test_step_delay_ms",0U);
#endif
            return true;
        }
        if(action=="request"){auto tracks=q.at("tracks").get<std::set<int>>();if(!tracks.empty()&&!direct(q.at("file"))){std::lock_guard<std::mutex> lock(mutex_);auto j=request_locked(q.at("file"),tracks,q.value("all",all_),true);if(q.value("urgent",false))j->priority=++priority_;}return true;}
        if(action=="retain"){
            std::set<std::string> keep;for(auto& f:q.at("files"))keep.insert(canonical(f.get<std::string>()));std::lock_guard<std::mutex> lock(mutex_);
            for(auto& pair:jobs_){auto& j=*pair.second;j.retained=keep.count(j.file);if(!j.retained&&!j.waiters&&j.state!="ready"&&j.state!="failed"){j.cancelled=true;if(!j.runner){j.state="cancelled";message("Subtitles: cancelled: "+j.file);}}}changed_.notify_all();return true;
        }
        if(action=="status"){
            J result=J::array();std::lock_guard<std::mutex> lock(mutex_);for(auto& request:q.value("files",J::array())){auto key=lexical(request.at("file"));auto alias=aliases_.find(key);if(alias!=aliases_.end())key=alias->second;auto it=jobs_.find(key);J value={{"key",request.value("key",J())},{"file",key},{"state","missing"}};
                if(it!=jobs_.end()){auto& j=*it->second;auto wanted=request.value("tracks",std::set<int>{});auto state=(!wanted.empty()&&ready(j,wanted))?"ready":j.state;value["state"]=state;value["job_state"]=j.state;value["error"]=j.error;value["progress"]=j.progress;value["passes"]=j.passes;value["packets"]=j.packets;value["tracks"]=J::array();for(auto& p:j.data->packets)value["tracks"].push_back(p.first);}
                else{auto kind=kinds_.find(key);if(kind!=kinds_.end()&&kind->second.text){value["state"]="direct";value["job_state"]="direct";}}
                result.push_back(std::move(value));
            }J log=J::array();if(q.value("drain_logs",true)){for(auto& line:logs_)log.push_back(line);logs_.clear();}return J{{"files",result},{"log",log},{"directory",session_.u8string()}};
        }
        throw std::runtime_error("Unknown subtitle cache action");
    }
    std::shared_ptr<const SubtitleCacheData> wait(const std::string& file,const std::set<int>& tracks,const std::function<bool()>& cancel,const std::function<void(bool)>& preparing){
        if(cancel&&cancel())throw std::runtime_error("Subtitle preparation cancelled");
        if(direct(file,cancel))return {};
        auto notify=[&](bool value){if(preparing)try{preparing(value);}catch(...) {}};
        std::unique_lock<std::mutex> lock(mutex_);auto job=request_locked(file,tracks,all_,true);++job->waiters;job->priority=++priority_;changed_.notify_all();bool announced=false;
        auto leave=[&]{--job->waiters;if(!job->waiters){job->priority=0;if(!job->retained&&job->state!="ready")job->cancelled=true;}changed_.notify_all();};
        try{while(!ready(*job,tracks)){
            if((cancel&&cancel())||job->cancelled||stopping_)throw std::runtime_error("Subtitle preparation cancelled");
            if(job->state=="failed")throw std::runtime_error("Prepare embedded subtitles: "+job->error);
            if(!announced&&preparing){announced=true;lock.unlock();notify(true);lock.lock();}changed_.wait_for(lock,std::chrono::milliseconds(30));
        }
        if((cancel&&cancel())||job->cancelled||stopping_)throw std::runtime_error("Subtitle preparation cancelled");
        auto data=job->data;leave();lock.unlock();if(announced)notify(false);return data;
        }catch(...){leave();lock.unlock();if(announced)notify(false);throw;}
    }
};
Manager& manager(){static Manager value;return value;}
} // namespace
std::string subtitle_cache_query(const std::string& request){return manager().query(J::parse(request)).dump();}
std::shared_ptr<const SubtitleCacheData> subtitle_cache_wait(const std::string& file,const std::set<int>& tracks,std::function<bool()> cancel,std::function<void(bool)> preparing){return manager().wait(file,tracks,cancel,preparing);}
bool read_subtitle_cache_packet(std::ifstream& input,AVPacket* packet,int stream){
    if(input.peek()==std::char_traits<char>::eof()){if(input.bad())throw std::runtime_error("Cannot read subtitle cache");return false;}
    std::int64_t pts,dts,duration;std::int32_t flags;std::uint32_t size;read_value(input,pts);read_value(input,dts);read_value(input,duration);read_value(input,flags);read_value(input,size);if(size>64*1024*1024)throw std::runtime_error("Invalid subtitle cache packet");
    checked(av_new_packet(packet,int(size)),"Read subtitle cache packet");input.read(reinterpret_cast<char*>(packet->data),size);if(!input)throw std::runtime_error("Incomplete subtitle cache packet");packet->pts=pts;packet->dts=dts;packet->duration=duration;packet->flags=flags;packet->stream_index=stream;
    std::uint32_t sides;read_value(input,sides);if(sides>1024)throw std::runtime_error("Invalid subtitle cache side data");for(std::uint32_t i=0;i<sides;++i){std::uint32_t type,length;read_value(input,type);read_value(input,length);if(length>64*1024*1024)throw std::runtime_error("Invalid subtitle cache side data size");auto* bytes=av_packet_new_side_data(packet,AVPacketSideDataType(type),length);if(!bytes)throw std::bad_alloc();input.read(reinterpret_cast<char*>(bytes),length);if(!input)throw std::runtime_error("Incomplete subtitle cache side data");}return true;
}
void prepare_cached_subtitles(const std::string& file,const MediaSpec& spec,std::function<bool()> cancel,std::function<void(bool)> preparing){
    std::map<std::string,std::set<int>> sources;for(auto& sub:spec.subtitles)if(sub.stream!=-2)sources[canonical(sub.file.empty()?file:sub.file)].insert(sub.stream);
    // One preparation phase across both layers, even with different containers.
    bool announced=false;auto notify=[&](bool value){if(preparing)try{preparing(value);}catch(...) {}};
    try{for(auto& source:sources)subtitle_cache_wait(source.first,source.second,cancel,[&](bool waiting){if(waiting&&!announced){announced=true;notify(true);}});}
    catch(...){if(announced)notify(false);throw;}
    if(announced)notify(false);
}
void subtitle_cache_shutdown(){manager().shutdown();}
} // namespace bmd
