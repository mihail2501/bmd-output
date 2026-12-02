#include "trim_units.hpp"
#include "item_options.hpp"
#include <iostream>
#include <stdexcept>
using U=bmd::TrimUnit;
static int checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
template<class F> static void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,"Invalid or unavailable conversion was accepted");}
static void equals(const bmd::TrimRange& a,const char* from,const char* to){check(a.from==from&&a.to==to,"Converted Trim values differ");}
static bmd::TrimRange convert(const bmd::TrimRange& r,U old,U next,double fps=25,double hz=48000){return bmd::convert_trim_units(r,old,next,fps,hz);}
int main(){try{
    auto r=convert({"00:00:10.000","00:01:00.000"},U::Timecode,U::Seconds);equals(r,"10","60");
    r=convert(r,U::Seconds,U::Frames);equals(r,"250","1500");
    equals(convert(r,U::Frames,U::Timecode),"00:00:10.000","00:01:00.000");
    r=convert({"30","60"},U::Frames,U::Seconds,30000.0/1001);equals(r,"1.001","2.002");
    equals(convert(r,U::Seconds,U::Timecode),"00:00:01.001","00:00:02.002");
    equals(convert({"59.9996","3599.9996"},U::Seconds,U::Timecode),"00:01:00.000","01:00:00.000");
    equals(convert({"1.25","3.75"},U::Seconds,U::Frames,2),"3","8");
    equals(convert({"10","60"},U::Seconds,U::Samples,25,44100),"441000","2646000");
    equals(convert({"441","4851"},U::Samples,U::Seconds,25,44100),"0.01","0.11");
    r=convert({"1","2"},U::Samples,U::Seconds);equals(r,"0.000020833","0.000041667");
    equals(convert(r,U::Seconds,U::Samples),"1","2");
    equals(convert({"25","50"},U::Frames,U::Samples),"48000","96000");
    equals(convert({"48000","96000"},U::Samples,U::Frames),"25","50");
    // No rate is required for zero defaults, or a purely time-based switch.
    for(U old:{U::Timecode,U::Seconds,U::Frames,U::Samples})for(U next:{U::Timecode,U::Seconds,U::Frames,U::Samples}){
        if(old==next)continue;
        r=convert({old==U::Timecode?"00:00:00.000":"0",""},old,next,0,0);
        const char* zero=next==U::Timecode?"00:00:00.000":"0";equals(r,zero,zero);
    }
    equals(convert({"10.125","0"},U::Seconds,U::Timecode,0,0),"00:00:10.125","00:00:00.000");
    for(double bad:{0.0,-1.0,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
        rejects([&]{convert({"10","20"},U::Seconds,U::Frames,bad);});
        rejects([&]{convert({"10","20"},U::Frames,U::Seconds,bad);});
        rejects([&]{convert({"10","20"},U::Seconds,U::Samples,25,bad);});
        rejects([&]{convert({"10","20"},U::Samples,U::Seconds,25,bad);});
    }
    for(const char* bad:{"-1","nan","inf","1junk","1:2","00:60:00","00:00:60","1e10000"})
        rejects([&]{convert({"10",bad},U::Seconds,U::Frames);});
    rejects([]{convert({"1.5","2"},U::Frames,U::Seconds);});
    rejects([]{convert({"1","2.5"},U::Samples,U::Seconds);});
    rejects([]{convert({"0","00:00:01.000"},U::Samples,U::Seconds);});
    rejects([]{convert({"0","1e30"},U::Seconds,U::Samples);});
    rejects([]{convert({"0","1e30"},U::Seconds,U::Timecode);});
    rejects([]{convert({"0","0.001"},U::Seconds,U::Frames);}); // never silently becomes EOF
    rejects([]{convert({"0","1"},U::Samples,U::Timecode);});
    rejects([]{convert({"0","1"},static_cast<U>(-1),U::Seconds);});
    bmd::TrimRange untouched{"10","bad"};rejects([&]{convert(untouched,U::Seconds,U::Frames);});
    equals(untouched,"10","bad"); // both fields calculated before commit
    using J=nlohmann::json;
    J probe={{"best_audio",4},{"streams",J::array({
        J{{"type","video"},{"index",0},{"sample_rate",0}},
        J{{"type","audio"},{"index",2},{"sample_rate",44100}},
        J{{"type","audio"},{"index",4},{"sample_rate",96000}}
    })}};
    check(bmd::trim_audio_sample_rate(probe,-1)==96000,"Auto did not use best_audio");
    check(bmd::trim_audio_sample_rate(probe,2)==44100,"Selected source audio sample rate lost");
    for(int i:{-2,0,3})check(bmd::trim_audio_sample_rate(probe,i)==0,"Unavailable track invented an audio rate");
    // Verify UI conversion against the actual settings parser. Input FPS is
    // used, independently of output/deinterlace; Samples stay native counts.
    for(double fps:{24000.0/1001,25.0,30000.0/1001,50.0,60000.0/1001})for(U u:{U::Timecode,U::Seconds,U::Frames,U::Samples}){
        r=convert({"1.001","10.01"},U::Seconds,u,fps,44100);
        J c={{std::to_string(IDC_ITEM_AUDIO_EXTERNAL),true},{std::to_string(IDC_ITEM_AUDIO_FILE),"external.wav"},
            {std::to_string(IDC_ITEM_AUDIO_TRIM),true},{std::to_string(IDC_ITEM_AUDIO_TRIM_UNIT),int(u)},
            {std::to_string(IDC_ITEM_AUDIO_FROM),r.from},{std::to_string(IDC_ITEM_AUDIO_TO),r.to},
            {std::to_string(IDC_ITEM_VIDEO_TRIM),true},{std::to_string(IDC_ITEM_VIDEO_TRIM_UNIT),1},
            {std::to_string(IDC_ITEM_VIDEO_FROM),"2"},{std::to_string(IDC_ITEM_VIDEO_TO),"12"}};
        bmd::MediaSpec s;bmd::apply_item_options(s,J{{"source_fps",fps},{"controls",c}}.dump());
        const double begin=u==U::Samples?s.audio_from/44100:s.audio_from;
        const double end=u==U::Samples?s.audio_to/44100:s.audio_to;
        const double tolerance=u==U::Frames?.5/fps+.000000001:u==U::Samples?.5/44100+.000000001:u==U::Timecode?.000500001:.000000001;
        check(std::abs(begin-1.001)<=tolerance&&std::abs(end-10.01)<=tolerance,"Conversion and engine disagree on external Trim");
        check(s.start==2&&s.end==12,"External conversion changed Video Trim");
        if(u!=U::Samples){
            c[std::to_string(IDC_ITEM_VIDEO_TRIM_UNIT)]=int(u);c[std::to_string(IDC_ITEM_VIDEO_FROM)]=r.from;c[std::to_string(IDC_ITEM_VIDEO_TO)]=r.to;
            c[std::to_string(IDC_ITEM_AUDIO_EXTERNAL)]=false;bmd::apply_item_options(s,J{{"source_fps",fps},{"controls",c}}.dump());
            check(std::abs(s.start-1.001)<=tolerance&&std::abs(s.end-10.01)<=tolerance,"Conversion and engine disagree on Video Trim");
        }
    }
    std::cout<<"PASS: "<<checks<<" Trim conversion checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
