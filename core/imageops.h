// Small, dependency-free image operations used by the retouch core.
#pragma once
#include "bling.h"

#include <functional>

namespace bling {

// Runs body(row) for row in [0, n) across the machine's cores.
void parallelFor(int n, const std::function<void(int)>& body);

// Downscaled copy used for face/skin analysis (long side at most maxSide).
Image analysisImage(const Image& src, int maxSide = 1280);

Image resizeArea(const Image& src, int w, int h);       // box-average down, bilinear up
Plane resizePlane(const Plane& src, int w, int h);       // same, single channel
Plane crop(const Plane& src, int x0, int y0, int w, int h);

void boxBlur(Plane& p, int r);                           // in place, edge-replicating
void gaussBlur(Plane& p, float sigma);                   // in place (exact kernel small, 3x box large)
Plane guidedFilter(const Plane& I, const Plane& p, int r, float eps);

// sRGB (0..1) <-> CIE Lab (L 0..100). Fast table-based gamma.
void rgbToLab(const float* rgb, float& L, float& a, float& b);
void labToRgb(float L, float a, float b, float* rgb);

// Rasterize into a Plane (value 1 inside), coordinates in the plane's pixels.
struct Pt { float x, y; };
std::vector<Pt> convexHull(std::vector<Pt> pts);
void fillPolygon(Plane& p, const std::vector<Pt>& poly, float value);   // even-odd scanline
void fillEllipse(Plane& p, float cx, float cy, float rx, float ry, float value);
void dilate(Plane& p, int r);                                           // max filter, square

}  // namespace bling
