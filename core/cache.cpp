#include "cache.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace bling {

namespace {
constexpr uint32_t kMagic = 0x42324C42;  // "BL2B"
}

std::string AnalysisCache::path(uint32_t clipId) const {
    return dir_ + "/" + std::to_string(clipId) + ".blingcache";
}

// File layout: repeated records [magic u32][key i64][faces u8][faces * 478*2 f32][skin 128*128 u8].
// Append-only, so a crash mid-write only loses the last record.
AnalysisCache::Clip& AnalysisCache::load(uint32_t clipId) {
    Clip& c = clips_[clipId];
    if (c.loaded) return c;
    c.loaded = true;
    FILE* f = std::fopen(path(clipId).c_str(), "rb");
    if (!f) return c;
    for (;;) {
        uint32_t magic; int64_t key; uint8_t nf;
        if (std::fread(&magic, 4, 1, f) != 1 || magic != kMagic) break;
        if (std::fread(&key, 8, 1, f) != 1 || std::fread(&nf, 1, 1, f) != 1) break;
        FrameAnalysis fa;
        fa.faces.resize(nf);
        bool ok = true;
        for (auto& face : fa.faces)
            if (std::fread(face.pts.data(), sizeof(float), face.pts.size(), f) != face.pts.size()) { ok = false; break; }
        if (!ok) break;
        fa.skin.resize(size_t(kSkinGrid) * kSkinGrid);
        if (std::fread(fa.skin.data(), 1, fa.skin.size(), f) != fa.skin.size()) break;
        c.frames[key] = std::move(fa);
    }
    std::fclose(f);
    return c;
}

bool AnalysisCache::get(uint32_t clipId, int64_t key, FrameAnalysis& out) {
    std::lock_guard<std::mutex> lk(mu_);
    Clip& c = load(clipId);
    auto it = c.frames.find(key);
    if (it == c.frames.end()) return false;
    out = it->second;
    return true;
}

void AnalysisCache::put(uint32_t clipId, int64_t key, const FrameAnalysis& fa) {
    std::lock_guard<std::mutex> lk(mu_);
    Clip& c = load(clipId);
    c.frames[key] = fa;
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    FILE* f = std::fopen(path(clipId).c_str(), "ab");
    if (!f) return;
    uint8_t nf = uint8_t(std::min<size_t>(fa.faces.size(), 255));
    std::fwrite(&kMagic, 4, 1, f);
    std::fwrite(&key, 8, 1, f);
    std::fwrite(&nf, 1, 1, f);
    for (size_t i = 0; i < nf; ++i) std::fwrite(fa.faces[i].pts.data(), sizeof(float), fa.faces[i].pts.size(), f);
    std::vector<uint8_t> skin = fa.skin;
    skin.resize(size_t(kSkinGrid) * kSkinGrid, 0);
    std::fwrite(skin.data(), 1, skin.size(), f);
    std::fclose(f);
}

bool AnalysisCache::getSmoothed(uint32_t clipId, int64_t key, int64_t step, int radius, FrameAnalysis& out) {
    std::vector<FrameAnalysis> nb;
    std::vector<float> w;
    FrameAnalysis center;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Clip& c = load(clipId);
        auto it = c.frames.find(key);
        if (it == c.frames.end()) return false;
        center = it->second;
        for (int d = -radius; d <= radius; ++d) {
            if (d == 0) continue;
            // tolerate small time rounding differences between renders
            auto jt = c.frames.lower_bound(key + d * step - step / 4);
            if (jt == c.frames.end() || jt->first > key + d * step + step / 4) continue;
            nb.push_back(jt->second);
            w.push_back(std::exp(-.5f * d * d / (radius * radius * .5f)));
        }
    }
    std::vector<const FrameAnalysis*> ptrs;
    for (auto& f : nb) ptrs.push_back(&f);
    out = smoothTemporal(center, ptrs, w);
    return true;
}

size_t AnalysisCache::count(uint32_t clipId) {
    std::lock_guard<std::mutex> lk(mu_);
    return load(clipId).frames.size();
}

}  // namespace bling
