#include <windows.h>
#include "win_compat.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include "gui_appearance_win.hpp"
#include "bmd_version.h"
#include "gui_controls_win.hpp"
#include "dialog_redraw_win.hpp"
#include "preview_win.hpp"
#include "resource.h"
#include "bindings.hpp"
#include "wss_controls_win.hpp"
#include "rate_policy.hpp"
#include "source_info.hpp"
#include "device_details.hpp"
#include "decklink/DeckLinkAPIVersion.h"
#include "output_modes.hpp"
#include "gui_api.hpp"
#include "ffmpeg_check_win.hpp"
#include "portable.hpp"
#include "profile_dialogs_win.hpp"
#include "logo_paths.hpp"
#include "audio_paths.hpp"
#include "audio_choices.hpp"
#include "playlist_runtime.hpp"
#include "playlist_drag_win.hpp"
#include "playlist_output.hpp"
#include "playlist_playback.hpp"
#include "trim_units.hpp"
#include "trim_edit.hpp"
#include "subtitle_choices.hpp"
#include "subtitle_cache_ui.hpp"
#include <cwchar>
#include "subtitle_fonts_win.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>
#include <condition_variable>
#include <map>
using J=bmd::Json;namespace fs=std::filesystem;
static GuiAppearance appearance;
static TrackbarValueTip seekTimeTip,volumeTip;
static ULONGLONG volumeTipUntil=0;
static std::atomic<int> masterVolumeDb{0};
static bool showRemaining=false,showPlaylistDuration=false;
static double playlistDuration=0;
static HINSTANCE instance;static HWND mainWindow,logWindow,previewWindow;static fs::path executable,root;
static std::optional<bmd::win::Profile> activeProfile;
static J config=J::object(),items=J::array(),devices=J::array();
static HMODULE engine;static PVOID dllCookie;static BmdQuery queryFn;static BmdCancelableQuery cancelableQueryFn;static BmdPlayLive playFn;static BmdDiagnostic diagnosticFn;
static std::wstring loadedFolder;static std::thread player;static std::atomic<bool> stopRequested{false};
static bool busy=false,paused=false,closing=false,smoke=false,seeking=false;static int repeatMode=0;
static bmd::PlaylistRuntime playlist;
static bmd::win::PlaylistDrag playlistDrag;
static J playbackItem=J::object();
static bmd::StopAction afterStop=bmd::StopAction::Stop;
static int jumpDirection=1;
static bool directJump=false;
static bmd::PlaylistRuntime::Id editingId=0,deferredStartId=0;
static bmd::PlaylistFailures playbackFailures;
static std::string pendingDeviceId,backendError;
static std::mutex backendErrorMutex;
static double backendFrom=0,backendDuration=0;
static std::atomic<bool> receivedPlaybackFrame{false},repeatStillAllowed{false};
static UINT_PTR playbackGeneration=0;
static std::atomic<bool> subtitlesWaiting{false};
static J subtitleDraft=J::object();
static std::map<bmd::PlaylistRuntime::Id,std::string> subtitleStates;
static void syncSubtitleCache();
static void pollSubtitleCache();
static void updateSubtitlePresentation();
static int nextItem(int,int,bool);
static double deferredSeek=0;
static void start(int index,double seek=0,bool newRequest=true);
static void clearPlayback();
static bool pendingSeekAtEnd=false;
static double pendingSeek=0,seekDisplayTime=0;static std::atomic<double> position{0};static std::mutex logMutex;
static std::wstring logText;
static bmd::PreviewMailbox previewMailbox;
static bmd::PreviewRefresh previewRefresh;
static PreviewSurface previewSurface;
static std::atomic<bool> previewNotification{false},previewActive{false};
static bool previewDeferred=false;static bool fullscreen=false;static WINDOWPLACEMENT previewPlacement{sizeof(WINDOWPLACEMENT)};
constexpr UINT WM_FINISHED=WM_APP+1,WM_PREVIEW_READY=WM_APP+2,WM_SUBTITLE_WAIT=WM_APP+3,WM_PLAYBACK_STARTED=WM_APP+4,WM_TRIM_READY=WM_APP+5,WM_PLAYBACK_TIMELINE=WM_APP+6;
constexpr UINT_PTR PREVIEW_DEFERRED=2;
static SIZE mainMinimum{};
static bool previewSizeChanging=false;
static bmd::PreviewDimensions previewBeforeFullClient{};
static void syncPreviewSize();
static void requestPreviewPaint(){
 if(!previewWindow||!IsWindowVisible(previewWindow))return;
 syncPreviewSize();
 auto now=bmd::PreviewRefresh::Clock::now();
 if(previewRefresh.ready(now)){
  if(previewDeferred){KillTimer(previewWindow,PREVIEW_DEFERRED);previewDeferred=false;}
  InvalidateRect(previewWindow,nullptr,FALSE);
 }else if(!previewDeferred){
  previewDeferred=SetTimer(previewWindow,PREVIEW_DEFERRED,previewRefresh.delay_ms(now),nullptr)!=0;
  if(!previewDeferred)InvalidateRect(previewWindow,nullptr,FALSE);
 }
}
static void sizeMainFromTemplate(HWND h){
 RECT client{0,0,319,190};
 if(!MapDialogRect(h,&client))throw std::runtime_error("Cannot convert main dialog units");
 RECT outer=client;
 if(!bmd::win::adjust_window_rect(&outer,DWORD(GetWindowLongPtrW(h,GWL_STYLE)),GetMenu(h)!=nullptr,
      DWORD(GetWindowLongPtrW(h,GWL_EXSTYLE)),bmd::win::window_dpi(h)))throw std::runtime_error("Cannot calculate main window frame");
 mainMinimum={outer.right-outer.left,outer.bottom-outer.top};
 SetWindowPos(h,nullptr,0,0,mainMinimum.cx,mainMinimum.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
}
static void logMainGeometry(HWND h){
 RECT client{},outer{},visible{};GetClientRect(h,&client);GetWindowRect(h,&outer);
 std::ostringstream out;out<<"Main window: 319 x 190 DLU; client="<<client.right<<'x'<<client.bottom
  <<" px; window="<<outer.right-outer.left<<'x'<<outer.bottom-outer.top<<" px";
 if(SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_EXTENDED_FRAME_BOUNDS,&visible,sizeof(visible))))
  out<<"; visible="<<visible.right-visible.left<<'x'<<visible.bottom-visible.top<<" px";
 out<<"; DPI="<<bmd::win::window_dpi(h)<<'\n';
 // This runs on the UI thread immediately after the window is shown.
 std::lock_guard<std::mutex> lock(logMutex);auto str=out.str();
 int n=MultiByteToWideChar(CP_UTF8,0,str.data(),int(str.size()),nullptr,0);std::wstring line(n,0);
 MultiByteToWideChar(CP_UTF8,0,str.data(),int(str.size()),line.data(),n);logText+=line;
}
static std::wstring wide(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);if(!n)throw std::runtime_error("Invalid UTF-8");std::wstring w(n,0);MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),n);return w;}
static std::string narrow(const std::wstring& w){if(w.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);std::string s(n,0);WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);return s;}
static void text(HWND h,int id,const std::string& s){SetDlgItemTextW(h,id,wide(s).c_str());}
static std::string text(HWND h,int id){HWND c=GetDlgItem(h,id);std::wstring w(GetWindowTextLengthW(c)+1,0);GetWindowTextW(c,w.data(),int(w.size()));w.resize(wcslen(w.c_str()));return narrow(w);}
static void log(const std::string& s){std::lock_guard<std::mutex> l(logMutex);std::wstring t=wide(s);for(size_t i=0;(i=t.find(L'\n',i))!=std::wstring::npos;i+=2)if(i==0||t[i-1]!=L'\r')t.insert(i,L"\r");logText+=t;if(logText.size()>500000)logText.erase(0,logText.size()-400000);}
static void error(HWND h,const std::exception& e){log(std::string("ERROR: ")+e.what()+"\n");if(!smoke)MessageBoxW(h,wide(e.what()).c_str(),L"BMD Output",MB_ICONERROR);}
static void combo(HWND h,int id,const std::vector<std::string>& values){auto c=GetDlgItem(h,id);SendMessageW(c,CB_RESETCONTENT,0,0);for(auto& s:values)SendMessageW(c,CB_ADDSTRING,0,LPARAM(wide(s).c_str()));SendMessageW(c,CB_SETCURSEL,0,0);RECT bounds{};GetWindowRect(c,&bounds);SendMessageW(c,CB_SETDROPPEDWIDTH,bounds.right-bounds.left,0);}
static int selected(HWND h,int id){return int(SendDlgItemMessageW(h,id,CB_GETCURSEL,0,0));}
static void select(HWND h,int id,int n){SendDlgItemMessageW(h,id,CB_SETCURSEL,n,0);}
static std::vector<std::string> browse(HWND h,bool save=false,bool multi=false){
 std::vector<wchar_t> buf(65536);OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=h;o.lpstrFile=buf.data();o.nMaxFile=DWORD(buf.size());
 o.lpstrFilter=save?L"BMD playlist (*.bmdplaylist)\0*.bmdplaylist\0All files\0*.*\0":L"Media files\0*.mkv;*.mp4;*.avi;*.mov;*.mpg;*.mpeg;*.vob;*.ts;*.m2ts;*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff;*.webp;*.gif;*.apng;*.wav;*.flac;*.m4a;*.bmdplaylist\0All files\0*.*\0";
 o.lpstrDefExt=save?L"bmdplaylist":nullptr;o.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST)|(multi?OFN_ALLOWMULTISELECT:0);
 if(!(save?GetSaveFileNameW(&o):GetOpenFileNameW(&o)))return {};
 std::vector<std::string> out;std::wstring first=buf.data();auto next=buf.data()+first.size()+1;
 if(!multi||!*next)out.push_back(narrow(first));else while(*next){out.push_back((fs::path(first)/next).u8string());next+=wcslen(next)+1;}return out;
}
static std::string browseLogo(HWND h){
 std::vector<wchar_t> buf(32768);OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=h;o.lpstrFile=buf.data();o.nMaxFile=DWORD(buf.size());
 o.lpstrFilter=L"PNG image (*.png)\0*.png\0";o.lpstrDefExt=L"png";o.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_FILEMUSTEXIST;
 if(!GetOpenFileNameW(&o))return {};return bmd::portable_logo_path(fs::path(buf.data()),root);
}
static std::string browseAudio(HWND h){
 std::vector<wchar_t> buf(32768);OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=h;o.lpstrFile=buf.data();o.nMaxFile=DWORD(buf.size());
 o.lpstrFilter=L"Audio and media files\0*.wav;*.flac;*.mp3;*.m4a;*.aac;*.ac3;*.eac3;*.dts;*.ogg;*.opus;*.wma;*.aif;*.aiff;*.mka;*.mkv;*.mp4;*.mov;*.avi;*.mpg;*.mpeg;*.ts;*.m2ts\0All files\0*.*\0";
 o.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_FILEMUSTEXIST;
 if(!GetOpenFileNameW(&o))return {};return bmd::portable_logo_path(fs::path(buf.data()),root);
}
static std::string browseFolder(HWND h){BROWSEINFOW b{};b.hwndOwner=h;b.lpszTitle=L"FFmpeg shared x64 libraries";b.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;auto pid=SHBrowseForFolderW(&b);if(!pid)return {};wchar_t p[MAX_PATH]{};bool ok=SHGetPathFromIDListW(pid,p);CoTaskMemFree(pid);return ok?narrow(p):"";}
static J placement(HWND h){WINDOWPLACEMENT w{sizeof(w)};GetWindowPlacement(h,&w);auto r=w.rcNormalPosition;return J::array({r.left,r.top,r.right-r.left,r.bottom-r.top});}
static void restore(HWND h,const J& j){if(!j.is_array()||j.size()!=4)return;try{RECT r{j[0],j[1],0,0};int w=j[2],ht=j[3];if(w<100||ht<80)return;r.right=r.left+w;r.bottom=r.top+ht;MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&mi);w=std::min(w,int(mi.rcWork.right-mi.rcWork.left));ht=std::min(ht,int(mi.rcWork.bottom-mi.rcWork.top));SetWindowPos(h,nullptr,std::clamp(int(r.left),int(mi.rcWork.left),int(mi.rcWork.right)-w),std::clamp(int(r.top),int(mi.rcWork.top),int(mi.rcWork.bottom)-ht),w,ht,SWP_NOZORDER);}catch(...) {}}
static J settingsSnapshot(){
 auto snapshot=config;
 snapshot["version"]=1;
 snapshot["format"]="bmd-settings";
 snapshot["items"]=items;
 snapshot["repeat"]=repeatMode;
 snapshot["master_volume_db"]=masterVolumeDb.load();
 if(mainWindow){
  const int device=selected(mainWindow,IDC_MAIN_DEVICE);
  if(device>=0&&device<int(devices.size())){
   snapshot["device_id"]=devices[device].at("id");
   snapshot.erase("choose_device");
  }
 }
 if(mainWindow)snapshot["main_window"]=placement(mainWindow);
 if(logWindow)snapshot["log_window"]=placement(logWindow);
 if(previewWindow)snapshot["preview_window"]=fullscreen?
     J::array({previewPlacement.rcNormalPosition.left,previewPlacement.rcNormalPosition.top,
               previewPlacement.rcNormalPosition.right-previewPlacement.rcNormalPosition.left,
               previewPlacement.rcNormalPosition.bottom-previewPlacement.rcNormalPosition.top}):placement(previewWindow);
 return snapshot;
}
static void save(){
 auto snapshot=settingsSnapshot();
 bmd::write_json(activeProfile->settings,snapshot);
 config.swap(snapshot);
}
static void closeEngine(){
 queryFn=nullptr;cancelableQueryFn=nullptr;playFn=nullptr;diagnosticFn=nullptr;
 if(engine){FreeLibrary(engine);engine=nullptr;}
 if(dllCookie){bmd::win::dll_search().remove_directory(dllCookie);dllCookie=nullptr;}
 loadedFolder.clear();
}
static void unload(){if(queryFn)try{queryFn("{\"op\":\"subtitle_cache\",\"action\":\"shutdown\"}");auto report=J::parse(queryFn("{\"op\":\"subtitle_cache\",\"action\":\"status\",\"files\":[]}"));if(report.value("ok",false))for(auto& line:report["data"].value("log",J::array()))log(line.get<std::string>()+"\n");}catch(...){}subtitleStates.clear();closeEngine();}
static fs::path ffmpegPath(const std::string& folder){
 auto path=fs::u8path(folder.empty()?"ffmpeg":folder);
 if(path.is_relative())path=root/path;
 return fs::absolute(path).lexically_normal();
}
static std::vector<std::string> missingFfmpegFiles(const fs::path& path){
 std::vector<std::string> missing;
 for(const auto* name:{L"avcodec-60.dll",L"avformat-60.dll",L"avfilter-9.dll",L"avutil-58.dll",L"swresample-4.dll",L"swscale-7.dll"}){
  std::error_code ec;
  if(!fs::is_regular_file(path/name,ec))missing.push_back(narrow(name));
 }
 return missing;
}
static std::string missingFfmpegMessage(const fs::path& path,const std::vector<std::string>& files){
 std::string lines;
 for(const auto& file:files)lines+="\n"+file;
 return "Missing FFmpeg libraries\n\nFolder: "+path.u8string()+"\n"+lines+
        "\n\nInstall FFmpeg 6.1.1 shared x64 or choose its folder in File > Settings.";
}
static std::string missingFfmpeg(const fs::path& path){
 const auto missing=missingFfmpegFiles(path);
 return missing.empty()?std::string():missingFfmpegMessage(path,missing);
}
struct EngineLoadFailure : std::runtime_error {
 explicit EngineLoadFailure(DWORD error):std::runtime_error("Cannot load engine or FFmpeg dependencies (Windows "+std::to_string(error)+"). Use a complete FFmpeg 6.1.1 shared x64 DLL set, including its dependencies."),code(error){}
 DWORD code;
};
static void openEngine(const fs::path& path){
 const auto& search=bmd::win::dll_search();
 if(!search)throw std::runtime_error(bmd::win::dll_search_error);
 if(!search.set_default(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS))
  throw std::runtime_error("Cannot configure DLL search (Windows error "+std::to_string(GetLastError())+").");
 dllCookie=search.add_directory(path.c_str());
 if(!dllCookie)throw std::runtime_error("Cannot add FFmpeg directory (Windows error "+std::to_string(GetLastError())+").");
 engine=LoadLibraryExW((root/L"app/bmd-output-engine.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);
 if(!engine){const auto e=GetLastError();closeEngine();throw EngineLoadFailure(e);}
 auto a=GetProcAddress(engine,"bmd_query"),b=GetProcAddress(engine,"bmd_play_live");std::memcpy(&queryFn,&a,sizeof(a));std::memcpy(&playFn,&b,sizeof(b));
 auto c=GetProcAddress(engine,"bmd_diagnostic");std::memcpy(&diagnosticFn,&c,sizeof(c));
 auto cq=GetProcAddress(engine,"bmd_query_cancelable");std::memcpy(&cancelableQueryFn,&cq,sizeof(cq));
 if(!queryFn||!cancelableQueryFn||!playFn||!diagnosticFn){closeEngine();throw std::runtime_error("Incompatible engine DLL");}loadedFolder=path.native();
}
static void load(const std::string& folder){
 const auto path=ffmpegPath(folder);
 if(engine&&loadedFolder==path.native())return;if(busy)throw std::runtime_error("Stop playback before changing FFmpeg libraries");unload();
 if(auto missing=missingFfmpeg(path);!missing.empty())throw std::runtime_error(missing);
 openEngine(path);
 auto cache=J::parse(queryFn(J{{"op","subtitle_cache"},{"action","configure"},{"directory",(root/L"temp"/L"subtitles").u8string()},{"all",config.value("extract_all_subtitles",true)}}.dump().c_str()));if(!cache.value("ok",false)){auto message=cache.value("error","Cannot configure subtitle cache");unload();throw std::runtime_error(message);}
}
static std::string inspectFfmpeg(const fs::path& path){
 J result;
 try{
  const auto missing=missingFfmpegFiles(path);
  if(!missing.empty()){
   const auto more=missing.size()>1?" (+"+std::to_string(missing.size()-1)+")":std::string();
   result={{"summary","FFmpeg libraries missing"},{"detail",missing.front()+more},{"error",missingFfmpegMessage(path,missing)}};
  }else{
   if(!fs::is_regular_file(root/L"app/bmd-output-engine.dll"))throw std::runtime_error("Missing engine DLL.");
   openEngine(path);
   const auto reply=J::parse(queryFn("{\"op\":\"version\"}"));
   if(!reply.value("ok",false))throw std::runtime_error(reply.value("error","Cannot read library versions."));
   const auto& versions=reply.at("data");
   result={{"summary","FFmpeg "+versions.at("ffmpeg").get<std::string>()},{"detail","Engine "+versions.at("app").get<std::string>()}};
  }
 }catch(const EngineLoadFailure& e){result={{"summary","Cannot load DLLs"},{"detail","Windows error "+std::to_string(e.code)},{"error",e.what()}};}
 catch(const std::exception& e){result={{"summary","FFmpeg check failed"},{"detail",e.what()},{"error",e.what()}};}
 return result.dump(-1,' ',false,J::error_handler_t::replace);
}
static J query(const J& q){load(config.value("ffmpeg_folder","ffmpeg"));auto r=J::parse(queryFn(q.dump().c_str()));if(!r.value("ok",false))throw std::runtime_error(r.value("error","Engine query failed"));if(r.contains("warning"))log(r.at("warning").get<std::string>()+"\n");return r.at("data");}
static int row();
static void requestSubtitleItem(const J& item){
 auto resolved=bmd::resolve_item_paths(item,root);
 for(auto& source:bmd::subtitle_cache_sources(resolved))query(J{{"op","subtitle_cache"},{"action","request"},{"file",source.first},{"tracks",source.second},{"all",config.value("extract_all_subtitles",true)}});
}
static void requestSubtitleDraft(const J& item){subtitleDraft=item;try{requestSubtitleItem(item);}catch(const std::exception& e){log(std::string("Subtitle preparation: ")+e.what()+"\n");}}
static void syncSubtitleCache(){
 J keep=J::array();for(auto& item:items){
  auto resolved=bmd::resolve_item_paths(item,root);for(auto& source:bmd::subtitle_cache_sources(resolved))keep.push_back(source.first);
  try{requestSubtitleItem(item);}catch(const std::exception& e){log(std::string("Subtitle preparation: ")+e.what()+"\n");}
 }
 if(queryFn)try{query(J{{"op","subtitle_cache"},{"action","retain"},{"files",keep}});}catch(const std::exception& e){log(std::string("Subtitle preparation: ")+e.what()+"\n");}
 pollSubtitleCache();
}
static void updateSubtitlePresentation(){
 if(!mainWindow)return;std::set<int> rows;
 for(int i=0;i<int(items.size());++i){auto found=subtitleStates.find(playlist.id(i));if(found!=subtitleStates.end()&&bmd::subtitle_preparation_pending(found->second))rows.insert(i);}
 if(seeking&&playlist.current_row()>=0)rows.insert(playlist.current_row());
 appearance.preparing_rows(std::move(rows));bool waiting=false;
 if(!busy){if(paused&&playlist.has_current()){
   int current=playlist.current_row();if(current>=0){auto found=subtitleStates.find(playlist.id(current));waiting=found!=subtitleStates.end()&&bmd::subtitle_preparation_pending(found->second);}
  }else{int target=row();if(target<0)target=nextItem(-1,1,false);if(target>=0){auto found=subtitleStates.find(playlist.id(target));waiting=found!=subtitleStates.end()&&bmd::subtitle_preparation_pending(found->second)&&!bmd::subtitle_cache_sources(items[target]).empty();}}
 }
 appearance.preparing_play(waiting,busy&&subtitlesWaiting,busy&&seeking);
}
static void pollSubtitleCache(){
 if(!queryFn)return;J files=J::array();std::set<bmd::PlaylistRuntime::Id> active;
 for(int i=0;i<int(items.size());++i){auto id=playlist.id(i);auto item=editingId==id&&!subtitleDraft.empty()?subtitleDraft:items[i];
  auto resolved=bmd::resolve_item_paths(item,root);auto sources=bmd::subtitle_cache_sources(resolved);if(!sources.empty())active.insert(id);else sources=bmd::subtitle_cache_sources(resolved,false);
  for(auto& source:sources)files.push_back(J{{"key",id},{"file",source.first},{"tracks",source.second}});
 }
 try{auto report=query(J{{"op","subtitle_cache"},{"action","status"},{"files",files}});subtitleStates.clear();for(auto& line:report.value("log",J::array()))log(line.get<std::string>()+"\n");
  for(auto& file:report["files"]){auto state=file.value("state","");auto id=file["key"].get<bmd::PlaylistRuntime::Id>();
   if(!active.count(id)){auto job=file.value("job_state","");state=job=="extracting"||job=="queued"||job=="paused"?job:"none";}
   subtitleStates[id]=bmd::merge_subtitle_preparation(subtitleStates[id],state);
  }
 }catch(const std::exception& e){log(std::string("Subtitle cache status: ")+e.what()+"\n");}
 updateSubtitlePresentation();
}
static int deviceIndex(){int n=selected(mainWindow,IDC_MAIN_DEVICE);return n>=0&&n<int(devices.size())?devices[n].at("index").get<int>():-1;}
static bool virtualSelected(){return deviceIndex()==bmd::virtual_device_index;}
static void refreshDevices(bool preserveSelection=true){
 if(busy)throw std::runtime_error("Stop playback before refreshing devices");
 clearPlayback();
 std::string wanted=config.value("device_id",std::string());int old=selected(mainWindow,IDC_MAIN_DEVICE);
 if(preserveSelection&&old>=0&&old<int(devices.size()))wanted=devices[old].value("id",wanted);
 try{devices=query(J{{"op","devices"}});}catch(const std::exception& e){
  log(std::string("Device scan: ")+e.what()+"\n");devices=J::array({bmd::virtual_device_json()});
 }
 std::vector<std::string> names;for(auto& d:devices)names.push_back(bmd::device_label(d));
 combo(mainWindow,IDC_MAIN_DEVICE,names);
 const bool chooseDevice=config.value("choose_device",false)||!wanted.empty();
 int pick=chooseDevice?-1:selected(mainWindow,IDC_MAIN_DEVICE);
 for(int i=0;i<int(devices.size());++i)if(devices[i]["id"]==wanted){pick=i;break;}
 select(mainWindow,IDC_MAIN_DEVICE,pick);
 text(mainWindow,IDC_MAIN_STATUS,pick<0?"Select an output device":"Stopped");
}
static std::string clockText(double sec){auto s=static_cast<long long>(std::max(0.0,sec));char b[64];std::snprintf(b,sizeof(b),"%02lld:%02lld:%02lld",s/3600,(s/60)%60,s%60);return b;}
static J newItem(const std::string& path){J c=J::object();for(const auto& b:bindings)c[std::to_string(b.id)]=b.kind==0?J(""):b.kind==1?J(0):J(false);c[std::to_string(IDC_ITEM_INPUT_DAR_NUM)]="16";c[std::to_string(IDC_ITEM_INPUT_DAR_DEN)]="9";c[std::to_string(IDC_ITEM_AUDIO_TRACK)]=1;for(int id:{IDC_ITEM_SUB1_FONT,IDC_ITEM_SUB2_FONT})c[std::to_string(id)]="Arial";for(int id:{IDC_ITEM_AUDIO_DELAY,IDC_ITEM_AUDIO_VOLUME,IDC_ITEM_SUB1_DELAY,IDC_ITEM_SUB2_DELAY,IDC_ITEM_CROP_LEFT,IDC_ITEM_CROP_TOP,IDC_ITEM_CROP_RIGHT,IDC_ITEM_CROP_BOTTOM,IDC_ITEM_LOGO_X,IDC_ITEM_LOGO_Y})c[std::to_string(id)]="0";for(int id:{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO,IDC_ITEM_AUDIO_FROM,IDC_ITEM_AUDIO_TO})c[std::to_string(id)]="00:00:00.000";for(int id:{IDC_ITEM_SUB1_SIZE,IDC_ITEM_SUB2_SIZE})c[std::to_string(id)]="48";return J{{"file",path},{"controls",c},{"skip",false},{"connection","current"},{"mode",0},{"audio_index",-1}};}
static J runtimeSettings(J item){item["still_seconds"]=config.value("still_seconds",10.0);item["hold_last"]=config.value("hold_last",true);item["sd_active_pixels"]=config.value("sd_active_pixels",720);return item;}
static void applyTimeline(J& item,const J& result){
 item["still"]=result.value("still",false);item["seconds"]=result.value("seconds",0.0);item["playback_from"]=result.value("from",0.0);
}
static void updateTimeline(J& item){
 applyTimeline(item,query(J{{"op","timeline"},{"item",bmd::resolve_item_paths(runtimeSettings(item),root)}}));
}
static void probe(J& item,bool timeline=true){
 auto p=query(J{{"op","probe"},{"file",item.at("file")}});item["probe"]=p;item["still"]=p.value("still",false);item["seconds"]=p.value("seconds",0.0);
 for(auto& st:p["streams"])if(st.value("type","")=="video"&&st.value("index",-1)==p.value("best_video",-1)){item["source_fps"]=st.value("fps",0.0);break;}
 if(timeline)updateTimeline(item);
}
static int row(){return ListView_GetNextItem(GetDlgItem(mainWindow,IDC_MAIN_PLAYLIST),-1,LVNI_SELECTED);}
static double itemDuration(const J& item){return std::max(0.0,item.value("seconds",0.0)-item.value("playback_from",0.0));}
static double trackDuration(){
 if(playlist.has_current())return itemDuration(playbackItem);
 const int selectedRow=row();return selectedRow>=0&&selectedRow<int(items.size())?itemDuration(items[selectedRow]):0;
}
static void updateElapsed(double elapsed){text(mainWindow,IDC_MAIN_TIME_ELAPSED,clockText(showRemaining?trackDuration()-std::max(0.0,elapsed):elapsed));}
static void updateTotal(){
 double total=showPlaylistDuration?playlistDuration:trackDuration();
 const int current=playlist.current_row();
 if(showPlaylistDuration&&current>=0&&current<int(items.size()))total+=itemDuration(playbackItem)-itemDuration(items[current]);
 text(mainWindow,IDC_MAIN_TIME_TOTAL,clockText(total));
}
static double currentElapsed(){
 if(!playlist.has_current())return 0;
 const double at=busy&&stopRequested&&afterStop==bmd::StopAction::Seek?pendingSeek:position.load();
 return at-playbackItem.value("playback_from",0.0);
}
static std::string playingStatus(){
 const auto name=fs::u8path(playbackItem.value("file","")).filename().u8string();
 return name.empty()?"Playing":"Playing - "+name;
}
static void updatePlaylistButtons();
static bool rebuildingPlaylist=false;
static void refreshList(int pick=-1,int selectedCount=1,int focused=-1){
 if(playlist.size()!=int(items.size()))throw std::logic_error("Playlist identities and rows differ");
 HWND list=GetDlgItem(mainWindow,IDC_MAIN_PLAYLIST);
 struct RefreshGuard {
  RefreshGuard(){rebuildingPlaylist=true;}
  ~RefreshGuard(){rebuildingPlaylist=false;}
 };
 {
  RefreshGuard guard;
  ListView_DeleteAllItems(list);
  playlistDuration=0;
  for(int i=0;i<int(items.size());++i){
   const auto& item=items[i];
   auto num=wide(std::to_string(i+1));
   LVITEMW row{};row.mask=LVIF_TEXT;row.iItem=i;row.pszText=num.data();
   ListView_InsertItem(list,&row);
   const auto duration=itemDuration(item);playlistDuration+=duration;
   const std::vector<std::string> columns={fs::u8path(item.value("file","")).filename().u8string(),
                                         clockText(duration),item.value("mode_name","Not set"),item.value("skip",false)?"Yes":""};
   for(int column=0;column<int(columns.size());++column){
    auto label=wide(columns[column]);
    ListView_SetItemText(list,i,column+1,label.data());
   }
  }
  if(pick>=0&&pick<int(items.size())){
   for(int n=pick;n<pick+selectedCount&&n<int(items.size());++n)
    ListView_SetItemState(list,n,LVIS_SELECTED,LVIS_SELECTED);
   if(focused<0)focused=pick;
   ListView_SetItemState(list,focused,LVIS_FOCUSED,LVIS_FOCUSED);
   ListView_SetSelectionMark(list,focused);
   ListView_EnsureVisible(list,focused,FALSE);
  }
 }
 updateTotal();
 updatePlaylistButtons();
}
static void removeSelectedRows(HWND list){
 const auto rows=bmd::win::selected_playlist_rows(list);
 if(rows.empty())return;
 playlistDrag.cancel();
 for(auto it=rows.rbegin();it!=rows.rend();++it){
  items.erase(*it);
  playlist.erase(*it);
 }
 syncSubtitleCache();
 refreshList(std::min(rows.front(),int(items.size())-1));
 save();
}
static void movePlaylistRows(const std::vector<int>& selected,int boundary,int focusRow){
 const auto move=bmd::plan_playlist_move(selected,boundary,int(items.size()));
 const auto focus=std::lower_bound(selected.begin(),selected.end(),focusRow);
 const int focused=move.first+(focus!=selected.end()&&*focus==focusRow?int(focus-selected.begin()):0);
 playlistDrag.cancel();
 if(move.order.empty())return;
 J reordered=J::array();
 reordered.get_ref<J::array_t&>().reserve(items.size());
 for(int old:move.order)reordered.push_back(items[old]);
 playlist.move(move);
 items.swap(reordered);
 refreshList(move.first,move.count,focused);
 save();
}
static void addFiles(const std::vector<std::string>& files){
 if(files.empty())return;
 playlistDrag.cancel();
 for(auto& path:files){auto item=newItem(path);try{probe(item);}catch(const std::exception& e){log(e.what()+std::string("\n"));}items.push_back(item);playlist.append();}
 refreshList(int(items.size())-1);save();
}
static std::vector<bool> skippedRows(){std::vector<bool> skip;for(const auto& item:items)skip.push_back(item.value("skip",false));return skip;}
static void updatePlaylistButtons(){
 if(!mainWindow)return;int n=row();bool selected=n>=0&&n<int(items.size());
 const int current=playlist.current_row();
 repeatStillAllowed=current>=0&&!items[current].value("skip",false)&&(repeatMode==2||(repeatMode==1&&items.size()==1));
 auto enable=[&](int id,bool on){EnableWindow(GetDlgItem(mainWindow,id),on);};
 enable(IDC_MAIN_PLAYLIST_ADD,true);enable(IDC_MAIN_PLAYLIST_REMOVE,selected);
 const HWND list=GetDlgItem(mainWindow,IDC_MAIN_PLAYLIST);
 const int last=int(items.size())-1;
 const bool lastSelected=last>=0&&(ListView_GetItemState(list,last,LVIS_SELECTED)&LVIS_SELECTED)!=0;
 enable(IDC_MAIN_PLAYLIST_UP,selected&&n>0);
 enable(IDC_MAIN_PLAYLIST_DOWN,selected&&!lastSelected);
 enable(IDC_MAIN_PLAYLIST_SKIP,selected);enable(IDC_MAIN_PLAYLIST_CLEAR,!items.empty());
 enable(IDC_MAIN_PLAYLIST_SETTINGS,playlist.editable(n,busy));
 updateSubtitlePresentation();
}
static void updateProfileSwitchCommand(){
 EnableMenuItem(GetMenu(mainWindow),IDM_FILE_SWITCH_PROFILE,MF_BYCOMMAND|(!busy&&!paused?MF_ENABLED:MF_GRAYED));
}
static void settingsEnabled(bool enabled){
 for(int id:{IDC_MAIN_DEVICE,IDC_MAIN_DEVICE_REFRESH})EnableWindow(GetDlgItem(mainWindow,id),enabled);
 for(int id:{IDM_FILE_SETTINGS,IDM_FILE_LOAD_PLAYLIST})
  EnableMenuItem(GetMenu(mainWindow),id,MF_BYCOMMAND|(enabled?MF_ENABLED:MF_GRAYED));
 updateProfileSwitchCommand();
 updatePlaylistButtons();
}
static constexpr UINT_PTR settingsCheckTimer=1;
static constexpr double maxStillDuration=86400;
static std::optional<double> readStillDuration(HWND h){
 const auto value=text(h,IDC_SETTINGS_STILL_SECONDS);
 try{
  std::size_t used=0;
  const double duration=std::stod(value,&used);
  if(used==value.size()&&std::isfinite(duration)&&duration>0&&duration<=maxStillDuration)return duration;
 }catch(const std::logic_error&){}
 return {};
}
static void writeStillDuration(HWND h,double duration){
 std::ostringstream str;
 str<<std::setprecision(12)<<duration;
 text(h,IDC_SETTINGS_STILL_SECONDS,str.str());
}
static void settingsCheckStatus(HWND h,const std::string& summary,const std::string& detail={}){
 const auto label=GetDlgItem(h,IDC_SETTINGS_INFO);
 RECT rect{};
 GetClientRect(label,&rect);
 const auto dc=GetDC(label);
 const auto font=reinterpret_cast<HFONT>(SendMessageW(label,WM_GETFONT,0,0));
 const auto saved=dc&&font?SelectObject(dc,font):nullptr;
 const auto fit=[&](const std::string& value){
  auto line=wide(value);
  std::replace_if(line.begin(),line.end(),[](wchar_t c){return c==L'\r'||c==L'\n'||c==L'\t';},L' ');
  if(dc&&!line.empty()){
   SIZE extent{};
   if(GetTextExtentPoint32W(dc,line.c_str(),int(line.size()),&extent)&&extent.cx>rect.right){
    SIZE ellipsis{};
    GetTextExtentPoint32W(dc,L"…",1,&ellipsis);
    int count=0;
    GetTextExtentExPointW(dc,line.c_str(),int(line.size()),std::max(0L,rect.right-ellipsis.cx),&count,nullptr,&extent);
    if(count>0&&line[count-1]>=0xd800&&line[count-1]<=0xdbff)--count;
    line.resize(count);
    line+=L'…';
   }
  }
  return line;
 };
 const auto first=fit(summary);
 const auto second=fit(detail);
 if(saved)SelectObject(dc,saved);
 if(dc)ReleaseDC(label,dc);
 SetWindowTextW(label,(second.empty()?first:first+L"\r\n"+second).c_str());
}
struct SettingsDialog {
 bmd::win::HoverTips tips;
 bmd::win::FfmpegCheck check;
 std::optional<std::string> checkedFolder;

 void stopCheck(HWND h){
  KillTimer(h,settingsCheckTimer);
  check.cancel();
 }
 void checkFailed(HWND h,const std::exception& e){
  stopCheck(h);
  settingsCheckStatus(h,"FFmpeg check failed",e.what());
  log(std::string("FFmpeg check: ")+e.what()+"\n");
 }
 void checkFolder(HWND h){
  const auto folder=text(h,IDC_SETTINGS_FFMPEG);
  if(checkedFolder==folder)return;
  checkedFolder=folder;
  settingsCheckStatus(h,"Checking…");
  try{
   check.start(executable,ffmpegPath(folder));
   if(!SetTimer(h,settingsCheckTimer,50,nullptr))throw std::runtime_error("Cannot monitor FFmpeg check.");
  }catch(const std::exception& e){checkFailed(h,e);}
 }
 void pollCheck(HWND h){
  try{
   const auto payload=check.poll();
   if(!payload)return;
   KillTimer(h,settingsCheckTimer);
   const auto result=J::parse(*payload);
   settingsCheckStatus(h,result.at("summary").get<std::string>(),result.at("detail").get<std::string>());
   if(result.contains("error"))log("FFmpeg check: "+result.at("error").get<std::string>()+"\n");
  }catch(const std::exception& e){checkFailed(h,e);}
 }
};
static void saveSettingsDialog(HWND h){
 const auto duration=readStillDuration(h);
 if(!duration)throw std::runtime_error("Still image duration must be above zero and at most 86400 seconds");
 config["still_seconds"]=*duration;
 config["sd_active_pixels"]=IsDlgButtonChecked(h,IDC_SETTINGS_SD_ACTIVE_704)==BST_CHECKED?704:720;
 config["hold_last"]=IsDlgButtonChecked(h,IDC_SETTINGS_HOLD_LAST)==BST_CHECKED;
 config["extract_all_subtitles"]=IsDlgButtonChecked(h,IDC_SETTINGS_SUB_ALL)==BST_CHECKED;
 config["ffmpeg_folder"]=text(h,IDC_SETTINGS_FFMPEG);
 config["debug"]=selected(h,IDC_SETTINGS_LOGLEVEL)==1;
 config["skip_unplayable"]=IsDlgButtonChecked(h,IDC_SETTINGS_SKIP_UNPLAYABLE)==BST_CHECKED;
 for(auto& item:items)try{updateTimeline(item);}catch(const std::exception& e){log(std::string("Timeline: ")+e.what()+"\n");}
 if(queryFn)query(J{{"op","subtitle_cache"},{"action","configure"},{"directory",(root/L"temp"/L"subtitles").u8string()},{"all",config.value("extract_all_subtitles",true)}});
 syncSubtitleCache();
 refreshList(row());
 config["button_style"]=IsDlgButtonChecked(h,IDC_SETTINGS_BUTTON_SOLID)==BST_CHECKED?"solid":"outline";
 save();
 appearance.button_style(config.value("button_style","outline")=="solid");
}
static INT_PTR CALLBACK settingsProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 auto* dialog=reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 try{
 if(msg==WM_INITDIALOG){
  text(h,IDC_SETTINGS_FFMPEG,config.value("ffmpeg_folder","ffmpeg"));
  combo(h,IDC_SETTINGS_LOGLEVEL,{"Normal","Debug"});
  select(h,IDC_SETTINGS_LOGLEVEL,config.value("debug",false)?1:0);
  CheckDlgButton(h,IDC_SETTINGS_SKIP_UNPLAYABLE,config.value("skip_unplayable",false)?BST_CHECKED:BST_UNCHECKED);
  writeStillDuration(h,config.value("still_seconds",10.0));
  SendDlgItemMessageW(h,IDC_SETTINGS_STILL_SECONDS_SPIN,UDM_SETRANGE32,WPARAM(-86400),86400);
  SendDlgItemMessageW(h,IDC_SETTINGS_STILL_SECONDS_SPIN,UDM_SETPOS32,0,0);
  CheckDlgButton(h,IDC_SETTINGS_HOLD_LAST,config.value("hold_last",true)?BST_CHECKED:BST_UNCHECKED);
  CheckDlgButton(h,IDC_SETTINGS_SUB_ALL,config.value("extract_all_subtitles",true)?BST_CHECKED:BST_UNCHECKED);
  CheckRadioButton(h,IDC_SETTINGS_SD_ACTIVE_720,IDC_SETTINGS_SD_ACTIVE_704,config.value("sd_active_pixels",720)==704?IDC_SETTINGS_SD_ACTIVE_704:IDC_SETTINGS_SD_ACTIVE_720);
  CheckRadioButton(h,IDC_SETTINGS_BUTTON_OUTLINE,IDC_SETTINGS_BUTTON_SOLID,config.value("button_style","outline")=="solid"?IDC_SETTINGS_BUTTON_SOLID:IDC_SETTINGS_BUTTON_OUTLINE);
  auto state=std::make_unique<SettingsDialog>();
  state->tips.init(h,instance);
  state->tips.add(bmd::win::tooltip_bindings::settings);
  SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state.get()));
  dialog=state.release();
  dialog->checkFolder(h);
  return TRUE;
 }
 if(!dialog)return FALSE;
 if(msg==WM_DESTROY){
  dialog->stopCheck(h);
  dialog->tips.reset();
  return TRUE;
 }
 if(msg==WM_NCDESTROY){
  SetWindowLongPtrW(h,GWLP_USERDATA,0);
  delete dialog;
  return FALSE;
 }
 if(msg==WM_TIMER&&wp==settingsCheckTimer){dialog->pollCheck(h);return TRUE;}
 if(msg==WM_NOTIFY){
  const auto* change=reinterpret_cast<const NMUPDOWN*>(lp);
  if(change->hdr.idFrom==IDC_SETTINGS_STILL_SECONDS_SPIN&&change->hdr.code==UDN_DELTAPOS){
   const double current=readStillDuration(h).value_or(config.value("still_seconds",10.0));
   const double next=std::min(maxStillDuration,current+change->iDelta);
   if(next>0)writeStillDuration(h,next);
   // The buddy is fractional. Keep the up-down's own position independent.
   SetWindowLongPtrW(h,DWLP_MSGRESULT,TRUE);
   return TRUE;
  }
 }
 if(msg==WM_COMMAND){
  const int id=LOWORD(wp),code=HIWORD(wp);
  if(id==IDC_SETTINGS_FFMPEG){
   if(code==EN_CHANGE){
    dialog->stopCheck(h);
    dialog->checkedFolder.reset();
    settingsCheckStatus(h,"");
   }else if(code==EN_KILLFOCUS)dialog->checkFolder(h);
   return TRUE;
  }
  if(id==IDC_SETTINGS_BROWSE&&code==BN_CLICKED){
   const auto folder=browseFolder(h);
   if(!folder.empty()){
    const auto relative=fs::u8path(folder).lexically_relative(root);
    text(h,IDC_SETTINGS_FFMPEG,!relative.empty()&&*relative.begin()!=L".."?relative.u8string():folder);
    dialog->checkFolder(h);
   }
   return TRUE;
  }
  if(id==IDOK){
   saveSettingsDialog(h);
   EndDialog(h,IDOK);
   return TRUE;
  }
  if(id==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
 }
 }catch(const std::exception& e){error(h,e);}
 return FALSE;
}
static bmd::win::HoverTips logTips;
static INT_PTR CALLBACK logProc(HWND h,UINT m,WPARAM wp,LPARAM){if(m==WM_INITDIALOG){logTips.init(h,instance);logTips.set(IDC_LOG_CLEAR,IDS_TIP_LOG_CLEAR);SendDlgItemMessageW(h,IDC_LOG_TEXT,EM_SETLIMITTEXT,600000,0);restore(h,config.value("log_window",J()));{std::lock_guard<std::mutex> l(logMutex);SetDlgItemTextW(h,IDC_LOG_TEXT,logText.c_str());}return TRUE;}if(m==WM_SIZE){RECT r;GetClientRect(h,&r);RECT u{0,0,7,7};MapDialogRect(h,&u);RECT b{0,0,60,14};MapDialogRect(h,&b);MoveWindow(GetDlgItem(h,IDC_LOG_TEXT),u.right,u.bottom,std::max(10L,r.right-2*u.right),std::max(10L,r.bottom-3*u.bottom-b.bottom),TRUE);MoveWindow(GetDlgItem(h,IDC_LOG_CLEAR),r.right-u.right-b.right,r.bottom-u.bottom-b.bottom,b.right,b.bottom,TRUE);bmd::redraw_resized_dialog(h);return TRUE;}if(m==WM_COMMAND&&LOWORD(wp)==IDC_LOG_CLEAR){std::lock_guard<std::mutex> l(logMutex);logText.clear();SetDlgItemTextW(h,IDC_LOG_TEXT,L"");return TRUE;}if(m==WM_CLOSE||(m==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){config["log_window"]=placement(h);DestroyWindow(h);return TRUE;}if(m==WM_DESTROY){logTips.reset();logWindow=nullptr;appearance.auxiliary_windows(false,previewWindow!=nullptr);}return FALSE;}
struct DeviceDetails {
 std::wstring contents;
 SIZE minimum{};
 bmd::win::HoverTips tips;
};
static void layoutDeviceDetails(HWND h){
 RECT r{};GetClientRect(h,&r);RECT margin{0,0,7,7},button{0,0,55,14};MapDialogRect(h,&margin);MapDialogRect(h,&button);
 const int y=r.bottom-margin.bottom-button.bottom;
 MoveWindow(GetDlgItem(h,IDC_DETAILS_TEXT),margin.right,margin.bottom,std::max(1L,r.right-2*margin.right),std::max(1L,y-2*margin.bottom),TRUE);
 MoveWindow(GetDlgItem(h,IDC_DETAILS_COPY),r.right-margin.right-button.right,y,button.right,button.bottom,TRUE);
 bmd::redraw_resized_dialog(h);
}
static INT_PTR CALLBACK detailsProc(HWND h,UINT m,WPARAM wp,LPARAM lp){
 auto d=reinterpret_cast<DeviceDetails*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 try{
  if(m==WM_INITDIALOG){d=reinterpret_cast<DeviceDetails*>(lp);SetWindowLongPtrW(h,GWLP_USERDATA,lp);SendDlgItemMessageW(h,IDC_DETAILS_TEXT,EM_SETLIMITTEXT,0x7ffffffe,0);SetDlgItemTextW(h,IDC_DETAILS_TEXT,d->contents.c_str());
   d->tips.init(h,instance);d->tips.set(IDC_DETAILS_COPY,IDS_TIP_DETAILS_COPY);
   RECT r{0,0,260,140};MapDialogRect(h,&r);bmd::win::adjust_window_rect(&r,DWORD(GetWindowLongPtrW(h,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtrW(h,GWL_EXSTYLE)),bmd::win::window_dpi(h));d->minimum={r.right-r.left,r.bottom-r.top};layoutDeviceDetails(h);return TRUE;}
  if(!d)return FALSE;
  if(m==WM_SIZE){layoutDeviceDetails(h);return TRUE;}
  if(m==WM_GETMINMAXINFO){auto info=reinterpret_cast<MINMAXINFO*>(lp);info->ptMinTrackSize={d->minimum.cx,d->minimum.cy};return TRUE;}
  if(m==WM_COMMAND){switch(LOWORD(wp)){
   case IDC_DETAILS_COPY:{
    const SIZE_T bytes=(d->contents.size()+1)*sizeof(wchar_t);HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!data)throw std::runtime_error("Cannot allocate clipboard text");
    void* target=GlobalLock(data);if(!target){GlobalFree(data);throw std::runtime_error("Cannot prepare clipboard text");}std::memcpy(target,d->contents.c_str(),bytes);GlobalUnlock(data);
    if(!OpenClipboard(h)){GlobalFree(data);throw std::runtime_error("Clipboard is busy");}EmptyClipboard();bool ok=SetClipboardData(CF_UNICODETEXT,data)!=nullptr;CloseClipboard();if(!ok){GlobalFree(data);throw std::runtime_error("Cannot copy device details");}return TRUE;
   }
   case IDCANCEL:EndDialog(h,IDCANCEL);return TRUE;
  }}
  if(m==WM_CLOSE){EndDialog(h,IDCANCEL);return TRUE;}
 }catch(const std::exception& e){error(h,e);}return FALSE;
}
static void showDeviceDetails(HWND h,const J& device){DeviceDetails d;d.contents=wide(bmd::device_details_text(device));if(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_DEVICE_DETAILS),h,detailsProc,LPARAM(&d))==-1)throw std::runtime_error("Cannot create device details window");}

static HICON loadWindowIcon(int resource,int width,int height){
 return static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(resource),IMAGE_ICON,width,height,0));
}
struct WindowIcons {
 HICON large=nullptr,small=nullptr;
 ~WindowIcons(){reset();}
 void reset(){
  if(large)DestroyIcon(large);
  if(small)DestroyIcon(small);
  large=small=nullptr;
 }
 void set(HWND h,int resource){
  const UINT dpi=bmd::win::window_dpi(h);
  large=loadWindowIcon(resource,bmd::win::system_metric(SM_CXICON,dpi),bmd::win::system_metric(SM_CYICON,dpi));
  small=loadWindowIcon(resource,bmd::win::system_metric(SM_CXSMICON,dpi),bmd::win::system_metric(SM_CYSMICON,dpi));
  if(large)SendMessageW(h,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(large));
  if(small)SendMessageW(h,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(small));
 }
};
static WindowIcons mainIcons,previewIcons;

struct AboutDialog {
 HICON icon=nullptr;
 HFONT titleFont=nullptr;
 ~AboutDialog(){if(icon)DestroyIcon(icon);if(titleFont)DeleteObject(titleFont);}
};
static INT_PTR CALLBACK aboutProc(HWND h,UINT m,WPARAM wp,LPARAM lp){
 if(m==WM_INITDIALOG){
  auto& about=*reinterpret_cast<AboutDialog*>(lp);
  const int iconSize=MulDiv(64,bmd::win::window_dpi(h),96);
  about.icon=loadWindowIcon(IDI_BMD_OUTPUT,iconSize,iconSize);
  if(about.icon)SendDlgItemMessageW(h,IDC_ABOUT_ICON,STM_SETICON,reinterpret_cast<WPARAM>(about.icon),0);
  const HWND title=GetDlgItem(h,IDC_ABOUT_NAME);
  LOGFONTW font{};
  auto base=reinterpret_cast<HFONT>(SendMessageW(title,WM_GETFONT,0,0));
  if(GetObjectW(base,sizeof(font),&font)){
   font.lfHeight*=2;
   about.titleFont=CreateFontIndirectW(&font);
   if(about.titleFont)SendMessageW(title,WM_SETFONT,reinterpret_cast<WPARAM>(about.titleFont),FALSE);
  }
  SetDlgItemTextW(h,IDC_ABOUT_VERSION,L"Version " TEXT(BMD_PRODUCT_VERSION));
  SetDlgItemTextW(h,IDC_ABOUT_DECKLINK,L"DeckLink API " TEXT(BLACKMAGIC_DECKLINK_API_VERSION_STRING));
  SetDlgItemTextW(h,IDC_ABOUT_COPYRIGHT,TEXT(BMD_COPYRIGHT));
  return TRUE;
 }
 if(m==WM_CLOSE||(m==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(h,IDCANCEL);return TRUE;}
 return FALSE;
}
static void showAbout(HWND h){
 AboutDialog about;
 if(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_ABOUT),h,aboutProc,reinterpret_cast<LPARAM>(&about))==-1)
  throw std::runtime_error("Cannot create About window");
}
struct SubtitleControls{int external,file,browse,track,font,encoding,size,sizeSpin,delay,delaySpin,bold,fileLabel,fontLabel,encodingLabel,sizeLabel,delayLabel;};
static constexpr SubtitleControls subtitleControls[2]={
 {IDC_ITEM_SUB1_EXTERNAL,IDC_ITEM_SUB1_FILE,IDC_ITEM_SUB1_BROWSE,IDC_ITEM_SUB1_TRACK,IDC_ITEM_SUB1_FONT,IDC_ITEM_SUB1_ENCODING,IDC_ITEM_SUB1_SIZE,IDC_ITEM_SUB1_SIZE_SPIN,IDC_ITEM_SUB1_DELAY,IDC_ITEM_SUB1_DELAY_SPIN,IDC_ITEM_SUB1_BOLD,IDC_ITEM_SUB1_FILE_LABEL,IDC_ITEM_SUB1_FONT_LABEL,IDC_ITEM_SUB1_ENCODING_LABEL,IDC_ITEM_SUB1_SIZE_LABEL,IDC_ITEM_SUB1_DELAY_LABEL},
 {IDC_ITEM_SUB2_EXTERNAL,IDC_ITEM_SUB2_FILE,IDC_ITEM_SUB2_BROWSE,IDC_ITEM_SUB2_TRACK,IDC_ITEM_SUB2_FONT,IDC_ITEM_SUB2_ENCODING,IDC_ITEM_SUB2_SIZE,IDC_ITEM_SUB2_SIZE_SPIN,IDC_ITEM_SUB2_DELAY,IDC_ITEM_SUB2_DELAY_SPIN,IDC_ITEM_SUB2_BOLD,IDC_ITEM_SUB2_FILE_LABEL,IDC_ITEM_SUB2_FONT_LABEL,IDC_ITEM_SUB2_ENCODING_LABEL,IDC_ITEM_SUB2_SIZE_LABEL,IDC_ITEM_SUB2_DELAY_LABEL}};
static bool subtitleField(int id){for(auto& c:subtitleControls)for(int n:{c.external,c.file,c.track,c.font,c.encoding,c.size,c.delay,c.bold})if(id==n)return true;return false;}
static std::string subtitleKey(int layer,const std::string& suffix="index"){return "subtitle"+std::to_string(layer+1)+"_"+suffix;}
struct SubtitleDialog{bool external=false;J probe=J::object();std::string path,error;std::vector<int> rows;};
struct VideoTrimCache {std::string key,value;};
enum class TrimAction { Edit, Units, Preview, Save };
struct TrimJob {
 struct Field {int id;std::string value;VideoTrimCache cache;};
 TrimAction action;
 std::vector<Field> fields;
 std::vector<HWND> disabled;
 J item;
 std::thread worker;
 std::atomic<bool> cancelled{false};
 std::string error,previousStatus;
 HWND focus=nullptr;
 bool saveAfter=false;
 explicit TrimJob(TrimAction action):action(action){}
 ~TrimJob(){cancelled=true;if(worker.joinable())worker.join();}
};
struct ItemDialog{J item,modes=J::array(),audioProbe=J::object();HWND pages[4]{};std::vector<std::string> connections,resolutions;std::vector<int> modeRows,audioRows,mixingRows;bool audioExternal=false;std::string audioProbePath,audioProbeError;DialogTabs tabs;bmd::win::HoverTips tips[4];HWND diagnostic=nullptr;std::string probedFile;int videoTrimUnit=0,audioTrimUnit=0;bool updatingTrim=false,ending=false;VideoTrimCache videoTrimCache[2];std::unique_ptr<TrimJob> trimJob;SubtitleDialog subs[2];std::vector<SubtitleFont> fonts;HFONT boldFont=nullptr;~ItemDialog(){if(boldFont)DeleteObject(boldFont);}};
struct TrimUpdateGuard{bool& value;bool old;explicit TrimUpdateGuard(bool& v):value(v),old(v){value=true;}~TrimUpdateGuard(){value=old;}};
static bool audioTrimField(int id){return id==IDC_ITEM_AUDIO_TRIM||id==IDC_ITEM_AUDIO_TRIM_UNIT||id==IDC_ITEM_AUDIO_FROM||id==IDC_ITEM_AUDIO_TO;}
static int mixingValue(const ItemDialog& d){int n=selected(d.pages[2],IDC_ITEM_AUDIO_MIXING);return n>=0&&n<int(d.mixingRows.size())?d.mixingRows[n]:0;}
static constexpr int cropFields[]={IDC_ITEM_CROP_LEFT,IDC_ITEM_CROP_TOP,IDC_ITEM_CROP_RIGHT,IDC_ITEM_CROP_BOTTOM};
static bool cropField(int id){return std::find(std::begin(cropFields),std::end(cropFields),id)!=std::end(cropFields);}
static bmd::ChromaGrid cropGrid(const ItemDialog& d){
 auto h=d.pages[1];if(IsDlgButtonChecked(h,IDC_ITEM_CROP_PRECISE)==BST_CHECKED)return {};
 auto probe=d.item.find("probe");if(probe==d.item.end())return {};
 const auto* source=bmd::primary_video_stream(*probe);if(!source)return {};
 const int scan=selected(h,IDC_ITEM_INPUT_SCAN),method=selected(h,IDC_ITEM_DEINTERLACE_FILTER);
 const auto sourceScan=source->value("scan","");
 const bool interlaced=scan==2||scan==3||(scan<=0&&(sourceScan=="TFF"||sourceScan=="BFF"));
 return bmd::crop_grid(bmd::source_chroma_grid(*source),interlaced,bmd::deinterlace_value(std::max(0,method)),scan==1?"prog":"auto");
}
static int cropStep(bmd::ChromaGrid grid,int id){return id==IDC_ITEM_CROP_LEFT||id==IDC_ITEM_CROP_RIGHT?grid.x:grid.y;}
static std::string alignedCropText(std::string value,int step){
 try{
  std::size_t used=0;double n=std::stod(value,&used);
  if(used==value.size()&&std::isfinite(n)&&n>=-8192&&n<=8192)
   return std::to_string(bmd::round_crop_up(int(std::ceil(n)),step));
 }catch(const std::exception&){}
 return value;
}
static void alignCropEdit(HWND h,int id,int step){
 const auto value=text(h,id);const auto aligned=alignedCropText(value,step);
 if(aligned!=value)text(h,id,aligned);
}
static void capture(ItemDialog& d){
 auto& c=d.item["controls"];const auto grid=cropGrid(d);for(const auto& b:bindings){
  if((!d.audioExternal&&(b.id==IDC_ITEM_AUDIO_FILE||audioTrimField(b.id)))||b.id==IDC_ITEM_AUDIO_MIXING)continue;
  bool skip=false;for(int i=0;i<2;++i)if(b.id==subtitleControls[i].file&&!d.subs[i].external)skip=true;if(skip)continue;
  HWND h=d.pages[b.page];auto& value=c[std::to_string(b.id)];
  if(cropField(b.id))value=alignedCropText(text(h,b.id),cropStep(grid,b.id));
  else value=b.kind==0?J(text(h,b.id)):b.kind==1?J(std::max(0,selected(h,b.id))):J(IsDlgButtonChecked(h,b.id)==BST_CHECKED);
 }
 c[std::to_string(IDC_ITEM_AUDIO_MIXING)]=mixingValue(d);
 d.item["file"]=text(d.pages[0],IDC_ITEM_SOURCE_FILE);int a=selected(d.pages[2],IDC_ITEM_AUDIO_TRACK);
 int index=a>=0&&a<int(d.audioRows.size())?d.audioRows[a]:-1;d.item["audio_index"]=index;
 d.item[d.audioExternal?"audio_external_index":"audio_internal_index"]=index;
 for(int i=0;i<2;++i){auto& state=d.subs[i];int row=selected(d.pages[2],subtitleControls[i].track);int stream=row>=0&&row<int(state.rows.size())?state.rows[row]:-2;d.item[subtitleKey(i)]=stream;d.item[subtitleKey(i,state.external?"external_index":"internal_index")]=stream;}

}
static void audioTrimDisplay(ItemDialog& d){
 auto a=d.pages[2],v=d.pages[1];auto& c=d.item["controls"];
 if(d.audioExternal){
  CheckDlgButton(a,IDC_ITEM_AUDIO_TRIM,c.value(std::to_string(IDC_ITEM_AUDIO_TRIM),false)?BST_CHECKED:BST_UNCHECKED);
  select(a,IDC_ITEM_AUDIO_TRIM_UNIT,c.value(std::to_string(IDC_ITEM_AUDIO_TRIM_UNIT),0));
  for(int id:{IDC_ITEM_AUDIO_FROM,IDC_ITEM_AUDIO_TO}){auto value=c.value(std::to_string(id),std::string());if(bmd::zero_trim(value))value=selected(a,IDC_ITEM_AUDIO_TRIM_UNIT)==0?"00:00:00.000":"0";text(a,id,value);}
 }else{
  CheckDlgButton(a,IDC_ITEM_AUDIO_TRIM,IsDlgButtonChecked(v,IDC_ITEM_VIDEO_TRIM));select(a,IDC_ITEM_AUDIO_TRIM_UNIT,selected(v,IDC_ITEM_VIDEO_TRIM_UNIT));
  text(a,IDC_ITEM_AUDIO_FROM,text(v,IDC_ITEM_VIDEO_FROM));text(a,IDC_ITEM_AUDIO_TO,text(v,IDC_ITEM_VIDEO_TO));
 }
 d.audioTrimUnit=selected(a,IDC_ITEM_AUDIO_TRIM_UNIT);
}
static void populateAudio(ItemDialog& d){
 auto a=d.pages[2];auto& c=d.item["controls"];d.audioExternal=IsDlgButtonChecked(a,IDC_ITEM_AUDIO_EXTERNAL)==BST_CHECKED;d.audioProbeError.clear();
 if(d.audioExternal){
  std::string file=c.value(std::to_string(IDC_ITEM_AUDIO_FILE),std::string());text(a,IDC_ITEM_AUDIO_FILE,file);
  auto path=fs::u8path(file);if(path.is_relative())path=root/path;auto absolute=path.lexically_normal().u8string();
  if(file.empty()){d.audioProbe=J::object();d.audioProbePath.clear();d.audioProbeError="Choose an external audio file";}
  else try{if(absolute!=d.audioProbePath){d.audioProbe=query(J{{"op","probe"},{"file",absolute}});d.audioProbePath=absolute;}}catch(const std::exception& e){d.audioProbe=J::object();d.audioProbePath.clear();d.audioProbeError=e.what();}
 }else{d.audioProbe=d.item.value("probe",J::object());d.audioProbePath.clear();text(a,IDC_ITEM_AUDIO_FILE,d.item.value("file",""));}
 d.audioRows={-2,-1};std::vector<std::string> tracks={"None (silence)","Auto"};
 if(d.audioProbe.contains("streams"))for(auto& st:d.audioProbe["streams"])if(st.value("type","")=="audio"){
  int index=st.at("index");d.audioRows.push_back(index);std::string label="#"+std::to_string(index)+" "+st.value("codec","")+" | "+std::to_string(st.value("channels",0))+" ch";
  for(auto key:{"language","title"}){auto value=st.value(key,"");if(!value.empty())label+=" | "+value;}tracks.push_back(label);
 }
 const auto key=d.audioExternal?"audio_external_index":"audio_internal_index";int wanted=d.item.value(key,-1);
 auto found=std::find(d.audioRows.begin(),d.audioRows.end(),wanted);
 if(found==d.audioRows.end()){d.audioRows.push_back(wanted);tracks.push_back("#"+std::to_string(wanted)+" (unavailable)");found=d.audioRows.end()-1;}
 int pick=int(found-d.audioRows.begin());combo(a,IDC_ITEM_AUDIO_TRACK,tracks);select(a,IDC_ITEM_AUDIO_TRACK,pick);d.item["audio_index"]=wanted;
 audioTrimDisplay(d);
}
static void audioMixing(ItemDialog& d){
 auto a=d.pages[2];int pick=selected(a,IDC_ITEM_AUDIO_TRACK);int index=pick>=0&&pick<int(d.audioRows.size())?d.audioRows[pick]:-2;
 if(index==-1){
  index=d.audioProbe.value("best_audio",-1);
  if(!d.audioExternal)index=d.audioProbe.value("best_audio_for_video",index);
 }
 int channels=0;std::string info=index==-2?"Silence":"No audio track";
 std::optional<double> gain;
 if(d.audioProbe.contains("streams"))for(auto& stream:d.audioProbe["streams"])if(stream.value("type","")=="audio"&&stream.value("index",-1)==index){
  channels=stream.value("channels",0);
  info=stream.value("codec","")+" | "+std::to_string(channels)+" ch | "+std::to_string(stream.value("sample_rate",0))+" Hz";
  if(auto value=stream.find("replaygain_track_db");value!=stream.end()&&value->is_number())gain=value->get<double>();
  break;
 }
 if(gain){
  std::ostringstream formatted;
  formatted<<std::showpos<<std::fixed<<std::setprecision(2)<<*gain;
  auto number=formatted.str();
  while(number.back()=='0')number.pop_back();
  if(number.back()=='.')number.pop_back();
  if(number=="+0"||number=="-0")number="0";
  info+=" | RG "+number+" dB";
 }
 if(!d.audioProbeError.empty())info="External audio unavailable";
 EnableWindow(GetDlgItem(a,IDC_ITEM_AUDIO_REPLAYGAIN),gain.has_value());
 auto choices=bmd::audio_mixing_choices(channels);int value=bmd::audio_mixing_choice(channels,mixingValue(d));
 if(choices!=d.mixingRows){std::vector<std::string> labels;for(int choice:choices)labels.push_back(bmd::audio_mixing_label(choice));combo(a,IDC_ITEM_AUDIO_MIXING,labels);d.mixingRows=choices;}
 select(a,IDC_ITEM_AUDIO_MIXING,int(std::find(choices.begin(),choices.end(),value)-choices.begin()));
 d.item["controls"][std::to_string(IDC_ITEM_AUDIO_MIXING)]=value;text(a,IDC_ITEM_AUDIO_INFO,info);
 EnableWindow(GetDlgItem(a,IDC_ITEM_AUDIO_MIXING),choices.size()>1);EnableWindow(GetDlgItem(a,IDC_ITEM_AUDIO_MIXING_LABEL),choices.size()>1);
}
static void subtitleDependencies(ItemDialog& d){
 auto h=d.pages[2];for(int i=0;i<2;++i){auto& c=subtitleControls[i];auto& state=d.subs[i];int row=selected(h,c.track);int index=row>=0&&row<int(state.rows.size())?state.rows[row]:-2;bool active=index!=-2,ass=false;
  for(auto& stream:state.probe.value("streams",J::array()))if(stream.value("index",-1)==index)ass=bmd::subtitle_kind(stream.value("codec",""))=="ASS";
  auto enable=[&](bool on,std::initializer_list<int> ids){for(int id:ids)EnableWindow(GetDlgItem(h,id),on);};
  enable(true,{c.external,c.track});enable(state.external,{c.file,c.fileLabel,c.browse,c.encoding,c.encodingLabel});
  enable(active,{c.delay,c.delayLabel,c.delaySpin});enable(active&&!ass,{c.font,c.fontLabel,c.size,c.sizeLabel,c.sizeSpin});
  bool bold=false;auto font=wide(text(h,c.font));for(auto& f:d.fonts)if(_wcsicmp(f.family.c_str(),font.c_str())==0){bold=f.bold;break;}
  enable(active&&!ass&&bold,{c.bold});if(!ass&&!bold)CheckDlgButton(h,c.bold,BST_UNCHECKED);
 }
}
static void populateSubtitles(ItemDialog& d,int i){
 TrimUpdateGuard guard(d.updatingTrim);auto h=d.pages[2];auto& c=subtitleControls[i];auto& state=d.subs[i];auto& controls=d.item["controls"];state.external=IsDlgButtonChecked(h,c.external)==BST_CHECKED;state.error.clear();
 if(state.external){auto file=controls.value(std::to_string(c.file),std::string());text(h,c.file,file);auto path=fs::u8path(file);if(path.is_relative())path=root/path;auto absolute=path.lexically_normal().u8string();
  if(file.empty()){state.probe=J::object();state.path.clear();state.error="Choose an external subtitle file";}
  else try{if(absolute!=state.path){state.probe=query(J{{"op","probe"},{"file",absolute}});state.path=absolute;}}catch(const std::exception& e){state.probe=J::object();state.path.clear();state.error=e.what();log(std::string("Subtitle source: ")+e.what()+"\n");}
 }else{state.probe=d.item.value("probe",J::object());state.path.clear();text(h,c.file,d.item.value("file",""));}
 state.rows={-2};std::vector<std::string> labels={"None"};
 for(auto& st:state.probe.value("streams",J::array()))if(bmd::subtitle_supported(st,i)){int index=st.value("index",-1);state.rows.push_back(index);auto label="#"+std::to_string(index)+" "+bmd::subtitle_kind(st.value("codec",""));for(auto key:{"language","title"}){auto t=st.value(key,"");if(!t.empty())label+=" | "+t;}labels.push_back(label);}
 auto key=subtitleKey(i,state.external?"external_index":"internal_index");int wanted=d.item.value(key,-2);if(wanted==-1&&state.rows.size()>1)wanted=state.rows[1];
 auto found=std::find(state.rows.begin(),state.rows.end(),wanted);if(found==state.rows.end()){state.rows.push_back(wanted);labels.push_back(wanted>=0?"#"+std::to_string(wanted)+" (unavailable)":"No supported subtitles (unavailable)");found=state.rows.end()-1;}
 int pick=int(found-state.rows.begin());combo(h,c.track,labels);select(h,c.track,pick);d.item[subtitleKey(i)]=wanted;d.item[key]=wanted;
}
static std::string browseSubtitle(HWND h,int layer){
 std::vector<wchar_t> buf(32768);OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=h;o.lpstrFile=buf.data();o.nMaxFile=DWORD(buf.size());
 o.lpstrFilter=layer?L"SRT and subtitle containers\0*.srt;*.mks;*.mkv;*.mp4;*.mov;*.ts;*.m2ts\0All files\0*.*\0":L"ASS, SRT and subtitle containers\0*.ass;*.ssa;*.srt;*.mks;*.mkv;*.mp4;*.mov;*.ts;*.m2ts\0All files\0*.*\0";
 o.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_FILEMUSTEXIST;if(!GetOpenFileNameW(&o))return {};return bmd::portable_logo_path(fs::path(buf.data()),root);
}
static void modeRates(ItemDialog& d,bool preserve=true){
 int r=selected(d.pages[1],IDC_ITEM_OUTPUT_RESOLUTION);d.modeRows.clear();std::vector<std::string> rates;int pick=-1;
 for(size_t i=0;i<d.modes.size();++i){auto& m=d.modes[i];
  if(r>=0&&r<int(d.resolutions.size())&&d.resolutions[r]==bmd::mode_resolution(m)){
   if(preserve&&m["id"]==d.item.value("mode",0U))pick=int(rates.size());
   rates.push_back(bmd::output_mode_label(m.value("name",""))+(m.value("available",true)?"":" (unavailable)"));d.modeRows.push_back(int(i));
  }
 }combo(d.pages[1],IDC_ITEM_OUTPUT_RATE,rates);if(pick>=0)select(d.pages[1],IDC_ITEM_OUTPUT_RATE,pick);
}
static void rememberMode(ItemDialog& d){
 int n=selected(d.pages[1],IDC_ITEM_OUTPUT_RATE);if(n<0||n>=int(d.modeRows.size()))return;
 auto m=d.modes[d.modeRows[n]];m.erase("available");d.item["mode"]=m["id"];d.item["mode_name"]=m["name"];d.item["mode_spec"]=std::move(m);
}
static void modes(ItemDialog& d){
 int c=selected(d.pages[1],IDC_ITEM_OUTPUT_CONNECTION);std::string connection=c>=0&&c<int(d.connections.size())?d.connections[c]:"current";
 if(deviceIndex()!=-1)d.modes=query(J{{"op","modes"},{"device",deviceIndex()},{"connection",connection}});else d.modes=J::array();
 d.modes=bmd::retain_saved_mode(std::move(d.modes),d.item);d.resolutions.clear();int pick=0;
 for(auto& m:d.modes){auto r=bmd::mode_resolution(m);auto found=std::find(d.resolutions.begin(),d.resolutions.end(),r);
  if(found==d.resolutions.end()){d.resolutions.push_back(r);found=d.resolutions.end()-1;}
  if(m["id"]==d.item.value("mode",0U))pick=int(found-d.resolutions.begin());
 }combo(d.pages[1],IDC_ITEM_OUTPUT_RESOLUTION,d.resolutions);select(d.pages[1],IDC_ITEM_OUTPUT_RESOLUTION,pick);modeRates(d);
}
static void dependencies(ItemDialog& d){auto h=d.pages[1],a=d.pages[2];auto enable=[&](HWND w,bool on,std::initializer_list<int> ids){for(int id:ids)EnableWindow(GetDlgItem(w,id),on);};
 const bool native=selected(h,IDC_ITEM_RESIZE_FILTER)==6;
 enable(h,bmd::deinterlace_choice_enabled(selected(h,IDC_ITEM_INPUT_SCAN),d.item.value("probe",J::object())),{IDC_ITEM_DEINTERLACE_LABEL,IDC_ITEM_DEINTERLACE_FILTER});
 enable(h,!native,{IDC_ITEM_INPUT_ASPECT_LABEL,IDC_ITEM_INPUT_DAR_MODE,IDC_ITEM_FIT_LABEL,IDC_ITEM_FIT});
 enable(h,!native&&selected(h,IDC_ITEM_INPUT_DAR_MODE)==2,{IDC_ITEM_INPUT_DAR_LABEL,IDC_ITEM_INPUT_DAR_NUM,IDC_ITEM_INPUT_DAR_NUM_SPIN,IDC_ITEM_INPUT_DAR_DEN,IDC_ITEM_INPUT_DAR_DEN_SPIN,IDC_ITEM_INPUT_DAR_SEPARATOR});
 const bool crop=IsDlgButtonChecked(h,IDC_ITEM_CROP)==BST_CHECKED;
 enable(h,crop,{IDC_ITEM_CROP_PRECISE,IDC_ITEM_CROP_LEFT,IDC_ITEM_CROP_LEFT_SPIN,IDC_ITEM_CROP_TOP,IDC_ITEM_CROP_TOP_SPIN,IDC_ITEM_CROP_RIGHT,IDC_ITEM_CROP_RIGHT_SPIN,IDC_ITEM_CROP_BOTTOM,IDC_ITEM_CROP_BOTTOM_SPIN});
 if(crop){const auto grid=cropGrid(d);for(int id:cropFields)alignCropEdit(h,id,cropStep(grid,id));}
 const bool still=d.item.value("still",false);enable(h,!still,{IDC_ITEM_VIDEO_TRIM});if(still)CheckDlgButton(h,IDC_ITEM_VIDEO_TRIM,BST_UNCHECKED);
 enable(h,!still&&IsDlgButtonChecked(h,IDC_ITEM_VIDEO_TRIM)==BST_CHECKED,{IDC_ITEM_VIDEO_TRIM_UNIT_LABEL,IDC_ITEM_VIDEO_TRIM_UNIT,IDC_ITEM_VIDEO_FROM_LABEL,IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO_LABEL,IDC_ITEM_VIDEO_TO});
 int n=selected(h,IDC_ITEM_OUTPUT_RATE);bool sd=false,interlaceEnabled=false,wssAvailable=false;std::string info="Select a supported output mode";
 if(n>=0&&n<int(d.modeRows.size())&&d.modes[d.modeRows[n]].value("width",0)>0){auto m=d.modes[d.modeRows[n]];wssAvailable=bmd::wss_supported(m.value("width",0),m.value("height",0),m.value("duration",0LL),m.value("timescale",0LL),m.value("scan","")=="interlaced-TFF"||m.value("scan","")=="interlaced-BFF");sd=m["width"].get<int>()<=720&&m["height"].get<int>()<=576;auto scan=m.value("scan","");bmd::MediaSpec video;video.still=d.item.value("still",false);video.timescale=m.value("timescale",0LL);video.duration=m.value("duration",1LL);video.scan=scan=="interlaced-TFF"?bmd::Scan::TFF:scan=="interlaced-BFF"?bmd::Scan::BFF:bmd::Scan::Progressive;video.input_scan=selected(h,IDC_ITEM_INPUT_SCAN)==1?"prog":selected(h,IDC_ITEM_INPUT_SCAN)==2?"tff":selected(h,IDC_ITEM_INPUT_SCAN)==3?"bff":"auto";video.deinterlace=bmd::deinterlace_value(selected(h,IDC_ITEM_DEINTERLACE_FILTER));interlaceEnabled=bmd::interlace_choice_enabled(video,bmd::source_cadence(d.item.value("probe",J::object())));std::string field=scan=="interlaced-TFF"?"TFF":scan=="interlaced-BFF"?"BFF":"Prog.";info="UYVY 8-bit SDR | "+std::string(sd?"BT.601":"BT.709")+" limited | "+field+" | PCM 48 kHz, 2 ch";if(!m.value("available",true))info+=" | Mode unavailable";}
 enable(h,!virtualSelected(),{IDC_ITEM_OUTPUT_CONNECTION_LABEL,IDC_ITEM_OUTPUT_CONNECTION});
 enable(h,interlaceEnabled,{IDC_ITEM_INTERLACE_LABEL,IDC_ITEM_INTERLACE_FILTER});
 enable(h,sd&&!native,{IDC_ITEM_SD_ASPECT,IDC_ITEM_SD_ASPECT_LABEL});
 const bool outputAvailable=n>=0&&n<int(d.modeRows.size())&&d.modes[d.modeRows[n]].value("width",0)>0&&d.modes[d.modeRows[n]].value("available",true);
 enable(h,outputAvailable,{IDC_ITEM_OUTPUT_APPLY_ALL,IDC_ITEM_OUTPUT_ONLY_UNSET});
 auto outputText=wide(info);SendDlgItemMessageW(d.pages[0],IDC_ITEM_OUTPUT_INFO,SB_SETTEXTW,0,LPARAM(outputText.c_str()));SendDlgItemMessageW(d.pages[0],IDC_ITEM_OUTPUT_INFO,SB_SETTIPTEXTW,0,LPARAM(outputText.c_str()));
 wss_tab(GetDlgItem(d.pages[0],IDC_ITEM_TABS),h,a,d.pages[3],wssAvailable);
 enable(h,true,{IDC_ITEM_LOGO});
 enable(h,IsDlgButtonChecked(h,IDC_ITEM_LOGO)==BST_CHECKED,{IDC_ITEM_LOGO_FILE_LABEL,IDC_ITEM_LOGO_FILE,IDC_ITEM_LOGO_BROWSE,IDC_ITEM_LOGO_X_LABEL,IDC_ITEM_LOGO_X,IDC_ITEM_LOGO_X_SPIN,IDC_ITEM_LOGO_Y_LABEL,IDC_ITEM_LOGO_Y,IDC_ITEM_LOGO_Y_SPIN});
 subtitleDependencies(d);
 enable(a,true,{IDC_ITEM_AUDIO_EXTERNAL});
 enable(a,d.audioExternal,{IDC_ITEM_AUDIO_FILE_LABEL,IDC_ITEM_AUDIO_FILE,IDC_ITEM_AUDIO_BROWSE,IDC_ITEM_AUDIO_TRIM});
 if(!d.audioExternal)audioTrimDisplay(d);
 enable(a,d.audioExternal&&IsDlgButtonChecked(a,IDC_ITEM_AUDIO_TRIM)==BST_CHECKED,{IDC_ITEM_AUDIO_TRIM_UNIT_LABEL,IDC_ITEM_AUDIO_TRIM_UNIT,IDC_ITEM_AUDIO_FROM_LABEL,IDC_ITEM_AUDIO_FROM,IDC_ITEM_AUDIO_TO_LABEL,IDC_ITEM_AUDIO_TO});
 audioMixing(d);
}
static void trimDefaults(HWND h,int unit,int from,int to){
 for(int id:{from,to}){auto value=text(h,id);if(bmd::zero_trim(value))text(h,id,selected(h,unit)==0?"00:00:00.000":"0");}
}
static void trimUnitChanged(ItemDialog& d,bool audio){
 auto h=d.pages[audio?2:1];const int unit=audio?IDC_ITEM_AUDIO_TRIM_UNIT:IDC_ITEM_VIDEO_TRIM_UNIT;
 const int from=audio?IDC_ITEM_AUDIO_FROM:IDC_ITEM_VIDEO_FROM,to=audio?IDC_ITEM_AUDIO_TO:IDC_ITEM_VIDEO_TO;
 auto& previous=audio?d.audioTrimUnit:d.videoTrimUnit;const int next=selected(h,unit);
 TrimUpdateGuard guard(d.updatingTrim);
 try{
  int track=selected(d.pages[2],IDC_ITEM_AUDIO_TRACK);
  int index=track>=0&&track<int(d.audioRows.size())?d.audioRows[track]:-2;
  auto converted=bmd::convert_trim_units({text(h,from),text(h,to)},static_cast<bmd::TrimUnit>(previous),static_cast<bmd::TrimUnit>(next),
      d.item.value("source_fps",0.0),audio?bmd::trim_audio_sample_rate(d.audioProbe,index):0);
  if(!audio){
   auto down=[&](const std::string& input){return bmd::video_trim_unit_text(input,static_cast<bmd::TrimUnit>(previous),static_cast<bmd::TrimUnit>(next),d.item.value("source_fps",0.0));};
   converted={down(text(h,from)),down(text(h,to))};
  }
  text(h,from,converted.from);text(h,to,converted.to);previous=next;
 }catch(...){select(h,unit,previous);throw;}
 capture(d);
 if(!d.audioExternal)audioTrimDisplay(d);
}
static void fieldDefaults(ItemDialog& d){
 for(auto pair:{std::pair<int,int>{IDC_ITEM_AUDIO_DELAY,2},{IDC_ITEM_AUDIO_VOLUME,2},{IDC_ITEM_SUB1_DELAY,2},{IDC_ITEM_SUB2_DELAY,2},{IDC_ITEM_CROP_LEFT,1},{IDC_ITEM_CROP_TOP,1},{IDC_ITEM_CROP_RIGHT,1},{IDC_ITEM_CROP_BOTTOM,1},{IDC_ITEM_LOGO_X,1},{IDC_ITEM_LOGO_Y,1}})if(text(d.pages[pair.second],pair.first).empty())text(d.pages[pair.second],pair.first,"0");
 trimDefaults(d.pages[1],IDC_ITEM_VIDEO_TRIM_UNIT,IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO);trimDefaults(d.pages[2],IDC_ITEM_AUDIO_TRIM_UNIT,IDC_ITEM_AUDIO_FROM,IDC_ITEM_AUDIO_TO);
}
static void startTrimJob(ItemDialog& d,TrimAction action,std::initializer_list<int> fields);
static void populate(ItemDialog& d){
 TrimUpdateGuard guard(d.updatingTrim);
 d.probedFile=d.item.value("file","");
 auto h=d.pages[1],a=d.pages[2];
 {std::vector<std::string> values(std::begin(bmd::wss_aspects),std::end(bmd::wss_aspects));combo(d.pages[3],IDC_ITEM_WSS_ASPECT,values);values.assign(std::begin(bmd::wss_open_subtitles),std::end(bmd::wss_open_subtitles));combo(d.pages[3],IDC_ITEM_WSS_OPEN_SUBTITLES,values);}
 bool external=d.item["controls"].value(std::to_string(IDC_ITEM_AUDIO_EXTERNAL),false);
 if(!d.item.contains("audio_internal_index"))d.item["audio_internal_index"]=external?-1:d.item.value("audio_index",-1);
 if(!d.item.contains("audio_external_index"))d.item["audio_external_index"]=external?d.item.value("audio_index",-1):-1;
 combo(h,IDC_ITEM_INPUT_SCAN,{"Auto","Progressive","Interlaced TFF","Interlaced BFF"});combo(h,IDC_ITEM_INPUT_COLOR,{"Auto","BT.709, limited","BT.709, full","PAL, limited","PAL, full","NTSC, limited","NTSC, full"});combo(h,IDC_ITEM_INPUT_DAR_MODE,{"From file SAR","Square pixels","Custom DAR"});
 combo(h,IDC_ITEM_RESIZE_FILTER,{"Lanczos","Bicubic","Bilinear","Spline","Area","Nearest","None (1:1)"});{std::vector<std::string> names;for(const auto& choice:bmd::deinterlace_choices)names.emplace_back(choice.label);combo(h,IDC_ITEM_DEINTERLACE_FILTER,names);}combo(h,IDC_ITEM_INTERLACE_FILTER,{"Simple","Linear VLPF","Complex FFMPEG","Linear VLPF (alt)","Lanczos VLPF"});combo(h,IDC_ITEM_FIT,{"Letterbox","Stretch","Crop"});combo(h,IDC_ITEM_SD_ASPECT,{"4:3","16:9"});combo(h,IDC_ITEM_VIDEO_TRIM_UNIT,{"Timecode","Seconds","Frames"});
 d.mixingRows={0,1,2,3,4};combo(a,IDC_ITEM_AUDIO_MIXING,{"Standard stereo","Front L/R only","Mono - same on L/R","Dolby Surround","Dolby Pro Logic II"});combo(a,IDC_ITEM_AUDIO_TRIM_UNIT,{"Timecode","Seconds","Frames","Samples"});
 if(d.fonts.empty())d.fonts=subtitle_fonts();std::vector<std::string> fontNames;for(auto& f:d.fonts)fontNames.push_back(narrow(f.family));if(fontNames.empty())fontNames={"Arial"};
 for(int id:{IDC_ITEM_SUB1_TRACK,IDC_ITEM_SUB2_TRACK})combo(a,id,{"None"});for(int id:{IDC_ITEM_SUB1_ENCODING,IDC_ITEM_SUB2_ENCODING})combo(a,id,{"Auto (UTF-8 / BOM)","Windows-1251 (Cyrillic)","Windows-1252 (Western)"});for(int id:{IDC_ITEM_SUB1_FONT,IDC_ITEM_SUB2_FONT})combo(a,id,fontNames);
 for(const auto& b:bindings){HWND page=d.pages[b.page];auto key=std::to_string(b.id);auto v=d.item["controls"].value(key,J());if(v.is_null())continue;
  if(b.kind==0&&v.is_string())text(page,b.id,v.get<std::string>());else if(b.kind==1&&v.is_number_integer())select(page,b.id,v.get<int>());else if(b.kind==2&&v.is_boolean())CheckDlgButton(page,b.id,v.get<bool>()?BST_CHECKED:BST_UNCHECKED);
 }
 for(auto& c:subtitleControls){auto value=d.item["controls"].value(std::to_string(c.font),J());auto name=value.is_string()?value.get<std::string>():"Arial";auto w=wide(name);auto found=SendDlgItemMessageW(a,c.font,CB_FINDSTRINGEXACT,-1,LPARAM(w.c_str()));select(a,c.font,int(found));if(found==CB_ERR)text(a,c.font,name);
  SendDlgItemMessageW(a,c.sizeSpin,UDM_SETRANGE32,1,200);SendDlgItemMessageW(a,c.delaySpin,UDM_SETRANGE32,-60000,60000);
 }
 if(!d.boldFont){LOGFONTW font{};GetObjectW(reinterpret_cast<HFONT>(SendMessageW(a,WM_GETFONT,0,0)),sizeof(font),&font);font.lfWeight=FW_BOLD;font.lfHeight=-(std::abs(font.lfHeight)+MulDiv(2,bmd::win::window_dpi(a),72));d.boldFont=CreateFontIndirectW(&font);}
 for(auto& c:subtitleControls)if(d.boldFont)SendDlgItemMessageW(a,c.bold,WM_SETFONT,reinterpret_cast<WPARAM>(d.boldFont),TRUE);
 d.videoTrimUnit=selected(h,IDC_ITEM_VIDEO_TRIM_UNIT);for(auto& cache:d.videoTrimCache)cache={};
 fieldDefaults(d);
 for(int id:{IDC_ITEM_INPUT_DAR_NUM_SPIN,IDC_ITEM_INPUT_DAR_DEN_SPIN,IDC_ITEM_LOGO_X_SPIN,IDC_ITEM_LOGO_Y_SPIN})
  SendDlgItemMessageW(h,id,UDM_SETRANGE32,0,8192);
 for(int id:{IDC_ITEM_CROP_LEFT_SPIN,IDC_ITEM_CROP_TOP_SPIN,IDC_ITEM_CROP_RIGHT_SPIN,IDC_ITEM_CROP_BOTTOM_SPIN})
  SendDlgItemMessageW(h,id,UDM_SETRANGE32,-8192,8192);
 SendDlgItemMessageW(a,IDC_ITEM_AUDIO_DELAY_SPIN,UDM_SETRANGE32,-60000,60000);
 SendDlgItemMessageW(a,IDC_ITEM_AUDIO_VOLUME_SPIN,UDM_SETRANGE32,bmd::min_volume_db,bmd::max_item_volume_db);
 text(d.pages[0],IDC_ITEM_SOURCE_FILE,d.item.value("file",""));text(d.pages[0],IDC_ITEM_SOURCE_INFO,bmd::source_info_line(d.item.value("probe",J::object())));populateAudio(d);for(int i=0;i<2;++i)populateSubtitles(d,i);
 d.connections={"current"};std::vector<std::string> names={"Driver default"};int dev=selected(mainWindow,IDC_MAIN_DEVICE);if(!virtualSelected()&&dev>=0&&dev<int(devices.size()))for(auto& c:devices[dev]["connections"]){d.connections.push_back(c);std::string s=c.get<std::string>();names.push_back(s=="hdmi"?"HDMI":s=="svideo"?"S-Video":s=="sdi"?"SDI":s=="opticalsdi"?"Optical SDI":s=="component"?"Component":"Composite");}
 combo(h,IDC_ITEM_OUTPUT_CONNECTION,names);auto it=std::find(d.connections.begin(),d.connections.end(),d.item.value("connection","current"));if(it!=d.connections.end())select(h,IDC_ITEM_OUTPUT_CONNECTION,int(it-d.connections.begin()));modes(d);dependencies(d);startTrimJob(d,TrimAction::Edit,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});
}
static bmd::PlaylistOutput selectedOutput(const ItemDialog& d){
 auto h=d.pages[1];const int n=selected(h,IDC_ITEM_OUTPUT_RATE),c=selected(h,IDC_ITEM_OUTPUT_CONNECTION);
 if(n<0||n>=int(d.modeRows.size())||c<0||c>=int(d.connections.size()))throw std::runtime_error("Select an available output mode");
 bmd::PlaylistOutput output{d.modes[d.modeRows[n]],d.connections[c],{c,selected(h,IDC_ITEM_OUTPUT_RESOLUTION),n}};
 bmd::validate_playlist_output(output);return output;
}
static void applyOutputToPlaylist(ItemDialog& d){
 const auto output=selectedOutput(d);
 query(J{{"op","check_mode"},{"device",deviceIndex()},{"mode",output.mode.at("id")},{"connection",output.connection}});
 const bool onlyUnset=IsDlgButtonChecked(d.pages[1],IDC_ITEM_OUTPUT_ONLY_UNSET)==BST_CHECKED;
 auto updated=items;const auto changed=bmd::apply_playlist_output(updated,output,onlyUnset);
 if(!onlyUnset&&!smoke){
  auto message="Apply the selected Output settings to the entire playlist?\n"+std::to_string(changed)+" item(s) will change. Other settings will be preserved.";
  if(MessageBoxW(d.pages[0],wide(message).c_str(),L"Apply to all",MB_OKCANCEL|MB_ICONWARNING|MB_DEFBUTTON2)!=IDOK)return;
 }
 items.swap(updated);try{save();}catch(...){items.swap(updated);config["items"]=items;throw;}
 capture(d);bmd::set_playlist_output(d.item,output);refreshList(row());
}
#include "diagnostic_win.hpp"

static void startTrimJob(ItemDialog& d,TrimAction action,std::initializer_list<int> fields){
 if(d.trimJob){if(action==TrimAction::Save&&!d.trimJob->cancelled)d.trimJob->saveAfter=true;return;}
 const HWND host=d.pages[0],video=d.pages[1];
 const int unit=action==TrimAction::Units?d.videoTrimUnit:selected(video,IDC_ITEM_VIDEO_TRIM_UNIT);
 const bool trim=IsDlgButtonChecked(video,IDC_ITEM_VIDEO_TRIM)==BST_CHECKED;
 if(!trim&&action!=TrimAction::Save){
  if(action==TrimAction::Units)trimUnitChanged(d,false);
  if(action==TrimAction::Preview)showDiagnostic(d);
  return;
 }
 if(action==TrimAction::Save||unit==2){
  capture(d);
  if(d.item.value("file","")!=d.probedFile){
   probe(d.item,false);d.probedFile=d.item.value("file","");
   text(host,IDC_ITEM_SOURCE_INFO,bmd::source_info_line(d.item.at("probe")));
   populateAudio(d);dependencies(d);
  }
 }
 capture(d);
 if(action==TrimAction::Save){
  bmd::set_playlist_output(d.item,selectedOutput(d));
  populateAudio(d);dependencies(d);capture(d);
 }
 load(config.value("ffmpeg_folder","ffmpeg"));
 auto job=std::make_unique<TrimJob>(action);
 job->item=d.item;job->previousStatus=text(host,IDC_ITEM_OUTPUT_INFO);job->focus=GetFocus();
 if(trim)for(int id:fields)job->fields.push_back({id,text(video,id),d.videoTrimCache[id==IDC_ITEM_VIDEO_FROM?0:1]});
 auto resolved=bmd::resolve_item_paths(runtimeSettings(job->item),root);
 const bool external=d.audioExternal;
 const bool debug=config.value("debug",false);
 auto api=cancelableQueryFn;
 auto* state=job.get();
 job->worker=std::thread([state,host,unit,external,debug,api,resolved=std::move(resolved)]() mutable {
  const auto began=std::chrono::steady_clock::now();
  try{
   auto request=[&](const J& q){
    const auto answer=J::parse(api(q.dump().c_str(),state,[](void* p){return int(static_cast<TrimJob*>(p)->cancelled.load());}));
    if(!answer.value("ok",false))throw std::runtime_error(answer.value("error","Trim check failed"));
    return answer.at("data");
   };
   const auto file=resolved.at("file").get<std::string>();
   const auto path=fs::u8path(file);
   std::error_code sizeError,timeError;
   const auto size=fs::file_size(path,sizeError);
   const auto stamp=fs::last_write_time(path,timeError);
   const int audio=resolved.value("audio_index",-1);
   const auto identity=file+"|"+(sizeError?"?":std::to_string(size))+"|"+
       (timeError?"?":std::to_string(stamp.time_since_epoch().count()))+"|"+
       std::to_string(unit)+"|"+std::to_string(audio)+"|"+std::to_string(external);
   for(auto& field:state->fields){
    if(state->cancelled)break;
    if(field.cache.key==identity&&field.cache.value==field.value)continue;
    field.value=bmd::correct_video_trim_text(field.value,static_cast<bmd::TrimUnit>(unit),
        resolved.value("source_fps",0.0),field.id==IDC_ITEM_VIDEO_TO,[&](double at,bool end){
     const auto result=request(J{{"op","trim_point"},{"file",file},{"time",at},{"end",end},
                                 {"audio_stream",audio},{"external_audio",external}});
     return bmd::VideoTrimPoint{result.at("time"),result.value("previous",-1.0),result.value("resolved",false)};
    });
    field.cache={identity,field.value};
   }
   if(state->action==TrimAction::Save&&!state->cancelled){
    if(!fs::is_regular_file(path))throw std::runtime_error("Source file does not exist");
    for(const auto& field:state->fields){
     const auto key=std::to_string(field.id);
     resolved["controls"][key]=field.value;
     state->item["controls"][key]=field.value;
    }
    request(J{{"op","validate"},{"item",resolved}});
    applyTimeline(state->item,request(J{{"op","timeline"},{"item",resolved}}));
   }
   if(debug&&!state->cancelled){
    const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-began).count();
    log("Trim check completed in "+std::to_string(elapsed)+" ms\n");
   }
  }catch(const std::exception& e){state->error=e.what();}
  PostMessageW(host,WM_TRIM_READY,reinterpret_cast<WPARAM>(state),0);
 });
 d.trimJob=std::move(job);
 for(HWND child=GetWindow(host,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
  const int id=GetDlgCtrlID(child);
  if(id!=IDCANCEL&&id!=IDOK&&id!=IDC_ITEM_OUTPUT_INFO&&IsWindowEnabled(child)){
   d.trimJob->disabled.push_back(child);EnableWindow(child,FALSE);
  }
 }
 text(host,IDC_ITEM_OUTPUT_INFO,"Checking trim...");
}
static void finishTrimJob(ItemDialog& d){
 auto job=std::move(d.trimJob);
 job->worker.join();
 const auto host=d.pages[0];
 if(job->cancelled){d.ending=true;EndDialog(host,IDCANCEL);return;}
 {
  TrimUpdateGuard guard(d.updatingTrim);
  for(HWND child:job->disabled)EnableWindow(child,TRUE);
  text(host,IDC_ITEM_OUTPUT_INFO,job->previousStatus);
  if(GetFocus()!=GetDlgItem(host,IDCANCEL)&&IsChild(host,job->focus)&&IsWindowEnabled(job->focus))
   SetFocus(job->focus);
  if(job->error.empty())for(const auto& field:job->fields){
   text(d.pages[1],field.id,field.value);
   d.videoTrimCache[field.id==IDC_ITEM_VIDEO_FROM?0:1]=field.cache;
  }
 }
 if(!job->error.empty()){
  if(job->action==TrimAction::Units)select(d.pages[1],IDC_ITEM_VIDEO_TRIM_UNIT,d.videoTrimUnit);
  throw std::runtime_error(job->error);
 }
 if(job->action==TrimAction::Save){d.item=std::move(job->item);d.ending=true;EndDialog(host,IDOK);return;}
 if(job->action==TrimAction::Units)trimUnitChanged(d,false);
 capture(d);dependencies(d);
 if(job->saveAfter)startTrimJob(d,TrimAction::Save,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});
 else if(job->action==TrimAction::Preview)showDiagnostic(d);
}
static void cancelItemDialog(ItemDialog& d){
 if(d.trimJob){
  d.trimJob->cancelled=true;
  text(d.pages[0],IDC_ITEM_OUTPUT_INFO,"Cancelling trim check...");
 }else{d.ending=true;EndDialog(d.pages[0],IDCANCEL);}
}

static INT_PTR CALLBACK pageProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 if(msg==WM_INITDIALOG){SetWindowLongPtrW(h,GWLP_USERDATA,lp);return TRUE;}
 auto d=reinterpret_cast<ItemDialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(!d)return FALSE;
 try{
 if(msg==WM_NOTIFY&&h==d->pages[1]){
  const auto* change=reinterpret_cast<const NMUPDOWN*>(lp);
  const int field=int(change->hdr.idFrom)-1;
  if(change->hdr.code==UDN_DELTAPOS&&cropField(field)){
   const int step=cropStep(cropGrid(*d),field),rounded=bmd::round_crop_up(change->iPos,step);
   const int delta=change->iDelta-(change->iDelta>0&&rounded!=change->iPos?1:0);
   const int next=std::clamp(rounded+delta*step,-8192,8192);
   SendMessageW(change->hdr.hwndFrom,UDM_SETPOS32,0,next);
   SetWindowLongPtrW(h,DWLP_MSGRESULT,TRUE);return TRUE;
  }
 }
 if(msg==WM_COMMAND){if(d->updatingTrim||d->ending||d->trimJob)return TRUE;int id=LOWORD(wp),code=HIWORD(wp);
  if(h==d->pages[1]&&cropField(id)&&code==EN_KILLFOCUS){
   alignCropEdit(h,id,cropStep(cropGrid(*d),id));return TRUE;
  }
  for(int i=0;i<2;++i){auto& c=subtitleControls[i];auto& state=d->subs[i];
   if(id==c.file&&code==EN_KILLFOCUS&&state.external){auto path=fs::u8path(text(h,id));if(path.is_relative())path=root/path;bool changed=path.lexically_normal().u8string()!=state.path;capture(*d);if(changed){d->item[subtitleKey(i,"external_index")]=-1;state.path.clear();}populateSubtitles(*d,i);dependencies(*d);capture(*d);requestSubtitleDraft(d->item);return TRUE;}
   if(id==c.browse&&code==BN_CLICKED){auto file=browseSubtitle(h,i);if(!file.empty()){capture(*d);text(h,c.file,file);d->item["controls"][std::to_string(c.file)]=file;d->item[subtitleKey(i,"external_index")]=-1;state.path.clear();populateSubtitles(*d,i);dependencies(*d);capture(*d);requestSubtitleDraft(d->item);}return TRUE;}
   if(id==c.external&&code==BN_CLICKED){capture(*d);populateSubtitles(*d,i);dependencies(*d);capture(*d);requestSubtitleDraft(d->item);return TRUE;}
   if(id==c.track&&code==CBN_SELCHANGE){capture(*d);dependencies(*d);requestSubtitleDraft(d->item);return TRUE;}
   if(id==c.font&&(code==CBN_SELCHANGE||code==CBN_EDITCHANGE||code==CBN_KILLFOCUS)){
    if(code==CBN_SELCHANGE){int pick=selected(h,id);if(pick>=0){auto length=SendDlgItemMessageW(h,id,CB_GETLBTEXTLEN,pick,0);std::wstring name(std::max<LRESULT>(0,length)+1,0);SendDlgItemMessageW(h,id,CB_GETLBTEXT,pick,LPARAM(name.data()));TrimUpdateGuard guard(d->updatingTrim);SetDlgItemTextW(h,id,name.c_str());}}
    dependencies(*d);capture(*d);return TRUE;
   }
  }
  if(id==IDC_ITEM_AUDIO_FILE&&code==EN_KILLFOCUS&&d->audioExternal){
   auto previous=d->item["controls"].value(std::to_string(id),std::string());capture(*d);
   if(previous!=text(h,id)){d->item["audio_external_index"]=-1;d->audioProbePath.clear();}
   populateAudio(*d);dependencies(*d);return TRUE;
  }
  if((id==IDC_ITEM_VIDEO_FROM||id==IDC_ITEM_VIDEO_TO)&&code==EN_KILLFOCUS){
   const auto focus=GetFocus();
   if(focus!=GetDlgItem(d->pages[0],IDCANCEL)&&focus!=GetDlgItem(d->pages[0],IDOK)&&
      focus!=GetDlgItem(d->pages[0],IDC_ITEM_DIAGNOSTIC)&&focus!=GetDlgItem(h,IDC_ITEM_VIDEO_TRIM_UNIT))
    startTrimJob(*d,TrimAction::Edit,{id});
   return TRUE;
  }
  if(id==IDC_ITEM_VIDEO_TRIM&&code==BN_CLICKED){
   dependencies(*d);capture(*d);
   if(IsDlgButtonChecked(h,id)==BST_CHECKED)startTrimJob(*d,TrimAction::Edit,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});
   return TRUE;
  }
  if((id==IDC_ITEM_VIDEO_FROM||id==IDC_ITEM_VIDEO_TO)&&code==EN_CHANGE&&!d->audioExternal){audioTrimDisplay(*d);return TRUE;}
  if(code!=CBN_SELCHANGE&&code!=BN_CLICKED)return FALSE;
  if(id==IDC_ITEM_OUTPUT_APPLY_ALL){applyOutputToPlaylist(*d);return TRUE;}
  if(id==IDC_ITEM_OUTPUT_ONLY_UNSET)return TRUE;
  if(id==IDC_ITEM_LOGO_BROWSE){auto file=browseLogo(h);if(!file.empty())text(h,IDC_ITEM_LOGO_FILE,file);return TRUE;}
  if(id==IDC_ITEM_AUDIO_BROWSE){auto file=browseAudio(h);if(!file.empty()){
   auto previous=text(h,IDC_ITEM_AUDIO_FILE);text(h,IDC_ITEM_AUDIO_FILE,file);capture(*d);
   if(previous!=file){d->item["audio_external_index"]=-1;d->audioProbePath.clear();}populateAudio(*d);dependencies(*d);
  }return TRUE;}
  if(id==IDC_ITEM_AUDIO_EXTERNAL){capture(*d);populateAudio(*d);}
  if(id==IDC_ITEM_VIDEO_TRIM_UNIT&&code==CBN_SELCHANGE){startTrimJob(*d,TrimAction::Units,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});return TRUE;}
  if(id==IDC_ITEM_AUDIO_TRIM_UNIT&&code==CBN_SELCHANGE&&d->audioExternal)trimUnitChanged(*d,true);
  if(id==IDC_ITEM_OUTPUT_CONNECTION){rememberMode(*d);modes(*d);}
  if(id==IDC_ITEM_OUTPUT_RESOLUTION)modeRates(*d,false);
  dependencies(*d);return TRUE;
 }}catch(const std::exception& e){error(h,e);}return FALSE;
}
static void layoutTabs(ItemDialog& d){
 HWND host=d.pages[0],tab=GetDlgItem(host,IDC_ITEM_TABS);RECT oldClient{};GetClientRect(host,&oldClient);
 auto rectangle=[&](HWND child){RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,host,reinterpret_cast<POINT*>(&r),2);return r;};
 RECT t=rectangle(tab);std::map<int,RECT> buttons;for(int id:{IDC_ITEM_DEFAULTS,IDC_ITEM_DIAGNOSTIC,IDOK,IDCANCEL})buttons[id]=rectangle(GetDlgItem(host,id));
 RECT p{};GetWindowRect(d.pages[1],&p);int w=p.right-p.left,h=p.bottom-p.top;RECT pad{0,0,5,5};MapDialogRect(host,&pad);
 RECT wanted{0,0,w+2*pad.right,h+2*pad.bottom};TabCtrl_AdjustRect(tab,TRUE,&wanted);int tw=wanted.right-wanted.left,th=wanted.bottom-wanted.top;
 SendDlgItemMessageW(host,IDC_ITEM_OUTPUT_INFO,WM_SIZE,0,0);
 RECT status=rectangle(GetDlgItem(host,IDC_ITEM_OUTPUT_INFO)),statusReserve{0,0,0,12};MapDialogRect(host,&statusReserve);
 int dx=tw-(t.right-t.left),dy=th-(t.bottom-t.top),cw=oldClient.right+dx,ch=oldClient.bottom+dy+(status.bottom-status.top)-statusReserve.bottom;
 SetWindowPos(tab,nullptr,t.left,t.top,tw,th,SWP_NOZORDER);
 RECT win{0,0,cw,ch};AdjustWindowRectEx(&win,DWORD(GetWindowLongPtr(host,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtr(host,GWL_EXSTYLE)));SetWindowPos(host,nullptr,0,0,win.right-win.left,win.bottom-win.top,SWP_NOMOVE|SWP_NOZORDER);
 RECT client{0,0,tw,th};TabCtrl_AdjustRect(tab,FALSE,&client);for(int i=1;i<4;++i)SetWindowPos(d.pages[i],HWND_TOP,t.left+client.left+pad.right,t.top+client.top+pad.bottom,w,h,0);
 for(auto [id,b]:buttons)SetWindowPos(GetDlgItem(host,id),nullptr,b.left+((id==IDOK||id==IDCANCEL)?dx:0),b.top+dy,b.right-b.left,b.bottom-b.top,SWP_NOZORDER);
 auto g=rectangle(GetDlgItem(host,IDC_ITEM_SOURCE_GROUP));SetWindowPos(GetDlgItem(host,IDC_ITEM_SOURCE_GROUP),nullptr,0,0,g.right-g.left+dx,g.bottom-g.top,SWP_NOMOVE|SWP_NOZORDER);
 show_item_page(tab,d.pages[1],d.pages[2],d.pages[3]);
}
static INT_PTR CALLBACK itemProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){auto d=reinterpret_cast<ItemDialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));try{if(msg==WM_INITDIALOG){d=reinterpret_cast<ItemDialog*>(lp);SetWindowLongPtrW(h,GWLP_USERDATA,lp);d->pages[0]=h;HWND tab=GetDlgItem(h,IDC_ITEM_TABS);d->tabs.attach(tab);for(auto title:{L"Video",L"Audio / Subtitles"}){TCITEMW v{};v.mask=TCIF_TEXT;v.pszText=const_cast<wchar_t*>(title);TabCtrl_InsertItem(tab,TabCtrl_GetItemCount(tab),&v);}d->pages[1]=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_VIDEO_ITEM),h,pageProc,lp);d->pages[2]=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_AUDIO_SUB_ITEM),h,pageProc,lp);d->pages[3]=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_WSS_ITEM),h,pageProc,lp);if(!d->pages[1]||!d->pages[2]||!d->pages[3])throw std::runtime_error("Cannot create settings pages");CheckDlgButton(d->pages[1],IDC_ITEM_OUTPUT_ONLY_UNSET,BST_CHECKED);
 layoutTabs(*d);
 for(int page=0;page<4;++page)d->tips[page].init(d->pages[page],instance);
 namespace bindings=bmd::win::tooltip_bindings;
 d->tips[0].add(bindings::item);
 d->tips[1].add(bindings::video);
 d->tips[2].add(bindings::audio);
 d->tips[3].add(bindings::wss);
 d->tips[3].add_disabled(IDC_ITEM_WSS_HELPER,IDS_TIP_ITEM_WSS_HELPER);
 populate(*d);return TRUE;}if(!d)return FALSE;
 if(msg==WM_SIZE){SendDlgItemMessageW(h,IDC_ITEM_OUTPUT_INFO,WM_SIZE,0,0);return TRUE;}
 if(msg==WM_NOTIFY&&reinterpret_cast<NMHDR*>(lp)->idFrom==IDC_ITEM_TABS&&reinterpret_cast<NMHDR*>(lp)->code==TCN_SELCHANGE){show_item_page(GetDlgItem(h,IDC_ITEM_TABS),d->pages[1],d->pages[2],d->pages[3]);return TRUE;}
 if(msg==WM_DESTROY){d->ending=true;if(d->diagnostic)DestroyWindow(d->diagnostic);for(auto& tips:d->tips)tips.reset();return TRUE;}
 if(msg==WM_TRIM_READY){
  if(d->trimJob.get()==reinterpret_cast<TrimJob*>(wp))finishTrimJob(*d);
  return TRUE;
 }
 if(msg==WM_CLOSE){cancelItemDialog(*d);return TRUE;}
 if(msg==WM_COMMAND){
  const int id=LOWORD(wp);
  if(id==IDCANCEL){cancelItemDialog(*d);return TRUE;}
  if(id==IDOK){startTrimJob(*d,TrimAction::Save,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});return TRUE;}
  if(d->trimJob)return TRUE;
  switch(id){
   case IDC_ITEM_DIAGNOSTIC:startTrimJob(*d,TrimAction::Preview,{IDC_ITEM_VIDEO_FROM,IDC_ITEM_VIDEO_TO});return TRUE;
   case IDC_ITEM_SOURCE_BROWSE:{auto files=browse(h);if(!files.empty()){capture(*d);d->item["file"]=files[0];probe(d->item);populate(*d);requestSubtitleDraft(d->item);}return TRUE;}
   case IDC_ITEM_DEFAULTS:{auto path=text(h,IDC_ITEM_SOURCE_FILE);d->item=newItem(path);probe(d->item);populate(*d);requestSubtitleDraft(d->item);return TRUE;}
  }
 }
 }catch(const std::exception& e){error(h,e);}return FALSE;}
static void editItem(int r){
 if(editingId||!playlist.editable(r,busy))return;
 const auto identity=playlist.id(r);ItemDialog d;d.item=items[r];
 try{probe(d.item,false);}catch(const std::exception& e){log(e.what()+std::string("\n"));}
 editingId=identity;requestSubtitleDraft(d.item);struct Guard{~Guard(){editingId=0;}}guard;
 auto result=DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_PLAYLIST_ITEM),mainWindow,itemProc,LPARAM(&d));editingId=0;
 r=playlist.row(identity);
 try{if(result==IDOK&&r>=0){items[r]=d.item;refreshList(r);save();}}
 catch(...){subtitleDraft=J::object();syncSubtitleCache();updatePlaylistButtons();throw;}
 subtitleDraft=J::object();syncSubtitleCache();updatePlaylistButtons();
 if(deferredStartId){int next=playlist.row(deferredStartId);double seek=deferredSeek;deferredStartId=0;deferredSeek=0;
  if(next>=0)start(next,seek,false);
  else{clearPlayback();text(mainWindow,IDC_MAIN_STATUS,"Stopped");}
 }
}
static bmd::PreviewSizeMode previewMode(){return bmd::preview_size_mode(config.value("preview_size_mode",3));}
static DWORD previewWindowStyle(){
 DWORD style=WS_OVERLAPPEDWINDOW;
 if(previewMode()!=bmd::PreviewSizeMode::Free)style&=~(WS_THICKFRAME|WS_MAXIMIZEBOX);
 return style|WS_VISIBLE;
}
static RECT previewOuterRect(HWND h,int width,int height){
 RECT r{0,0,width,height};UINT dpi=h?bmd::win::window_dpi(h):bmd::win::window_dpi(mainWindow);if(!dpi)dpi=bmd::win::system_dpi();
 if(!bmd::win::adjust_window_rect(&r,previewWindowStyle(),FALSE,h?DWORD(GetWindowLongPtrW(h,GWL_EXSTYLE)):0,dpi))throw std::runtime_error("Cannot calculate Preview window frame");
 return r;
}
static bmd::PreviewDimensions previewFixedTarget(){
 int w,h;previewMailbox.dimensions(w,h);return bmd::preview_target_size(previewMode(),w,h);
}
static void sizePreviewClient(int width,int height,bool frameChanged=false){
 RECT client{};GetClientRect(previewWindow,&client);
 if(!frameChanged&&client.right==width&&client.bottom==height)return;
 auto r=previewOuterRect(previewWindow,width,height);
 if(!SetWindowPos(previewWindow,nullptr,0,0,r.right-r.left,r.bottom-r.top,
     SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|(frameChanged?SWP_FRAMECHANGED:0)))throw std::runtime_error("Cannot size Preview window");
}
static void syncPreviewSize(){
 if(!previewWindow||fullscreen||previewSizeChanging||IsIconic(previewWindow)||previewMode()==bmd::PreviewSizeMode::Free)return;
 previewSizeChanging=true;struct Reset{~Reset(){previewSizeChanging=false;}}reset;
 if(IsZoomed(previewWindow))ShowWindow(previewWindow,SW_RESTORE);
 auto target=previewFixedTarget();if(target.width>0&&target.height>0)sizePreviewClient(target.width,target.height);
}
static void setPreviewMode(bmd::PreviewSizeMode mode){
 if(mode==previewMode())return;
 config["preview_size_mode"]=int(mode);
 if(previewWindow&&!fullscreen){
  previewSizeChanging=true;struct Reset{~Reset(){previewSizeChanging=false;}}reset;
  if(mode!=bmd::PreviewSizeMode::Free&&IsZoomed(previewWindow))ShowWindow(previewWindow,SW_RESTORE);
  RECT client{};GetClientRect(previewWindow,&client);
  SetWindowLongPtrW(previewWindow,GWL_STYLE,previewWindowStyle());
  if(IsIconic(previewWindow))SetWindowPos(previewWindow,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
  else{
   auto target=mode==bmd::PreviewSizeMode::Free?bmd::PreviewDimensions{client.right,client.bottom}:previewFixedTarget();
   sizePreviewClient(target.width,target.height,true);
  }
 }
}
static void previewFull(){
 if(!previewWindow)return;
 if(!fullscreen){
  GetWindowPlacement(previewWindow,&previewPlacement);RECT client{};GetClientRect(previewWindow,&client);previewBeforeFullClient={client.right,client.bottom};
  MONITORINFO m{sizeof(m)};GetMonitorInfoW(MonitorFromWindow(previewWindow,MONITOR_DEFAULTTONEAREST),&m);
  fullscreen=true;SetWindowLongPtrW(previewWindow,GWL_STYLE,WS_POPUP|WS_VISIBLE);
  SetWindowPos(previewWindow,config.value("preview_top",false)?HWND_TOPMOST:HWND_NOTOPMOST,m.rcMonitor.left,m.rcMonitor.top,
      m.rcMonitor.right-m.rcMonitor.left,m.rcMonitor.bottom-m.rcMonitor.top,SWP_FRAMECHANGED);
 }else{
  fullscreen=false;previewSizeChanging=true;
  SetWindowLongPtrW(previewWindow,GWL_STYLE,previewWindowStyle());auto saved=previewPlacement;
  if(previewMode()!=bmd::PreviewSizeMode::Free)saved.showCmd=SW_SHOWNORMAL;
  SetWindowPlacement(previewWindow,&saved);
  SetWindowPos(previewWindow,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
  previewSizeChanging=false;
  if(previewMode()==bmd::PreviewSizeMode::Free){
   if(!IsZoomed(previewWindow)&&previewBeforeFullClient.width>0&&previewBeforeFullClient.height>0)sizePreviewClient(previewBeforeFullClient.width,previewBeforeFullClient.height);
  }else syncPreviewSize();
 }
 InvalidateRect(previewWindow,nullptr,FALSE);
}
static LRESULT CALLBACK previewProc(HWND h,UINT m,WPARAM wp,LPARAM lp){try{
 if(m==WM_ERASEBKGND)return 1;
 if(m==WM_SIZE){if(wp!=SIZE_MINIMIZED)syncPreviewSize();InvalidateRect(h,nullptr,FALSE);return 0;}
 if(m==WM_GETMINMAXINFO&&!fullscreen&&previewMode()!=bmd::PreviewSizeMode::Free){
  auto target=previewFixedTarget();auto r=previewOuterRect(h,target.width,target.height);auto limits=reinterpret_cast<MINMAXINFO*>(lp);
  limits->ptMinTrackSize={r.right-r.left,r.bottom-r.top};limits->ptMaxTrackSize=limits->ptMinTrackSize;return 0;
 }
 if(m==WM_SYSCOMMAND&&!fullscreen&&previewMode()!=bmd::PreviewSizeMode::Free&&((wp&0xfff0)==SC_SIZE||(wp&0xfff0)==SC_MAXIMIZE))return 0;
 if(m==WM_DPICHANGED&&!fullscreen){
  auto r=reinterpret_cast<RECT*>(lp);bool free=previewMode()==bmd::PreviewSizeMode::Free;
  SetWindowPos(h,nullptr,r->left,r->top,free?r->right-r->left:0,free?r->bottom-r->top:0,SWP_NOZORDER|SWP_NOACTIVATE|(free?0:SWP_NOSIZE));
  syncPreviewSize();return 0;
 }
 if(m==WM_TIMER&&wp==PREVIEW_DEFERRED){KillTimer(h,PREVIEW_DEFERRED);previewDeferred=false;requestPreviewPaint();return 0;}
 if(m==WM_PAINT){
  PAINTSTRUCT paint{};HDC dc=BeginPaint(h,&paint);
  struct FinishPaint{HWND h;PAINTSTRUCT* p;~FinishPaint(){EndPaint(h,p);}}finish{h,&paint};
  static bmd::PreviewFrame frame;
  static std::uint64_t converted=0;
  static std::vector<unsigned char> rgb;
  previewMailbox.read(frame);
  if(frame.serial!=converted){
   if(!bmd::preview_bgra(frame,rgb))rgb.clear();
   converted=frame.serial;
  }
  RECT client;GetClientRect(h,&client);
  previewSurface.paint(dc,client,frame,rgb,config.value("preview_keep",false),config.value("preview_aspect",0));
  return 0;
 }
 static bool moving=false,dragged=false;static POINT dragStart{};static RECT dragWindow{};
 if(m==WM_LBUTTONDOWN&&!fullscreen){GetCursorPos(&dragStart);GetWindowRect(h,&dragWindow);moving=true;dragged=false;SetCapture(h);return 0;}
 if(m==WM_MOUSEMOVE&&moving&&GetCapture()==h){POINT now{};GetCursorPos(&now);int dx=now.x-dragStart.x,dy=now.y-dragStart.y;if(!dragged&&(std::abs(dx)>=GetSystemMetrics(SM_CXDRAG)||std::abs(dy)>=GetSystemMetrics(SM_CYDRAG)))dragged=true;if(dragged)SetWindowPos(h,nullptr,dragWindow.left+dx,dragWindow.top+dy,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);return 0;}
 if(m==WM_LBUTTONUP&&moving){moving=false;if(GetCapture()==h)ReleaseCapture();return 0;}if(m==WM_CAPTURECHANGED)moving=false;
 if(m==WM_LBUTTONDBLCLK){if(GetCapture()==h)ReleaseCapture();moving=false;previewFull();return 0;}if(m==WM_KEYDOWN&&wp==VK_ESCAPE){if(fullscreen)previewFull();else PostMessageW(h,WM_CLOSE,0,0);return 0;}
 if(m==WM_CONTEXTMENU){
  HMENU menu=CreatePopupMenu();auto add=[&](int id,const wchar_t* name,bool check=false,bool enabled=true){AppendMenuW(menu,MF_STRING|(check?MF_CHECKED:0)|(enabled?0:MF_GRAYED),id,name);};
  add(1,L"Stay on top",config.value("preview_top",false));AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
  bool keep=config.value("preview_keep",false);add(2,L"Keep aspect ratio",keep);int ar=config.value("preview_aspect",0);
  add(3,L"Original aspect ratio",ar==0,keep);add(4,L"4:3",ar==1,keep);add(5,L"16:9",ar==2,keep);CheckMenuRadioItem(menu,3,5,3+ar,MF_BYCOMMAND);
  AppendMenuW(menu,MF_SEPARATOR,0,nullptr);add(6,L"1:2");add(7,L"Original size");add(8,L"2:1");add(9,L"Free");
  CheckMenuRadioItem(menu,6,9,6+int(previewMode()),MF_BYCOMMAND);
  AppendMenuW(menu,MF_SEPARATOR,0,nullptr);add(10,L"Full screen",fullscreen);
  POINT point;GetCursorPos(&point);int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,h,nullptr);DestroyMenu(menu);
  if(choice==1){config["preview_top"]=!config.value("preview_top",false);SetWindowPos(h,config["preview_top"].get<bool>()?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);}
  if(choice==2)config["preview_keep"]=!keep;if(choice>=3&&choice<=5)config["preview_aspect"]=choice-3;
  if(choice>=6&&choice<=9)setPreviewMode(bmd::preview_size_mode(choice-6));
  if(choice==10)previewFull();if(choice>=1&&choice<=9)save();InvalidateRect(h,nullptr,FALSE);return 0;
 }
 if(m==WM_CLOSE){if(fullscreen)previewFull();config["preview_window"]=placement(h);previewActive=false;KillTimer(h,PREVIEW_DEFERRED);previewDeferred=false;previewSurface.reset();DestroyWindow(h);previewIcons.reset();previewWindow=nullptr;appearance.auxiliary_windows(logWindow!=nullptr,false);return 0;}
 }catch(const std::exception& e){error(h,e);}return DefWindowProcW(h,m,wp,lp);}
static void showPreview(){
 if(!previewWindow){
  int w,h;previewMailbox.dimensions(w,h);auto initial=previewOuterRect(nullptr,w,h);
  previewWindow=CreateWindowExW(config.value("preview_top",false)?WS_EX_TOPMOST:0,L"BmdPreview",L"Preview - BMD Output",previewWindowStyle()&~WS_VISIBLE,
      CW_USEDEFAULT,CW_USEDEFAULT,initial.right-initial.left,initial.bottom-initial.top,nullptr,nullptr,instance,nullptr);
  if(!previewWindow)throw std::runtime_error("Cannot create Preview");
  previewIcons.set(previewWindow,IDI_BMD_PREVIEW);
  restore(previewWindow,config.value("preview_window",placement(previewWindow)));
 }
 previewActive=true;ShowWindow(previewWindow,SW_SHOW);appearance.auxiliary_windows(logWindow!=nullptr,true);syncPreviewSize();InvalidateRect(previewWindow,nullptr,FALSE);SetForegroundWindow(previewWindow);
}
static void clearPlayback(){
 subtitlesWaiting=false;
 playlist.stop();playbackItem=J::object();paused=false;seeking=false;seekTimeTip.hide();position=0;pendingSeek=0;pendingSeekAtEnd=false;afterStop=bmd::StopAction::Stop;
 deferredStartId=0;deferredSeek=0;directJump=false;jumpDirection=1;pendingDeviceId.clear();playbackFailures.clear();stopRequested=false;
 updateElapsed(0);updateTotal();SendDlgItemMessageW(mainWindow,IDC_MAIN_SEEK,TBM_SETPOS,TRUE,0);
 updatePlaylistButtons();appearance.transport(false,repeatMode);updateProfileSwitchCommand();
}
static void stop(bmd::StopAction action=bmd::StopAction::Stop,int target=-1,int direction=1,bool explicitPlay=false){
 if(!busy){clearPlayback();return;}
 if(!pendingDeviceId.empty())action=bmd::StopAction::Stop;
 if(action==bmd::StopAction::Stop){deferredStartId=0;deferredSeek=0;playbackFailures.clear();}
 afterStop=action;jumpDirection=direction;directJump=explicitPlay;
 if(action==bmd::StopAction::Jump)playlist.target(target);
 stopRequested=true;
 seeking=action==bmd::StopAction::Seek;
 text(mainWindow,IDC_MAIN_STATUS,seeking?"Seeking to "+clockText(seekDisplayTime)+"...":"Stopping...");
 updateSubtitlePresentation();
}
static void finishDeviceChange(){
 const auto wanted=pendingDeviceId;clearPlayback();
 for(int i=0;i<int(devices.size());++i)if(devices[i].value("id",std::string())==wanted){
  select(mainWindow,IDC_MAIN_DEVICE,i);config["device_id"]=wanted;config.erase("choose_device");break;
 }
 text(mainWindow,IDC_MAIN_STATUS,"Stopped");save();
}
static int failedPlayback(const J& snapshot,const std::string& reason){
 seeking=false;
 const int failedRow=playlist.current_row();
 const auto message=bmd::playlist_failure_message(failedRow,snapshot.value("file",""),reason);
 log("ERROR: "+message+"\n");
 const bool skip=config.value("skip_unplayable",false);
 const int next=playbackFailures.next(playlist,skippedRows(),repeatMode,skip);
 if(next>=0){text(mainWindow,IDC_MAIN_STATUS,"Skipping unplayable item...");return next;}
 refreshList(failedRow);clearPlayback();
 text(mainWindow,IDC_MAIN_STATUS,skip?"Stopped - no playable items remaining":"Playback failed - see Log");
 if(skip)log("Playback stopped: no playable items remaining in this attempt sequence.\n");
 else if(!smoke)MessageBoxW(mainWindow,wide(message).c_str(),L"BMD Output",MB_OK|MB_ICONERROR);
 return -1;
}
static int nextItem(int from,int direction,bool wrap){int n=int(items.size());for(int i=0;i<n;++i){from+=direction;if(from<0||from>=n){if(!wrap)return -1;from=from<0?n-1:0;}if(!items[from].value("skip",false))return from;}return -1;}
static void startSnapshot(J snapshot,double seek){
 if(busy||!playlist.has_current())return;
 if(deviceIndex()==-1)throw std::runtime_error("Select an output device");
 const int index=playlist.current_row();auto item=bmd::resolve_item_paths(runtimeSettings(snapshot),root);if(virtualSelected())item["connection"]="current";
 try{query(J{{"op","check_mode"},{"device",deviceIndex()},{"mode",item.at("mode")},{"connection",item.value("connection","current")}});}
 catch(const std::exception& e){text(mainWindow,IDC_MAIN_STATUS,"Playback blocked - see Log");int dev=selected(mainWindow,IDC_MAIN_DEVICE);throw std::runtime_error("Playlist row "+std::to_string(index>=0?index+1:item.value("playlist_row",0))+": "+item.value("mode_name","Saved mode")+"; "+bmd::device_label(devices.at(dev))+"; Connection: "+(item.value("connection","current")=="current"?std::string("Driver default"):bmd::connection_label(item.value("connection","current")))+". "+e.what());}
 load(config.value("ffmpeg_folder","ffmpeg"));if(index>=0)snapshot["playlist_row"]=index+1;
 const double from=snapshot.value("playback_from",0.0);
 item["playlist_row"]=snapshot.value("playlist_row",0);item["seek"]=seek;
 item["seek_to_end"]=pendingSeekAtEnd&&seek==pendingSeek;
 seeking=seeking||seek>0;seekDisplayTime=std::max(0.0,seek-from);item["device"]=deviceIndex();item["debug"]=config.value("debug",false);
 playbackItem=std::move(snapshot);subtitlesWaiting=false;stopRequested=false;afterStop=bmd::StopAction::Stop;position=seek;paused=false;busy=true;settingsEnabled(false);text(mainWindow,IDC_MAIN_STATUS,seeking?"Seeking to "+clockText(seekDisplayTime)+"...":playingStatus());appearance.transport(true,repeatMode);refreshList(index>=0?index:row());
 if(player.joinable())player.join();
 {std::lock_guard<std::mutex> lock(backendErrorMutex);backendError.clear();}
 receivedPlaybackFrame=false;
 const auto generation=++playbackGeneration;
 player=std::thread([item,generation]{BmdCallbacks cb{};cb.context=const_cast<UINT_PTR*>(&generation);cb.preparation=[](void* p,int waiting){PostMessageW(mainWindow,WM_SUBTITLE_WAIT,WPARAM(waiting),LPARAM(*static_cast<UINT_PTR*>(p)));};cb.repeat_still=[](void*){return repeatStillAllowed.load()?1:0;};cb.stop=[](void*){return stopRequested.load()?1:0;};cb.log=[](void*,const char* s){try{
  if(s&&std::strncmp(s,"ERROR: ",7)==0){std::lock_guard<std::mutex> lock(backendErrorMutex);backendError=s;}
  log(s);
 }catch(...) {}};cb.timeline=[](void* p,double from,double duration){
  {std::lock_guard<std::mutex> lock(backendErrorMutex);backendFrom=from;backendDuration=duration;}
  PostMessageW(mainWindow,WM_PLAYBACK_TIMELINE,*static_cast<UINT_PTR*>(p),0);
 };cb.frame=[](void* p,const unsigned char* pixels,int w,int h,int stride,double time,double sar){
  position=time;
  if(!receivedPlaybackFrame.exchange(true))PostMessageW(mainWindow,WM_PLAYBACK_STARTED,*static_cast<UINT_PTR*>(p),0);
  try{
   if(previewMailbox.publish(pixels,w,h,stride,sar)&&previewActive.load()&&!previewNotification.exchange(true)){
    if(!PostMessageW(mainWindow,WM_PREVIEW_READY,0,0))previewNotification=false;
   }
  }catch(...){}
 };int code=playFn(item.dump().c_str(),&cb,[](void*){return masterVolumeDb.load(std::memory_order_relaxed);});PostMessageW(mainWindow,WM_FINISHED,generation,code);});
}
static void start(int index,double seek,bool newRequest){
 if(busy||closing||!pendingDeviceId.empty())return;
 if(newRequest){seeking=false;pendingSeekAtEnd=false;playbackFailures.clear();deferredStartId=0;deferredSeek=0;}
 // Advance synchronously over invalid rows without recursion or GUI selection.
 while(index>=0&&index<int(items.size())){
  const auto identity=playlist.id(index);
  const bool needs_mode=bmd::playlist_activation(items,index)==bmd::PlaylistActivation::Settings;
  const bool open_settings=needs_mode&&!config.value("skip_unplayable",false);
  if(editingId&&(editingId==identity||open_settings)){deferredStartId=identity;deferredSeek=seek;text(mainWindow,IDC_MAIN_STATUS,"Waiting for item settings...");return;}
  if(open_settings){
   clearPlayback();
   refreshList(index);
   text(mainWindow,IDC_MAIN_STATUS,"Stopped");
   editItem(index);
   return;
  }
  playlist.play(index);const J snapshot=items[index];
  if(needs_mode){
   index=failedPlayback(snapshot,"Output mode is not set.");seek=0;
   continue;
  }
  try{
   startSnapshot(snapshot,seek);return;
  }catch(const std::exception& e){
   busy=false;settingsEnabled(true);appearance.transport(false,repeatMode);
   index=failedPlayback(snapshot,e.what());seek=0;
  }
 }
}
static void resumeAt(double seek){
 const int index=playlist.current_row();
 if(index>=0)start(index,seek,false);
 else if(playlist.has_current()){
  const J snapshot=playbackItem;
  try{startSnapshot(snapshot,seek);}catch(const std::exception& e){
   busy=false;settingsEnabled(true);appearance.transport(false,repeatMode);
   const int next=failedPlayback(snapshot,e.what());if(next>=0)start(next,0,false);
  }
 }
}
static void seekTo(double to){
 if(!playlist.has_current())return;double seconds=playbackItem.value("seconds",0.0);if(!(seconds>0))return;
 double from=playbackItem.value("playback_from",0.0);if(seconds<=from)return;pendingSeek=std::clamp(to,from,seconds);pendingSeekAtEnd=pendingSeek>=seconds;position=pendingSeek;seekDisplayTime=pendingSeek-from;
 SendDlgItemMessageW(mainWindow,IDC_MAIN_SEEK,TBM_SETPOS,TRUE,bmd::seek_bar_position(pendingSeek-from,seconds-from));updateElapsed(pendingSeek-from);
 if(busy)stop(bmd::StopAction::Seek);else paused=true;
}
static std::vector<std::pair<int,RECT>> original;static SIZE initialClient{};
static void rememberLayout(HWND h){RECT client;GetClientRect(h,&client);initialClient={client.right,client.bottom};for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){RECT r;GetWindowRect(child,&r);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);original.push_back({GetDlgCtrlID(child),r});}}
static void resizeMain(HWND h){if(original.empty())return;RECT client;GetClientRect(h,&client);int dx=client.right-initialClient.cx,dy=client.bottom-initialClient.cy;for(auto [id,r]:original){if(id==IDC_MAIN_STATUS){SendDlgItemMessageW(h,id,WM_SIZE,0,0);continue;}int w=r.right-r.left,ht=r.bottom-r.top;if(id==IDC_MAIN_DEVICE_GROUP||id==IDC_MAIN_DEVICE)w+=dx;else if(id==IDC_MAIN_DEVICE_REFRESH||id==IDC_MAIN_DEVICE_DETAILS)r.left+=dx;else if(id==IDC_MAIN_PLAYLIST_GROUP||id==IDC_MAIN_PLAYLIST){w+=dx;ht+=dy;}else if(id>=IDC_MAIN_PLAYLIST_ADD&&id<=IDC_MAIN_PLAYLIST_SETTINGS){r.top+=dy;if(id==IDC_MAIN_PLAYLIST_SETTINGS)r.left+=dx;}else{r.top+=dy;if(id==IDC_MAIN_SEEK)w+=dx;else if(id==IDC_MAIN_TIME_TOTAL||id==IDC_MAIN_VOLUME||id==IDC_MAIN_PREVIEW)r.left+=dx;else if(id>=IDC_MAIN_STOP&&id<=IDC_MAIN_REPEAT)r.left+=dx/2;}MoveWindow(GetDlgItem(h,id),r.left,r.top,std::max(w,1),std::max(ht,1),TRUE);}appearance.columns();bmd::redraw_resized_dialog(h);}
static J newProfileDefaults(const bmd::win::Profiles& profiles){
 try{return bmd::fresh_profile_settings(bmd::win::read_profile_settings(profiles.settings(bmd::default_profile),true));}
 catch(const std::exception& e){log(std::string("Profile defaults: ")+e.what()+"\n");return bmd::fresh_profile_settings(J::object());}
}
static void updateProfileTitle(HWND h){
 auto title=std::wstring(L"BMD Output");
 if(!bmd::win::same_profile_name(activeProfile->name,bmd::default_profile))title+=L" — "+activeProfile->name;
 SetWindowTextW(h,title.c_str());
}
static void loadProfileWindows(HWND h){
 updateProfileTitle(h);
 appearance.button_style(config.value("button_style","outline")=="solid");
 SendDlgItemMessageW(h,IDC_MAIN_VOLUME,TBM_SETPOS,TRUE,masterVolumeDb.load());
 restore(h,config.value("main_window",J()));
}
static std::optional<bmd::win::Profile> startupProfile(const bmd::win::Profiles& profiles,const std::optional<std::wstring>& requested){
 if(requested){
  const auto name=profiles.resolve(*requested);
  if(auto profile=profiles.try_lock(name))return profile;
  throw std::runtime_error("Profile is already in use.\n"+profiles.settings(name).u8string());
 }
 if(auto profile=profiles.try_lock(bmd::default_profile))return profile;
 if(smoke)throw std::runtime_error("Default profile is already in use.");
 return bmd::win::select_profile(nullptr,instance,profiles,newProfileDefaults(profiles));
}
static void initializeProfileDevices(HWND h,bool missing){
 if(missing){
  devices=J::array();
  combo(h,IDC_MAIN_DEVICE,{});
  text(h,IDC_MAIN_STATUS,"Missing FFmpeg libraries");
 }else if(!smoke){
  try{refreshDevices(false);}catch(const std::exception& e){
   log(e.what()+std::string("\n"));text(h,IDC_MAIN_STATUS,"Configure FFmpeg / Refresh devices");
  }
  syncSubtitleCache();
 }
}
static void probeProfileTimeline(bool missing){
 if(!missing)for(auto& item:items)try{updateTimeline(item);}catch(const std::exception& e){
  log(std::string("Timeline: ")+e.what()+"\n");
 }
}
static void activateProfile(HWND h,bmd::win::Profile target){
 if(busy||paused)throw std::runtime_error("Stop playback before switching profiles.");
 auto next=bmd::win::read_profile_settings(target.settings,
     bmd::win::same_profile_name(target.name,bmd::default_profile));
 auto nextItems=next.value("items",J::array());
 bmd::PlaylistRuntime nextPlaylist;
 nextPlaylist.reset(int(nextItems.size()));
 const auto nextRepeat=std::clamp(next.value("repeat",0),0,2);
 const auto nextVolume=std::clamp(next.value("master_volume_db",0),bmd::min_volume_db,0);
 const auto missing=missingFfmpeg(ffmpegPath(next.value("ffmpeg_folder","ffmpeg")));
 save();
 playlistDrag.cancel();
 const bool logWasOpen=logWindow!=nullptr,previewWasOpen=previewWindow!=nullptr;
 if(logWasOpen)SendMessageW(logWindow,WM_CLOSE,0,0);
 if(previewWasOpen)SendMessageW(previewWindow,WM_CLOSE,0,0);
 previewMailbox.clear();
 volumeTip.hide();
 unload();
 config.swap(next);
 items.swap(nextItems);
 playlist=std::move(nextPlaylist);
 repeatMode=nextRepeat;
 masterVolumeDb=nextVolume;
 activeProfile=std::move(target);
 clearPlayback();
 loadProfileWindows(h);
 probeProfileTimeline(!missing.empty());
 refreshList(0);
 initializeProfileDevices(h,!missing.empty());
 log("Profile: "+narrow(activeProfile->name)+"\n");
 if(logWasOpen)SendMessageW(h,WM_COMMAND,IDC_MAIN_LOG,0);
 if(previewWasOpen)SendMessageW(h,WM_COMMAND,IDC_MAIN_PREVIEW,0);
 SetForegroundWindow(h);
 if(!missing.empty())error(h,std::runtime_error(missing));
}
static void switchProfile(HWND h){
 if(busy||paused)throw std::runtime_error("Stop playback before switching profiles.");
 const bmd::win::Profiles profiles(root);
 if(auto target=bmd::win::select_profile(h,instance,profiles,newProfileDefaults(profiles),activeProfile->name))
  activateProfile(h,std::move(*target));
}
static void saveAsProfile(HWND h){
 const bmd::win::Profiles profiles(root);
 auto snapshot=settingsSnapshot();
 if(auto saved=bmd::win::new_profile(h,instance,profiles,snapshot,[]{return !busy&&!paused;})){
  log("Saved profile: "+saved->profile.settings.u8string()+"\n");
  if(saved->switch_now)activateProfile(h,std::move(saved->profile));
 }
}
static void playlistFile(bool saving){auto file=browse(mainWindow,saving);if(file.empty())return;auto path=fs::u8path(file[0]);if(saving&&bmd::win::Profiles(root).is_storage_file(path))throw std::runtime_error("Choose a different file for the playlist. This path is reserved for profile settings.");if(saving){auto output=items;for(auto& it:output)it=bmd::rebase_item_paths(std::move(it),root,path.parent_path());bmd::write_json(path,J{{"format","bmd-playlist"},{"version",1},{"items",output}});}else{auto doc=bmd::read_json(path);bmd::validate_playlist(doc);auto replacement=doc.at("items");for(auto& it:replacement){auto p=fs::u8path(it["file"].get<std::string>());if(p.is_relative())it["file"]=(path.parent_path()/p).lexically_normal().u8string();it=bmd::resolve_item_paths(std::move(it),path.parent_path());}playlistDrag.cancel();clearPlayback();items=std::move(replacement);playlist.reset(int(items.size()));syncSubtitleCache();refreshList(0);save();}}
static INT_PTR CALLBACK mainProc(HWND h,UINT m,WPARAM wp,LPARAM lp){try{
 if(m==WM_INITDIALOG){mainWindow=h;sizeMainFromTemplate(h);mainIcons.set(h,IDI_BMD_OUTPUT);HWND list=GetDlgItem(h,IDC_MAIN_PLAYLIST);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP);int widths[]={37,200,56,95,31};int i=0;for(auto title:{L"Num.",L"Name",L"Length",L"Mode",L"Skip"}){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<wchar_t*>(title);c.cx=widths[i];ListView_InsertColumn(list,i,&c);++i;}HDITEMW numHeader{};numHeader.mask=HDI_FORMAT;Header_GetItem(ListView_GetHeader(list),0,&numHeader);numHeader.fmt=(numHeader.fmt&~HDF_JUSTIFYMASK)|HDF_RIGHT;Header_SetItem(ListView_GetHeader(list),0,&numHeader);
 playlistDrag.attach(list);
 appearance.init(h,instance);appearance.columns();
 auto seekBar=GetDlgItem(h,IDC_MAIN_SEEK),volumeBar=GetDlgItem(h,IDC_MAIN_VOLUME);
 SendMessageW(seekBar,TBM_SETRANGE,TRUE,MAKELPARAM(0,bmd::seek_bar_max));
 masterVolumeDb=std::clamp(config.value("master_volume_db",0),bmd::min_volume_db,0);
 SendMessageW(volumeBar,TBM_SETRANGEMIN,FALSE,bmd::min_volume_db);SendMessageW(volumeBar,TBM_SETRANGEMAX,TRUE,0);
 installPlayerBars(seekBar,volumeBar);seekTimeTip.attach(seekBar,appearance.hover_tips());volumeTip.attach(volumeBar,appearance.hover_tips());rememberLayout(h);
 loadProfileWindows(h);
 const bool missing=*reinterpret_cast<const bool*>(lp);
 probeProfileTimeline(missing);
 refreshList(0);appearance.transport(busy,repeatMode);DragAcceptFiles(h,TRUE);SetTimer(h,1,100,nullptr);
 initializeProfileDevices(h,missing);
 return TRUE;}
 if(m==WM_SIZE){resizeMain(h);return TRUE;}if(m==WM_GETMINMAXINFO&&mainMinimum.cx>0){auto info=reinterpret_cast<MINMAXINFO*>(lp);info->ptMinTrackSize={mainMinimum.cx,mainMinimum.cy};return TRUE;}
 if(playlistDrag.active()){
  if(m==WM_MOUSEMOVE){playlistDrag.track({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return TRUE;}
  if(m==WM_LBUTTONUP){
   const int boundary=playlistDrag.track({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
   movePlaylistRows(playlistDrag.rows(),boundary,playlistDrag.grabbed());
   return TRUE;
  }
  if(m==WM_CAPTURECHANGED||m==WM_CANCELMODE||(m==WM_ACTIVATE&&LOWORD(wp)==WA_INACTIVE))
   playlistDrag.cancel();
 }
 if(m==WM_DROPFILES){HDROP drop=reinterpret_cast<HDROP>(wp);std::vector<std::string> files;UINT n=DragQueryFileW(drop,0xffffffff,nullptr,0);for(UINT i=0;i<n;++i){std::wstring path(DragQueryFileW(drop,i,nullptr,0)+1,0);DragQueryFileW(drop,i,path.data(),UINT(path.size()));path.resize(wcslen(path.c_str()));files.push_back(narrow(path));}DragFinish(drop);addFiles(files);return TRUE;}
 if(m==WM_TIMER){
  if(playlistDrag.active())playlistDrag.update();
  const auto capture=GetCapture();
  if(capture!=GetDlgItem(h,IDC_MAIN_SEEK))seekTimeTip.hide();
  if(capture!=GetDlgItem(h,IDC_MAIN_VOLUME)&&GetTickCount64()>=volumeTipUntil)volumeTip.hide();
  pollSubtitleCache();if(logWindow){static std::wstring shown;std::wstring copy;{std::lock_guard<std::mutex> l(logMutex);copy=logText;}if(copy!=shown){SetDlgItemTextW(logWindow,IDC_LOG_TEXT,copy.c_str());SendDlgItemMessageW(logWindow,IDC_LOG_TEXT,EM_SETSEL,copy.size(),copy.size());SendDlgItemMessageW(logWindow,IDC_LOG_TEXT,EM_SCROLLCARET,0,0);shown=std::move(copy);}}
  if(capture!=GetDlgItem(h,IDC_MAIN_SEEK)){
   const double elapsed=currentElapsed(),duration=trackDuration();updateElapsed(elapsed);
   if(playlist.has_current()&&duration>0)SendDlgItemMessageW(h,IDC_MAIN_SEEK,TBM_SETPOS,TRUE,bmd::seek_bar_position(elapsed,duration));
  }
  updateTotal();return TRUE;
 }
 if(m==WM_PLAYBACK_TIMELINE){
  if(wp==playbackGeneration&&busy&&!stopRequested){
   std::lock_guard<std::mutex> lock(backendErrorMutex);
   playbackItem["playback_from"]=backendFrom;playbackItem["seconds"]=backendFrom+backendDuration;
  }
  return TRUE;
 }
 if(m==WM_PLAYBACK_STARTED){
  if(wp==playbackGeneration&&busy&&!stopRequested){seeking=false;text(h,IDC_MAIN_STATUS,playingStatus());updateSubtitlePresentation();}
  return TRUE;
 }
 if(m==WM_SUBTITLE_WAIT){if(UINT_PTR(lp)==playbackGeneration&&busy){subtitlesWaiting=wp!=0;if(!stopRequested&&!seeking)text(h,IDC_MAIN_STATUS,wp?"Preparing subtitles...":playingStatus());updateSubtitlePresentation();}return TRUE;}
 if(m==WM_PREVIEW_READY){previewNotification=false;requestPreviewPaint();return TRUE;}
 if(m==WM_FINISHED){
  if(wp!=playbackGeneration||!busy)return TRUE;
  if(player.joinable())player.join();busy=false;subtitlesWaiting=false;settingsEnabled(true);appearance.transport(false,repeatMode);
  if(closing){clearPlayback();PostMessageW(h,WM_CLOSE,0,0);return TRUE;}
  if(!pendingDeviceId.empty()){finishDeviceChange();return TRUE;}
  if(stopRequested.load()){
   if(afterStop!=bmd::StopAction::Seek)seeking=false;
   if(afterStop==bmd::StopAction::Pause){updateSubtitlePresentation();paused=true;updateProfileSwitchCommand();text(h,IDC_MAIN_STATUS,"Paused");}
   else if(afterStop==bmd::StopAction::Seek)resumeAt(pendingSeek);
   else if(afterStop==bmd::StopAction::Jump){int next=playlist.pending(skippedRows(),jumpDirection,repeatMode==1,directJump);if(next>=0)start(next);else{clearPlayback();text(h,IDC_MAIN_STATUS,"Stopped");}}
   else{clearPlayback();text(h,IDC_MAIN_STATUS,"Stopped");}
   return TRUE;
  }
  if(lp!=0||!receivedPlaybackFrame.load()){
   std::string reason;{std::lock_guard<std::mutex> lock(backendErrorMutex);reason=backendError;}
   if(reason.empty())reason=lp==0?"The file produced no video frames":"Playback failed (code "+std::to_string(lp)+"). See Log for decoder/output details.";
   const int next=failedPlayback(playbackItem,reason);if(next>=0)start(next,0,false);return TRUE;
  }
  seeking=false;playbackFailures.clear();
  if(int current=playlist.current_row();current>=0){items[current]["seconds"]=position.load();refreshList(row());}
  int next=playlist.finished(skippedRows(),repeatMode);if(next>=0)start(next,0,false);else{clearPlayback();text(h,IDC_MAIN_STATUS,"Stopped");}return TRUE;
 }
 if(m==WM_HSCROLL&&reinterpret_cast<HWND>(lp)==GetDlgItem(h,IDC_MAIN_VOLUME)){
  masterVolumeDb=int(SendDlgItemMessageW(h,IDC_MAIN_VOLUME,TBM_GETPOS,0,0));
  if(LOWORD(wp)==TB_ENDTRACK)volumeTip.hide();
  else{seekTimeTip.hide();volumeTip.show(wide(std::to_string(masterVolumeDb.load())+" dB"));volumeTipUntil=GetTickCount64()+850;}
  return TRUE;
 }
 if(m==WM_HSCROLL&&reinterpret_cast<HWND>(lp)==GetDlgItem(h,IDC_MAIN_SEEK)&&playlist.has_current()){
  auto code=LOWORD(wp);double seconds=playbackItem.value("seconds",0.0);
  if(code==TB_LINEUP||code==TB_LINEDOWN){double base=busy&&stopRequested&&afterStop==bmd::StopAction::Seek?pendingSeek:position.load();seekTo(bmd::seek_step(base,seconds,code==TB_LINEUP?-1:1));}
  else if(code==TB_THUMBTRACK||code==TB_ENDTRACK){
   const double from=playbackItem.value("playback_from",0.0);
   const int thumb=int(SendDlgItemMessageW(h,IDC_MAIN_SEEK,TBM_GETPOS,0,0));
   const double relative=bmd::seek_bar_time(thumb,seconds-from);
   if(code==TB_THUMBTRACK&&seconds>from&&GetCapture()==GetDlgItem(h,IDC_MAIN_SEEK)){
    volumeTip.hide();seekTimeTip.show(wide(clockText(relative)));
    updateElapsed(relative);
   }else if(code==TB_ENDTRACK){
    seekTimeTip.hide();seekTo(thumb==bmd::seek_bar_max?seconds:from+relative);
   }
  }
  return TRUE;
 }
 if(m==WM_NOTIFY){
  auto p=reinterpret_cast<NMHDR*>(lp);
  if(p->idFrom==IDC_MAIN_PLAYLIST&&p->code==LVN_BEGINDRAG){
   const int n=reinterpret_cast<NMLISTVIEW*>(lp)->iItem;
   playlistDrag.begin(p->hwndFrom,n);
   return TRUE;
  }
  if(p->idFrom==IDC_MAIN_PLAYLIST&&p->code==LVN_GETINFOTIPW){auto tip=reinterpret_cast<NMLVGETINFOTIPW*>(lp);if(tip->iItem>=0&&tip->iItem<int(items.size())&&tip->cchTextMax>0){auto found=subtitleStates.find(playlist.id(tip->iItem));if(found!=subtitleStates.end()&&bmd::subtitle_preparation_pending(found->second)){auto value=wide(found->second=="extracting"?"Subtitles: extracting":"Subtitles: queued");std::wcsncpy(tip->pszText,value.c_str(),tip->cchTextMax-1);tip->pszText[tip->cchTextMax-1]=0;}}return TRUE;}
  if(p->idFrom==IDC_MAIN_PLAYLIST&&p->code==LVN_ITEMCHANGED&&!rebuildingPlaylist)updatePlaylistButtons();
  if(p->idFrom==IDC_MAIN_PLAYLIST&&p->code==NM_CUSTOMDRAW){
   auto* event=reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
   auto result=appearance.draw(event,playlist.current_row(),busy&&!subtitlesWaiting&&!seeking);
   if(playlistDrag.active()&&event->nmcd.dwDrawStage==CDDS_PREPAINT)result|=CDRF_NOTIFYPOSTPAINT;
   if(event->nmcd.dwDrawStage==CDDS_POSTPAINT)playlistDrag.draw(event->nmcd.hdc);
   SetWindowLongPtrW(h,DWLP_MSGRESULT,result);
   return TRUE;
  }
  if(p->idFrom==IDC_MAIN_PLAYLIST&&p->code==NM_DBLCLK){
  const int n=reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem;
  const auto action=bmd::playlist_activation(items,n);if(action==bmd::PlaylistActivation::None)return TRUE;
  ListView_SetItemState(GetDlgItem(h,IDC_MAIN_PLAYLIST),-1,0,LVIS_SELECTED|LVIS_FOCUSED);
  ListView_SetItemState(GetDlgItem(h,IDC_MAIN_PLAYLIST),n,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  if(action==bmd::PlaylistActivation::Settings)editItem(n);
  else if(busy){pendingSeek=0;position=0;stop(bmd::StopAction::Jump,n,1,true);}
  else start(n);
  return TRUE;
 }}
 if(m==WM_COMMAND){int id=LOWORD(wp);if(id==IDC_MAIN_DEVICE&&HIWORD(wp)==CBN_SELCHANGE){int n=selected(h,id);if(n>=0&&n<int(devices.size())){
   pendingDeviceId=devices[n].at("id").get<std::string>();
   if(busy)stop();else finishDeviceChange();
  }return TRUE;}
  if(busy&&(id==IDM_FILE_LOAD_PLAYLIST||id==IDM_FILE_SETTINGS||id==IDM_FILE_SWITCH_PROFILE||id==IDC_MAIN_DEVICE_REFRESH))return TRUE;
  if(HIWORD(wp)==STN_CLICKED&&id==IDC_MAIN_TIME_ELAPSED){
   showRemaining=!showRemaining;appearance.hover_tips().set(id,showRemaining?IDS_TIP_MAIN_TIME_REMAINING:IDS_TIP_MAIN_TIME_ELAPSED);
   updateElapsed(currentElapsed());return TRUE;
  }
  if(HIWORD(wp)==STN_CLICKED&&id==IDC_MAIN_TIME_TOTAL){
   showPlaylistDuration=!showPlaylistDuration;appearance.hover_tips().set(id,showPlaylistDuration?IDS_TIP_MAIN_TIME_PLAYLIST:IDS_TIP_MAIN_TIME_TOTAL);
   updateTotal();return TRUE;
  }
  switch(id){case IDM_FILE_ADD_FILES:case IDC_MAIN_PLAYLIST_ADD:addFiles(browse(h,false,true));return TRUE;case IDC_MAIN_DEVICE_REFRESH:refreshDevices();return TRUE;
   case IDC_MAIN_DEVICE_DETAILS:{int n=selected(h,IDC_MAIN_DEVICE);if(n>=0&&n<int(devices.size()))showDeviceDetails(h,devices[n]);return TRUE;}
   case IDM_FILE_SETTINGS:if(DialogBoxW(instance,MAKEINTRESOURCEW(IDD_SETTINGS),h,settingsProc)==IDOK)try{refreshDevices();}catch(const std::exception& e){log(e.what()+std::string("\n"));}return TRUE;
   case IDM_FILE_SWITCH_PROFILE:switchProfile(h);return TRUE;
   case IDM_FILE_SAVE_PROFILE:saveAsProfile(h);return TRUE;
   case IDC_MAIN_PLAYLIST_SETTINGS:editItem(row());return TRUE;
   case IDC_MAIN_PLAYLIST_REMOVE:removeSelectedRows(GetDlgItem(h,IDC_MAIN_PLAYLIST));return TRUE;
   case IDC_MAIN_PLAYLIST_UP:case IDC_MAIN_PLAYLIST_DOWN:{
    const HWND list=GetDlgItem(h,IDC_MAIN_PLAYLIST);
    const auto selected=bmd::win::selected_playlist_rows(list);
    if(!selected.empty()){
     const int boundary=bmd::playlist_step_boundary(selected.front(),selected.back(),int(items.size()),id==IDC_MAIN_PLAYLIST_UP);
     movePlaylistRows(selected,boundary,ListView_GetNextItem(list,-1,LVNI_FOCUSED));
    }
    return TRUE;
   }
   case IDC_MAIN_PLAYLIST_SKIP:{int n=row();if(n>=0){items[n]["skip"]=!items[n].value("skip",false);refreshList(n);save();}return TRUE;}case IDC_MAIN_PLAYLIST_CLEAR:playlistDrag.cancel();items=J::array();playlist.clear();syncSubtitleCache();refreshList();save();return TRUE;
   case IDM_FILE_SAVE_PLAYLIST:playlistFile(true);return TRUE;case IDM_FILE_LOAD_PLAYLIST:playlistFile(false);return TRUE;
   case IDC_MAIN_LOG:if(logWindow)SendMessageW(logWindow,WM_CLOSE,0,0);else{logWindow=CreateDialogW(instance,MAKEINTRESOURCEW(IDD_LOG),h,logProc);if(!logWindow)throw std::runtime_error("Cannot create Log");ShowWindow(logWindow,SW_SHOW);SetForegroundWindow(logWindow);appearance.auxiliary_windows(true,previewWindow!=nullptr);}return TRUE;
   case IDC_MAIN_PREVIEW:if(previewWindow)SendMessageW(previewWindow,WM_CLOSE,0,0);else showPreview();return TRUE;
   case IDC_MAIN_PLAY_PAUSE:if(busy)stop(bmd::StopAction::Pause);else if(paused&&playlist.has_current())resumeAt(position.load());else{int n=row();if(n<0)n=nextItem(-1,1,false);if(n>=0)start(n);}return TRUE;
   case IDC_MAIN_STOP:stop();text(h,IDC_MAIN_STATUS,"Stopped");return TRUE;
   case IDC_MAIN_NEXT:case IDC_MAIN_PREVIOUS:{int direction=id==IDC_MAIN_NEXT?1:-1;int n=playlist.has_current()?playlist.adjacent(skippedRows(),direction,repeatMode==1):nextItem(row(),direction,repeatMode==1);if(busy){pendingSeek=0;position=0;stop(n>=0?bmd::StopAction::Jump:bmd::StopAction::Stop,n,direction);}else if(n>=0)start(n);return TRUE;}
   case IDC_MAIN_REPEAT:repeatMode=(repeatMode+1)%3;updatePlaylistButtons();appearance.transport(busy,repeatMode);save();return TRUE;
   case IDM_HELP_ABOUT:showAbout(h);return TRUE;
   case IDM_HELP_MANUAL:{
    const auto manual=root/L"bmd-output-user-guide-en.chm";
    const auto result=reinterpret_cast<INT_PTR>(
     ShellExecuteW(h,L"open",manual.c_str(),nullptr,root.c_str(),SW_SHOWNORMAL));
    if(result<=32)
     error(h,std::runtime_error("Cannot open bmd-output-user-guide-en.chm (Shell error "+std::to_string(result)+")."));
    return TRUE;
   }
   case IDCANCEL:playlistDrag.cancel();return TRUE;
   case IDM_FILE_EXIT:PostMessageW(h,WM_CLOSE,0,0);return TRUE;
  }
 }
 if(m==WM_CLOSE){playlistDrag.cancel();if(busy){closing=true;stop();return TRUE;}save();if(logWindow)DestroyWindow(logWindow);previewActive=false;if(previewWindow){previewSurface.reset();DestroyWindow(previewWindow);}DestroyWindow(h);return TRUE;}if(m==WM_DESTROY){mainWindow=nullptr;PostQuitMessage(0);return TRUE;}
 }catch(const std::exception& e){error(h,e);}return FALSE;}
int WINAPI wWinMain(HINSTANCE hi,HINSTANCE,LPWSTR,int show){instance=hi;SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&ic);
 try{std::vector<wchar_t> name(32768);DWORD n=GetModuleFileNameW(nullptr,name.data(),DWORD(name.size()));if(!n||n==name.size())throw std::runtime_error("Cannot determine EXE directory");executable=fs::path(std::wstring(name.data(),n));root=executable.parent_path();
 int argc=0;
 auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
 if(!argv)throw std::runtime_error("Cannot read command-line arguments.");
 struct FreeArgs{wchar_t** args;~FreeArgs(){LocalFree(args);}} freeArgs{argv};
 if(argc==3&&std::wstring_view(argv[1])==bmd::win::ffmpeg_check_option){
  SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX|SEM_NOGPFAULTERRORBOX);
  const int result=bmd::win::run_ffmpeg_check(argv[2],inspectFfmpeg);
  closeEngine();
  CoUninitialize();
  return result;
 }
 std::optional<std::wstring> requested;
 if(argc==2&&std::wstring_view(argv[1])==L"--ui-smoke")smoke=true;
 else if(argc==3&&std::wstring_view(argv[1])==L"--profile")requested=argv[2];
 else if(argc>1)throw std::runtime_error("Usage: bmd-output.exe [--profile \"Name\"]");
 if(!fs::is_regular_file(root/L"app/bmd-output-engine.dll"))
  throw std::runtime_error("Missing app\\bmd-output-engine.dll. Extract the complete application archive.");
 activeProfile=startupProfile(bmd::win::Profiles(root),requested);
 if(!activeProfile){CoUninitialize();return 0;}
 config=bmd::win::read_profile_settings(activeProfile->settings,
     bmd::win::same_profile_name(activeProfile->name,bmd::default_profile));
 items=config.value("items",J::array());
 playlist.reset(int(items.size()));
 repeatMode=std::clamp(config.value("repeat",0),0,2);
 const auto missing=smoke?std::string():missingFfmpeg(ffmpegPath(config.value("ffmpeg_folder","ffmpeg")));
 const bool missing_at_start=!missing.empty();
 WNDCLASSW wc{};wc.style=CS_DBLCLKS;wc.lpfnWndProc=previewProc;wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=L"BmdPreview";RegisterClassW(&wc);
 auto h=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_MAIN),nullptr,mainProc,reinterpret_cast<LPARAM>(&missing_at_start));if(!h)throw std::runtime_error("Create main dialog failed: "+std::to_string(GetLastError()));ShowWindow(h,show);UpdateWindow(h);logMainGeometry(h);auto accelerators=LoadAcceleratorsW(instance,MAKEINTRESOURCEW(IDR_MAIN_ACCELERATORS));
 if(missing_at_start)error(h,std::runtime_error(missing));
 if(smoke){log("UI smoke: main created\n");logWindow=CreateDialogW(instance,MAKEINTRESOURCEW(IDD_LOG),h,logProc);ShowWindow(logWindow,SW_SHOW);showPreview();auto settings=CreateDialogW(instance,MAKEINTRESOURCEW(IDD_SETTINGS),h,settingsProc);if(!logWindow||!settings)throw std::runtime_error("Secondary dialog creation failed");DestroyWindow(settings);ItemDialog d;d.item=newItem("");auto editor=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_PLAYLIST_ITEM),h,itemProc,LPARAM(&d));if(!editor||!d.pages[1]||!d.pages[2]||!d.pages[3])throw std::runtime_error("Tab pages failed");TabCtrl_SetCurSel(GetDlgItem(editor,IDC_ITEM_TABS),1);NMHDR nm{GetDlgItem(editor,IDC_ITEM_TABS),IDC_ITEM_TABS,TCN_SELCHANGE};SendMessageW(editor,WM_NOTIFY,IDC_ITEM_TABS,LPARAM(&nm));DestroyWindow(editor);previewFull();previewFull();bmd::write_json(root/L"ui-smoke.json",J{{"main",true},{"log",true},{"preview",true},{"settings",true},{"tabs",true}});PostMessageW(h,WM_CLOSE,0,0);}
 MSG msg;
 const HWND list=GetDlgItem(h,IDC_MAIN_PLAYLIST);
 while(GetMessageW(&msg,nullptr,0,0)>0){
  if(playlistDrag.active()&&msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE){
   playlistDrag.cancel();
   continue;
  }
  if(msg.hwnd==list&&msg.message==WM_KEYDOWN&&msg.wParam==VK_DELETE){
   if(!(msg.lParam&(1L<<30))&&!playlistDrag.active())SendMessageW(h,WM_COMMAND,IDC_MAIN_PLAYLIST_REMOVE,0);
   continue;
  }
  if(TranslateAcceleratorW(h,accelerators,&msg))continue;
  if(logWindow&&IsDialogMessageW(logWindow,&msg))continue;
  if(!IsDialogMessageW(h,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
 }
 if(player.joinable())player.join();unload();CoUninitialize();return 0;
 }catch(const std::exception& e){if(smoke){std::ofstream f(root/L"ui-smoke-error.txt");f<<e.what();}else MessageBoxW(nullptr,wide(e.what()).c_str(),L"BMD Output",MB_ICONERROR);if(player.joinable()){stopRequested=true;player.join();}unload();CoUninitialize();return 1;}
}
