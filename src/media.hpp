#pragma once
#include <cstdint>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "wss.hpp"
#include "trim_edit.hpp"

namespace bmd {
inline constexpr int min_volume_db=-96;
inline constexpr int max_item_volume_db=12;
enum class Scan { Progressive, TFF, BFF };
enum class InterlaceFilter { Simple, Linear, Complex, LinearAlt, Lanczos };
struct StaticImageCache;
std::shared_ptr<StaticImageCache> make_static_image_cache();
struct SubtitleSpec {
    int stream=-2; // -2 off, -1 first supported, >=0 absolute stream index
    std::string file,font="Arial",encoding; // Empty file: video container
    int size=48;double delay=0,time_shift=0;bool bold=false,ass=false;
};
struct MediaSpec {
    WssSettings wss;
    std::array<SubtitleSpec,2> subtitles;
    int subtitle_sar_num=0,subtitle_sar_den=1; // Physical SD aspect, independent of None

    int width=720,height=576;
    int sd_active_pixels=720;
    std::int64_t duration=1000,timescale=25000;
    int sar_num=16,sar_den=15;
    Scan scan=Scan::TFF;
    InterlaceFilter interlace_filter=InterlaceFilter::Simple;
    unsigned seconds=0,queue_frames=24;
    std::uint64_t output_frame_base=0; // Continuous device PCM phase across still cycles.
    bool audio=true;
    bool hold_last=true,still=false,extend_video=false,still_alpha=false,still_alpha_high=false;
    double still_seconds=10,presentation_seconds=-1;
    std::shared_ptr<StaticImageCache> static_cache;
    double start=0,end=0,audio_delay=0;
    double audio_volume_db=0;
    bool track_replaygain=false;
    std::function<int()> master_volume_db;
    double seek_position=0;
    bool seek_to_end=false;
    bool timeline_only=false;
    double clip_start=0; // Video Trim From before applying the absolute seek.
    std::int64_t video_start_pts=-1; // Runtime-only aligned start in the video input time base.
    std::string audio_file; // Empty: selected stream in the video container.
    double audio_from=0,audio_to=0; // Seconds, or source samples when flagged.
    bool audio_trim_samples=false;
    int audio_stream=-1; // -1 auto, -2 silence
    int crop_left=0,crop_top=0,crop_right=0,crop_bottom=0;
    bool precise_crop=false;
    std::string frozen_deinterlace; // Runtime continuation of an already processed picture.
    bool recover_frozen=true; // A seek into an audio tail may need a short video-only decode.
    std::string logo_file;
    int logo_x=0,logo_y=0;
    std::string resize="lanczos",fit="letterbox",deinterlace="bwdif",input_scan="auto",input_dar,input_color,mixing="stereo";
};
struct MediaInfo {
    std::string video_codec,audio_codec,video_filter,telecine_pattern;
    int width=0,height=0;
    int logo_width=0,logo_height=0;
    int audio_channels=0,audio_sample_rate=0,audio_stream=-1;
    bool has_audio=false;
    bool still=false;
    double playback_seconds=0,video_seconds=0,audio_seconds=0;
    double seconds=0;
    double requested_start=0,effective_start=0,effective_clip_start=0;
};
struct MediaFrame {
    std::uint64_t index=0;
    double position=0;
    std::vector<std::uint8_t> video;
    std::vector<std::int16_t> audio; // interleaved stereo, one video-frame interval
};
struct VideoRatePlan {
    std::string telecine;
    std::int64_t input_num=0,input_den=1;
    bool source_interlaced=false,preserve_interlaced=false,top_first=true;
};
struct VideoStage {std::string id,name,detail;std::size_t offset=0;int rate_kind=0;};
std::string video_filter(const MediaSpec& spec,int source_height=0,int source_width=0,const VideoRatePlan& plan={},std::vector<VideoStage>* stages=nullptr,int source_format=-1,bool source_full_range=false);
class MediaSource {
public:
    MediaSource(const std::string& file,const MediaSpec& spec,std::function<bool()> interrupted={});
    ~MediaSource();
    MediaSource(const MediaSource&)=delete;
    MediaSource& operator=(const MediaSource&)=delete;
    const MediaInfo& info() const;
    void start();
    // false means timeout or EOF. finished() distinguishes EOF. Errors throw.
    bool pop(MediaFrame& frame,unsigned timeout_ms);
    bool finished() const;
    std::uint64_t produced() const;
    void cancel();
private:
    friend class DiagnosticSession;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
MediaInfo inspect_media(const std::string& file);
std::string media_version();
std::string probe_json(const std::string& file);
VideoTrimPoint resolve_video_trim_point(const std::string& file,double time,bool end=false,int audio_stream=-1,bool external_audio=false,std::function<bool()> cancel={});
void validate_png_logo(const std::string& file);
void validate_external_audio(const MediaSpec& spec,const std::function<bool()>& cancel={});
void validate_subtitles(const std::string& video,MediaSpec& spec,const std::function<bool()>& cancel={});
}
