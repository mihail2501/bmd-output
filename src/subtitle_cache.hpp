#pragma once
#include "media.hpp"
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
struct AVFormatContext;
struct AVPacket;
namespace bmd {
// Immutable published snapshot. Only small codec headers stay in memory;
// source packets and attached font bytes live in this session's disk cache.
struct SubtitleCacheData {
    std::shared_ptr<AVFormatContext> format;
    std::map<int,std::string> packets,fonts;
};
std::string subtitle_cache_query(const std::string& request);
std::shared_ptr<const SubtitleCacheData> subtitle_cache_wait(const std::string& file,const std::set<int>& tracks,
    std::function<bool()> cancel={},std::function<void(bool)> preparing={});
bool read_subtitle_cache_packet(std::ifstream& input,AVPacket* packet,int stream);
// Detect the actual demuxer; a subtitle-only container is still a container.
bool subtitle_source_is_text(const std::string& file,std::function<bool()> cancel={});
void prepare_cached_subtitles(const std::string& file,const MediaSpec& spec,std::function<bool()> cancel={},std::function<void(bool)> preparing={});
void subtitle_cache_shutdown();
}
