#include "source_info.hpp"
#include "ui_behavior.hpp"
#include "item_options.hpp"
#include "video_layout.hpp"
#include "audio_choices.hpp"
#include <iostream>
#include <stdexcept>
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
    bmd::MediaSpec spec;spec.width=720;spec.height=486;spec.sar_num=9;spec.sar_den=10;
    auto layout=bmd::video_layout(spec,480);
    check(layout.height==480&&layout.top==6&&layout.sar_num==8&&layout.sar_den==9,"486 mode must use 480-line picture area and six rows above");
    check(bmd::video_layout(spec,486).top==0,"Native 486 source incorrectly loses six rows");
    spec.sd_active_pixels=704;layout=bmd::video_layout(spec,480);
    check(layout.width==704&&layout.left==8&&layout.height==480&&layout.top==6&&layout.sar_num==10&&layout.sar_den==11,"704-pixel NTSC picture geometry or SAR is wrong");
    spec.width=1920;spec.height=1080;layout=bmd::video_layout(spec,1080);
    check(layout.width==1920&&layout.left==0,"SD active width affects HD");
    spec.width=720;spec.height=486;spec.sd_active_pixels=720;
    check(bmd::round_crop_up(3,2)==4&&bmd::round_crop_up(-3,2)==-2&&bmd::round_crop_up(-7,4)==-4,"Crop alignment must round signed values toward positive infinity");
    spec.crop_top=6;check(bmd::video_layout(spec,486).top==6,"486 exception checked before manual Crop");
    spec.height=576;check(bmd::video_layout(spec,480).height==576,"NTSC placement rule leaks into PAL");
    using J=nlohmann::json;
    check(bmd::audio_mixing_choices(1)==std::vector<int>({2}),"Mono exposes redundant Mixing modes");
    check(bmd::audio_mixing_choices(2)==std::vector<int>({0,2}),"Stereo exposes redundant front/Dolby modes");
    for(int channels:{3,4,6,8})check(bmd::audio_mixing_choices(channels)==std::vector<int>({0,1,2,3,4}),"Multichannel Mixing modes lost");
    for(int requested=0;requested<5;++requested){
        check(bmd::audio_mixing_choice(1,requested)==2,"Mono must send the same sound to L/R");
        check(bmd::audio_mixing_choice(2,requested)==(requested==2?2:0),"Stereo fallback or stored Mono ID is wrong");
        check(bmd::audio_mixing_choice(6,requested)==requested,"Multichannel Mixing choice not preserved");
    }
    {bmd::MediaSpec audio;bmd::apply_item_options(audio,J{{"seek",1.2},{"source_fps",25.0},{"audio_index",3},{"controls",{
        {std::to_string(IDC_ITEM_AUDIO_EXTERNAL),true},{std::to_string(IDC_ITEM_AUDIO_FILE),u8"audio/声.wav"},
        {std::to_string(IDC_ITEM_AUDIO_TRIM),true},{std::to_string(IDC_ITEM_AUDIO_TRIM_UNIT),2},{std::to_string(IDC_ITEM_AUDIO_FROM),"5"},{std::to_string(IDC_ITEM_AUDIO_TO),"25"},
        {std::to_string(IDC_ITEM_VIDEO_TRIM),true},{std::to_string(IDC_ITEM_VIDEO_TRIM_UNIT),1},{std::to_string(IDC_ITEM_VIDEO_FROM),"0.4"},{std::to_string(IDC_ITEM_VIDEO_TO),"2"},
        {std::to_string(IDC_ITEM_AUDIO_MIXING),2}}}}.dump());
     check(audio.audio_file==u8"audio/声.wav"&&audio.audio_stream==3&&audio.mixing=="mono","External audio controls/track/Mixing ID differ from engine");
     check(std::abs(audio.audio_from-.2)<1e-12&&audio.audio_to==1&&audio.start==1.2&&audio.clip_start==.4,"Audio Frames or seek offset tied to wrong Trim");
     bmd::apply_item_options(audio,J{{"controls",{{std::to_string(IDC_ITEM_AUDIO_EXTERNAL),false},{std::to_string(IDC_ITEM_AUDIO_FILE),"missing.wav"},{std::to_string(IDC_ITEM_AUDIO_TRIM),true},{std::to_string(IDC_ITEM_AUDIO_FROM),"unused"}}}}.dump());
     check(audio.audio_file.empty()&&audio.audio_from==0&&audio.audio_to==0,"Built-in audio reads inactive external Trim/file");
    }
    {bmd::MediaSpec logo;bmd::apply_item_options(logo,J{{"controls",{{std::to_string(IDC_ITEM_LOGO),true},{std::to_string(IDC_ITEM_LOGO_FILE),u8"logo/标志.png"},{std::to_string(IDC_ITEM_LOGO_X),"3"},{std::to_string(IDC_ITEM_LOGO_Y),"5"}}}}.dump());
     check(logo.logo_file==u8"logo/标志.png"&&logo.logo_x==3&&logo.logo_y==5,"Logo GUI/engine controls differ");
     bmd::apply_item_options(logo,J{{"controls",{{std::to_string(IDC_ITEM_LOGO),false},{std::to_string(IDC_ITEM_LOGO_FILE),"missing.png"},{std::to_string(IDC_ITEM_LOGO_X),"unused"}}}}.dump());
     check(logo.logo_file.empty(),"Disabled logo still reads stale settings");
     bool rejected=false;try{bmd::apply_item_options(logo,J{{"controls",{{std::to_string(IDC_ITEM_LOGO),true},{std::to_string(IDC_ITEM_LOGO_FILE),""}}}}.dump());}catch(const std::exception&){rejected=true;}
     check(rejected,"Enabled logo accepts empty file");
    }
    spec.input_dar="9/1";
    bmd::apply_item_options(spec,J{{"controls",J{{std::to_string(IDC_ITEM_RESIZE_FILTER),6},{std::to_string(IDC_ITEM_INPUT_DAR_MODE),2},{std::to_string(IDC_ITEM_INPUT_DAR_NUM),"unused"},{std::to_string(IDC_ITEM_FIT),2},{std::to_string(IDC_ITEM_DEINTERLACE_FILTER),1}}}}.dump());
    check(spec.resize=="none"&&spec.sar_num==1&&spec.sar_den==1&&spec.input_dar.empty()&&spec.deinterlace=="yadif","None must ignore stale DAR/Fit but retain deinterlacing");
    check(bmd::playlist_widths(440,96)==std::vector<int>({37,200,56,95,31}),"Initial columns differ from agreed pixel widths");
    auto wider=bmd::playlist_widths(740,96);check(wider==std::vector<int>({37,500,56,95,31}),"Resize changes columns other than Name");
    for(int dpi:{96,120,144,192}){auto widths=bmd::playlist_widths(800,dpi);int total=0;for(auto w:widths)total+=w;check(total+(21*dpi+48)/96==800,"Scrollbar/frame reserve lost at higher DPI");}
    // Five seconds must stay five seconds even when the normalized slider has
    // less precision (a 30-hour source has 10.8 seconds per slider unit).
    double target=123.125;
    for(int i=0;i<10;++i)target=bmd::seek_step(target,108000,1);
    check(std::abs(target-173.125)<1e-9,"Repeated arrow steps lose seconds to slider quantization");
    for(int i=0;i<10;++i)target=bmd::seek_step(target,108000,-1);
    check(std::abs(target-123.125)<1e-9,"Reverse arrow steps do not restore the original position");
    check(bmd::seek_step(2,60,-1)==0&&bmd::seek_step(58,60,1)==60,"Arrow seeks escape file bounds");
    check(bmd::seek_step(0,0,1)==0,"Unknown duration allows seeking");
    for(int width:{119,231,511}) {
        check(bmd::seek_bar_click(10,10,10+width)==0&&bmd::seek_bar_click(10+width,10,10+width)==bmd::seek_bar_max,"Click mapping misses channel endpoints");
        int pos=bmd::seek_bar_click(10+width/2,10,10+width);
        check(std::abs(bmd::seek_bar_time(pos,120)-120.0*(width/2)/width)<0.01,"Mouse click is quantized into page jumps");
    }
    check(bmd::seek_bar_click(-500,10,240)==0&&bmd::seek_bar_click(900,10,240)==bmd::seek_bar_max,"Clicks outside the channel escape its range");
    std::vector<std::int64_t> pts;for(int i=0;i<256;++i)pts.push_back(i*1001LL/24);
    check(!bmd::variable_cadence(pts),"23.976 CFR quantization mistaken for VFR");
    std::swap(pts[30],pts[35]);check(!bmd::variable_cadence(pts),"Presentation reordering mistaken for VFR");
    pts.clear();for(int i=0;i<160;++i)pts.push_back(i<60?i*40LL:2400+(i-60)*80LL);check(bmd::variable_cadence(pts),"Two genuine frame cadences not marked VFR");
    check(!bmd::variable_cadence({1,2,3}),"Insufficient samples mistaken for VFR");
    std::vector<bmd::FrameTimestamp> frames;
    for(int i=0;i<100;++i)if(i%3!=1)frames.push_back({i*3600LL,i,i*2LL});
    auto cadence=bmd::decoded_cadence(frames);
    check(cadence.sufficient&&!cadence.variable,"Missing timestamps mistaken for missing decoded frames");
    frames.clear();std::int64_t display=0;
    for(int i=0;i<100;++i){frames.push_back({display*1800,i,display});display+=i%2?3:2;}
    check(!bmd::decoded_cadence(frames).variable,"MPEG repeat_pict mistaken for VFR");
    frames.clear();for(int i=0;i<100;++i)frames.push_back({i*1001LL/24,i,i*2LL});
    check(!bmd::decoded_cadence(frames).variable,"Decoded quantized CFR mistaken for VFR");
    frames.clear();for(int i=0;i<100;++i)frames.push_back({i*3600LL+(i%2?2:0),i,i*2LL});
    check(!bmd::decoded_cadence(frames).variable,"Small MPEG clock jitter mistaken for VFR");
    frames.clear();for(int i=0;i<100;++i)frames.push_back({i<40?i*40LL:1600+(i-40)*80LL,i,i*2LL});
    cadence=bmd::decoded_cadence(frames);
    check(cadence.sufficient&&cadence.variable&&std::abs(cadence.frames_per_tick-99.0/6320)<1e-12,"Decoded VFR or frame-count average incorrect");
    frames.clear();for(int i=0;i<100;++i)frames.push_back({i*40LL+(i>20?40:0)+(i>50?40:0),i,i*2LL});
    check(!bmd::decoded_cadence(frames).variable,"Isolated timestamp gaps mistaken for VFR");
    frames[30].pts=0;check(!bmd::decoded_cadence(frames).sufficient,"Discontinuous timestamps prove VFR");
    frames.resize(12);check(!bmd::decoded_cadence(frames).sufficient,"Insufficient decoded sample proves CFR/VFR");
    J probe={{"seconds",125.5},{"best_video",1},{"streams",J::array({
        J{{"index",0},{"type","video"},{"width",32},{"height",32}},
        J{{"index",1},{"type","video"},{"width",720},{"height",576},{"fps",25.0},{"fps_avg",24.5},{"vfr",false},{"sar_num",16},{"sar_den",15},{"dar_num",4},{"dar_den",3},{"scan","TFF"}}
    })}};
    auto line=bmd::source_info_line(probe);check(line=="00:02:05 | 720x576 | 25 fps | SAR 16:15 | DAR 4:3 | TFF","Source line omits or misidentifies primary video parameters");
    probe["streams"][1]["vfr"]=true;line=bmd::source_info_line(probe);check(line.find("VFR 24.5 fps (avg)")!=std::string::npos,"VFR average rate not labelled");
    probe["streams"][1]["fps_avg_estimated"]=true;check(bmd::source_info_line(probe).find("VFR ~24.5 fps (avg)")!=std::string::npos,"Estimated average FPS looks exact");
    probe["seconds"]=-1;probe["streams"][1].erase("sar_num");probe["streams"][1].erase("scan");line=bmd::source_info_line(probe);check(line.front()=='?'&&line.find("SAR ?")!=std::string::npos&&line.back()=='?',"Unknown metadata presented as a known value");
    std::cout<<"PASS: columns/resize/DPI, quantized CFR vs VFR, source line and primary-video selection\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
