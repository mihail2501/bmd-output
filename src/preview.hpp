#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace bmd {
struct PreviewFrame {
    int width=720, height=576;
    double sar=16.0/15;
    std::uint64_t serial=0;
    std::vector<unsigned char> uyvy;
};

// One latest frame, with no queue of stale images. The device callback skips
// a preview update when the UI owns the lock, rather than waiting for the UI.
class PreviewMailbox {
public:
    bool publish(const unsigned char* pixels,int width,int height,int stride,double sar) {
        if(!pixels || width<2 || (width&1) || height<1 || width>8192 || height>8192 || stride<width*2 || !(sar>0))return false;
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock())return false;
        frame_.uyvy.resize(static_cast<std::size_t>(width)*height*2);
        for(int y=0;y<height;++y)std::memcpy(frame_.uyvy.data()+static_cast<std::size_t>(y)*width*2,
            pixels+static_cast<std::size_t>(y)*stride,static_cast<std::size_t>(width)*2);
        frame_.width=width;frame_.height=height;frame_.sar=sar;++frame_.serial;
        return true;
    }
    bool read(PreviewFrame& destination) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(destination.serial==frame_.serial)return false;
        destination.uyvy=frame_.uyvy;
        destination.width=frame_.width;destination.height=frame_.height;
        destination.sar=frame_.sar;destination.serial=frame_.serial;
        return true;
    }
    void dimensions(int& width,int& height) {
        std::lock_guard<std::mutex> lock(mutex_);width=frame_.width;height=frame_.height;
    }
    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto serial=frame_.serial+1;
        frame_=PreviewFrame{};
        frame_.serial=serial;
    }
private:
    std::mutex mutex_;
    PreviewFrame frame_;
};

// Conversion has no Windows/FFmpeg dependency, so Settings remains available
// when FFmpeg DLLs are missing. Fixed-point arithmetic replaces scalar double
// arithmetic in the first GUI build. Output is top-down BGRA, limited YUV.
inline bool preview_bgra(const PreviewFrame& frame,std::vector<unsigned char>& rgb) {
    if(frame.width<2 || (frame.width&1) || frame.height<1 || frame.width>8192 || frame.height>8192 ||
       frame.uyvy.size()!=static_cast<std::size_t>(frame.width)*frame.height*2)return false;
    rgb.resize(static_cast<std::size_t>(frame.width)*frame.height*4);
    const bool hd=frame.width>720 || frame.height>576;
    const int bu=hd?541:516,gu=hd?55:100,gv=hd?136:208,rv=hd?459:409;
    auto byte=[](int value){return static_cast<unsigned char>(std::clamp(value/256,0,255));};
    for(std::size_t i=0;i<frame.uyvy.size();i+=4) {
        const int u=frame.uyvy[i]-128,v=frame.uyvy[i+2]-128;
        const int b=bu*u,g=-gu*u-gv*v,r=rv*v;
        for(int k=0;k<2;++k) {
            const int y=298*(frame.uyvy[i+1+2*k]-16)+128;
            const auto at=(i/2+k)*4;
            rgb[at]=byte(y+b);rgb[at+1]=byte(y+g);rgb[at+2]=byte(y+r);rgb[at+3]=255;
        }
    }
    return true;
}

// At most 120 update requests/s. Normal 60 / 59.94 fps needs no deferred wakeup.
// A deferred request uses a one-shot UI timer; it never controls device output.
class PreviewRefresh {
public:
    using Clock=std::chrono::steady_clock;
    bool ready(Clock::time_point now) {
        if(now<next_)return false;
        next_=now+std::chrono::nanoseconds(1000000000/120);return true;
    }
    unsigned delay_ms(Clock::time_point now)const {
        if(now>=next_)return 1;
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(next_-now).count();
        return static_cast<unsigned>((ns+999999)/1000000);
    }
private:
    Clock::time_point next_{};
};
}
