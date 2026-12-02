#pragma once
#include "media.hpp"
namespace bmd {
// Stage IDs are open-ended; future primary-ass (before Crop), primary-srt /
// secondary-srt (after Fit), wss and line21 can add checkpoints without changing
// the table/navigation protocol. This preview describes raster data only.

struct DiagnosticRequest {std::string stage="output";double time=0;std::int64_t frame=-1;bool bob=false;};
struct DiagnosticImage {int width=0,height=0;std::vector<unsigned char> bgra,raster;std::string metadata;};
class DiagnosticSession {
public:
 DiagnosticSession(const std::string&,const MediaSpec&);~DiagnosticSession();
 DiagnosticSession(const DiagnosticSession&)=delete;DiagnosticSession& operator=(const DiagnosticSession&)=delete;
 DiagnosticImage render(const DiagnosticRequest&,std::function<bool()> cancel={});
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
