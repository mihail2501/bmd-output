#include "core.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
#include <deque>

namespace {
int checks=0;
void check(bool ok,const char* message) { ++checks; if(!ok) throw std::runtime_error(message); }
template<class F> void rejects(F f,const char* message) {
    bool threw=false;try { f(); }catch(const std::exception&) {threw=true;}check(threw,message);
}
}
int main() {
    try {
        using namespace bmd;
        check(parse_mode("Hp25")==0x48703235,"FourCC byte order");
        check(parse_mode("pal")==0x70616c20,"PAL trailing space");
        check(parse_mode("0x48703235")==parse_mode("Hp25"),"hex mode");
        check(mode_code(parse_mode("pal"))=="pal ","FourCC round trip");
        rejects([]{parse_mode("1080p25");},"reject descriptive mode");
        rejects([]{parse_mode("0x100000000");},"reject mode overflow");
        check(parse_args({}).command==Command::Help,"default help");
        auto o=parse_args({"test","--device","0","--mode","Hp25","--pattern","ramp","--seconds","3"});
        check(o.device==0 && o.mode==0x48703235 && o.seconds==3 && o.pattern==Pattern::Ramp,"parse test");
        check(parse_args({"test","--help"}).command==Command::Help,"help needs no hardware args");
        const auto play=parse_args({"play","--device","0","--mode","pal","--file","a b.mkv","--aspect","16:9","--audio","off"});
        check(play.command==Command::Play && play.file=="a b.mkv" && play.seconds==0 && !play.audio && play.aspect=="16:9","parse file playback");
        check(parse_args({"inspect","--file","video.mp4"}).command==Command::Inspect,"inspect needs no device");
        rejects([]{parse_args({"play","--device","0","--mode","pal"});},"require playback filename");
        rejects([]{parse_args({"play","--device","0","--mode","pal","--file","x","--aspect","2:1"});},"reject unsupported target aspect");
        check(audio_boundary(1,1000,25000)==1920,"PAL audio sample boundary");
        check(audio_boundary(1,1001,30000)==1601 && audio_boundary(2,1001,30000)==3203,"fractional-frame audio sample boundaries");
        check(audio_boundary(30000,1001,30000)==48048000,"fractional audio timeline does not drift");
        rejects([]{audio_boundary(1,1,0);},"reject invalid audio clock");
        rejects([]{parse_args({"test","--device","0"});},"require mode");
        rejects([]{parse_args({"modes"});},"require explicit device");
        rejects([]{parse_args({"modes","--device","-1"});},"reject negative index");
        rejects([]{parse_args({"devices","--seconds","3"});},"reject inapplicable option");
        rejects([]{parse_args({"test","--device","0","--mode","Hp25","--seconds","0"});},"reject zero duration");
        rejects([]{parse_args({"modes","--device","0","--device","1"});},"reject duplicate options");
        check(frame_time(1000,1001)==1001000,"rational timestamp");
        check(frame_count(10,1001,30000)==300,"29.97 frame count rounds up");
        check(frame_count(10,1,25)==250,"integer frame count");
        rejects([]{frame_time(std::numeric_limits<std::uint64_t>::max(),1001);},"timestamp overflow");
        rejects([]{frame_count(1,0,25);},"reject zero frame duration");
        FrameSchedule schedule(250,6,1000);
        check(schedule.target_frames()==250 && schedule.limit()==256,"content and tail stay separate");
        check(schedule.next_timestamp()==0,"schedule starts at zero");
        schedule.commit();
        check(schedule.next_timestamp()==1000,"schedule uses exact timestamps");
        rejects([]{FrameSchedule invalid(0,6,1000);},"reject empty content");
        rejects([]{FrameSchedule invalid(250,0,1000);},"reject missing tail");
        rejects([]{FrameSchedule invalid(std::numeric_limits<std::uint64_t>::max(),6,1000);},"reject schedule overflow");
        rejects([]{FrameSchedule invalid(2,1,std::numeric_limits<std::int64_t>::max());},"reject tail timestamp overflow");
        FrameSchedule one(1,1,1001);
        one.commit();one.commit();
        check(!one.has_next() && one.tail_scheduled()==1,"bounded schedule is exhausted");
        rejects([&]{one.next_timestamp();},"no timestamp after schedule end");
        rejects([&]{one.commit();},"no submission after schedule end");

        // Regression model for the reported 249/250 stall: a driver keeps its
        // final queued frame until a successor is available. This models one
        // possible hardware behaviour, not a claim about every DeckLink device.
        {
            unsigned submitted=6, completed=0, queued=6;
            while(queued>1) {
                --queued;++completed;
                if(submitted<250) {++submitted;++queued;}
            }
            check(completed==249 && queued==1,"old finite-queue policy reproduces 249/250 stall");
        }
        auto simulate_retained_last = [](std::uint64_t target, unsigned preroll,
                                        unsigned retained, std::int64_t duration) {
            FrameSchedule plan(target,preroll,duration);
            std::deque<std::int64_t> queue;
            auto submit=[&] {queue.push_back(plan.next_timestamp());plan.commit();};
            for(unsigned i=0;i<preroll && plan.has_next();++i) submit();
            std::uint64_t completed=0;
            while(completed<target && queue.size()>retained) {
                queue.pop_front();++completed;
                if(completed<target && plan.has_next()) submit();
            }
            return std::make_pair(completed,plan.scheduled());
        };
        for(auto target : {std::uint64_t(1),std::uint64_t(25),std::uint64_t(250),std::uint64_t(300)}) {
            auto result=simulate_retained_last(target,6,1,1000);
            check(result.first==target,"retained-last regression completes all content");
            check(result.second<=target+6,"tail schedule remains bounded");
        }
        check(simulate_retained_last(250,6,2,1000).first==250,"two retained frames also drain");
        check(simulate_retained_last(300,6,1,1001).first==300,"fractional-rate schedule drains");
        check(simulate_retained_last(250,2,1,1000).first==250,"minimum preroll drains");
        // A tail must not turn an actually non-progressing device into success.
        check(simulate_retained_last(250,6,6,1000).first==0,"no progress stays incomplete");
        std::vector<std::uint8_t> buf(2*20,0xEE);
        fill_uyvy(buf.data(),20,8,2,Pattern::Black,Matrix::BT709);
        for (std::size_t i=0;i<buf.size();++i) check(buf[i]==((i&1)?16:128),"legal black and stride padding");
        fill_uyvy(buf.data(),20,8,2,Pattern::Ramp,Matrix::BT709);
        check(buf[1]==16 && buf[15]==235,"ramp black/white endpoints");
        fill_uyvy(buf.data(),20,8,2,Pattern::Bars,Matrix::BT709);
        // Width 16 gives two pixels per bar, allowing exact independent color checks.
        std::vector<std::uint8_t> bars(32);
        fill_uyvy(bars.data(),32,16,1,Pattern::Bars,Matrix::BT709);
        check(bars[0]==128 && bars[1]==235 && bars[2]==128,"white bar BT.709");
        check(bars[20]==102 && bars[21]==63 && bars[22]==240,"red bar BT.709 limited range");
        check(bars[28]==128 && bars[29]==16 && bars[30]==128,"black bar");
        fill_uyvy(bars.data(),32,16,1,Pattern::Bars,Matrix::BT601);
        check(bars[20]==90 && bars[21]==81 && bars[22]==240,"red bar BT.601 limited range");
        std::vector<std::uint8_t> odd(4*817);
        fill_uyvy(odd.data(),4,2,817,Pattern::Black,Matrix::BT709);
        check(odd.back()==16,"odd height is valid in 4:2:2");
        rejects([&]{fill_uyvy(buf.data(),20,7,1,Pattern::Bars,Matrix::BT709);},"reject odd width");
        rejects([&]{fill_uyvy(buf.data(),10,8,1,Pattern::Bars,Matrix::BT709);},"reject short stride");
        std::cout << "PASS: " << checks << " checks\n";
        return 0;
    }catch(const std::exception& e) {std::cerr << "FAIL: " << e.what() << '\n';return 1;}
}
