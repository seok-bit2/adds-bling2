// ADD'S Bling 2 — retouch core. No Adobe dependency: the Premiere effect and the
// command-line test tool both call into this.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bling {

// Single-channel float image.
struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane() = default;
    Plane(int w_, int h_, float fill = 0.f) : w(w_), h(h_), v(size_t(w_) * h_, fill) {}
    float& at(int x, int y) { return v[size_t(y) * w + x]; }
    float at(int x, int y) const { return v[size_t(y) * w + x]; }
};

// Interleaved RGB float image, sRGB-encoded values in 0..1.
struct Image {
    int w = 0, h = 0;
    std::vector<float> px;
    Image() = default;
    Image(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * h_ * 3, 0.f) {}
    float* at(int x, int y) { return &px[(size_t(y) * w + x) * 3]; }
    const float* at(int x, int y) const { return &px[(size_t(y) * w + x) * 3]; }
};

constexpr int kNumLandmarks = 478;

// One face: 478 landmark positions normalized to the frame (0..1 in x and y).
struct Face {
    std::array<float, kNumLandmarks * 2> pts{};
};

// What the analysis keeps for one frame. Small on purpose: this is what goes
// into the per-clip cache file.
struct FrameAnalysis {
    std::vector<Face> faces;
    // skin probability on a kSkinGrid x kSkinGrid grid stretched over the frame, 0..255
    std::vector<uint8_t> skin;
};
constexpr int kSkinGrid = 128;

// Convert the stored skin grid back to a probability plane.
Plane skinPlane(const FrameAnalysis& fa);
// Store a skin probability plane (any size) into fa.skin.
void storeSkin(FrameAnalysis& fa, const Plane& prob);

enum class Look : int { Natural = 0, Broadcast = 1, Bright = 2, Men = 3 };

struct Settings {
    Look look = Look::Broadcast;
    float amount = 1.f;          // 0..1 overall strength (100 in the UI = recommended look)
    bool lipOn = true;
    float lipRGB[3] = {201 / 255.f, 130 / 255.f, 130 / 255.f};
    float lipAmount = .5f;       // 0..1
    bool showMask = false;       // paint the detected areas instead of retouching
};

// Runs the three ONNX models. Thread-safe: one instance may serve many render threads.
class Analyzer {
public:
    // modelDir holds face_detector.onnx, face_landmarks_detector.onnx, selfie_multiclass.onnx
    explicit Analyzer(const std::string& modelDir);
    ~Analyzer();
    // Faces + skin grid for one frame. Pass a downscaled copy (see analysisImage) for speed.
    FrameAnalysis analyze(const Image& img) const;
    FrameAnalysis analyzeFaces(const Image& img) const;
    // Skin probability (body + face skin) on the model's 256x256 grid, stretched over the frame.
    Plane skinProbability(const Image& img) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Retouch img in place using the frame's analysis (faces + skin grid).
void retouch(Image& img, const FrameAnalysis& fa, const Settings& s);

// Temporal smoothing of landmarks: blends a frame's faces with its neighbours'
// (closest face match, motion-aware weights) to remove jitter without lag on fast moves.
FrameAnalysis smoothTemporal(const FrameAnalysis& center, const std::vector<const FrameAnalysis*>& neighbors,
                             const std::vector<float>& neighborWeights);

}  // namespace bling
