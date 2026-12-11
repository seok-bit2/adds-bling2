// The look: frequency-separated skin smoothing, tone evening, under-eye lift,
// lip colour, highlight glow and soft-mist diffusion. Every radius is relative to
// the face width, so a close-up and a wide shot, HD and 4K, get the same look.
//
// Speed: skin work runs only in a box around the faces at full resolution; the
// frame-wide glow/mist runs at reduced resolution and is upsampled.
#include "bling.h"
#include "imageops.h"
#include "landmark_groups.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bling {

namespace {

// BLING_PROFILE=1 prints per-stage timings to stderr.
struct Prof {
    bool on = std::getenv("BLING_PROFILE") != nullptr;
    std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
    void mark(const char* what) {
        if (!on) return;
        auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "  %-10s %6.1f ms\n", what, std::chrono::duration<double, std::milli>(now - t).count());
        t = now;
    }
};

struct LookParams { float smooth, texture, even, redness, lift, undereye, glow, diffuse; };

LookParams paramsFor(Look l) {
    switch (l) {
        case Look::Natural:   return {.55f, .85f, .35f, .25f, .25f, .35f, .15f, .06f};
        case Look::Bright:    return {.70f, .70f, .60f, .40f, .60f, .55f, .30f, .10f};
        case Look::Men:       return {.55f, .85f, .30f, .20f, .15f, .45f, .10f, .04f};
        case Look::Broadcast:
        default:              return {.70f, .70f, .55f, .30f, .35f, .60f, .45f, .12f};
    }
}

struct Box { int x0, y0, x1, y1; int w() const { return x1 - x0; } int h() const { return y1 - y0; } };

// Points of one landmark group, in ROI pixel coordinates.
std::vector<Pt> groupPts(const Face& f, const std::vector<int>& idx, int W, int H, const Box& r, float ds) {
    std::vector<Pt> out;
    out.reserve(idx.size());
    for (int i : idx) out.push_back({(f.pts[i * 2] * W - r.x0) / ds, (f.pts[i * 2 + 1] * H - r.y0) / ds});
    return out;
}

float faceWidthPx(const Face& f, int W) {
    float mn = 1e9f, mx = -1e9f;
    for (int i : kFaceOval) { mn = std::min(mn, f.pts[i * 2]); mx = std::max(mx, f.pts[i * 2]); }
    return (mx - mn) * W;
}

inline float bilinear(const Plane& p, float x, float y) {
    x = std::clamp(x, 0.f, float(p.w - 1));
    y = std::clamp(y, 0.f, float(p.h - 1));
    int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, p.w - 1), y1 = std::min(y0 + 1, p.h - 1);
    float fx = x - x0, fy = y - y0;
    return (p.at(x0, y0) * (1 - fx) + p.at(x1, y0) * fx) * (1 - fy) + (p.at(x0, y1) * (1 - fx) + p.at(x1, y1) * fx) * fy;
}

}  // namespace

Plane skinPlane(const FrameAnalysis& fa) {
    Plane p(kSkinGrid, kSkinGrid);
    if (fa.skin.size() != size_t(kSkinGrid) * kSkinGrid) return p;
    for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = fa.skin[i] / 255.f;
    return p;
}

void storeSkin(FrameAnalysis& fa, const Plane& prob) {
    Plane g = resizePlane(prob, kSkinGrid, kSkinGrid);
    fa.skin.resize(g.v.size());
    for (size_t i = 0; i < g.v.size(); ++i) fa.skin[i] = uint8_t(std::clamp(g.v[i], 0.f, 1.f) * 255.f + .5f);
}

void retouch(Image& img, const FrameAnalysis& fa, const Settings& s) {
    if (fa.faces.empty() || img.w < 16 || img.h < 16) return;
    const Plane skinGrid = skinPlane(fa);
    const float G = float(kSkinGrid);
    const int W = img.w, H = img.h;
    Prof prof;
    const LookParams base = paramsFor(s.look);
    const float k = std::clamp(s.amount, 0.f, 1.5f);
    LookParams P{base.smooth * k, base.texture, base.even * k, base.redness * k, base.lift * k,
                 base.undereye * k, base.glow * k, base.diffuse * k};
    P.smooth = std::min(P.smooth, .95f);

    // ---- region of interest: faces plus neck ----
    float F = 0;
    Box roi{W, H, 0, 0};
    for (const auto& f : fa.faces) {
        float fw = faceWidthPx(f, W);
        F = std::max(F, fw);
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
        for (int i = 0; i < kNumLandmarks; ++i) {
            mnx = std::min(mnx, f.pts[i * 2] * W); mxx = std::max(mxx, f.pts[i * 2] * W);
            mny = std::min(mny, f.pts[i * 2 + 1] * H); mxy = std::max(mxy, f.pts[i * 2 + 1] * H);
        }
        roi.x0 = std::min(roi.x0, int(mnx - .6f * fw)); roi.x1 = std::max(roi.x1, int(mxx + .6f * fw));
        roi.y0 = std::min(roi.y0, int(mny - .6f * fw)); roi.y1 = std::max(roi.y1, int(mxy + .9f * fw));
    }
    roi.x0 = std::clamp(roi.x0, 0, W); roi.x1 = std::clamp(roi.x1, 0, W);
    roi.y0 = std::clamp(roi.y0, 0, H); roi.y1 = std::clamp(roi.y1, 0, H);
    if (roi.w() < 8 || roi.h() < 8 || F < 8) return;
    // Big faces are processed at reduced resolution (face ~320 px wide); only the
    // smooth correction is upsampled back, so the frame's own fine grain stays intact.
    const float ds = std::max(1.f, F / 320.f);
    const float Fw = F / ds;
    const int rw = std::max(8, int(roi.w() / ds)), rh = std::max(8, int(roi.h() / ds));
    const size_t n = size_t(rw) * rh;
    Image work;
    {
        Image region(roi.w(), roi.h());
        for (int y = 0; y < roi.h(); ++y)
            std::copy_n(img.at(roi.x0, roi.y0 + y), size_t(roi.w()) * 3, region.at(0, y));
        work = ds > 1.f ? resizeArea(region, rw, rh) : region;
    }
    const Image workIn = work;
    // write the processed ROI back: direct copy at 1:1, otherwise add the upsampled correction
    auto writeBack = [&]() {
        if (ds <= 1.f) {
            for (int y = 0; y < rh; ++y) std::copy_n(work.at(0, y), size_t(rw) * 3, img.at(roi.x0, roi.y0 + y));
            return;
        }
        Plane d[3];
        for (int c = 0; c < 3; ++c) {
            d[c] = Plane(rw, rh);
            for (size_t i = 0; i < n; ++i) d[c].v[i] = work.px[i * 3 + c] - workIn.px[i * 3 + c];
        }
        const float sx = float(rw) / roi.w(), sy = float(rh) / roi.h();
        parallelFor(roi.h(), [&](int y) {
            for (int x = 0; x < roi.w(); ++x) {
                float* p = img.at(roi.x0 + x, roi.y0 + y);
                const float xx = (x + .5f) * sx - .5f, yy = (y + .5f) * sy - .5f;
                for (int c = 0; c < 3; ++c) p[c] = std::clamp(p[c] + bilinear(d[c], xx, yy), 0.f, 1.f);
            }
        });
    };

    prof.mark("setup");
    // ---- Lab planes of the ROI ----
    Plane L(rw, rh), A(rw, rh), B(rw, rh), gray(rw, rh);
    parallelFor(rh, [&](int y) {
        for (int x = 0; x < rw; ++x) {
            const float* p = work.at(x, y);
            float l, a, b;
            rgbToLab(p, l, a, b);
            L.at(x, y) = l / 100.f; A.at(x, y) = a; B.at(x, y) = b;
            gray.at(x, y) = .299f * p[0] + .587f * p[1] + .114f * p[2];
        }
    });

    prof.mark("lab");
    // ---- masks ----
    Plane skin(rw, rh);
    for (int y = 0; y < rh; ++y)
        for (int x = 0; x < rw; ++x)
            skin.at(x, y) = bilinear(skinGrid, (roi.x0 + (x + .5f) * ds) * G / W - .5f, (roi.y0 + (y + .5f) * ds) * G / H - .5f);
    skin = guidedFilter(gray, skin, int(Fw * .02f), 1e-3f);
    for (auto& v : skin.v) v = std::clamp(v, 0.f, 1.f);

    prof.mark("skinmask");
    // Areas are rasterized straight into their masks; "grown" outlines are the
    // polygons pushed outward from their centre (cheap stand-in for a dilation).
    Plane protect(rw, rh), under(rw, rh), eyes(rw, rh), lips(rw, rh), scratch(rw, rh);
    auto expand = [](std::vector<Pt> p, float g) {
        float cx = 0, cy = 0;
        for (auto& q : p) { cx += q.x; cy += q.y; }
        cx /= p.size(); cy /= p.size();
        for (auto& q : p) {
            float dx = q.x - cx, dy = q.y - cy, d = std::max(1e-3f, std::hypot(dx, dy));
            q.x += dx / d * g; q.y += dy / d * g;
        }
        return p;
    };
    for (const auto& f : fa.faces) {
        const float fw = faceWidthPx(f, W) / ds;
        const float grow = std::max(1.f, fw * .012f);
        for (const auto* grp : {&kLeftEye, &kRightEye}) {
            auto e = convexHull(groupPts(f, *grp, W, H, roi, ds));
            fillPolygon(eyes, e, 1.f);
            fillPolygon(protect, expand(e, grow), 1.f);
            float x0 = 1e9f, x1 = -1e9f, yb = -1e9f;
            for (auto& q : e) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); yb = std::max(yb, q.y); }
            const float ew = x1 - x0;
            fillEllipse(under, (x0 + x1) / 2, yb + ew * .18f, ew * .5f, ew * .22f, 1.f);
        }
        for (const auto* grp : {&kLeftBrow, &kRightBrow})
            fillPolygon(protect, expand(convexHull(groupPts(f, *grp, W, H, roi, ds)), grow), 1.f);
        {   // lips: the ring between the outer and inner contour (teeth stay untouched)
            auto outer = groupPts(f, kLipOuter, W, H, roi, ds);
            fillPolygon(lips, outer, 1.f);
            fillPolygon(lips, groupPts(f, kLipInner, W, H, roi, ds), 0.f);
            fillPolygon(protect, expand(outer, grow), 1.f);
        }
        {   // nostrils: darkest 12% of the nose area
            auto nose = convexHull(groupPts(f, kNose, W, H, roi, ds));
            fillPolygon(scratch, nose, 1.f);
            int bx0 = rw, by0 = rh, bx1 = 0, by1 = 0;
            for (auto& q : nose) {
                bx0 = std::min(bx0, std::max(0, int(q.x))); bx1 = std::max(bx1, std::min(rw - 1, int(q.x) + 1));
                by0 = std::min(by0, std::max(0, int(q.y))); by1 = std::max(by1, std::min(rh - 1, int(q.y) + 1));
            }
            std::vector<float> vals;
            for (int y = by0; y <= by1; ++y)
                for (int x = bx0; x <= bx1; ++x) if (scratch.at(x, y) > 0) vals.push_back(gray.at(x, y));
            if (!vals.empty()) {
                auto mid = vals.begin() + vals.size() * 12 / 100;
                std::nth_element(vals.begin(), mid, vals.end());
                const float thr = *mid;
                for (int y = by0; y <= by1; ++y)
                    for (int x = bx0; x <= bx1; ++x)
                        if (scratch.at(x, y) > 0 && gray.at(x, y) < thr) protect.at(x, y) = 1.f;
            }
            for (int y = by0; y <= by1; ++y)
                for (int x = bx0; x <= bx1; ++x) scratch.at(x, y) = 0.f;
        }
    }
    gaussBlur(protect, Fw * .008f);
    for (size_t i = 0; i < n; ++i) under.v[i] *= 1.f - protect.v[i];
    gaussBlur(under, Fw * .03f);
    for (size_t i = 0; i < n; ++i) { under.v[i] *= 1.f - protect.v[i]; skin.v[i] *= 1.f - protect.v[i]; }
    gaussBlur(lips, Fw * .006f);
    gaussBlur(eyes, Fw * .01f);

    prof.mark("facemasks");
    if (s.showMask) {
        for (int y = 0; y < rh; ++y)
            for (int x = 0; x < rw; ++x) {
                float* p = work.at(x, y);
                size_t i = size_t(y) * rw + x;
                p[0] = std::min(1.f, p[0] * .35f + under.v[i] * .8f + lips.v[i] * .85f);
                p[1] = std::min(1.f, p[1] * .35f + skin.v[i] * .65f);
                p[2] = std::min(1.f, p[2] * .35f + lips.v[i] * .85f);
            }
        writeBack();
        return;
    }

    // ---- 1) frequency separation on lightness ----
    Plane baseL = guidedFilter(L, L, int(Fw * .035f), .035f * .035f);
    Plane lowFine = L;
    gaussBlur(lowFine, Fw * .0035f);
    Plane Ls(rw, rh);
    for (size_t i = 0; i < n; ++i) {
        float fine = L.v[i] - lowFine.v[i];
        float mid = lowFine.v[i] - baseL.v[i];
        float dark = std::min(mid, 0.f) * .35f;
        Ls.v[i] = baseL.v[i] + fine * P.texture + mid * (1 - P.smooth) - dark * P.smooth;
    }
    prof.mark("freqsep");
    // ---- 2) under-eye shadow lifted toward the cheek level ----
    if (P.undereye > 0) {
        Plane cheek = L, lsBlur = Ls;
        gaussBlur(cheek, Fw * .08f);
        gaussBlur(lsBlur, Fw * .01f);
        for (size_t i = 0; i < n; ++i)
            Ls.v[i] += std::max(cheek.v[i] - lsBlur.v[i], 0.f) * P.undereye * under.v[i];
    }
    // ---- 3) gentle brightness lift + blend through the skin mask ----
    for (size_t i = 0; i < n; ++i) {
        float v = Ls.v[i];
        v += P.lift * .10f * (1 - v) * (.4f + v);
        L.v[i] += (v - L.v[i]) * skin.v[i];
    }
    prof.mark("undereye+lift");
    // ---- 4) tone: even out blotches, reduce redness ----
    {
        std::vector<float> av;
        for (size_t i = 0; i < n; i += 3) if (skin.v[i] > .5f) av.push_back(A.v[i]);
        if (!av.empty()) {
            auto mid = av.begin() + av.size() / 2;
            std::nth_element(av.begin(), mid, av.end());
            const float aMed = *mid;
            Plane Ab = A, Bb = B;
            gaussBlur(Ab, Fw * .06f);
            gaussBlur(Bb, Fw * .06f);
            for (size_t i = 0; i < n; ++i) {
                float ae = A.v[i] + (Ab.v[i] - A.v[i]) * P.even;
                float be = B.v[i] + (Bb.v[i] - B.v[i]) * P.even;
                ae -= std::max(ae - aMed, 0.f) * P.redness * .8f + P.redness * .5f;
                A.v[i] += (ae - A.v[i]) * skin.v[i];
                B.v[i] += (be - B.v[i]) * skin.v[i];
            }
        }
    }
    prof.mark("tone");
    // ---- 4b) lip colour: move the lips' own colour toward the chosen one; shading is kept ----
    if (s.lipOn && s.lipAmount > 0) {
        const float kl = std::clamp(s.lipAmount, 0.f, 1.f);
        float tL, ta, tb;
        rgbToLab(s.lipRGB, tL, ta, tb);
        const float tHue = std::atan2(tb, ta), tChroma = std::hypot(ta, tb);
        double lsum = 0, wsum = 0;
        for (size_t i = 0; i < n; ++i) { lsum += L.v[i] * lips.v[i]; wsum += lips.v[i]; }
        const float lipMeanL = wsum > 0 ? float(lsum / wsum) : .5f;
        for (size_t i = 0; i < n; ++i) {
            const float m = lips.v[i];
            if (m <= 0.001f) continue;
            float chroma = std::hypot(A.v[i], B.v[i]), hue = std::atan2(B.v[i], A.v[i]);
            float d = std::atan2(std::sin(tHue - hue), std::cos(tHue - hue));
            hue += d * kl * .75f;
            chroma += (std::max(tChroma, chroma * 1.2f) - chroma) * kl * .7f + 3.f * kl;
            A.v[i] += (chroma * std::cos(hue) - A.v[i]) * m;
            B.v[i] += (chroma * std::sin(hue) - B.v[i]) * m;
            L.v[i] += (tL / 100.f - lipMeanL) * kl * .25f * m;
        }
    }
    prof.mark("lip");
    // ---- back to RGB, plus a touch of eye clarity ----
    const bool clarity = k > 0;
    parallelFor(rh, [&](int y) {
        for (int x = 0; x < rw; ++x) {
            size_t i = size_t(y) * rw + x;
            labToRgb(std::clamp(L.v[i], 0.f, 1.f) * 100.f, A.v[i], B.v[i], work.at(x, y));
        }
    });
    prof.mark("torgb");
    if (clarity) {
        int bx0 = rw, by0 = rh, bx1 = -1, by1 = -1;
        for (int y = 0; y < rh; ++y)
            for (int x = 0; x < rw; ++x)
                if (eyes.at(x, y) > .001f) { bx0 = std::min(bx0, x); bx1 = std::max(bx1, x); by0 = std::min(by0, y); by1 = std::max(by1, y); }
        if (bx1 >= bx0) {
            const int pad = int(Fw * .02f) + 2;
            bx0 = std::max(0, bx0 - pad); by0 = std::max(0, by0 - pad);
            bx1 = std::min(rw - 1, bx1 + pad); by1 = std::min(rh - 1, by1 + pad);
            const int cw = bx1 - bx0 + 1, chh = by1 - by0 + 1;
            const float ke = .6f * std::min(1.f, k);
            Plane det[3];
            for (int c = 0; c < 3; ++c) {
                det[c] = Plane(cw, chh);
                for (int y = 0; y < chh; ++y)
                    for (int x = 0; x < cw; ++x) det[c].at(x, y) = work.at(bx0 + x, by0 + y)[c];
                Plane blur = det[c];
                gaussBlur(blur, Fw * .006f);
                for (size_t i = 0; i < det[c].v.size(); ++i) det[c].v[i] -= blur.v[i];
            }
            for (int y = 0; y < chh; ++y)
                for (int x = 0; x < cw; ++x) {
                    const float e = eyes.at(bx0 + x, by0 + y);
                    if (e < .001f) continue;
                    float* p = work.at(bx0 + x, by0 + y);
                    for (int c = 0; c < 3; ++c) p[c] = std::clamp(p[c] + det[c].at(x, y) * ke * e, 0.f, 1.f);
                }
        }
    }
    prof.mark("clarity");
    writeBack();
    prof.mark("writeback");

    // ---- 5) glow + soft mist, computed at reduced resolution ----
    if (P.glow <= 0 && P.diffuse <= 0) return;
    const int q = std::max(1, std::min(8, int(F / 60.f)));  // keeps blur radii a few px at low res
    const int sw = std::max(4, W / q), sh = std::max(4, H / q);
    Image small = resizeArea(img, sw, sh);
    const float Fs = F * sw / W;
    Plane skinS = resizePlane(skinGrid, sw, sh);
    gaussBlur(skinS, Fs * .03f);
    Plane bloom[3];
    for (int c = 0; c < 3; ++c) bloom[c] = Plane(sw, sh);
    for (int i = 0; i < sw * sh; ++i) {
        const float* p = &small.px[size_t(i) * 3];
        float luma = .2126f * p[0] + .7152f * p[1] + .0722f * p[2];
        float hl = std::clamp((luma - .55f) / .45f, 0.f, 1.f);
        for (int c = 0; c < 3; ++c) bloom[c].v[i] = hl * p[c];
    }
    Plane mist[3];
    for (int c = 0; c < 3; ++c) {
        gaussBlur(bloom[c], Fs * .06f);
        for (int i = 0; i < sw * sh; ++i) {
            bloom[c].v[i] *= (.35f + .65f * skinS.v[i]) * P.glow;
            float& v = small.px[size_t(i) * 3 + c];
            v = 1 - (1 - v) * (1 - bloom[c].v[i]);
        }
        mist[c] = Plane(sw, sh);
        for (int i = 0; i < sw * sh; ++i) mist[c].v[i] = small.px[size_t(i) * 3 + c];
        gaussBlur(mist[c], Fs * .05f);
    }
    prof.mark("glow-low");
    // Upsample the two low-res layers row by row: vertical lerp into a short row,
    // then horizontal lerp with precomputed indices. v = screen(p, bloom); v += mist*(1-v)*diffuse
    for (int c = 0; c < 3; ++c) for (auto& v : mist[c].v) v *= P.diffuse;
    const float sx = float(sw) / W, sy = float(sh) / H;
    std::vector<int> xi(W);
    std::vector<float> xf(W);
    for (int x = 0; x < W; ++x) {
        float xx = std::clamp((x + .5f) * sx - .5f, 0.f, float(sw - 1));
        xi[x] = std::min(int(xx), sw - 2 < 0 ? 0 : sw - 2);
        xf[x] = xx - xi[x];
    }
    parallelFor(H, [&](int y) {
        const float yy = std::clamp((y + .5f) * sy - .5f, 0.f, float(sh - 1));
        const int y0 = int(yy), y1 = std::min(y0 + 1, sh - 1);
        const float fy = yy - y0;
        std::vector<float> rowB(size_t(sw) * 3), rowM(size_t(sw) * 3);
        for (int c = 0; c < 3; ++c)
            for (int x = 0; x < sw; ++x) {
                rowB[x * 3 + c] = bloom[c].at(x, y0) * (1 - fy) + bloom[c].at(x, y1) * fy;
                rowM[x * 3 + c] = mist[c].at(x, y0) * (1 - fy) + mist[c].at(x, y1) * fy;
            }
        float* p = img.at(0, y);
        for (int x = 0; x < W; ++x, p += 3) {
            const int i0 = xi[x] * 3, i1 = std::min(xi[x] + 1, sw - 1) * 3;
            const float f = xf[x];
            for (int c = 0; c < 3; ++c) {
                const float bl = rowB[i0 + c] + (rowB[i1 + c] - rowB[i0 + c]) * f;
                const float m = rowM[i0 + c] + (rowM[i1 + c] - rowM[i0 + c]) * f;
                float v = 1 - (1 - p[c]) * (1 - bl);
                v += m * (1 - v);
                p[c] = std::clamp(v, 0.f, 1.f);
            }
        }
    });
    prof.mark("glow-full");
}

FrameAnalysis smoothTemporal(const FrameAnalysis& center, const std::vector<const FrameAnalysis*>& neighbors,
                             const std::vector<float>& weights) {
    FrameAnalysis out = center;
    for (size_t fi = 0; fi < center.faces.size(); ++fi) {
        const Face& c = center.faces[fi];
        float cx = 0, cy = 0, mn = 1e9f, mx = -1e9f;
        for (int i = 0; i < kNumLandmarks; ++i) { cx += c.pts[i * 2]; cy += c.pts[i * 2 + 1]; }
        cx /= kNumLandmarks; cy /= kNumLandmarks;
        for (int i : kFaceOval) { mn = std::min(mn, c.pts[i * 2]); mx = std::max(mx, c.pts[i * 2]); }
        const float fw = std::max(mx - mn, 1e-4f), sigma = fw * .02f;
        std::array<double, kNumLandmarks * 2> acc{};
        std::array<double, kNumLandmarks> wsum{};
        for (int i = 0; i < kNumLandmarks; ++i) { acc[i * 2] = c.pts[i * 2]; acc[i * 2 + 1] = c.pts[i * 2 + 1]; wsum[i] = 1; }
        for (size_t ni = 0; ni < neighbors.size(); ++ni) {
            if (!neighbors[ni]) continue;
            const Face* best = nullptr;
            float bestD = fw * .5f;
            for (const auto& f : neighbors[ni]->faces) {
                float fx = 0, fy = 0;
                for (int i = 0; i < kNumLandmarks; ++i) { fx += f.pts[i * 2]; fy += f.pts[i * 2 + 1]; }
                float d = std::hypot(fx / kNumLandmarks - cx, fy / kNumLandmarks - cy);
                if (d < bestD) { bestD = d; best = &f; }
            }
            if (!best) continue;
            for (int i = 0; i < kNumLandmarks; ++i) {
                float dx = best->pts[i * 2] - c.pts[i * 2], dy = best->pts[i * 2 + 1] - c.pts[i * 2 + 1];
                float w = weights[ni] * std::exp(-(dx * dx + dy * dy) / (sigma * sigma));
                acc[i * 2] += best->pts[i * 2] * w; acc[i * 2 + 1] += best->pts[i * 2 + 1] * w; wsum[i] += w;
            }
        }
        for (int i = 0; i < kNumLandmarks; ++i) {
            out.faces[fi].pts[i * 2] = float(acc[i * 2] / wsum[i]);
            out.faces[fi].pts[i * 2 + 1] = float(acc[i * 2 + 1] / wsum[i]);
        }
    }
    return out;
}

}  // namespace bling
