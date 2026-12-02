#include "core.hpp"
#include "bmd_version.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace bmd {
const char* const version = BMD_VERSION;

namespace {
unsigned number(const std::string& s, unsigned min, unsigned max, const char* what) {
    if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument(std::string("Invalid ") + what + ": " + s);
    unsigned long long value = 0;
    try { value = std::stoull(s); }
    catch (...) { throw std::invalid_argument(std::string("Invalid ") + what + ": " + s); }
    if (value < min || value > max)
        throw std::invalid_argument(std::string(what) + " is outside " + std::to_string(min) + ".." + std::to_string(max));
    return static_cast<unsigned>(value);
}
struct Yuv { int y, u, v; };
Yuv rgb(int r, int g, int b, Matrix matrix) {
    const double kr = matrix == Matrix::BT601 ? 0.299 : 0.2126;
    const double kb = matrix == Matrix::BT601 ? 0.114 : 0.0722;
    const double y = kr*r + (1.0-kr-kb)*g + kb*b;
    auto clamp = [](double v, int lo, int hi) { return std::clamp(static_cast<int>(std::lround(v)), lo, hi); };
    return {clamp(16.0+219.0*y/255.0,16,235),
            clamp(128.0+112.0*(b-y)/(255.0*(1.0-kb)),16,240),
            clamp(128.0+112.0*(r-y)/(255.0*(1.0-kr)),16,240)};
}
}

std::uint32_t parse_mode(const std::string& text) {
    if (text.size() > 2 && text.substr(0,2) == "0x") {
        const std::string digits = text.substr(2);
        if (digits.empty() || digits.size()>8 || digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            throw std::invalid_argument("Mode ID must be 0x followed by 1..8 hexadecimal digits");
        return static_cast<std::uint32_t>(std::stoull(digits,nullptr,16));
    }
    std::string code = text == "pal" ? "pal " : text;
    if (code.size()!=4) throw std::invalid_argument("Mode must be an exact FourCC (e.g. Hp25, pal) or hexadecimal ID");
    std::uint32_t value = 0;
    for (unsigned char ch : code) {
        if (ch<32 || ch>126) throw std::invalid_argument("FourCC must contain printable ASCII characters");
        value = (value<<8)|ch;
    }
    return value;
}
std::string mode_code(std::uint32_t value) {
    std::string s(4, ' ');
    for (int i=0;i<4;++i) {
        auto c = (value >> (24-i*8)) & 255;
        s[static_cast<std::size_t>(i)] = c >= 32 && c <= 126 ? static_cast<char>(c) : '?';
    }
    return s;
}
std::string hex32(std::uint32_t value) {
    std::ostringstream s; s << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << value;
    return s.str();
}
Options parse_args(const std::vector<std::string>& args) {
    Options o;
    if (args.empty()) return o;
    const auto& cmd=args.front();
    if (cmd=="help" || cmd=="--help" || cmd=="-h") o.command=Command::Help;
    else if (cmd=="--version" || cmd=="version") o.command=Command::Version;
    else if (cmd=="devices") o.command=Command::Devices;
    else if (cmd=="modes") o.command=Command::Modes;
    else if (cmd=="test") o.command=Command::Test;
    else if (cmd=="play") {o.command=Command::Play;o.seconds=0;}
    else if (cmd=="inspect") o.command=Command::Inspect;
    else throw std::invalid_argument("Unknown command: " + cmd);
    std::vector<std::string> seen;
    for (std::size_t i=1;i<args.size();++i) {
        const std::string key=args[i];
        if (key=="--help" || key=="-h") { o.command=Command::Help; return o; }
        if (std::find(seen.begin(),seen.end(),key)!=seen.end()) throw std::invalid_argument("Duplicate option: " + key);
        seen.push_back(key);
        if (key=="--all" && o.command==Command::Modes) { o.all=true; continue; }
        const bool playing=o.command==Command::Play;
        const bool output=o.command==Command::Test || playing;
        const bool common=o.command==Command::Modes || output;
        const bool valid=(common && (key=="--device" || key=="--connection")) ||
            (output && (key=="--mode" || key=="--seconds" || key=="--preroll")) ||
            (o.command==Command::Test && key=="--pattern") ||
            ((playing || o.command==Command::Inspect) && key=="--file") ||
            (playing && (key=="--aspect" || key=="--audio"));
        if (!valid) throw std::invalid_argument("Unknown option for this command: " + key);
        if (++i==args.size()) throw std::invalid_argument("Missing value for " + key);
        const auto& v=args[i];
        if (key=="--device") o.device=v=="virtual"?virtual_device_index:static_cast<int>(number(v,0,1023,"device index"));
        else if(key=="--file") {if(v.empty())throw std::invalid_argument("Empty filename");o.file=v;}
        else if(key=="--aspect") {
            if(v!="auto" && v!="4:3" && v!="16:9")throw std::invalid_argument("Aspect must be auto, 4:3 or 16:9");
            o.aspect=v;
        } else if(key=="--audio") {
            if(v!="on" && v!="off")throw std::invalid_argument("Audio must be on or off");
            o.audio=v=="on";
        }
        else if (key=="--mode") { o.mode=parse_mode(v); o.has_mode=true; }
        else if (key=="--seconds") o.seconds=number(v,1,86400,"seconds");
        else if (key=="--preroll") o.preroll=number(v,2,120,"preroll frames");
        else if (key=="--connection") {
            const std::array<const char*,7> names={"current","hdmi","component","composite","svideo","sdi","opticalsdi"};
            if (std::none_of(names.begin(),names.end(),[&](const char* x){return v==x;}))
                throw std::invalid_argument("Unknown connection: " + v);
            o.connection=v;
        } else if (key=="--pattern") {
            if (v=="bars") o.pattern=Pattern::Bars;
            else if (v=="ramp") o.pattern=Pattern::Ramp;
            else if (v=="grid") o.pattern=Pattern::Grid;
            else if (v=="black") o.pattern=Pattern::Black;
            else throw std::invalid_argument("Unknown pattern: " + v);
        }
    }
    if ((o.command==Command::Modes || o.command==Command::Test || o.command==Command::Play) && o.device<0 && o.device!=virtual_device_index)
        throw std::invalid_argument("Select a device explicitly with --device N or --device virtual (see devices)");
    if ((o.command==Command::Test || o.command==Command::Play) && !o.has_mode)
        throw std::invalid_argument("Select an output mode with --mode FOURCC (see modes)");
    if((o.command==Command::Play || o.command==Command::Inspect) && o.file.empty())
        throw std::invalid_argument("Specify a local media file with --file PATH");
    return o;
}
std::string fps_text(std::int64_t duration, std::int64_t timescale) {
    if (duration<=0 || timescale<=0) throw std::invalid_argument("Invalid frame rate");
    std::ostringstream s; s << std::fixed << std::setprecision(3) << static_cast<double>(timescale)/static_cast<double>(duration);
    return s.str();
}
const char* pattern_name(Pattern p) {
    switch(p) { case Pattern::Bars:return "bars";case Pattern::Ramp:return "ramp";case Pattern::Grid:return "grid";case Pattern::Black:return "black"; }
    return "unknown";
}
std::int64_t frame_time(std::uint64_t index, std::int64_t duration) {
    if (duration<=0 || index>static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()/duration))
        throw std::overflow_error("Frame timestamp overflow or invalid duration");
    return static_cast<std::int64_t>(index)*duration;
}
std::uint64_t frame_count(unsigned seconds, std::int64_t duration, std::int64_t timescale) {
    if (!seconds || duration<=0 || timescale<=0) throw std::invalid_argument("Invalid playback duration or frame rate");
    const auto end=frame_time(seconds,timescale);
    return static_cast<std::uint64_t>(end/duration + (end%duration!=0));
}
std::int64_t audio_boundary(std::uint64_t frame, std::int64_t duration, std::int64_t timescale) {
    if(timescale<=0)throw std::invalid_argument("Invalid audio timeline timescale");
    const auto ticks=frame_time(frame,duration);
    const auto whole=ticks/timescale, rem=ticks%timescale;
    if(whole>std::numeric_limits<std::int64_t>::max()/48000 || rem>std::numeric_limits<std::int64_t>::max()/48000)
        throw std::overflow_error("Audio timestamp overflow");
    const auto a=whole*48000, b=rem*48000/timescale;
    if(a>std::numeric_limits<std::int64_t>::max()-b)throw std::overflow_error("Audio timestamp overflow");
    return a+b;
}
FrameSchedule::FrameSchedule(std::uint64_t target_frames, unsigned tail_frames, std::int64_t duration)
    : target_(target_frames), limit_(0), duration_(duration) {
    if(!target_frames || !tail_frames || duration<=0)
        throw std::invalid_argument("A frame schedule requires positive content, tail and frame duration");
    if(target_frames>std::numeric_limits<std::uint64_t>::max()-tail_frames)
        throw std::overflow_error("Frame schedule count overflow");
    limit_=target_frames+tail_frames;
    (void)frame_time(limit_-1,duration_);
}
std::int64_t FrameSchedule::next_timestamp() const {
    if(!has_next()) throw std::out_of_range("The bounded frame schedule is exhausted");
    return frame_time(next_,duration_);
}
void FrameSchedule::commit() {
    if(!has_next()) throw std::out_of_range("The bounded frame schedule is exhausted");
    ++next_;
}
void fill_uyvy(std::uint8_t* dst, std::size_t stride, int width, int height, Pattern pattern, Matrix matrix) {
    if (!dst || width<2 || width>8192 || (width&1) || height<1 || height>8192 ||
        stride<static_cast<std::size_t>(width)*2 || stride>std::numeric_limits<std::size_t>::max()/static_cast<std::size_t>(height))
        throw std::invalid_argument("Invalid UYVY frame dimensions, stride or buffer");
    const std::array<std::array<int,3>,8> colors={{{255,255,255},{255,255,0},{0,255,255},{0,255,0},{255,0,255},{255,0,0},{0,0,255},{0,0,0}}};
    std::array<Yuv,8> bars{};
    for (std::size_t i=0;i<bars.size();++i) bars[i]=rgb(colors[i][0],colors[i][1],colors[i][2],matrix);
    const int step=std::max(8,width/16);
    auto pixel=[&](int x,int y)->Yuv {
        switch(pattern) {
        case Pattern::Bars: return bars[static_cast<std::size_t>(x)*8/static_cast<std::size_t>(width)];
        case Pattern::Ramp: return {16+static_cast<int>((219LL*x)/(width-1)),128,128};
        case Pattern::Grid: {
            bool line=x<2 || x>=width-2 || y<2 || y>=height-2 || x%step<2 || y%step<2;
            return {line?235:16,128,128};
        }
        case Pattern::Black:return {16,128,128};
        }
        return {16,128,128};
    };
    for (int y=0;y<height;++y) {
        auto* row=dst+static_cast<std::size_t>(y)*stride;
        // Deterministic black padding for a driver that returns an aligned stride.
        for (std::size_t b=0;b<stride;++b) row[b]=(b&1)?16:128;
        for (int x=0;x<width;x+=2) {
            const auto a=pixel(x,y), b=pixel(x+1,y);
            const auto pos=static_cast<std::size_t>(x)*2;
            row[pos]=static_cast<std::uint8_t>((a.u+b.u+1)/2);
            row[pos+1]=static_cast<std::uint8_t>(a.y);
            row[pos+2]=static_cast<std::uint8_t>((a.v+b.v+1)/2);
            row[pos+3]=static_cast<std::uint8_t>(b.y);
        }
    }
}
const char* help_text() { return R"(bmd-output 0.6 - Blackmagic and virtual output (Windows x64)

Usage:
  bmd-output devices
  bmd-output modes --device N [--connection NAME] [--all]
  bmd-output test --device N --mode FOURCC [options]
  bmd-output play --device N --mode FOURCC --file PATH [options]
  bmd-output modes --device virtual
  bmd-output play --device virtual --mode FOURCC --file PATH [options]
  bmd-output inspect --file PATH
  bmd-output --version

Test options:
  --connection NAME  current (default), hdmi, component, composite, svideo,
                     sdi, opticalsdi. Explicit routing is restored on exit.
  --pattern NAME     bars (default), ramp, grid, black
  --seconds N        1..86400, default 10; Ctrl+C stops early
  --preroll N        2..120 queued frames, default 6
                     Also bounds the extra final-image tail used during drain.
  --mode FOURCC      Case-sensitive FourCC or hex ID printed by modes.
                     Example: Hp25, pal, 0x48703235

Output is 8-bit UYVY 4:2:2 SDR, BT.601 for SD and BT.709 for HD.
Play options:
  --aspect NAME      auto (SD 4:3, HD square pixels), 4:3 or 16:9
  --audio on|off     stereo PCM 48 kHz (default on); silence for video-only files
  --seconds N        optional playback limit; default is the whole file
  --preroll N        also available for play; default 6
Play fits the full image with black borders and converts field cadence as needed.
Virtual output processes media in real time without Blackmagic hardware/runtime.
It has no CLI Preview window and does not play audio through the computer.
Input must be SDR. Filesystem paths are UTF-8; quote paths containing spaces.
Modes lists supported UYVY modes; --all also shows rejected/query-error modes.
No persistent Desktop Video settings are written. Mirrored ports may remain
active together; --connection does not guarantee that other ports turn off.
)"; }
}
