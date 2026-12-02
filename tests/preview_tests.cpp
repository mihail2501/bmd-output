#include "preview.hpp"
#include "preview_layout.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

static void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
static int cases=0;
int main(){try{
    using bmd::PreviewSizeMode;
    for(auto mode:{PreviewSizeMode::Half,PreviewSizeMode::Original,PreviewSizeMode::Double}){
        for(auto raster:{bmd::PreviewDimensions{720,576},bmd::PreviewDimensions{720,486},bmd::PreviewDimensions{1920,1080},bmd::PreviewDimensions{3840,2160}}){
            auto target=bmd::preview_target_size(mode,raster.width,raster.height);
            const int num=mode==PreviewSizeMode::Double?2:1,den=mode==PreviewSizeMode::Half?2:1;
            check(target.width==raster.width*num/den&&target.height==raster.height*num/den,"Fixed preview size does not follow the output raster");++cases;
        }
    }
    auto free=bmd::preview_target_size(PreviewSizeMode::Free,3840,2160);
    check(free.width==0&&free.height==0,"Free mode imposes a raster-dependent size");++cases;
    auto half=bmd::preview_target_size(PreviewSizeMode::Half,720,486);
    check(half.width==360&&half.height==243,"Half-size 486-line raster loses its odd row");++cases;
    check(bmd::preview_size_mode(3)==PreviewSizeMode::Free&&bmd::preview_size_mode(-1)==PreviewSizeMode::Free&&bmd::preview_size_mode(99)==PreviewSizeMode::Free,"Unknown/missing sizing mode must fall back to Free");++cases;
    for(int zoom:{1,2,3,4}){
        check(!bmd::preview_smoothing(720,576,720*zoom,576*zoom),"Integral zoom enables smoothing");++cases;
    }
    check(!bmd::preview_smoothing(720,576,1440,1728),"Integer zoom on each axis is interpolated");++cases;
    for(auto size:{bmd::PreviewDimensions{360,288},bmd::PreviewDimensions{1080,864},bmd::PreviewDimensions{1440,1151},bmd::PreviewDimensions{1441,1152},bmd::PreviewDimensions{720,540}}){
        check(bmd::preview_smoothing(720,576,size.width,size.height),"Reduction/fractional scale disables smoothing");++cases;
    }
    // Actual fitted image dimensions determine the filter, including Free and
    // fullscreen-like viewports and aspect-corrected SD, independently of zoom.
    auto rect=bmd::preview_picture_rect(1920,1200,1920,1080,1,true,0);
    check(rect.x==0&&rect.y==60&&rect.width==1920&&rect.height==1080&&!bmd::preview_smoothing(1920,1080,rect.width,rect.height),"Letterboxed 1:1 image is smoothed because the window is larger");++cases;
    rect=bmd::preview_picture_rect(3840,2400,1920,1080,1,true,0);
    check(rect.y==120&&rect.width==3840&&rect.height==2160&&!bmd::preview_smoothing(1920,1080,rect.width,rect.height),"Fullscreen integer zoom is smoothed");++cases;
    rect=bmd::preview_picture_rect(720,576,720,576,16.0/15,true,0);
    check(rect.width==720&&rect.height==540&&rect.y==18&&bmd::preview_smoothing(720,576,rect.width,rect.height),"Corrected PAL DAR incorrectly inherits Original-size filtering");++cases;
    rect=bmd::preview_picture_rect(1440,1152,720,576,1,true,2);
    check(rect.width==1440&&rect.height==810&&bmd::preview_smoothing(720,576,rect.width,rect.height),"Forced 16:9 at Double zoom bypasses the actual scaling test");++cases;
    for(auto raster:{bmd::PreviewDimensions{1280,720},bmd::PreviewDimensions{1920,1080},bmd::PreviewDimensions{3840,2160}}){
        rect=bmd::preview_picture_rect(raster.width,raster.height,raster.width,raster.height,1,true,0);
        check(rect.width==raster.width&&rect.height==raster.height,"Floating point rounding removes a row at exact 1:1");++cases;
    }
    rect=bmd::preview_picture_rect(1280,720,720,576,1,false,0);
    check(rect.width==1280&&rect.height==720&&bmd::preview_smoothing(720,576,rect.width,rect.height),"Free stretch skips interpolation at a fractional scale");++cases;
    bmd::PreviewMailbox box;bmd::PreviewFrame frame;
    std::vector<unsigned char> pixels(4*2*2,16);
    check(!box.read(frame),"Empty preview reports a frame");
    check(box.publish(pixels.data(),4,2,8,1),"Publish failed");
    check(box.read(frame)&&frame.uyvy==pixels,"Initial frame missing");
    check(!box.read(frame)&&!frame.uyvy.empty(),"A missing update erased the retained image");++cases;
    for(int i=0;i<20;++i){std::fill(pixels.begin(),pixels.end(),static_cast<unsigned char>(i));check(box.publish(pixels.data(),4,2,8,1),"Publish failed");}
    check(box.read(frame)&&frame.uyvy.front()==19&&frame.serial==21,"Preview accumulated stale frames");++cases;
    check(!box.publish(nullptr,4,2,8,1)&&!box.publish(pixels.data(),3,2,8,1)&&!box.publish(pixels.data(),4,2,7,1),"Invalid frame accepted");
    check(!box.read(frame)&&frame.uyvy.front()==19,"Invalid input erased the last good frame");++cases;
    std::vector<unsigned char> padded(24,240);std::fill(padded.begin(),padded.begin()+8,20);std::fill(padded.begin()+12,padded.begin()+20,90);
    check(box.publish(padded.data(),4,2,12,1)&&box.read(frame),"Padded rows rejected");
    check(frame.uyvy.size()==16&&frame.uyvy[7]==20&&frame.uyvy[8]==90,"Driver row padding became image data");++cases;
    for(int fps:{25,30,50,60,120}){
        bmd::PreviewRefresh clock;auto origin=bmd::PreviewRefresh::Clock::time_point{}+std::chrono::seconds(1);int accepted=0;
        for(int i=0;i<fps*2;++i)if(clock.ready(origin+std::chrono::nanoseconds(static_cast<long long>(i)*1000000000/fps)))++accepted;
        check(accepted==fps*2,"Refresh limiter discards normal frame cadence");++cases;
    }
    {bmd::PreviewRefresh clock;auto origin=bmd::PreviewRefresh::Clock::time_point{}+std::chrono::seconds(1);check(clock.ready(origin),"First wake rejected");
     check(!clock.ready(origin+std::chrono::milliseconds(1))&&clock.delay_ms(origin+std::chrono::milliseconds(1))==8,"Burst wake is not deferred");
     check(clock.ready(origin+std::chrono::milliseconds(9)),"Deferred wake cannot proceed");++cases;}
    {bmd::PreviewRefresh clock;auto t=bmd::PreviewRefresh::Clock::time_point{}+std::chrono::seconds(1);for(int i=0;i<240;++i)check(clock.ready(t+std::chrono::nanoseconds(static_cast<long long>(i)*1001000000000LL/60000)),"59.94 fps is throttled");++cases;}
    for(bool hd:{false,true}){
        bmd::PreviewFrame f;f.width=hd?1280:640;f.height=1;f.uyvy.resize(f.width*2);std::vector<unsigned char> rgb;
        for(int base=0;base<256;base+=17){
            for(std::size_t i=0;i<f.uyvy.size();i+=4){f.uyvy[i]=static_cast<unsigned char>((i/4*29+base)%256);f.uyvy[i+1]=static_cast<unsigned char>((i/4*7+base)%256);f.uyvy[i+2]=static_cast<unsigned char>((i/4*53+base)%256);f.uyvy[i+3]=static_cast<unsigned char>((i/4*11+base)%256);}
            check(bmd::preview_bgra(f,rgb),"Valid UYVY rejected");
            auto expected=[](double n){return std::clamp(int(n+0.5),0,255);};
            for(std::size_t i=0;i<f.uyvy.size();i+=4)for(int k=0;k<2;++k){double u=f.uyvy[i]-128.,v=f.uyvy[i+2]-128.,y=(f.uyvy[i+1+2*k]-16)*1.164383;auto at=(i/2+k)*4;
                check(std::abs(int(rgb[at])-expected(y+(hd?2.1124:2.0172)*u))<=2,"Blue conversion differs from reference");
                check(std::abs(int(rgb[at+1])-expected(y-(hd?.2132:.3918)*u-(hd?.5329:.8130)*v))<=2,"Green conversion differs from reference");
                check(std::abs(int(rgb[at+2])-expected(y+(hd?1.7927:1.5960)*v))<=2&&rgb[at+3]==255,"Red/alpha conversion differs from reference");
            }
        }++cases;
    }
    {bmd::PreviewMailbox mailbox;std::atomic<bool> done{false};std::thread producer([&]{std::vector<unsigned char> bytes(64*32*2);for(int i=0;i<5000;++i){std::fill(bytes.begin(),bytes.end(),static_cast<unsigned char>(i%256));mailbox.publish(bytes.data(),64,32,128,1);}done=true;});
     bmd::PreviewFrame read;bool coherent=true;std::uint64_t serial=0;
     while(!done){if(mailbox.read(read)){coherent=coherent&&read.serial>serial&&std::all_of(read.uyvy.begin(),read.uyvy.end(),[&](auto value){return value==read.uyvy.front();});serial=read.serial;}}
     producer.join();check(coherent,"Concurrent producer/UI access tore a frame");++cases;}
    bmd::PreviewFrame full;full.width=1920;full.height=1080;full.uyvy.resize(1920*1080*2,128);std::vector<unsigned char> rgb;
    auto start=std::chrono::steady_clock::now();for(int i=0;i<60;++i)check(bmd::preview_bgra(full,rgb),"1080 conversion failed");
    double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::cout<<"PASS: "<<cases<<" preview cases; 1080p conversion throughput="<<60/seconds<<" fps on test host (not a presentation benchmark)\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
