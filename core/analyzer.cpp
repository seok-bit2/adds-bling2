// Face detection (BlazeFace short range), 478-point face mesh and skin segmentation
// via ONNX Runtime. Pre/post-processing mirrors MediaPipe; checked against MediaPipe's
// own output on test frames (mean landmark error ~0.5% of face width).
#include "bling.h"
#include "imageops.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace bling {

namespace {

#ifdef _WIN32
std::wstring toOrtPath(const std::string& s) { return std::wstring(s.begin(), s.end()); }
#else
std::string toOrtPath(const std::string& s) { return s; }
#endif

struct Anchor { float x, y; };

std::vector<Anchor> makeAnchors() {
    std::vector<Anchor> a;
    const int strides[2] = {8, 16}, perCell[2] = {2, 6};
    for (int l = 0; l < 2; ++l) {
        int g = 128 / strides[l];
        for (int y = 0; y < g; ++y)
            for (int x = 0; x < g; ++x)
                for (int k = 0; k < perCell[l]; ++k) a.push_back({(x + .5f) / g, (y + .5f) / g});
    }
    return a;  // 896
}

struct Detection {
    float score, cx, cy, w, h;  // normalized to the frame
    float kp[6][2];
};

float iou(const Detection& a, const Detection& b) {
    float ax0 = a.cx - a.w / 2, ax1 = a.cx + a.w / 2, ay0 = a.cy - a.h / 2, ay1 = a.cy + a.h / 2;
    float bx0 = b.cx - b.w / 2, bx1 = b.cx + b.w / 2, by0 = b.cy - b.h / 2, by1 = b.cy + b.h / 2;
    float iw = std::max(0.f, std::min(ax1, bx1) - std::max(ax0, bx0));
    float ih = std::max(0.f, std::min(ay1, by1) - std::max(ay0, by0));
    float in = iw * ih, un = a.w * a.h + b.w * b.h - in;
    return un > 0 ? in / un : 0.f;
}

// Bilinear sample of an interleaved RGB image, clamped at the border.
inline void sampleRGB(const Image& img, float x, float y, float out[3]) {
    x = std::clamp(x, 0.f, float(img.w - 1));
    y = std::clamp(y, 0.f, float(img.h - 1));
    int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, img.w - 1), y1 = std::min(y0 + 1, img.h - 1);
    float fx = x - x0, fy = y - y0;
    const float *a = img.at(x0, y0), *b = img.at(x1, y0), *c = img.at(x0, y1), *d = img.at(x1, y1);
    for (int k = 0; k < 3; ++k)
        out[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
}

}  // namespace

struct Analyzer::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "bling"};
    Ort::SessionOptions opts;
    std::unique_ptr<Ort::Session> det, lmk, seg;
    std::vector<Anchor> anchors = makeAnchors();
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

    explicit Impl(const std::string& dir) {
        opts.SetIntraOpNumThreads(2);  // render threads already run in parallel
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#if defined(__APPLE__) && defined(BLING_USE_COREML)
        // Apple Neural Engine / GPU through CoreML; ONNX Runtime falls back to CPU for any op it can't place.
        try {
            opts.AppendExecutionProvider("CoreML", {{"ModelFormat", "MLProgram"}, {"MLComputeUnits", "ALL"}});
        } catch (const Ort::Exception&) { /* CPU only */ }
#endif
        det = std::make_unique<Ort::Session>(env, toOrtPath(dir + "/face_detector.onnx").c_str(), opts);
        lmk = std::make_unique<Ort::Session>(env, toOrtPath(dir + "/face_landmarks_detector.onnx").c_str(), opts);
        seg = std::make_unique<Ort::Session>(env, toOrtPath(dir + "/selfie_multiclass.onnx").c_str(), opts);
    }

    std::vector<Ort::Value> run(Ort::Session& s, const char* in, std::vector<float>& data,
                                std::vector<int64_t> shape, std::vector<const char*> outs) const {
        Ort::Value t = Ort::Value::CreateTensor<float>(mem, data.data(), data.size(), shape.data(), shape.size());
        return s.Run(Ort::RunOptions{nullptr}, &in, &t, 1, outs.data(), outs.size());
    }

    std::vector<Detection> detect(const Image& img) const {
        const float s = 128.f / std::max(img.w, img.h);
        const int nw = std::max(1, int(std::lround(img.w * s))), nh = std::max(1, int(std::lround(img.h * s)));
        const int px = (128 - nw) / 2, py = (128 - nh) / 2;
        std::vector<float> in(128 * 128 * 3, -1.f);  // letterbox, black = -1
        Image small = resizeArea(img, nw, nh);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int k = 0; k < 3; ++k) in[((y + py) * 128 + x + px) * 3 + k] = small.at(x, y)[k] * 2.f - 1.f;
        auto out = run(*det, "input", in, {1, 128, 128, 3}, {"regressors", "classificators"});
        const float* reg = out[0].GetTensorData<float>();
        const float* cls = out[1].GetTensorData<float>();

        std::vector<Detection> cand;
        for (size_t i = 0; i < anchors.size(); ++i) {
            float logit = std::clamp(cls[i], -100.f, 100.f);
            float score = 1.f / (1.f + std::exp(-logit));
            if (score < .5f) continue;
            const float* r = reg + i * 16;
            auto ux = [&](float v) { return (v * 128.f - px) / nw; };
            auto uy = [&](float v) { return (v * 128.f - py) / nh; };
            Detection d;
            d.score = score;
            d.cx = ux(r[0] / 128.f + anchors[i].x);
            d.cy = uy(r[1] / 128.f + anchors[i].y);
            d.w = r[2] / nw;
            d.h = r[3] / nh;
            for (int k = 0; k < 6; ++k) {
                d.kp[k][0] = ux(r[4 + k * 2] / 128.f + anchors[i].x);
                d.kp[k][1] = uy(r[5 + k * 2] / 128.f + anchors[i].y);
            }
            cand.push_back(d);
        }
        // weighted non-max suppression, as MediaPipe does
        std::sort(cand.begin(), cand.end(), [](auto& a, auto& b) { return a.score > b.score; });
        std::vector<Detection> keep;
        std::vector<bool> used(cand.size(), false);
        for (size_t i = 0; i < cand.size(); ++i) {
            if (used[i]) continue;
            Detection acc{}; float wsum = 0;
            for (size_t j = i; j < cand.size(); ++j) {
                if (used[j] || iou(cand[i], cand[j]) < .3f) continue;
                used[j] = true;
                float w = cand[j].score; wsum += w;
                acc.cx += cand[j].cx * w; acc.cy += cand[j].cy * w; acc.w += cand[j].w * w; acc.h += cand[j].h * w;
                for (int k = 0; k < 6; ++k) { acc.kp[k][0] += cand[j].kp[k][0] * w; acc.kp[k][1] += cand[j].kp[k][1] * w; }
            }
            acc.cx /= wsum; acc.cy /= wsum; acc.w /= wsum; acc.h /= wsum;
            for (int k = 0; k < 6; ++k) { acc.kp[k][0] /= wsum; acc.kp[k][1] /= wsum; }
            acc.score = cand[i].score;
            keep.push_back(acc);
        }
        return keep;
    }

    bool landmarks(const Image& img, const Detection& d, Face& face) const {
        const float W = float(img.w), H = float(img.h);
        // rotate so the eyes are level (keypoint 0 / 1 are the two eyes)
        const float ang = -std::atan2(-(d.kp[1][1] - d.kp[0][1]) * H, (d.kp[1][0] - d.kp[0][0]) * W);
        const float size = std::max(d.w * W, d.h * H) * 1.5f;
        const float c = std::cos(ang), s = std::sin(ang), sc = size / 256.f;
        const float ccx = d.cx * W, ccy = d.cy * H;
        // crop pixel (u, v) -> image (x, y)
        const float a00 = c * sc, a01 = -s * sc, a10 = s * sc, a11 = c * sc;
        const float t0 = ccx - (c * 128 - s * 128) * sc, t1 = ccy - (s * 128 + c * 128) * sc;
        std::vector<float> in(256 * 256 * 3);
        for (int v = 0; v < 256; ++v)
            for (int u = 0; u < 256; ++u) {
                float rgb[3];
                sampleRGB(img, a00 * u + a01 * v + t0, a10 * u + a11 * v + t1, rgb);
                float* o = &in[(v * 256 + u) * 3];
                o[0] = rgb[0]; o[1] = rgb[1]; o[2] = rgb[2];
            }
        auto out = run(*lmk, "input_12", in, {1, 256, 256, 3}, {"Identity", "Identity_1"});
        const float* p = out[0].GetTensorData<float>();
        const float presence = out[1].GetTensorData<float>()[0];  // logit
        if (presence < 0.f) return false;
        for (int i = 0; i < kNumLandmarks; ++i) {
            float u = p[i * 3], v = p[i * 3 + 1];
            face.pts[i * 2] = (a00 * u + a01 * v + t0) / W;
            face.pts[i * 2 + 1] = (a10 * u + a11 * v + t1) / H;
        }
        return true;
    }
};

Analyzer::Analyzer(const std::string& modelDir) : impl_(std::make_unique<Impl>(modelDir)) {}
Analyzer::~Analyzer() = default;

FrameAnalysis Analyzer::analyze(const Image& img) const {
    FrameAnalysis fa = analyzeFaces(img);
    storeSkin(fa, skinProbability(img));
    return fa;
}

FrameAnalysis Analyzer::analyzeFaces(const Image& img) const {
    FrameAnalysis fa;
    for (const auto& d : impl_->detect(img)) {
        Face f;
        if (impl_->landmarks(img, d, f)) fa.faces.push_back(f);
        if (fa.faces.size() >= 6) break;
    }
    return fa;
}

Plane Analyzer::skinProbability(const Image& img) const {
    Image small = resizeArea(img, 256, 256);  // stretch, no letterbox (model card)
    std::vector<float> in(small.px);
    auto out = impl_->run(*impl_->seg, "input_29", in, {1, 256, 256, 3}, {"Identity"});
    const float* lg = out[0].GetTensorData<float>();
    Plane p(256, 256);
    for (int i = 0; i < 256 * 256; ++i) {
        const float* l = lg + i * 6;
        float m = *std::max_element(l, l + 6), e[6], sum = 0;
        for (int k = 0; k < 6; ++k) { e[k] = std::exp(l[k] - m); sum += e[k]; }
        p.v[i] = (e[2] + e[3]) / sum;  // body skin + face skin
    }
    return p;
}

}  // namespace bling
