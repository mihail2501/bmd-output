#include "gui_api.hpp"
#include "decklink_win.hpp"
#include "media.hpp"
#include "subtitle_cache.hpp"
#include "item_options.hpp"
#include "output_modes.hpp"
#include "output_spec.hpp"
#include "video_layout.hpp"
#include "deinterlace.hpp"
#include "source_info.hpp"
#include "virtual_output.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <streambuf>
#include <mutex>
#include <atomic>
extern "C" {
#include <libavutil/log.h>
}
using J=nlohmann::json;
#ifdef _WIN32
#define BMD_EXPORT __declspec(dllexport)
#else
#define BMD_EXPORT
#endif
static std::mutex avCallbackMutex;
static const BmdCallbacks* avCallback=nullptr;
static void ffmpeg_log(void* ctx,int level,const char* fmt,va_list args){
 if(level>av_log_get_level())return;
 // Probe/validate for another row can log on the UI thread during playback.
 // Hold this lock through delivery so the playing callback cannot expire
 // between loading its pointer and using its context.
 std::lock_guard<std::mutex> lock(avCallbackMutex);auto cb=avCallback;if(!cb)return;
 char line[4096];thread_local int prefix=1;av_log_format_line2(ctx,level,fmt,args,line,sizeof(line),&prefix);
 try{cb->log(cb->context,line);}catch(...){}
}

static const char* engine_query(const char* text,const std::function<bool()>& cancel){
 thread_local std::string response;
 try{if(cancel&&cancel())throw std::runtime_error("Query cancelled");auto q=J::parse(text);auto op=q.at("op").get<std::string>();J data;std::string warning;
  if(op=="devices"){
   data=J::array();try{data=J::parse(bmd::query_devices());}catch(const std::exception& e){warning=std::string("Blackmagic device scan: ")+e.what()+"; Virtual output remains available";}
   data.push_back(bmd::virtual_device_json());
  }
  else if(op=="modes")data=q.at("device")==bmd::virtual_device_index?bmd::virtual_modes_json():J::parse(bmd::query_modes(q.at("device"),q.value("connection","current")));
  else if(op=="check_mode"){
   if(q.at("device")==bmd::virtual_device_index){auto mode=bmd::virtual_mode(q.at("mode"));if(!mode)throw std::runtime_error(bmd::unavailable_mode_message("",q.at("mode")));data=bmd::output_mode_json(*mode);}
   else data=J::parse(bmd::query_mode(q.at("device"),q.value("connection","current"),q.at("mode")));
  }
  else if(op=="subtitle_cache")data=J::parse(bmd::subtitle_cache_query(q.dump()));
  else if(op=="probe")data=J::parse(bmd::probe_json(q.at("file")));
  else if(op=="timeline"){
   auto item=q.at("item");bmd::MediaSpec spec;bmd::apply_item_options(spec,item.dump());spec.seconds=0;spec.timeline_only=true;
   bmd::MediaSource source(item.at("file"),spec,cancel);const auto& info=source.info();
   data=J{{"still",info.still},{"from",info.effective_clip_start},{"duration",info.playback_seconds},{"seconds",info.effective_clip_start+info.playback_seconds}};
  }
  else if(op=="trim_point"){
   auto point=bmd::resolve_video_trim_point(q.at("file"),q.at("time"),q.value("end",false),q.value("audio_stream",-1),q.value("external_audio",false),cancel);
   data=J{{"time",point.seconds},{"previous",point.previous},{"resolved",point.resolved}};
  }
  else if(op=="validate"){
   auto item=q.at("item");bmd::MediaSpec spec;bool configured=false;
   if(item.contains("mode_spec")){
    const auto& m=item["mode_spec"];if(m.value("width",0)>0&&m.value("height",0)>0){
     bmd::Options o;o.aspect=item.value("aspect","4:3");o.settings_json=item.dump();auto scan=m.value("scan","");
     spec=bmd::output_spec(m.at("width"),m.at("height"),m.at("duration"),m.at("timescale"),scan=="interlaced-TFF"?bmd::Scan::TFF:scan=="interlaced-BFF"?bmd::Scan::BFF:bmd::Scan::Progressive,o);configured=true;
    }
   }
   if(!configured)bmd::apply_item_options(spec,item.dump());
   if(item.contains("probe"))if(const auto* st=bmd::primary_video_stream(item.at("probe"))){
    const auto scan=st->value("scan","");
    const bool interlaced=spec.input_scan=="auto"?(scan=="TFF"||scan=="BFF"):spec.input_scan!="prog";
    bmd::align_crop(spec,bmd::crop_grid(bmd::source_chroma_grid(*st),interlaced,spec.deinterlace,spec.input_scan));
    const int height=bmd::half_height_deinterlace(spec.deinterlace)&&spec.input_scan=="auto"&&(scan.empty()||scan=="?")
      ?0:bmd::deinterlaced_height(spec,st->value("height",0),interlaced);
    bmd::validate_crop(spec,st->value("width",0),height);
   }
   if(!spec.logo_file.empty())bmd::validate_png_logo(spec.logo_file);
   bmd::validate_external_audio(spec,cancel);
   bmd::validate_subtitles(item.at("file"),spec,cancel);
   data=bmd::video_filter(spec);
  }
  else if(op=="version")data=J{{"app",bmd::version},{"ffmpeg",bmd::media_version()}};
  else throw std::runtime_error("Unknown engine request");
  response=J{{"ok",true},{"data",data}}.dump();if(!warning.empty())response=J{{"ok",true},{"data",data},{"warning",warning}}.dump();
 }catch(const std::exception& e){response=J{{"ok",false},{"error",e.what()}}.dump();}
 return response.c_str();
}
extern "C" BMD_EXPORT const char* bmd_query(const char* text){return engine_query(text,{});}
extern "C" BMD_EXPORT const char* bmd_query_cancelable(const char* text,void* context,int (*stop)(void*)){
 return engine_query(text,[=]{return stop&&stop(context)!=0;});
}
class LogStream:public std::streambuf{
 const BmdCallbacks* cb;std::string line;std::mutex mutex;
 int overflow(int c)override{if(c==traits_type::eof())return traits_type::not_eof(c);std::lock_guard<std::mutex> l(mutex);line+=char(c);if(c=='\n'||line.size()>4096){cb->log(cb->context,line.c_str());line.clear();}return c;}
 int sync()override{std::lock_guard<std::mutex> l(mutex);if(!line.empty()){cb->log(cb->context,line.c_str());line.clear();}return 0;}
 public:explicit LogStream(const BmdCallbacks* c):cb(c){}~LogStream(){sync();}
};
static int play(const char* text,const BmdCallbacks* cb,BmdMasterVolume master_volume){
 if(!cb||!cb->log||!cb->stop)return 5;
 struct AvLogGuard{int old=av_log_get_level();explicit AvLogGuard(const BmdCallbacks* cb){{std::lock_guard<std::mutex> lock(avCallbackMutex);avCallback=cb;}av_log_set_callback(ffmpeg_log);}~AvLogGuard(){av_log_set_callback(av_log_default_callback);{std::lock_guard<std::mutex> lock(avCallbackMutex);avCallback=nullptr;}av_log_set_level(old);}}avGuard(cb);
 LogStream log(cb);auto oldout=std::cout.rdbuf(&log),olderr=std::cerr.rdbuf(&log);
 struct Restore{std::streambuf* a;std::streambuf* b;~Restore(){std::cout.flush();std::cerr.flush();std::cout.rdbuf(a);std::cerr.rdbuf(b);}}restore{oldout,olderr};
 std::string context;
 try{auto j=J::parse(text);if(j.contains("playlist_row"))context="Playlist row "+std::to_string(j.at("playlist_row").get<int>())+": ";bmd::Options o;o.command=bmd::Command::Play;o.seconds=0;o.device=j.at("device");o.mode=j.at("mode");o.has_mode=true;
  o.connection=j.value("connection","current");o.aspect=j.value("aspect","4:3");o.file=j.at("file");o.settings_json=j.dump();
  if(master_volume)o.master_volume_db=[=]{return master_volume(cb->context);};
  o.repeat_still=[&]{return cb->repeat_still&&cb->repeat_still(cb->context)!=0;};
  o.cancel=[&]{return cb->stop(cb->context)!=0;};o.preview=[&](const unsigned char* p,int w,int h,int stride,double t,double sar){if(cb->frame)cb->frame(cb->context,p,w,h,stride,t,sar);};
  if(cb->timeline)o.timeline=[&](double from,double duration){cb->timeline(cb->context,from,duration);};
  av_log_set_level(j.value("debug",false)?AV_LOG_DEBUG:AV_LOG_WARNING);
  bmd::MediaSpec subtitleSpec;bmd::apply_item_options(subtitleSpec,j.dump());
  bmd::prepare_cached_subtitles(o.file,subtitleSpec,o.cancel,[&](bool waiting){if(cb->preparation)cb->preparation(cb->context,waiting?1:0);});
  return o.device==bmd::virtual_device_index?bmd::play_virtual(o):bmd::run_decklink(o);
 }catch(const std::exception& e){if(cb->stop(cb->context))return 0;cb->log(cb->context,(std::string("ERROR: ")+context+e.what()+"\n").c_str());return 5;}
}
extern "C" BMD_EXPORT int bmd_play(const char* text,const BmdCallbacks* cb){return play(text,cb,nullptr);}
extern "C" BMD_EXPORT int bmd_play_live(const char* text,const BmdCallbacks* cb,BmdMasterVolume master_volume){return play(text,cb,master_volume);}

#include "diagnostic.hpp"
namespace {struct DiagnosticHandle {std::string settings;std::unique_ptr<bmd::DiagnosticSession> session;};}
extern "C" BMD_EXPORT const char* bmd_diagnostic(void** handle,const char* text,const BmdDiagnosticCallbacks* cb){
 thread_local std::string response;
 try{
  if(!handle)throw std::invalid_argument("Missing diagnostic handle");
  if(!text){delete static_cast<DiagnosticHandle*>(*handle);*handle=nullptr;response="{\"ok\":true}";return response.c_str();}
  if(!cb||!cb->stop||!cb->image)throw std::invalid_argument("Missing diagnostic callbacks");
  if(!*handle)*handle=new DiagnosticHandle;auto& state=*static_cast<DiagnosticHandle*>(*handle);auto q=J::parse(text);auto item=q.at("item");auto& controls=item["controls"];
  item.erase("seek");auto settings=item.dump();
  if(!state.session||state.settings!=settings){
   const auto& mode=item.at("mode_spec");bmd::Options options;options.seconds=0;options.aspect=item.value("aspect","auto");options.settings_json=settings;
   auto scan=mode.value("scan","");auto field=scan=="interlaced-TFF"?bmd::Scan::TFF:scan=="interlaced-BFF"?bmd::Scan::BFF:bmd::Scan::Progressive;
   double presentation=-1;
   try{auto full=bmd::output_spec(mode.at("width"),mode.at("height"),mode.at("duration"),mode.at("timescale"),field,options);bmd::MediaSource timeline(item.at("file"),full,[&]{return cb->stop(cb->context)!=0;});presentation=timeline.info().audio_seconds;}catch(const std::exception&){}
   for(int id:{IDC_ITEM_AUDIO_EXTERNAL,IDC_ITEM_AUDIO_TRIM})controls[std::to_string(id)]=false;
   controls[std::to_string(IDC_ITEM_AUDIO_MIXING)]=0;controls[std::to_string(IDC_ITEM_AUDIO_DELAY)]="0";
   controls[std::to_string(IDC_ITEM_AUDIO_VOLUME)]="0";controls[std::to_string(IDC_ITEM_AUDIO_REPLAYGAIN)]=false;
   options.audio=false;options.settings_json=item.dump();auto spec=bmd::output_spec(mode.at("width"),mode.at("height"),mode.at("duration"),mode.at("timescale"),field,options);spec.presentation_seconds=presentation;
   state.session=std::make_unique<bmd::DiagnosticSession>(item.at("file"),spec);state.settings=settings;
  }
  bmd::DiagnosticRequest request;request.stage=q.value("stage","output");request.time=q.value("time",0.0);request.frame=q.value("frame",-1LL);request.bob=q.value("bob",false);
  auto result=state.session->render(request,[&]{return cb->stop(cb->context)!=0;});if(!cb->stop(cb->context))cb->image(cb->context,result.metadata.c_str(),result.bgra.data(),result.width,result.height,result.width*4);response="{\"ok\":true}";
 }catch(const std::exception& e){response=J{{"ok",false},{"cancelled",cb&&cb->stop&&cb->stop(cb->context)!=0},{"error",e.what()}}.dump();}return response.c_str();
}
