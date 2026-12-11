// Round-trip check for the analysis cache file and temporal smoothing.
#include "cache.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAILED: %s\n", #x); std::exit(1); } } while (0)
#include <filesystem>

int main() {
    const std::string dir = std::filesystem::temp_directory_path() / "bling_cache_test";
    std::filesystem::remove_all(dir);
    {
        bling::AnalysisCache c(dir);
        for (int f = 0; f < 5; ++f) {
            bling::FrameAnalysis fa;
            fa.faces.resize(1);
            for (int i = 0; i < bling::kNumLandmarks; ++i) {
                fa.faces[0].pts[i * 2] = .3f + .2f * (i % 50) / 50.f + (f == 2 ? .002f : 0.f);  // frame 2 jitters
                fa.faces[0].pts[i * 2 + 1] = .3f + .2f * (i / 50) / 10.f;
            }
            fa.skin.assign(bling::kSkinGrid * bling::kSkinGrid, uint8_t(f * 10));
            c.put(7, f * 40000, fa);
        }
    }
    bling::AnalysisCache c2(dir);  // fresh instance: reads the file
    CHECK(c2.count(7) == 5);
    bling::FrameAnalysis raw, sm;
    CHECK(c2.get(7, 80000, raw) && raw.skin[0] == 20);
    CHECK(c2.getSmoothed(7, 80000, 40000, 2, sm));
    const float jitter = raw.faces[0].pts[0] - .3f, after = sm.faces[0].pts[0] - .3f;
    std::printf("cache ok: 5 frames; jitter %.4f -> %.4f after smoothing\n", jitter, after);
    CHECK(after < jitter * .6f);
    std::filesystem::remove_all(dir);
    return 0;
}
