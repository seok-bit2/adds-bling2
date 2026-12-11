// Per-clip analysis cache: face landmarks for every analysed frame, kept in one
// small file per clip so playback and export only read, never re-analyse.
#pragma once
#include "bling.h"

#include <map>
#include <mutex>
#include <string>

namespace bling {

class AnalysisCache {
public:
    // dir: folder for cache files. Each clip gets <dir>/<clipId>.blingcache
    explicit AnalysisCache(std::string dir) : dir_(std::move(dir)) {}

    // Frame keys are times in microseconds of the clip's own (layer) time.
    bool get(uint32_t clipId, int64_t key, FrameAnalysis& out);
    void put(uint32_t clipId, int64_t key, const FrameAnalysis& fa);
    // Landmarks for key, smoothed with up to `radius` analysed frames on each side.
    bool getSmoothed(uint32_t clipId, int64_t key, int64_t step, int radius, FrameAnalysis& out);
    size_t count(uint32_t clipId);

private:
    struct Clip { bool loaded = false; std::map<int64_t, FrameAnalysis> frames; };
    Clip& load(uint32_t clipId);  // call with mu_ held
    std::string path(uint32_t clipId) const;
    std::string dir_;
    std::mutex mu_;
    std::map<uint32_t, Clip> clips_;
};

}  // namespace bling
