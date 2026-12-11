#include "imageops.h"

#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

namespace bling {

void parallelFor(int n, const std::function<void(int)>& body) {
    const int T = std::max(1, std::min<int>(std::thread::hardware_concurrency(), 16));
    if (n < 64 || T == 1) { for (int i = 0; i < n; ++i) body(i); return; }
    std::vector<std::thread> th;
    const int chunk = (n + T - 1) / T;
    for (int t = 0; t < T; ++t) {
        const int a = t * chunk, b = std::min(n, a + chunk);
        if (a >= b) break;
        th.emplace_back([&body, a, b] { for (int i = a; i < b; ++i) body(i); });
    }
    for (auto& t : th) t.join();
}

Image analysisImage(const Image& src, int maxSide) {
    const int m = std::max(src.w, src.h);
    if (m <= maxSide) return src;
    const float s = float(maxSide) / m;
    return resizeArea(src, std::max(1, int(src.w * s)), std::max(1, int(src.h * s)));
}

namespace {
template <class Get, class Put>
void resample1D(int nsrc, int ndst, Get get, Put put) {
    // area average when shrinking, linear when growing
    const float scale = float(nsrc) / ndst;
    if (scale >= 1.f) {
        for (int i = 0; i < ndst; ++i) {
            float a = i * scale, b = (i + 1) * scale, acc = 0, wsum = 0;
            for (int j = int(a); j < int(std::ceil(b)) && j < nsrc; ++j) {
                float w = std::min(b, float(j + 1)) - std::max(a, float(j));
                acc += get(j) * w; wsum += w;
            }
            put(i, acc / wsum);
        }
    } else {
        for (int i = 0; i < ndst; ++i) {
            float x = std::clamp((i + .5f) * scale - .5f, 0.f, float(nsrc - 1));
            int j = int(x), k = std::min(j + 1, nsrc - 1);
            float f = x - j;
            put(i, get(j) * (1 - f) + get(k) * f);
        }
    }
}
}  // namespace

Plane resizePlane(const Plane& src, int w, int h) {
    Plane tmp(w, src.h), out(w, h);
    parallelFor(src.h, [&](int y) {
        resample1D(src.w, w, [&](int x) { return src.at(x, y); }, [&](int x, float v) { tmp.at(x, y) = v; });
    });
    parallelFor(w, [&](int x) {
        resample1D(src.h, h, [&](int y) { return tmp.at(x, y); }, [&](int y, float v) { out.at(x, y) = v; });
    });
    return out;
}

Image resizeArea(const Image& src, int w, int h) {
    Image out(w, h);
    if (src.w >= w && src.h >= h) {
        // one pass over the source: average each destination pixel's source block
        const float fx = float(src.w) / w, fy = float(src.h) / h;
        std::vector<int> xs(w + 1);
        for (int x = 0; x <= w; ++x) xs[x] = std::min(src.w, int(std::lround(x * fx)));
        parallelFor(h, [&](int y) {
            const int y0 = int(std::lround(y * fy)), y1 = std::max(y0 + 1, std::min(src.h, int(std::lround((y + 1) * fy))));
            std::vector<float> acc(size_t(w) * 3, 0.f);
            for (int sy = y0; sy < y1; ++sy) {
                const float* row = src.at(0, sy);
                for (int x = 0; x < w; ++x) {
                    float r = 0, g = 0, b = 0;
                    const int a = xs[x], e = std::max(a + 1, xs[x + 1]);
                    for (int sx = a; sx < e; ++sx) { r += row[sx * 3]; g += row[sx * 3 + 1]; b += row[sx * 3 + 2]; }
                    acc[x * 3] += r; acc[x * 3 + 1] += g; acc[x * 3 + 2] += b;
                }
            }
            for (int x = 0; x < w; ++x) {
                const float inv = 1.f / float((y1 - y0) * std::max(1, xs[x + 1] - xs[x]));
                float* o = out.at(x, y);
                o[0] = acc[x * 3] * inv; o[1] = acc[x * 3 + 1] * inv; o[2] = acc[x * 3 + 2] * inv;
            }
        });
        return out;
    }
    for (int k = 0; k < 3; ++k) {
        Plane p(src.w, src.h);
        for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = src.px[i * 3 + k];
        Plane r = resizePlane(p, w, h);
        for (size_t i = 0; i < r.v.size(); ++i) out.px[i * 3 + k] = r.v[i];
    }
    return out;
}

Plane crop(const Plane& src, int x0, int y0, int w, int h) {
    Plane out(w, h);
    for (int y = 0; y < h; ++y)
        std::copy_n(&src.v[size_t(y0 + y) * src.w + x0], w, &out.v[size_t(y) * w]);
    return out;
}

void boxBlur(Plane& p, int r) {
    if (r <= 0 || p.w == 0) return;
    const float inv = 1.f / (2 * r + 1);
    auto pass = [&](int n, int count, auto get, auto put) {
        parallelFor(count, [&](int c) {
            std::vector<float> line(n);
            float acc = 0;
            for (int i = -r; i <= r; ++i) acc += get(c, std::clamp(i, 0, n - 1));
            for (int i = 0; i < n; ++i) {
                line[i] = acc * inv;
                acc += get(c, std::min(i + r + 1, n - 1)) - get(c, std::max(i - r, 0));
            }
            for (int i = 0; i < n; ++i) put(c, i, line[i]);
        });
    };
    pass(p.w, p.h, [&](int y, int x) { return p.v[size_t(y) * p.w + x]; },
         [&](int y, int x, float v) { p.v[size_t(y) * p.w + x] = v; });
    pass(p.h, p.w, [&](int x, int y) { return p.v[size_t(y) * p.w + x]; },
         [&](int x, int y, float v) { p.v[size_t(y) * p.w + x] = v; });
}

void gaussBlur(Plane& p, float sigma) {
    if (sigma < .3f || p.w == 0) return;
    if (sigma > 2.5f) {  // three box passes approximate a gaussian
        const int n = 3;
        float wIdeal = std::sqrt(12.f * sigma * sigma / n + 1);
        int wl = int(wIdeal); if (wl % 2 == 0) --wl;
        int wu = wl + 2;
        int m = int(std::lround((12 * sigma * sigma - n * wl * wl - 4 * n * wl - 3 * n) / (-4 * wl - 4)));
        for (int i = 0; i < n; ++i) boxBlur(p, ((i < m ? wl : wu) - 1) / 2);
        return;
    }
    const int r = int(std::ceil(sigma * 3));
    std::vector<float> k(2 * r + 1);
    float sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = std::exp(-.5f * i * i / (sigma * sigma));
    for (auto& x : k) x /= sum;
    Plane tmp(p.w, p.h);
    parallelFor(p.h, [&](int y) {
        for (int x = 0; x < p.w; ++x) {
            float acc = 0;
            for (int i = -r; i <= r; ++i) acc += k[i + r] * p.at(std::clamp(x + i, 0, p.w - 1), y);
            tmp.at(x, y) = acc;
        }
    });
    parallelFor(p.h, [&](int y) {
        for (int x = 0; x < p.w; ++x) {
            float acc = 0;
            for (int i = -r; i <= r; ++i) acc += k[i + r] * tmp.at(x, std::clamp(y + i, 0, p.h - 1));
            p.at(x, y) = acc;
        }
    });
}

Plane guidedFilter(const Plane& I, const Plane& p, int r, float eps) {
    r = std::max(1, r);
    const size_t n = I.v.size();
    Plane mI = I, mP = p, Ip(I.w, I.h), II(I.w, I.h);
    for (size_t i = 0; i < n; ++i) { Ip.v[i] = I.v[i] * p.v[i]; II.v[i] = I.v[i] * I.v[i]; }
    boxBlur(mI, r); boxBlur(mP, r); boxBlur(Ip, r); boxBlur(II, r);
    Plane a(I.w, I.h), b(I.w, I.h);
    for (size_t i = 0; i < n; ++i) {
        float cov = Ip.v[i] - mI.v[i] * mP.v[i], var = II.v[i] - mI.v[i] * mI.v[i];
        a.v[i] = cov / (var + eps);
        b.v[i] = mP.v[i] - a.v[i] * mI.v[i];
    }
    boxBlur(a, r); boxBlur(b, r);
    Plane q(I.w, I.h);
    for (size_t i = 0; i < n; ++i) q.v[i] = a.v[i] * I.v[i] + b.v[i];
    return q;
}

// ---- color ----
namespace {
struct GammaTables {
    static constexpr int N = 4096;
    float toLin[N + 1], toSrgb[N + 1];  // toSrgb indexed by sqrt(linear) for precision near black
    GammaTables() {
        for (int i = 0; i <= N; ++i) {
            float c = float(i) / N;
            toLin[i] = c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
            float l = c * c;
            toSrgb[i] = l <= .0031308f ? l * 12.92f : 1.055f * std::pow(l, 1 / 2.4f) - .055f;
        }
    }
    static float lookup(const float* t, float x) {
        x = std::clamp(x, 0.f, 1.f) * N;
        int i = std::min(int(x), N - 1);
        float f = x - i;
        return t[i] + (t[i + 1] - t[i]) * f;
    }
};
const GammaTables& gt() { static GammaTables t; return t; }
inline float fLab(float t) { return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.f / 116.f; }
inline float fInv(float t) { float t3 = t * t * t; return t3 > 0.008856f ? t3 : (t - 16.f / 116.f) / 7.787f; }
}  // namespace

void rgbToLab(const float* rgb, float& L, float& a, float& b) {
    const auto& g = gt();
    float r = GammaTables::lookup(g.toLin, rgb[0]), gg = GammaTables::lookup(g.toLin, rgb[1]),
          bb = GammaTables::lookup(g.toLin, rgb[2]);
    float x = (0.4124f * r + 0.3576f * gg + 0.1805f * bb) / 0.95047f;
    float y = 0.2126f * r + 0.7152f * gg + 0.0722f * bb;
    float z = (0.0193f * r + 0.1192f * gg + 0.9505f * bb) / 1.08883f;
    float fx = fLab(x), fy = fLab(y), fz = fLab(z);
    L = 116.f * fy - 16.f; a = 500.f * (fx - fy); b = 200.f * (fy - fz);
}

void labToRgb(float L, float a, float b, float* rgb) {
    const auto& g = gt();
    float fy = (L + 16.f) / 116.f, fx = fy + a / 500.f, fz = fy - b / 200.f;
    float x = fInv(fx) * 0.95047f, y = fInv(fy), z = fInv(fz) * 1.08883f;
    float lin[3] = {3.2406f * x - 1.5372f * y - 0.4986f * z, -0.9689f * x + 1.8758f * y + 0.0415f * z,
                    0.0557f * x - 0.2040f * y + 1.0570f * z};
    for (int k = 0; k < 3; ++k) rgb[k] = GammaTables::lookup(g.toSrgb, std::sqrt(std::clamp(lin[k], 0.f, 1.f)));
}

// ---- rasterizing ----
std::vector<Pt> convexHull(std::vector<Pt> p) {
    if (p.size() < 3) return p;
    std::sort(p.begin(), p.end(), [](const Pt& a, const Pt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    auto cross = [](const Pt& o, const Pt& a, const Pt& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<Pt> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) { while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k; h[k++] = p[i]; }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) { while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k; h[k++] = p[i - 1]; }
    h.resize(k - 1);
    return h;
}

void fillPolygon(Plane& p, const std::vector<Pt>& poly, float value) {
    if (poly.size() < 3) return;
    float ymin = 1e9f, ymax = -1e9f;
    for (auto& q : poly) { ymin = std::min(ymin, q.y); ymax = std::max(ymax, q.y); }
    std::vector<float> xs;
    for (int y = std::max(0, int(std::floor(ymin))); y <= std::min(p.h - 1, int(std::ceil(ymax))); ++y) {
        const float sy = y + .5f;
        xs.clear();
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const Pt &a = poly[i], &b = poly[j];
            if ((a.y > sy) != (b.y > sy)) xs.push_back(a.x + (sy - a.y) / (b.y - a.y) * (b.x - a.x));
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2)
            for (int x = std::max(0, int(std::ceil(xs[k] - .5f))); x <= std::min(p.w - 1, int(std::floor(xs[k + 1] - .5f))); ++x)
                p.at(x, y) = value;
    }
}

void fillEllipse(Plane& p, float cx, float cy, float rx, float ry, float value) {
    for (int y = std::max(0, int(cy - ry)); y <= std::min(p.h - 1, int(cy + ry) + 1); ++y)
        for (int x = std::max(0, int(cx - rx)); x <= std::min(p.w - 1, int(cx + rx) + 1); ++x) {
            float dx = (x + .5f - cx) / rx, dy = (y + .5f - cy) / ry;
            if (dx * dx + dy * dy <= 1.f) p.at(x, y) = value;
        }
}

void dilate(Plane& p, int r) {
    if (r <= 0) return;
    Plane t = p;
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            float m = 0;
            for (int i = std::max(0, x - r); i <= std::min(p.w - 1, x + r); ++i) m = std::max(m, p.at(i, y));
            t.at(x, y) = m;
        }
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            float m = 0;
            for (int i = std::max(0, y - r); i <= std::min(p.h - 1, y + r); ++i) m = std::max(m, t.at(x, i));
            p.at(x, y) = m;
        }
}

}  // namespace bling
