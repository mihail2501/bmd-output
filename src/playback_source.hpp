#pragma once
#include "media.hpp"
#include "core.hpp"
#include <utility>

namespace bmd {
// The device sees one uninterrupted, contiguous scheduled stream. Only the
// still's content timeline (including external audio/subtitles) starts over.
class PlaybackSource {
public:
    PlaybackSource(std::string file,MediaSpec spec,std::function<bool()> cancel={},std::function<bool()> repeat={})
        :file_(std::move(file)),spec_(std::move(spec)),cancel_(std::move(cancel)),repeat_(std::move(repeat)){
        spec_.static_cache=make_static_image_cache();open();info_=source_->info();
    }
    const MediaInfo& info()const{return info_;}
    void start(){source_->start();}
    bool pop(MediaFrame& frame,unsigned timeout){
        if(spec_.seek_to_end&&!end_delivered_){
            // Bounded work per poll, with only one retained output frame.
            for(int n=0;n<8;++n){
                if(cancelled_||(cancel_&&cancel_()))return false;
                if(!source_->pop(last_,n?0:timeout))break;
            }
            if(!source_->finished()||last_.video.empty())return false;
            frame=std::move(last_);frame.index=0;
            if(spec_.audio)frame.audio.resize(2*audio_boundary(1,spec_.duration,spec_.timescale),0);
            end_delivered_=true;
            return true;
        }
        if(!spec_.seek_to_end&&source_->pop(frame,timeout)){frame.index+=base_;return true;}
        if(source_->finished()&&loop()){
            base_=produced();spec_.output_frame_base=base_;spec_.start=spec_.clip_start=spec_.seek_position=0;spec_.video_start_pts=-1;
            spec_.seek_to_end=false;
            open();source_->start();
        }
        return false;
    }
    bool finished()const{return source_->finished()&&(!spec_.seek_to_end||end_delivered_||last_.video.empty())&&!loop();}
    std::uint64_t produced()const{return spec_.seek_to_end?std::uint64_t(end_delivered_):base_+source_->produced();}
    void cancel(){cancelled_=true;source_->cancel();}
private:
    bool loop()const{return !cancelled_&&produced()>0&&info_.still&&repeat_&&repeat_()&&!(cancel_&&cancel_());}
    void open(){source_=std::make_unique<MediaSource>(file_,spec_,cancel_);}
    std::string file_;MediaSpec spec_;std::function<bool()> cancel_,repeat_;
    std::unique_ptr<MediaSource> source_;MediaInfo info_;std::uint64_t base_=0;bool cancelled_=false;
    MediaFrame last_;
    bool end_delivered_=false;
};
}
