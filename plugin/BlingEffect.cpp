// ADD'S Bling 2 — Premiere Pro / After Effects effect wrapper around the retouch core.
//
// The panel drives this effect through its parameters (matched by display name, so
// keep the names below in sync with panel/params.js):
//   룩, 강도, 입술 색 사용, 입술 색상, 입술 진하기, 원본 보기, 인식 영역 보기,
//   and in the "패널 연동" group: 분석 ID, 분석 모드.
//
// Analysis: when 분석 ID is set, every analysed frame is stored in a per-clip cache;
// later renders read it (with temporal smoothing) instead of running the models.
// With 분석 모드 on, a render only analyses and passes the frame through — that is
// how the panel's "클립 전체 분석" pass fills the cache quickly.
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_Macros.h"
#include "Param_Utils.h"
#include "PrSDKAESupport.h"

#include "bling.h"
#include "cache.h"
#include "imageops.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

#ifdef AE_OS_MAC
#include <dlfcn.h>
#endif
#ifdef AE_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

namespace {

enum {
    P_INPUT = 0,
    P_LOOK,
    P_AMOUNT,
    P_LIP_ON,
    P_LIP_COLOR,
    P_LIP_AMOUNT,
    P_ORIGINAL,
    P_SHOW_MASK,
    P_LINK_START,
    P_ANALYSIS_ID,
    P_ANALYZE_MODE,
    P_LINK_END,
    P_NUM
};

// Disk IDs: never change or reuse them, saved projects refer to these.
enum {
    ID_LOOK = 1, ID_AMOUNT, ID_LIP_ON, ID_LIP_COLOR, ID_LIP_AMOUNT, ID_ORIGINAL, ID_SHOW_MASK,
    ID_LINK_START, ID_ANALYSIS_ID, ID_ANALYZE_MODE, ID_LINK_END
};

constexpr int kMajor = 1, kMinor = 0, kBug = 0, kBuild = 1;

std::string moduleDir() {
#ifdef AE_OS_MAC
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&moduleDir), &info) && info.dli_fname) {
        std::string p = info.dli_fname;            // .../BlingEffect.plugin/Contents/MacOS/BlingEffect
        p = p.substr(0, p.find_last_of('/'));       // .../Contents/MacOS
        return p.substr(0, p.find_last_of('/')) + "/Resources";
    }
    return ".";
#else
    HMODULE h = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&moduleDir), &h);
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(h, buf, MAX_PATH);
    std::string p = buf;
    return p.substr(0, p.find_last_of("\\/")) + "\\BlingModels";
#endif
}

std::string cacheDir() {
#ifdef AE_OS_MAC
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/Library/Application Support/ADDS/Bling2/cache";
#else
    char buf[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, buf);
    return std::string(buf) + "\\ADDS\\Bling2\\cache";
#endif
}

// Created on first render, shared by all render threads.
struct Engine {
    std::unique_ptr<bling::Analyzer> analyzer;
    std::unique_ptr<bling::AnalysisCache> cache;
    std::string error;
};
Engine& engine() {
    static Engine e;
    static std::once_flag once;
    std::call_once(once, [] {
        try {
            e.analyzer = std::make_unique<bling::Analyzer>(moduleDir());
        } catch (const std::exception& ex) {
            e.error = ex.what();
        }
        e.cache = std::make_unique<bling::AnalysisCache>(cacheDir());
    });
    return e;
}

PF_Err About(PF_InData* in_data, PF_OutData* out_data) {
    PF_SPRINTF(out_data->return_msg, "ADD'S Bling 2  v%d.%d\r얼굴 보정 · ADD'S Edit Factory", kMajor, kMinor);
    return PF_Err_NONE;
}

bool inPremiere(const PF_InData* in_data) { return in_data->appl_id == 'PrMr'; }

PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data) {
    out_data->my_version = PF_VERSION(kMajor, kMinor, kBug, PF_Stage_DEVELOP, kBuild);
    out_data->out_flags = PF_OutFlag_DEEP_COLOR_AWARE;   // must match the PiPL
    out_data->out_flags2 = 0;
    if (inPremiere(in_data)) {
        const PF_PixelFormatSuite1* pfs = nullptr;
        if (in_data->pica_basicP->AcquireSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1,
                                               reinterpret_cast<const void**>(&pfs)) == kSPNoError && pfs) {
            pfs->ClearSupportedPixelFormats(in_data->effect_ref);
            pfs->AddSupportedPixelFormat(in_data->effect_ref, PrPixelFormat_BGRA_4444_32f);
            pfs->AddSupportedPixelFormat(in_data->effect_ref, PrPixelFormat_BGRA_4444_8u);
            in_data->pica_basicP->ReleaseSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        }
    }
    return PF_Err_NONE;
}

PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
    PF_Err err = PF_Err_NONE;
    PF_ParamDef def;

    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP("룩", 4, 2, "자연스럽게|방송|화사하게|남성 출연자", ID_LOOK);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("강도", 0, 150, 0, 100, 100, PF_Precision_INTEGER, 0, 0, ID_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOX("입술 색 사용", "", TRUE, 0, ID_LIP_ON);
    AEFX_CLR_STRUCT(def);
    PF_ADD_COLOR("입술 색상", 201, 130, 130, ID_LIP_COLOR);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("입술 진하기", 0, 100, 0, 100, 50, PF_Precision_INTEGER, 0, 0, ID_LIP_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOX("원본 보기", "", FALSE, 0, ID_ORIGINAL);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOX("인식 영역 보기", "", FALSE, 0, ID_SHOW_MASK);

    // Values the panel writes. Collapsed so nobody edits them by accident.
    AEFX_CLR_STRUCT(def);
    def.param_type = PF_Param_GROUP_START;
    def.flags = PF_ParamFlag_START_COLLAPSED;
    PF_STRCPY(def.name, "패널 연동");
    def.uu.id = ID_LINK_START;
    ERR(PF_ADD_PARAM(in_data, -1, &def));
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX("분석 ID", 0, 999999, 0, 999999, 0, PF_Precision_INTEGER, 0, 0, ID_ANALYSIS_ID);
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOX("분석 모드", "", FALSE, 0, ID_ANALYZE_MODE);
    AEFX_CLR_STRUCT(def);
    def.param_type = PF_Param_GROUP_END;
    def.uu.id = ID_LINK_END;
    ERR(PF_ADD_PARAM(in_data, -1, &def));

    out_data->num_params = P_NUM;
    return err;
}

// ---- pixel conversion ----
enum class Fmt { ARGB8, ARGB16, BGRA8, BGRA32F };

Fmt worldFormat(PF_InData* in_data, PF_EffectWorld* w) {
    if (inPremiere(in_data)) {
        const PF_PixelFormatSuite1* pfs = nullptr;
        PrPixelFormat pf = PrPixelFormat_BGRA_4444_8u;
        if (in_data->pica_basicP->AcquireSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1,
                                               reinterpret_cast<const void**>(&pfs)) == kSPNoError && pfs) {
            pfs->GetPixelFormat(w, &pf);
            in_data->pica_basicP->ReleaseSuite(kPFPixelFormatSuite, kPFPixelFormatSuiteVersion1);
        }
        return pf == PrPixelFormat_BGRA_4444_32f ? Fmt::BGRA32F : Fmt::BGRA8;
    }
    return PF_WORLD_IS_DEEP(w) ? Fmt::ARGB16 : Fmt::ARGB8;
}

// Reads straight colour (alpha is kept separately and restored on write).
void readWorld(PF_EffectWorld* w, Fmt f, bling::Image& img, std::vector<float>& alpha) {
    img = bling::Image(w->width, w->height);
    alpha.assign(size_t(w->width) * w->height, 1.f);
    bling::parallelFor(w->height, [&](int y) {
        const char* row = reinterpret_cast<const char*>(w->data) + size_t(y) * w->rowbytes;
        for (int x = 0; x < w->width; ++x) {
            float* o = img.at(x, y);
            float& a = alpha[size_t(y) * w->width + x];
            switch (f) {
                case Fmt::ARGB8: { auto p = reinterpret_cast<const PF_Pixel8*>(row)[x];
                    o[0] = p.red / 255.f; o[1] = p.green / 255.f; o[2] = p.blue / 255.f; a = p.alpha / 255.f; break; }
                case Fmt::ARGB16: { auto p = reinterpret_cast<const PF_Pixel16*>(row)[x];
                    o[0] = p.red / 32768.f; o[1] = p.green / 32768.f; o[2] = p.blue / 32768.f; a = p.alpha / 32768.f; break; }
                case Fmt::BGRA8: { auto p = reinterpret_cast<const unsigned char*>(row) + x * 4;
                    o[0] = p[2] / 255.f; o[1] = p[1] / 255.f; o[2] = p[0] / 255.f; a = p[3] / 255.f; break; }
                case Fmt::BGRA32F: { auto p = reinterpret_cast<const float*>(row) + x * 4;
                    o[0] = p[2]; o[1] = p[1]; o[2] = p[0]; a = p[3]; break; }
            }
            for (int c = 0; c < 3; ++c) o[c] = std::min(1.f, std::max(0.f, o[c]));
        }
    });
}

void writeWorld(PF_EffectWorld* w, Fmt f, const bling::Image& img, const std::vector<float>& alpha) {
    bling::parallelFor(w->height, [&](int y) {
        char* row = reinterpret_cast<char*>(w->data) + size_t(y) * w->rowbytes;
        for (int x = 0; x < w->width; ++x) {
            const float* c = img.at(x, y);
            const float a = alpha[size_t(y) * w->width + x];
            switch (f) {
                case Fmt::ARGB8: { auto& p = reinterpret_cast<PF_Pixel8*>(row)[x];
                    p.alpha = A_u_char(a * 255.f + .5f); p.red = A_u_char(c[0] * 255.f + .5f);
                    p.green = A_u_char(c[1] * 255.f + .5f); p.blue = A_u_char(c[2] * 255.f + .5f); break; }
                case Fmt::ARGB16: { auto& p = reinterpret_cast<PF_Pixel16*>(row)[x];
                    p.alpha = A_u_short(a * 32768.f + .5f); p.red = A_u_short(c[0] * 32768.f + .5f);
                    p.green = A_u_short(c[1] * 32768.f + .5f); p.blue = A_u_short(c[2] * 32768.f + .5f); break; }
                case Fmt::BGRA8: { auto p = reinterpret_cast<unsigned char*>(row) + x * 4;
                    p[0] = (unsigned char)(c[2] * 255.f + .5f); p[1] = (unsigned char)(c[1] * 255.f + .5f);
                    p[2] = (unsigned char)(c[0] * 255.f + .5f); p[3] = (unsigned char)(a * 255.f + .5f); break; }
                case Fmt::BGRA32F: { auto p = reinterpret_cast<float*>(row) + x * 4;
                    p[0] = c[2]; p[1] = c[1]; p[2] = c[0]; p[3] = a; break; }
            }
        }
    });
}

PF_Err Render(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output) {
    PF_EffectWorld* input = &params[P_INPUT]->u.ld;
    auto copyThrough = [&]() { return PF_COPY(input, output, nullptr, nullptr); };

    if (params[P_ORIGINAL]->u.bd.value) return copyThrough();
    Engine& e = engine();
    if (!e.analyzer) {
        PF_SPRINTF(out_data->return_msg, "ADD'S Bling: 보정 모델을 불러오지 못했습니다. 다시 설치해 주세요.");
        return copyThrough();
    }

    const Fmt fmt = worldFormat(in_data, input);
    bling::Image img;
    std::vector<float> alpha;
    readWorld(input, fmt, img, alpha);

    const uint32_t clipId = uint32_t(std::lround(params[P_ANALYSIS_ID]->u.fs_d.value));
    const bool analyzeOnly = params[P_ANALYZE_MODE]->u.bd.value != 0;
    const double scale = 1e6 / double(in_data->time_scale ? in_data->time_scale : 1);
    const int64_t key = std::llround(double(in_data->current_time) * scale);
    const int64_t step = std::max<int64_t>(1, std::llround(double(in_data->time_step) * scale));

    bling::FrameAnalysis fa;
    bool have = false;
    if (clipId) have = analyzeOnly ? e.cache->get(clipId, key, fa) : e.cache->getSmoothed(clipId, key, step, 2, fa);
    if (!have) {
        fa = e.analyzer->analyze(bling::analysisImage(img));
        if (clipId) e.cache->put(clipId, key, fa);
    }
    if (analyzeOnly) return copyThrough();

    bling::Settings s;
    s.look = bling::Look(std::max(0, std::min(3, int(params[P_LOOK]->u.pd.value) - 1)));
    s.amount = float(params[P_AMOUNT]->u.fs_d.value / 100.0);
    s.lipOn = params[P_LIP_ON]->u.bd.value != 0;
    const PF_Pixel lc = params[P_LIP_COLOR]->u.cd.value;
    s.lipRGB[0] = lc.red / 255.f; s.lipRGB[1] = lc.green / 255.f; s.lipRGB[2] = lc.blue / 255.f;
    s.lipAmount = float(params[P_LIP_AMOUNT]->u.fs_d.value / 100.0);
    s.showMask = params[P_SHOW_MASK]->u.bd.value != 0;

    bling::retouch(img, fa, s);
    writeWorld(output, fmt, img, alpha);
    return PF_Err_NONE;
}

}  // namespace

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                    SPBasicSuite* inSPBasicSuitePtr, const char* inHostName,
                                                    const char* inHostVersion) {
    return PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, "ADD'S Bling 2", "ADDS Bling2", "ADD'S",
                                   AE_RESERVED_INFO, "EffectMain", "https://addsfactory.com");
}

extern "C" DllExport PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                                       PF_LayerDef* output, void* extra) {
    try {
        switch (cmd) {
            case PF_Cmd_ABOUT: return About(in_data, out_data);
            case PF_Cmd_GLOBAL_SETUP: return GlobalSetup(in_data, out_data);
            case PF_Cmd_PARAMS_SETUP: return ParamsSetup(in_data, out_data);
            case PF_Cmd_RENDER: return Render(in_data, out_data, params, output);
            default: return PF_Err_NONE;
        }
    } catch (...) {
        return PF_Err_INTERNAL_STRUCT_DAMAGED;
    }
}
