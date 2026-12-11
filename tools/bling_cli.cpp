// Test tool: retouch still images with the same core the Premiere effect uses.
//   bling_cli <models_dir> <in.png|jpg|webp-as-png> <out.jpg> [look 0-3] [amount 0-100] [lip #RRGGBB|off] [lipAmount 0-100] [mask]
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image.h"
#include "stb_image_write.h"
#include "bling.h"
#include "imageops.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using clk = std::chrono::steady_clock;
static double ms(clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); }

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: bling_cli models in out [look amount lip lipAmount mask]\n"); return 2; }
    int w, h, ch;
    unsigned char* data = stbi_load(argv[2], &w, &h, &ch, 3);
    if (!data) { std::fprintf(stderr, "cannot read %s\n", argv[2]); return 1; }
    bling::Image img(w, h);
    for (size_t i = 0; i < img.px.size(); ++i) img.px[i] = data[i] / 255.f;
    stbi_image_free(data);

    bling::Settings s;
    if (argc > 4) s.look = bling::Look(std::atoi(argv[4]));
    if (argc > 5) s.amount = std::atof(argv[5]) / 100.f;
    if (argc > 6) {
        if (!std::strcmp(argv[6], "off")) s.lipOn = false;
        else { unsigned c = std::strtoul(argv[6] + (argv[6][0] == '#'), nullptr, 16);
               s.lipRGB[0] = ((c >> 16) & 255) / 255.f; s.lipRGB[1] = ((c >> 8) & 255) / 255.f; s.lipRGB[2] = (c & 255) / 255.f; }
    }
    if (argc > 7) s.lipAmount = std::atof(argv[7]) / 100.f;
    if (argc > 8) s.showMask = true;

    auto t0 = clk::now();
    bling::Analyzer an(argv[1]);
    double tLoad = ms(t0);
    t0 = clk::now();
    bling::Image small = bling::analysisImage(img);
    double tDown = ms(t0);
    t0 = clk::now();
    bling::FrameAnalysis fa = an.analyzeFaces(small);
    double tFace = ms(t0);
    t0 = clk::now();
    bling::storeSkin(fa, an.skinProbability(small));
    double tSkin = ms(t0);
    t0 = clk::now();
    bling::retouch(img, fa, s);
    double tRet = ms(t0);
    std::printf("%dx%d faces=%zu  load %.0fms  down %.1fms  faces %.1fms  skin %.1fms  retouch %.1fms\n", w, h, fa.faces.size(),
                tLoad, tDown, tFace, tSkin, tRet);

    std::vector<unsigned char> out(img.px.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = (unsigned char)(std::min(1.f, std::max(0.f, img.px[i])) * 255.f + .5f);
    stbi_write_jpg(argv[3], w, h, 3, out.data(), 92);
    return 0;
}
