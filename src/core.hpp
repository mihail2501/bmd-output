#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <functional>

namespace bmd {
extern const char* const version;
inline constexpr int virtual_device_index=-2;
enum class Command { Help, Version, Devices, Modes, Test, Play, Inspect };
enum class Pattern { Bars, Ramp, Grid, Black };
enum class Matrix { BT601, BT709 };
struct Options {
    Command command = Command::Help;
    int device = -1;
    std::string connection = "current";
    std::uint32_t mode = 0;
    bool has_mode = false;
    bool all = false;
    Pattern pattern = Pattern::Bars;
    unsigned seconds = 10;
    unsigned preroll = 6;
    std::string file;
    std::string aspect = "auto";
    bool audio = true;
    std::string settings_json;
    std::function<bool()> cancel;
    std::function<bool()> repeat_still;
    std::function<int()> master_volume_db;
    std::function<void(double,double)> timeline;
    std::function<void(const unsigned char*,int,int,int,double,double)> preview;
};
Options parse_args(const std::vector<std::string>& args);
std::uint32_t parse_mode(const std::string& text);
std::string mode_code(std::uint32_t mode);
std::string hex32(std::uint32_t value);
std::string fps_text(std::int64_t duration, std::int64_t timescale);
const char* pattern_name(Pattern pattern);
// Positive, exact integer arithmetic; never uses a floating-point frame clock.
std::int64_t frame_time(std::uint64_t index, std::int64_t duration);
std::uint64_t frame_count(unsigned seconds, std::int64_t duration, std::int64_t timescale);
std::int64_t audio_boundary(std::uint64_t frame, std::int64_t duration, std::int64_t timescale);
// Bounded schedule containing content frames followed by copies of the final
// image. Some output pipelines retain the final queued frame until another
// frame is available. The tail keeps the queue alive while content completes.
// Callers serialize access; commit() follows a successful device submission.
class FrameSchedule {
public:
    FrameSchedule(std::uint64_t target_frames, unsigned tail_frames, std::int64_t duration);
    bool has_next() const noexcept { return next_ < limit_; }
    std::int64_t next_timestamp() const;
    void commit();
    std::uint64_t target_frames() const noexcept { return target_; }
    std::uint64_t limit() const noexcept { return limit_; }
    std::uint64_t scheduled() const noexcept { return next_; }
    std::uint64_t tail_scheduled() const noexcept { return next_>target_ ? next_-target_ : 0; }
private:
    std::uint64_t target_, limit_, next_=0;
    std::int64_t duration_;
};
void fill_uyvy(std::uint8_t* dst, std::size_t stride, int width, int height,
               Pattern pattern, Matrix matrix);
const char* help_text();
}
