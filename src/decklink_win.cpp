#include <windows.h>
#include <oleauto.h>
#include "DeckLinkAPI_h.h"
#include "decklink_win.hpp"
#include "media.hpp"
#include "playback_source.hpp"
#include "item_options.hpp"
#include "video_layout.hpp"
#include "rate_policy.hpp"
#include "output_modes.hpp"
#include "output_spec.hpp"
#include "virtual_output.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <utility>
#include <deque>
#include <vector>
#include <cstring>
#include <numeric>

namespace bmd {
std::string utf8(const wchar_t* text, int size) {
    if(!text) return {};
    if(size<0) size=static_cast<int>(wcslen(text));
    if(!size) return {};
    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,size,nullptr,0,nullptr,nullptr);
    if(!n) throw Error(5,"Cannot convert a Windows string to UTF-8");
    std::string result(static_cast<std::size_t>(n),'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,size,&result[0],n,nullptr,nullptr))
        throw Error(5,"Cannot convert a Windows string to UTF-8");
    return result;
}
namespace {
template<class T> class ComPtr {
public:
    ComPtr() = default;
    explicit ComPtr(T* p) noexcept : p_(p) {}
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& other) noexcept : p_(std::exchange(other.p_,nullptr)) {}
    ComPtr& operator=(ComPtr&& other) noexcept { if(this!=&other){reset();p_=std::exchange(other.p_,nullptr);}return *this; }
    void reset() noexcept {if(p_){auto* old=std::exchange(p_,nullptr);old->Release();}}
    T* get() const noexcept {return p_;}
    T* operator->() const noexcept {return p_;}
    explicit operator bool() const noexcept {return p_!=nullptr;}
    T** put() noexcept {reset();return &p_;}
    void** as_void() noexcept {return reinterpret_cast<void**>(put());}
private:
    T* p_=nullptr;
};
struct ComApartment {
    bool owned=false;
    ComApartment() {
        HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        owned=SUCCEEDED(hr);
        if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE) throw Error(3,"Cannot initialize the COM multithreaded apartment: "+hex32(static_cast<std::uint32_t>(hr)));
    }
    ~ComApartment(){if(owned)CoUninitialize();}
};
struct BString {
    BSTR value=nullptr;
    ~BString(){SysFreeString(value);}
    std::string text() const {return utf8(value,static_cast<int>(SysStringLen(value)));}
};
std::string hr_text(HRESULT hr) {
    return hex32(static_cast<std::uint32_t>(hr));
}
void require(HRESULT hr,const std::string& what,int code=4) {
    if(FAILED(hr)) {
        std::string extra;
        if(hr==E_ACCESSDENIED) extra="; output may be busy in VLC, Media Express, OBS or another application";
        else if(hr==E_NOINTERFACE) extra="; required interface is unavailable for this device/driver";
        else if(hr==E_NOTIMPL) extra="; operation is not implemented by this device/driver";
        throw Error(code,what+": "+hr_text(hr)+extra);
    }
}
ComPtr<IDeckLinkIterator> make_iterator() {
    ComPtr<IDeckLinkIterator> iterator;
    HRESULT hr=CoCreateInstance(CLSID_CDeckLinkIterator,nullptr,CLSCTX_ALL,IID_IDeckLinkIterator,iterator.as_void());
    if(FAILED(hr)) throw Error(3,"Cannot open the Blackmagic Desktop Video runtime ("+hr_text(hr)+
        "). Check the x64 Desktop Video installation; the initial target is version 14.1.");
    return iterator;
}
std::string driver_version() {
    ComPtr<IDeckLinkAPIInformation> info;
    if(FAILED(CoCreateInstance(CLSID_CDeckLinkAPIInformation,nullptr,CLSCTX_ALL,IID_IDeckLinkAPIInformation,info.as_void())))
        return "unavailable";
    BString version;
    if(FAILED(info->GetString(BMDDeckLinkAPIVersion,&version.value))) return "unavailable";
    return version.text();
}
std::string device_name(IDeckLink* device) {
    BString name;
    if(SUCCEEDED(device->GetDisplayName(&name.value)) && name.value) return name.text();
    BString model;
    if(SUCCEEDED(device->GetModelName(&model.value)) && model.value) return model.text();
    return "<unnamed device>";
}
ComPtr<IDeckLink> select_device(int wanted) {
    auto iterator=make_iterator();
    int index=0;
    for(;;++index) {
        ComPtr<IDeckLink> device;
        const HRESULT hr=iterator->Next(device.put());
        if(hr==S_FALSE) break;
        require(hr,"Enumerate devices");
        if(!device) throw Error(4,"Device iterator returned a null device");
        if(index==wanted) return device;
    }
    throw Error(4,"Device "+std::to_string(wanted)+" not found; detected "+std::to_string(index)+" device(s). Run devices again.");
}
struct Connection {const char* name;BMDVideoConnection value;};
const Connection connections[]={
    {"sdi",bmdVideoConnectionSDI},{"hdmi",bmdVideoConnectionHDMI},
    {"opticalsdi",bmdVideoConnectionOpticalSDI},{"component",bmdVideoConnectionComponent},
    {"composite",bmdVideoConnectionComposite},{"svideo",bmdVideoConnectionSVideo}
};
std::string connection_names(LONGLONG mask) {
    std::string result;
    for(const auto& c:connections) if(mask & c.value) {if(!result.empty()) result+=", ";result+=c.name;}
    return result.empty()?"not reported":result;
}
BMDVideoConnection connection_value(const std::string& name) {
    for(const auto& c:connections) if(name==c.name) return c.value;
    return bmdVideoConnectionUnspecified;
}
ComPtr<IDeckLinkOutput> output_interface(IDeckLink* device) {
    ComPtr<IDeckLinkOutput> output;
    require(device->QueryInterface(IID_IDeckLinkOutput,output.as_void()),"Open output interface");
    return output;
}
class Routing {
public:
    Routing(IDeckLink* device,const std::string& requested) : requested_(requested) {
        if(SUCCEEDED(device->QueryInterface(IID_IDeckLinkConfiguration,config_.as_void()))) {
            if(SUCCEEDED(config_->GetInt(bmdDeckLinkConfigVideoOutputConnection,&previous_))) {
                has_previous_=true;
                // Some devices report several mirrored ports. The support query
                // accepts one connector or "unspecified", not a connector mask.
                if(requested=="current" && previous_>0 && (previous_ & (previous_-1))==0)
                    query_=static_cast<BMDVideoConnection>(previous_);
            }
        }
        if(requested!="current") query_=connection_value(requested);
        ComPtr<IDeckLinkProfileAttributes> attributes;
        if(SUCCEEDED(device->QueryInterface(IID_IDeckLinkProfileAttributes,attributes.as_void()))) {
            LONGLONG supported=0;
            if(SUCCEEDED(attributes->GetInt(BMDDeckLinkVideoOutputConnections,&supported))) {
                if(requested!="current" && !(supported & query_))
                    throw Error(4,"Device does not report the requested output connection: "+requested);
            }
        }
    }
    BMDVideoConnection query() const noexcept {return query_;}
    void describe() const {
        std::cout << "Connection query: " << (requested_=="current" ?
            (has_previous_?connection_names(previous_):"driver default / any (current routing not reported)") : requested_) << '\n';
    }
    void apply() {
        if(requested_=="current") return;
        if(has_previous_ && previous_==query_) {
            std::cout << "Output routing already selected: " << routing_value(previous_) << '\n';
            return;
        }
        if(!config_ || !has_previous_)
            throw Error(4,"Cannot read the existing output routing. Use --connection current.");
        require(config_->SetInt(bmdDeckLinkConfigVideoOutputConnection,query_),
            "Set output connection (omit --connection to retain the driver routing)");
        changed_=true;
        std::cout << "Output routing before override: " << routing_value(previous_)
                  << " | requested: " << routing_value(query_) << '\n';
    }
    void release_and_report(IDeckLink* device) {
        if(!std::exchange(changed_,false)) return;
        // The SDK rolls back temporary changes on release. A readback is
        // diagnostic only. GetInt may return a mask that SetInt cannot accept.
        config_.reset();
        ComPtr<IDeckLinkConfiguration> readback;
        auto hr=device->QueryInterface(IID_IDeckLinkConfiguration,readback.as_void());
        LONGLONG after=0;
        if(SUCCEEDED(hr)) hr=readback->GetInt(bmdDeckLinkConfigVideoOutputConnection,&after);
        if(FAILED(hr)) {
            std::cerr << ("WARNING: Could not read output routing after releasing configuration: "+hr_text(hr)+'\n');
        } else if(after!=previous_) {
            std::cerr << ("WARNING: Output routing after release differs from the previous value. Before: "+
                          routing_value(previous_)+" | after: "+routing_value(after)+'\n');
        } else {
            std::cout << "Output routing after release: " << routing_value(after)
                      << " (matches previous value)\n";
        }
    }
private:
    static std::string routing_value(LONGLONG value) {
        std::ostringstream text;
        text << "0x" << std::uppercase << std::hex << static_cast<std::uint64_t>(value)
             << " [" << connection_names(value) << ']';
        return text.str();
    }
    std::string requested_;
    ComPtr<IDeckLinkConfiguration> config_;
    LONGLONG previous_=0;
    BMDVideoConnection query_=bmdVideoConnectionUnspecified;
    bool has_previous_=false, changed_=false;
};
const char* scan_name(BMDFieldDominance field) {
    switch(field) {
    case bmdProgressiveFrame:return "progressive";
    case bmdProgressiveSegmentedFrame:return "PsF";
    case bmdUpperFieldFirst:return "interlaced-TFF";
    case bmdLowerFieldFirst:return "interlaced-BFF";
    default:return "unknown";
    }
}
HRESULT supports(IDeckLinkOutput* output,BMDVideoConnection connection,BMDDisplayMode mode,BOOL& supported) {
    supported=FALSE;
    return output->DoesSupportVideoMode(connection,mode,bmdFormat8BitYUV,bmdNoVideoOutputConversion,
        bmdSupportedVideoModeDefault,nullptr,&supported);
}
void print_mode(IDeckLinkDisplayMode* mode,const std::string& support) {
    BString name; mode->GetName(&name.value);
    BMDTimeValue duration=0; BMDTimeScale scale=0;
    const bool rate_ok=SUCCEEDED(mode->GetFrameRate(&duration,&scale)) && duration>0 && scale>0;
    const auto id=static_cast<std::uint32_t>(mode->GetDisplayMode());
    std::cout << hex32(id) << "  '" << mode_code(id) << "'  "
              << std::setw(4) << mode->GetWidth() << 'x' << std::setw(4) << mode->GetHeight() << "  "
              << std::setw(7) << (rate_ok?fps_text(duration,scale):"?") << " fps  "
              << std::setw(14) << scan_name(mode->GetFieldDominance()) << "  "
              << support << "  " << name.text();
    if(rate_ok) std::cout << "  [rate=" << scale << '/' << duration << "]";
    std::cout << '\n';
}
int list_devices() {
    auto iterator=make_iterator();
    int index=0;
    for(;;++index) {
        ComPtr<IDeckLink> device;
        const HRESULT hr=iterator->Next(device.put());
        if(hr==S_FALSE) break;
        require(hr,"Enumerate devices");
        if(!device) throw Error(4,"Device iterator returned a null device");
        std::cout << '[' << index << "] " << device_name(device.get()) << '\n';
        ComPtr<IDeckLinkOutput> output;
        std::cout << "    Output interface: " << (SUCCEEDED(device->QueryInterface(IID_IDeckLinkOutput,output.as_void()))?"yes":"no") << '\n';
        ComPtr<IDeckLinkProfileAttributes> attributes;
        if(SUCCEEDED(device->QueryInterface(IID_IDeckLinkProfileAttributes,attributes.as_void()))) {
            LONGLONG value=0;
            if(SUCCEEDED(attributes->GetInt(BMDDeckLinkVideoOutputConnections,&value)))
                std::cout << "    Output connections: " << connection_names(value) << '\n';
            if(SUCCEEDED(attributes->GetInt(BMDDeckLinkPersistentID,&value)))
                std::cout << "    Persistent ID: 0x" << std::hex << std::uppercase << static_cast<std::uint64_t>(value) << std::dec << '\n';
        }
    }
    std::cout << "Detected: " << index << " device(s). Indices follow the driver enumeration order.\n";
    if(!index) throw Error(4,"No Blackmagic devices detected. Check connection, USB controller and Desktop Video Setup.");
    return 0;
}
int list_modes(const Options& options) {
    auto device=select_device(options.device);
    auto output=output_interface(device.get());
    Routing route(device.get(),options.connection);
    std::cout << "Device [" << options.device << "]: " << device_name(device.get()) << '\n';
    route.describe();
    std::cout << "Pixel format: 8-bit UYVY 4:2:2; no driver output conversion requested.\n"
                 "FPS below means frames per second; interlaced field rate is twice FPS.\n\n";
    ComPtr<IDeckLinkDisplayModeIterator> modes;
    require(output->GetDisplayModeIterator(modes.put()),"Get output mode iterator");
    unsigned count=0, errors=0;
    for(;;) {
        ComPtr<IDeckLinkDisplayMode> mode;
        const auto hr=modes->Next(mode.put());
        if(hr==S_FALSE) break;
        require(hr,"Enumerate output modes");
        if(!mode) throw Error(4,"Mode iterator returned a null display mode");
        BOOL supported=FALSE;
        const auto query_hr=supports(output.get(),route.query(),mode->GetDisplayMode(),supported);
        if(FAILED(query_hr)) ++errors;
        const bool accepted=SUCCEEDED(query_hr) && supported;
        if(accepted) ++count;
        if(options.all || accepted) print_mode(mode.get(),FAILED(query_hr)?("QUERY-ERROR "+hr_text(query_hr)):(supported?"YES":"NO"));
    }
    std::cout << "\nSupported UYVY modes: " << count << "; query errors: " << errors << '\n';
    if(!count) throw Error(4,"No supported UYVY modes returned. Retry with --all and --connection current and retain the output for diagnosis.");
    return 0;
}
volatile LONG interrupted=0;
BOOL WINAPI ctrl_handler(DWORD event) {
    if(event==CTRL_C_EVENT || event==CTRL_BREAK_EVENT) {InterlockedExchange(&interrupted,1);return TRUE;}
    return FALSE;
}
struct CtrlHandler {
    CtrlHandler(){InterlockedExchange(&interrupted,0);require(SetConsoleCtrlHandler(ctrl_handler,TRUE)?S_OK:HRESULT_FROM_WIN32(GetLastError()),"Install Ctrl+C handler",5);}
    ~CtrlHandler(){SetConsoleCtrlHandler(ctrl_handler,FALSE);}
};

class Playback final : public IDeckLinkVideoOutputCallback {
public:
    Playback(IDeckLinkOutput* output,BMDTimeValue duration,BMDTimeScale timescale,std::uint64_t total,unsigned tail_frames)
        : duration_(duration), timescale_(timescale), total_(total), schedule_(total,tail_frames,duration) {
        output->AddRef();
        output_=ComPtr<IDeckLinkOutput>(output);
        done_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!done_) throw Error(5,"Cannot create playback completion event");
    }
    ~Playback(){if(done_) CloseHandle(done_);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,LPVOID* result) override {
        if(!result) return E_POINTER;
        *result=nullptr;
        if(IsEqualIID(iid,IID_IUnknown) || IsEqualIID(iid,IID_IDeckLinkVideoOutputCallback)) {
            *result=static_cast<IDeckLinkVideoOutputCallback*>(this);AddRef();return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs_;}
    ULONG STDMETHODCALLTYPE Release() override {const ULONG n=--refs_;if(!n) delete this;return n;}
    HRESULT STDMETHODCALLTYPE ScheduledFrameCompleted(IDeckLinkVideoFrame* frame,BMDOutputFrameCompletionResult result) override {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            if(result==bmdOutputFrameFlushed) {++flushed_;if(!stopping_) fail(E_ABORT);return S_OK;}
            if(stopping_) return S_OK;
            // Extra copies keep the pipeline fed; they are not content frames.
            if(completed_.load()>=total_) {++tail_completed_;return S_OK;}
            ++completed_;
            if(result==bmdOutputFrameDisplayedLate) ++late_;
            else if(result==bmdOutputFrameDropped) ++dropped_;
            else if(result!=bmdOutputFrameCompleted) {fail(E_FAIL);return S_OK;}
            if(completed_.load()>=total_) SetEvent(done_);
            else if(schedule_.has_next()) schedule(frame);
        }catch(...) {fail(E_FAIL);}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ScheduledPlaybackHasStopped() override {
        if(!stopping_.load() && completed_.load()<total_) fail(E_ABORT);
        return S_OK;
    }
    void start(BMDDisplayMode mode,int width,int height,Pattern pattern,unsigned preroll) {
        require(output_->EnableVideoOutput(mode,bmdVideoOutputFlagDefault),"Enable video output",5);
        enabled_=true;
        require(output_->CreateVideoFrame(width,height,width*2,bmdFormat8BitYUV,bmdFrameFlagDefault,frame_.put()),"Allocate test frame",5);
        if(!frame_) throw Error(5,"Driver returned no video frame");
        void* bytes=nullptr;
        require(frame_->GetBytes(&bytes),"Access test frame memory",5);
        fill_uyvy(static_cast<std::uint8_t*>(bytes),static_cast<std::size_t>(frame_->GetRowBytes()),width,height,
                  pattern,width<=720 && height<=576?Matrix::BT601:Matrix::BT709);
        require(output_->SetScheduledFrameCompletionCallback(this),"Register output callback",5);
        registered_=true;
        const auto initial=std::min<std::uint64_t>(preroll,schedule_.limit());
        for(std::uint64_t i=0;i<initial;++i) schedule(frame_.get());
        require(error_.load(),"Schedule preroll frames",5);
        require(output_->StartScheduledPlayback(0,timescale_,1.0),"Start scheduled playback",5);
        started_=true;
    }
    bool wait() {
        using Clock=std::chrono::steady_clock;
        auto last_progress=Clock::now(), last_report=last_progress;
        const auto timeout=std::chrono::milliseconds(static_cast<long long>(std::max(5000.0,3000.0*static_cast<double>(duration_)/static_cast<double>(timescale_))));
        std::uint64_t previous=0;
        for(;;) {
            if(InterlockedCompareExchange(&interrupted,0,0)) return false;
            const DWORD result=WaitForSingleObject(done_,200);
            if(result==WAIT_FAILED) throw Error(5,"Waiting for output callback failed");
            const auto hr=error_.load();
            require(hr,"Output callback or scheduler failed",5);
            if(completed_.load()>=total_) return true;
            const auto now=Clock::now();
            const auto count=completed_.load();
            if(count!=previous) {previous=count;last_progress=now;}
            if(now-last_progress>timeout) throw Error(5,"No completed-frame callbacks received within the watchdog interval; output stopped or device disconnected");
            if(now-last_report>=std::chrono::seconds(1)) {
                std::cout << "Frames: " << count << '/' << total_ << ", late=" << late_.load() << ", dropped=" << dropped_.load() << '\n';
                last_report=now;
            }
        }
    }
    void stop() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_.exchange(true)) return;
        }
        // Never hold the callback mutex while invoking a method that may drain callbacks.
        if(enabled_) {
            const auto hr=output_->StopScheduledPlayback(0,nullptr,0);
            if(started_ && FAILED(hr)) {fail(hr);std::cerr << "WARNING: StopScheduledPlayback: " << hr_text(hr) << '\n';}
        }
        if(registered_) {
            const auto hr=output_->SetScheduledFrameCompletionCallback(nullptr);
            if(FAILED(hr)) {fail(hr);std::cerr << "WARNING: Unregister callback: " << hr_text(hr) << '\n';}
            registered_=false;
        }
        if(enabled_) {
            const auto hr=output_->DisableVideoOutput();
            if(FAILED(hr)) {fail(hr);std::cerr << "WARNING: DisableVideoOutput: " << hr_text(hr) << '\n';}
            enabled_=false;
        }
        frame_.reset();
    }
    int report(bool finished) const {
        std::cout << (finished?"Finished":"Stopped") << ": completed=" << completed_.load()
                  << '/' << total_ << ", late=" << late_.load() << ", dropped=" << dropped_.load()
                  << ", flushed=" << flushed_.load() << ", scheduled=" << schedule_.scheduled()
                  << " (tail=" << schedule_.tail_scheduled() << ", tail-completed=" << tail_completed_.load() << ")\n";
        return FAILED(error_.load()) || late_.load() || dropped_.load()?5:0;
    }
private:
    void fail(HRESULT hr) noexcept {HRESULT expected=S_OK;error_.compare_exchange_strong(expected,hr);SetEvent(done_);}
    void schedule(IDeckLinkVideoFrame* frame) {
        if(FAILED(error_.load())) return;
        const auto hr=output_->ScheduleVideoFrame(frame,schedule_.next_timestamp(),duration_,timescale_);
        if(FAILED(hr)) fail(hr);else schedule_.commit();
    }
    std::atomic<ULONG> refs_{1};
    ComPtr<IDeckLinkOutput> output_;
    ComPtr<IDeckLinkMutableVideoFrame> frame_;
    HANDLE done_=nullptr;
    BMDTimeValue duration_;
    BMDTimeScale timescale_;
    std::uint64_t total_;
    FrameSchedule schedule_;
    std::mutex mutex_;
    std::atomic<std::uint64_t> completed_{0},late_{0},dropped_{0},flushed_{0};
    std::atomic<std::uint64_t> tail_completed_{0};
    std::atomic<HRESULT> error_{S_OK};
    std::atomic<bool> stopping_{false};
    bool enabled_=false,registered_=false,started_=false;
};
struct StopOnExit {Playback* playback;~StopOnExit(){playback->stop();}};

class FilePlayback final : public IDeckLinkVideoOutputCallback, public IDeckLinkAudioOutputCallback {
public:
    FilePlayback(IDeckLinkOutput* output,MediaSpec spec,unsigned preroll,const Options& options):options_(options),spec_(spec),preroll_(preroll) {
        output->AddRef();output_=ComPtr<IDeckLinkOutput>(output);
        wake_=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!wake_)throw Error(5,"Cannot create playback event");
    }
    ~FilePlayback(){if(wake_)CloseHandle(wake_);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** value)override {
        if(!value)return E_POINTER;
        *value=nullptr;
        if(IsEqualIID(iid,IID_IUnknown)||IsEqualIID(iid,IID_IDeckLinkVideoOutputCallback))*value=static_cast<IDeckLinkVideoOutputCallback*>(this);
        else if(IsEqualIID(iid,IID_IDeckLinkAudioOutputCallback))*value=static_cast<IDeckLinkAudioOutputCallback*>(this);
        else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs_;}
    ULONG STDMETHODCALLTYPE Release()override{const auto n=--refs_;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE RenderAudioSamples(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE ScheduledPlaybackHasStopped()override {
        if(!stopping_.load())fail(E_ABORT);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ScheduledFrameCompleted(IDeckLinkVideoFrame* frame,BMDOutputFrameCompletionResult result)override {
        try {
            if(result==bmdOutputFrameFlushed){++flushed_;if(!stopping_)fail(E_ABORT);return S_OK;}
            if(stopping_)return S_OK;
            ComPtr<IUnknown> identity;
            const auto hr=frame->QueryInterface(IID_IUnknown,identity.as_void());
            if(FAILED(hr)){fail(hr);return S_OK;}
            std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_)return S_OK;
            auto found=std::find_if(slots_.begin(),slots_.end(),[&](const Slot& s){return s.identity.get()==identity.get();});
            if(found==slots_.end() || !found->busy){fail(E_UNEXPECTED);return S_OK;}
            if(!found->tail){
                ++completed_;
                if(options_.preview){void* data=nullptr;if(SUCCEEDED(frame->GetBytes(&data))&&data)
                    options_.preview(static_cast<const unsigned char*>(data),spec_.width,spec_.height,frame->GetRowBytes(),
                        found->position,double(spec_.sar_num)/spec_.sar_den);}

                if(result==bmdOutputFrameDisplayedLate)++late_;
                else if(result==bmdOutputFrameDropped)++dropped_;
                else if(result!=bmdOutputFrameCompleted)fail(E_FAIL);
            }else ++tail_completed_;
            found->busy=false;free_.push_back(static_cast<std::size_t>(found-slots_.begin()));
            SetEvent(wake_);
        }catch(...){fail(E_FAIL);}
        return S_OK;
    }
    bool run(PlaybackSource& source,BMDDisplayMode mode) {
        std::vector<MediaFrame> initial;
        const auto load_start=std::chrono::steady_clock::now();
        while(initial.size()<preroll_) {
            if((InterlockedCompareExchange(&interrupted,0,0) || (options_.cancel && options_.cancel())))return false;
            MediaFrame frame;
            if(source.pop(frame,100))initial.push_back(std::move(frame));
            else if(source.finished())break;
            if(std::chrono::steady_clock::now()-load_start>std::chrono::seconds(30))throw Error(5,"Decoder preroll timed out");
        }
        if(initial.empty())throw Error(5,"The file produced no video frames");
        if(source.finished()){known_total_=true;total_=source.produced();}
        require(output_->EnableVideoOutput(mode,bmdVideoOutputFlagDefault),"Enable file video output",5);video_enabled_=true;
        slots_.resize(preroll_);
        for(auto& slot:slots_) {
            require(output_->CreateVideoFrame(spec_.width,spec_.height,spec_.width*2,bmdFormat8BitYUV,bmdFrameFlagDefault,slot.frame.put()),"Allocate playback frame",5);
            if(!slot.frame)throw Error(5,"Driver returned no playback frame");
            require(slot.frame->QueryInterface(IID_IUnknown,slot.identity.as_void()),"Get playback frame identity",5);
        }
        require(output_->SetScheduledFrameCompletionCallback(this),"Register file video callback",5);video_registered_=true;
        if(spec_.audio) {
            require(output_->EnableAudioOutput(bmdAudioSampleRate48kHz,bmdAudioSampleType16bitInteger,2,bmdAudioOutputStreamTimestamped),"Enable stereo PCM 48 kHz",5);audio_enabled_=true;
            require(output_->SetAudioCallback(this),"Register audio callback",5);audio_registered_=true;
            require(output_->BeginAudioPreroll(),"Begin audio preroll",5);
        }
        for(std::size_t i=0;i<slots_.size();++i) {
            if(i<initial.size())submit(i,&initial[i]);else submit(i,nullptr);
        }
        if(spec_.audio)require(output_->EndAudioPreroll(),"End audio preroll",5);
        require(output_->StartScheduledPlayback(0,spec_.timescale,1.0),"Start file playback",5);started_=true;
        auto last_progress=std::chrono::steady_clock::now(),last_report=last_progress;
        std::uint64_t previous=0;
        auto check=[&] {
            require(error_.load(),"File output callback failed",5);
            const auto now=std::chrono::steady_clock::now();
            const auto n=completed_.load();
            if(n!=previous){previous=n;last_progress=now;}
            const double seconds=std::max(5.0,3.0*static_cast<double>(spec_.duration)/static_cast<double>(spec_.timescale));
            if(now-last_progress>std::chrono::duration<double>(seconds))throw Error(5,"File playback made no frame progress within the watchdog interval");
            if(now-last_report>=std::chrono::seconds(1)) {
                std::cout << "Frames: " << n << '/' << (known_total_?std::to_string(total_):"EOF")
                          << ", late=" << late_ << ", dropped=" << dropped_ << ", audio-samples=" << audio_scheduled_ << '\n';
                last_report=now;
            }
        };
        for(;;) {
            if((InterlockedCompareExchange(&interrupted,0,0) || (options_.cancel && options_.cancel())))return false;
            check();
            if(known_total_ && completed_.load()>=total_)return true;
            std::size_t slot=0;bool available=false;
            {std::lock_guard<std::mutex> lock(mutex_);if(!free_.empty()){slot=free_.front();free_.pop_front();available=true;}}
            if(!available){WaitForSingleObject(wake_,50);continue;}
            if(!known_total_) {
                MediaFrame frame;
                for(;;) {
                    if((InterlockedCompareExchange(&interrupted,0,0) || (options_.cancel && options_.cancel())))return false;
                    check();
                    if(source.pop(frame,50)){submit(slot,&frame);break;}
                    if(source.finished()){known_total_=true;total_=source.produced();break;}
                }
                if(!known_total_)continue;
            }
            if(completed_.load()>=total_)return true;
            if(tail_scheduled_<preroll_)submit(slot,nullptr);
        }
    }
    void stop()noexcept {
        {std::lock_guard<std::mutex> lock(mutex_);if(stopping_.exchange(true))return;}
        if(video_enabled_) {const auto hr=output_->StopScheduledPlayback(0,nullptr,0);if(started_&&FAILED(hr))fail(hr);}
        if(audio_registered_){const auto hr=output_->SetAudioCallback(nullptr);if(FAILED(hr))fail(hr);audio_registered_=false;}
        if(video_registered_){const auto hr=output_->SetScheduledFrameCompletionCallback(nullptr);if(FAILED(hr))fail(hr);video_registered_=false;}
        if(audio_enabled_){const auto hr=output_->DisableAudioOutput();if(FAILED(hr))fail(hr);audio_enabled_=false;}
        if(video_enabled_){const auto hr=output_->DisableVideoOutput();if(FAILED(hr))fail(hr);video_enabled_=false;}
    }
    int report(bool finished)const {
        std::cout << (finished?"Finished":"Stopped") << ": completed=" << completed_ << '/'
                  << (known_total_?std::to_string(total_):"EOF") << ", late=" << late_ << ", dropped=" << dropped_
                  << ", flushed=" << flushed_ << ", scheduled=" << scheduled_ << " (tail=" << tail_scheduled_
                  << ", tail-completed=" << tail_completed_ << "), audio-samples=" << audio_scheduled_ << '\n';
        return FAILED(error_.load())||late_.load()||dropped_.load()?5:0;
    }
private:
    struct Slot {ComPtr<IDeckLinkMutableVideoFrame> frame;ComPtr<IUnknown> identity;std::vector<std::int16_t> pcm;double position=0;bool busy=false,tail=false;};
    void fail(HRESULT hr)noexcept{HRESULT expected=S_OK;error_.compare_exchange_strong(expected,hr);SetEvent(wake_);}
    void submit(std::size_t index,MediaFrame* media) {
        auto& slot=slots_.at(index);
        const bool tail=media==nullptr;if(media)slot.position=media->position;
        if(!tail && media->index!=scheduled_)throw Error(5,"Non-contiguous decoded frame sequence");
        const auto& pixels=tail?last_video_:media->video;
        if(pixels.size()!=static_cast<std::size_t>(spec_.width)*spec_.height*2)throw Error(5,"Invalid decoded frame size");
        void* bytes=nullptr;require(slot.frame->GetBytes(&bytes),"Access playback frame",5);
        if(!bytes || slot.frame->GetRowBytes()<spec_.width*2)throw Error(5,"Invalid driver video buffer");
        for(int y=0;y<spec_.height;++y)std::memcpy(static_cast<std::uint8_t*>(bytes)+static_cast<std::size_t>(y)*slot.frame->GetRowBytes(),
            pixels.data()+static_cast<std::size_t>(y)*spec_.width*2,static_cast<std::size_t>(spec_.width)*2);
        const auto begin=audio_boundary(scheduled_,spec_.duration,spec_.timescale);
        const auto end=audio_boundary(scheduled_+1,spec_.duration,spec_.timescale);
        if(spec_.audio) {
            if(tail)slot.pcm.assign(static_cast<std::size_t>(end-begin)*2,0);else slot.pcm=std::move(media->audio);
            if(slot.pcm.size()!=static_cast<std::size_t>(end-begin)*2)throw Error(5,"Invalid decoded audio interval");
            unsigned written=0;
            require(output_->ScheduleAudioSamples(slot.pcm.data(),static_cast<unsigned>(end-begin),begin,48000,&written),"Schedule file audio",5);
            if(written!=static_cast<unsigned>(end-begin))throw Error(5,"Driver accepted only part of an audio block; playback stopped to preserve synchronization");
            audio_scheduled_+=written;
        }
        {std::lock_guard<std::mutex> lock(mutex_);slot.tail=tail;slot.busy=true;}
        require(output_->ScheduleVideoFrame(slot.frame.get(),frame_time(scheduled_,spec_.duration),spec_.duration,spec_.timescale),"Schedule file video",5);
        ++scheduled_;
        if(tail)++tail_scheduled_;else last_video_=std::move(media->video);
    }
    const Options& options_;
    std::atomic<ULONG> refs_{1};ComPtr<IDeckLinkOutput> output_;MediaSpec spec_;unsigned preroll_;
    HANDLE wake_=nullptr;std::mutex mutex_;std::vector<Slot> slots_;std::deque<std::size_t> free_;
    std::vector<std::uint8_t> last_video_;
    std::atomic<bool> stopping_{false};std::atomic<HRESULT> error_{S_OK};
    std::atomic<std::uint64_t> completed_{0},late_{0},dropped_{0},flushed_{0},tail_completed_{0};
    std::uint64_t scheduled_=0,tail_scheduled_=0,audio_scheduled_=0,total_=0;
    bool known_total_=false,video_enabled_=false,audio_enabled_=false,video_registered_=false,audio_registered_=false,started_=false;
};
struct StopFileOnExit {FilePlayback* player;~StopFileOnExit(){player->stop();}};

int play_output(const Options& options) {
    auto device=select_device(options.device);auto output=output_interface(device.get());Routing route(device.get(),options.connection);
    ComPtr<IDeckLinkDisplayMode> mode;
    ComPtr<IDeckLinkDisplayModeIterator> modes;
    require(output->GetDisplayModeIterator(modes.put()),"Get playback modes");
    for(;;) {
        ComPtr<IDeckLinkDisplayMode> candidate;
        const auto hr=modes->Next(candidate.put());
        if(hr==S_FALSE)break;
        require(hr,"Enumerate playback modes");
        if(!candidate)throw Error(4,"Mode iterator returned no display mode");
        if(static_cast<std::uint32_t>(candidate->GetDisplayMode())==options.mode){mode=std::move(candidate);break;}
    }
    if(!mode)throw Error(4,unavailable_mode_message("",options.mode));
    BOOL supported=FALSE;require(supports(output.get(),route.query(),mode->GetDisplayMode(),supported),"Check playback mode");
    if(!supported)throw Error(4,unavailable_mode_message("",options.mode));
    BMDTimeValue duration=0;BMDTimeScale timescale=0;
    require(mode->GetFrameRate(&duration,&timescale),"Read playback frame rate");
    const auto field=mode->GetFieldDominance();
    const auto scan=field==bmdUpperFieldFirst?Scan::TFF:field==bmdLowerFieldFirst?Scan::BFF:Scan::Progressive;
    auto spec=output_spec(mode->GetWidth(),mode->GetHeight(),duration,timescale,scan,options);
    CtrlHandler ctrl;
    PlaybackSource source(options.file,spec,[&]{return InterlockedCompareExchange(&interrupted,0,0)!=0 || (options.cancel && options.cancel());},options.repeat_still);
    if(spec.wss.enabled)std::cout<<"Raster overlay: "<<wss_detail(spec.wss)<<'\n';
    const auto& info=source.info();spec.start=info.effective_start;spec.clip_start=info.effective_clip_start;
    if(options.timeline)options.timeline(info.effective_clip_start,info.playback_seconds);
    const auto layout=video_layout(spec,info.height);spec.sar_num=layout.sar_num;spec.sar_den=layout.sar_den;
    std::cout << "File: " << options.file << "\nInput: " << info.video_codec << ' ' << info.width << 'x' << info.height
              << "; audio: " << info.audio_codec << "\nOutput SAR: " << spec.sar_num << '/' << spec.sar_den
              << "; audio output: " << (spec.audio?"stereo PCM s16 48000 Hz":"off") << '\n';
    if(layout.top||layout.left)std::cout << "Picture canvas: " << layout.width << 'x' << layout.height << "; " << layout.top << " black rows above; " << layout.left << " black pixels per side\n";
    if(spec.resize=="none")std::cout << "Resize: None (1:1); source SAR/DAR and Fit ignored; centered crop/pad\n";
    route.describe();print_mode(mode.get(),"YES");
    std::cout << "Video filters: " << info.video_filter << '\n';
    if(!spec.audio_file.empty())std::cout<<"External audio: "<<spec.audio_file<<" | track "<<info.audio_stream<<" | "<<info.audio_codec<<" | "<<info.audio_channels<<" ch, "<<info.audio_sample_rate<<" Hz | mixing="<<spec.mixing<<" | delay="<<spec.audio_delay*1000<<" ms\n";
    if(!spec.logo_file.empty())std::cout<<"Logo PNG: "<<spec.logo_file<<" | "<<info.logo_width<<'x'<<info.logo_height<<" | output X="<<spec.logo_x<<", Y="<<spec.logo_y<<" | 1:1, straight alpha\n";
    if(!info.telecine_pattern.empty())std::cout << "Cadence: FFmpeg telecine, pattern=" << info.telecine_pattern << "; interlace smoothing bypassed\n";
    else if(spec.scan!=Scan::Progressive)std::cout << "Interlace: " << interlace_name(spec.interlace_filter) << "; " << (spec.scan==Scan::TFF?"TFF":"BFF") << "; timestamp-based fps to field rate\n";
    else std::cout << "Interlace: unused (progressive output)\n";
    std::cout << "Press Ctrl+C to stop.\n" << std::flush;
    source.start();route.apply();
    ComPtr<FilePlayback> player(new FilePlayback(output.get(),spec,options.preroll,options));StopFileOnExit cleanup{player.get()};
    const bool finished=player->run(source,mode->GetDisplayMode());player->stop();source.cancel();
    const auto result=player->report(finished);
    route.release_and_report(device.get());
    return result;
}

int test_output(const Options& options) {
    auto device=select_device(options.device);
    auto output=output_interface(device.get());
    Routing route(device.get(),options.connection);
    ComPtr<IDeckLinkDisplayModeIterator> iterator;
    require(output->GetDisplayModeIterator(iterator.put()),"Get output mode iterator");
    ComPtr<IDeckLinkDisplayMode> selected;
    for(;;) {
        ComPtr<IDeckLinkDisplayMode> mode;
        const auto hr=iterator->Next(mode.put());
        if(hr==S_FALSE) break;
        require(hr,"Enumerate output modes");
        if(!mode) throw Error(4,"Mode iterator returned a null display mode");
        if(static_cast<std::uint32_t>(mode->GetDisplayMode())==options.mode) {selected=std::move(mode);break;}
    }
    if(!selected) throw Error(4,"Selected mode "+hex32(options.mode)+" was not enumerated by this output. See modes --device N.");
    BOOL supported=FALSE;
    require(supports(output.get(),route.query(),selected->GetDisplayMode(),supported),"Check output mode support");
    if(!supported) throw Error(4,"Selected connection/mode does not support 8-bit UYVY without driver conversion");
    BMDTimeValue duration=0; BMDTimeScale timescale=0;
    require(selected->GetFrameRate(&duration,&timescale),"Read mode frame rate");
    if(duration<=0 || timescale<=0) throw Error(4,"Driver returned an invalid frame rate");
    const auto width=selected->GetWidth(), height=selected->GetHeight();
    if(width<2 || width>8192 || (width&1) || height<1 || height>8192)
        throw Error(4,"Mode dimensions are outside the supported limits (even width, at most 8192x8192)");
    const auto total=frame_count(options.seconds,duration,timescale);
    std::cout << "Device [" << options.device << "]: " << device_name(device.get()) << '\n';
    route.describe();print_mode(selected.get(),"YES");
    std::cout << "Pattern: " << pattern_name(options.pattern) << "; matrix: " << (width<=720 && height<=576?"BT.601":"BT.709")
              << "; UYVY 8-bit SDR; audio: off\n"
              << "Target frames: " << total << "; preroll: " << options.preroll
              << "; drain tail: up to " << options.preroll << " extra final-image frames"
              << ". Press Ctrl+C to stop.\n" << std::flush;
    route.apply();
    CtrlHandler ctrl;
    ComPtr<Playback> playback(new Playback(output.get(),duration,timescale,total,options.preroll));
    StopOnExit cleanup{playback.get()};
    playback->start(selected->GetDisplayMode(),static_cast<int>(width),static_cast<int>(height),options.pattern,options.preroll);
    const bool finished=playback->wait();
    playback->stop();
    const auto result=playback->report(finished);
    route.release_and_report(device.get());
    return result;
}
}

std::string query_devices(){
    using J=nlohmann::json;ComApartment apartment;J result=J::array();auto iterator=make_iterator();
    for(int i=0;;++i){ComPtr<IDeckLink> d;auto hr=iterator->Next(d.put());if(hr==S_FALSE)break;require(hr,"Enumerate devices");
        ComPtr<IDeckLinkOutput> out;if(FAILED(d->QueryInterface(IID_IDeckLinkOutput,out.as_void())))continue;
        J item={{"index",i},{"name",device_name(d.get())},{"id",device_name(d.get())},{"connections",J::array()}};
        ComPtr<IDeckLinkProfileAttributes> attr;if(SUCCEEDED(d->QueryInterface(IID_IDeckLinkProfileAttributes,attr.as_void()))){
            LONGLONG v=0;if(SUCCEEDED(attr->GetInt(BMDDeckLinkPersistentID,&v)))item["id"]=std::to_string(v);
            if(SUCCEEDED(attr->GetInt(BMDDeckLinkVideoOutputConnections,&v)))for(const auto& c:connections)if(v&c.value)item["connections"].push_back(c.name);
        }result.push_back(item);
    }return result.dump();
}
std::string query_modes(int index,const std::string& connection){
    using J=nlohmann::json;ComApartment apartment;auto d=select_device(index);auto out=output_interface(d.get());Routing r(d.get(),connection);
    ComPtr<IDeckLinkDisplayModeIterator> it;require(out->GetDisplayModeIterator(it.put()),"Enumerate modes");J rows=J::array();
    for(;;){ComPtr<IDeckLinkDisplayMode> m;auto hr=it->Next(m.put());if(hr==S_FALSE)break;require(hr,"Read mode");BOOL ok=FALSE;
        if(FAILED(supports(out.get(),r.query(),m->GetDisplayMode(),ok))||!ok)continue;
        BMDTimeValue dur=0;BMDTimeScale scale=0;require(m->GetFrameRate(&dur,&scale),"Frame rate");BString name;m->GetName(&name.value);
        rows.push_back(J{{"id",static_cast<unsigned>(m->GetDisplayMode())},{"name",name.text()},{"width",m->GetWidth()},{"height",m->GetHeight()},
             {"duration",dur},{"timescale",scale},{"scan",scan_name(m->GetFieldDominance())}});
    }return rows.dump();
}
std::string query_mode(int index,const std::string& connection,std::uint32_t id) {
    auto modes=nlohmann::json::parse(query_modes(index,connection));
    for(const auto& mode:modes)if(mode.at("id")==id)return mode.dump();
    throw Error(4,unavailable_mode_message("",id));
}
int run_decklink(const Options& options) {
    // A virtual endpoint must branch before COM/driver discovery, even on a PC
    // on which Desktop Video has never been installed.
    if(options.device==virtual_device_index) {
        if(options.command==Command::Play)return play_virtual(options);
        if(options.command==Command::Modes){std::cout<<virtual_modes_json().dump(2)<<'\n';return 0;}
        throw Error(4,"Virtual output supports media playback and mode listing; test patterns require a physical device");
    }
    ComApartment apartment;
    std::cout << "bmd-output " << version << " | Desktop Video runtime: " << driver_version() << '\n';
    switch(options.command) {
    case Command::Devices:return list_devices();
    case Command::Modes:return list_modes(options);
    case Command::Test:return test_output(options);
    case Command::Play:return play_output(options);
    default:return 0;
    }
}
}
