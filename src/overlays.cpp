// Renders zone pieces into D3D11 textures and pushes them to SteamVR overlays.
#include "app.h"
#include "log.h"
#include <d3d11.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <d3dcompiler.h>
#include <cstring>
#include <map>
#include <windows.h>

using namespace vr;

static ID3D11Device* gDev;
static ID3D11DeviceContext* gCtx;
static ID3D11VertexShader *gVsFull, *gVsLine;
static ID3D11PixelShader *gPsPat, *gPsLine;
static ID3D11InputLayout* gLayout;
static ID3D11Buffer* gCB;
static ID3D11Buffer* gVB; static UINT gVBCap = 0;
static ID3D11BlendState* gBlendPremul;
static ID3D11RasterizerState* gRast;
static ID3D11ShaderResourceView* gImgSrv; static ID3D11SamplerState* gImgSmp; static float gImgAspect = 1;

// SteamVR composites overlays strictly in sort order and an overlay drawn later is hidden behind an earlier
// one that is closer (even where that one is transparent). So our translucent quads must be drawn LAST:
// then other apps' windows are already in the image and show through our walls.
static const uint32_t kSort = 200;

struct CB {
    float color[4], alarmColor[4];
    float sizeM[2], gridSize, lineW;
    float borderW, time, fillA; int style;
    int shape, nGlow; float spotR, spotOnly;
    float alarmMix, glowBoost, texPx[2];
    float glow[Seg::kGlow][4];
    float reveal[4];          // alarm reveal: x along wall, y height, z perpendicular dist, w radius
    float pat[4];             // pattern coordinate along the outline = pat.x + pat.y * x (seamless corners)
    float img[4];             // custom picture: x tile width, y tile height (m), z 1 = loaded
};

static const char* kShader = R"(
cbuffer CB : register(b0) {
    float4 color; float4 alarmColor;
    float2 sizeM; float gridSize; float lineW;
    float borderW; float time; float fillA; int style;
    int shape; int nGlow; float spotR; float spotOnly;
    float alarmMix; float glowBoost; float2 texPx;
    float4 glow[16];
    float4 reveal;
    float4 pat;
    float4 img;
};
Texture2D gImg : register(t0);
SamplerState gSmp : register(s0);
float4 VSFull(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
float lineM(float d, float w, float px) { return 1 - smoothstep(w * 0.5, w * 0.5 + px * 1.5, d); }
float gridD(float v, float g) { return abs(frac(v / g + 0.5) - 0.5) * g; }
float hexD(float2 p, float s) {
    float2 r = float2(1, 1.7320508); float2 h = r * 0.5;
    float2 a = fmod(abs(p / s), r) - h; float2 b = fmod(abs(p / s) - h, r) - h;
    float2 g = dot(a, a) < dot(b, b) ? a : b;
    float2 q = abs(g);
    float e = max(dot(q, normalize(float2(1, 1.7320508))), q.x);
    return (0.5 - e) * s;
}
float4 PSPat(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / texPx;
    float2 p = float2(uv.x * sizeM.x, (1 - uv.y) * sizeM.y);
    float px = sizeM.x / texPx.x;
    float a = 0; float3 texCol = 0; float hasTex = 0;
    if (shape == 1) { // circular sector (frustum face): apex at top centre, radius = height, half-angle asin(w/2h)
        float R = sizeM.y, sh = saturate(sizeM.x * 0.5 / R), ch = sqrt(1 - sh * sh);
        float lx = abs(uv.x - 0.5) * sizeM.x, ly = uv.y * R;
        float r = length(float2(lx, ly));
        float dRay = ly * sh - lx * ch;          // distance to the edge ray (inside > 0)
        float dArc = R - r;
        if (dRay < 0 || dArc < 0) discard;
        float de = min(dRay, dArc);
        a = max(fillA * (0.4 + 0.6 * r / R), 0.9 * lineM(de, lineW, px));
    } else {
        // only top and bottom edges: a line on the left/right edge showed as a seam between neighbouring walls
        float border = lineM(min(p.y, sizeM.y - p.y), borderW * 2, px);
        float2 q = float2(pat.x + pat.y * p.x, p.y);   // continuous along the whole outline
        float gx = gridD(q.x, gridSize), gy = gridD(q.y, gridSize);
        float pt = 0;
        if (style == 1 && img.z > 0.5) {
            float4 t = gImg.Sample(gSmp, float2(q.x / img.x, 1 - q.y / img.y));
            texCol = t.rgb; hasTex = 1; pt = t.a;
        } else if (style == 0) pt = max(lineM(gx, lineW, px), lineM(gy, lineW, px));
        else if (style == 1) pt = 0;
        else if (style == 2) pt = 0.55 * (1 - p.y / sizeM.y * 0.8);
        else if (style == 3) pt = lineM(hexD(q, gridSize), lineW, px);
        else pt = 1 - smoothstep(lineW * 1.2, lineW * 1.2 + px * 1.5, length(float2(gx, gy)));
        a = hasTex > 0.5 ? pt : max(max(pt, border), fillA);
    }
    float gl = 0;
    for (int i = 0; i < nGlow; i++) {
        float2 d = p - glow[i].xy;
        float dd = sqrt(dot(d, d) + glow[i].z * glow[i].z);
        float g = saturate(1 - dd / spotR);
        gl = max(gl, g * g);
    }
    float rv = 0;
    if (reveal.w > 0) {
        float2 d = p - reveal.xy;
        float dd = sqrt(dot(d, d) + reveal.z * reveal.z);
        rv = saturate((reveal.w - dd) / 0.35);
    }
    if (spotOnly > 0.5) a *= max(gl, rv); else a = saturate(a * (1 + glowBoost * gl));
    float3 col = lerp(hasTex > 0.5 ? texCol : color.rgb, alarmColor.rgb, alarmMix);
    col = lerp(col, float3(1, 1, 1), gl * 0.25);
    a *= color.a;
    return float4(col * a, a);
}
struct LV { float2 pos : POSITION; float2 aux : TEXCOORD0; float4 col : COLOR0; };
struct LO { float4 pos : SV_Position; float2 aux : TEXCOORD0; float4 col : COLOR0; };
LO VSLine(LV v) { LO o; o.pos = float4(v.pos, 0, 1); o.aux = v.aux; o.col = v.col; return o; }
float4 PSLine(LO i) : SV_Target {
    float a = i.col.a * (1 - smoothstep(0.55, 1.0, abs(i.aux.x)));
    return float4(i.col.rgb * a, a);
}
)";

static ID3DBlob* compile(const char* entry, const char* target) {
    ID3DBlob *b = nullptr, *err = nullptr;
    HRESULT hr = D3DCompile(kShader, strlen(kShader), "zone", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &err);
    if (FAILED(hr)) { logf("shader %s compile failed: %s", entry, err ? (char*)err->GetBufferPointer() : "?"); if (err) { MessageBoxA(nullptr, (char*)err->GetBufferPointer(), "Shader error", 0); err->Release(); } return nullptr; }
    return b;
}

bool rendInit() {
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &gDev, &fl, &gCtx);
    logf("D3D11 device: hr=0x%08lx feature level 0x%x", (unsigned long)hr, (unsigned)fl);
    if (FAILED(hr)) return false;
    ID3DBlob *vf = compile("VSFull", "vs_5_0"), *pp = compile("PSPat", "ps_5_0"), *vl = compile("VSLine", "vs_5_0"), *pl = compile("PSLine", "ps_5_0");
    if (!vf || !pp || !vl || !pl) return false;
    gDev->CreateVertexShader(vf->GetBufferPointer(), vf->GetBufferSize(), nullptr, &gVsFull);
    gDev->CreatePixelShader(pp->GetBufferPointer(), pp->GetBufferSize(), nullptr, &gPsPat);
    gDev->CreateVertexShader(vl->GetBufferPointer(), vl->GetBufferSize(), nullptr, &gVsLine);
    gDev->CreatePixelShader(pl->GetBufferPointer(), pl->GetBufferSize(), nullptr, &gPsLine);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    gDev->CreateInputLayout(il, 3, vl->GetBufferPointer(), vl->GetBufferSize(), &gLayout);
    vf->Release(); pp->Release(); vl->Release(); pl->Release();
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(CB); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    gDev->CreateBuffer(&bd, nullptr, &gCB);
    D3D11_BLEND_DESC bl{}; auto& rt = bl.RenderTarget[0];
    rt.BlendEnable = TRUE; rt.SrcBlend = D3D11_BLEND_ONE; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD; rt.RenderTargetWriteMask = 0xF;
    gDev->CreateBlendState(&bl, &gBlendPremul);
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE;
    gDev->CreateRasterizerState(&rd, &gRast);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    gDev->CreateSamplerState(&sd, &gImgSmp);
    return true;
}

// ---------------- overlay objects ----------------
struct Ov {
    VROverlayHandle_t h = k_ulOverlayHandleInvalid;
    ID3D11Texture2D* tex = nullptr; ID3D11RenderTargetView* rtv = nullptr;
    int w = 0, hh = 0;
    bool shown = false; float alpha = -1, width = -1;
    double drawAt = 0;                      // next allowed light-spot / model redraw
    ULONGLONG hiddenAt = 0;                 // when it was hidden (0 = never shown)
    unsigned geom = 0, look = 0, anchor = 0; bool alarm = false; int extra = -1;
    float fx = 0, fz = 0, fw = 0, fh = 0;   // floor map rect
};
static std::vector<Ov> gWalls, gFloors, gCaps;
static std::map<std::string, Ov> gModels;
static void freeModels();
static Ov gMarkFloor, gHand, gCenter, gTip;   // gHand = mini room panel, gTip = marking line
static std::map<std::string, Ov> gFrusta;           // serial#face
static int gOvCount = 0;

static void ovDestroy(Ov& o) {
    if (o.h != k_ulOverlayHandleInvalid && VROverlay()) { VROverlay()->DestroyOverlay(o.h); gOvCount--; }
    if (o.rtv) o.rtv->Release();
    if (o.tex) o.tex->Release();
    o = Ov();
}
struct TexUp { ID3D11Texture2D *t = nullptr, *st[2] = {nullptr, nullptr}; int w = 0, h = 0, next = 0; };
static void texUpFree(TexUp& u) {
    if (u.t) u.t->Release();
    for (auto*& s : u.st) { if (s) s->Release(); s = nullptr; }
    u.t = nullptr; u.w = u.h = 0;
}
static TexUp* gHandTex = nullptr;

void rendDestroyOverlays() {
    for (auto& o : gWalls) ovDestroy(o);
    for (auto& o : gFloors) ovDestroy(o);
    for (auto& o : gCaps) ovDestroy(o);
    gWalls.clear(); gFloors.clear(); gCaps.clear();
    ovDestroy(gMarkFloor); ovDestroy(gHand); ovDestroy(gCenter); ovDestroy(gTip);
    for (auto& kv : gFrusta) ovDestroy(kv.second);
    gFrusta.clear();
    for (auto& kv : gModels) ovDestroy(kv.second);
    gModels.clear();
    freeModels();
    gOvCount = 0;
}
void rendShutdown() {
    rendDestroyOverlays();
    if (gHandTex) { texUpFree(*gHandTex); delete gHandTex; gHandTex = nullptr; }
    ID3D11DeviceChild* r[] = {gVsFull, gVsLine, gPsPat, gPsLine, gLayout, gCB, gVB, gBlendPremul, gRast};
    for (auto* x : r) if (x) x->Release();
    if (gCtx) gCtx->Release();
    if (gDev) gDev->Release();
}

// SteamVR allows 128 overlays for ALL programs together, so we can be refused at any count of ours.
// A log from a user had 39k refused creations (every model, every frame). Walls are safety: retry sooner.
static ULONGLONG gLimitAt = 0;
// frees one non-wall overlay of ours: station rays, then models, center, caps, marking helpers
static bool evictForWall() {
    for (auto* m : {&gFrusta, &gModels})
        if (!m->empty()) { auto it = m->begin(); for (auto j = it; j != m->end(); ++j) if (!j->second.shown) { it = j; break; }
                           if (it->second.h != k_ulOverlayHandleInvalid) { logf("overlay limit: freeing %s for a wall", it->first.c_str()); ovDestroy(it->second); m->erase(it); return true; }
                           m->erase(it); }
    for (Ov* o : {&gCenter}) if (o->h != k_ulOverlayHandleInvalid) { logf("overlay limit: freeing center for a wall"); ovDestroy(*o); return true; }
    for (auto& o : gCaps) if (o.h != k_ulOverlayHandleInvalid && !o.shown) { ovDestroy(o); return true; }
    for (auto& o : gCaps) if (o.h != k_ulOverlayHandleInvalid) { logf("overlay limit: freeing a cap for a wall"); ovDestroy(o); return true; }
    return false;
}
// how many overlays other programs hold: fill the free slots with probes, count, release at once
int rendOtherOverlays() {
    if (!VROverlay()) return -1;
    std::vector<VROverlayHandle_t> hs;
    for (int i = 0; i < 130; i++) {
        VROverlayHandle_t h = k_ulOverlayHandleInvalid;
        std::string k = "roomsketch.probe" + std::to_string(i);
        if (VROverlay()->CreateOverlay(k.c_str(), "probe", &h) != VROverlayError_None) break;
        hs.push_back(h);
    }
    for (auto h : hs) VROverlay()->DestroyOverlay(h);
    return std::max(0, 128 - gOvCount - (int)hs.size());
}
static bool ovEnsure(Ov& o, const std::string& key, const char* name) {
    if (o.h != k_ulOverlayHandleInvalid) return true;
    static ULONGLONG retryWall = 0, retryOther = 0, nextLog = 0;
    const ULONGLONG now = GetTickCount64();
    ULONGLONG& retry = key.rfind("wall", 0) == 0 ? retryWall : retryOther;
    if (now < retry) return false;
    if (gOvCount >= 110) { static double t = 0; if (GetTickCount64() / 1000.0 > t) { t = GetTickCount64() / 1000.0 + 10; logf("overlay limit reached (%d), cannot create %s", gOvCount, key.c_str()); } return false; }
    std::string k = "roomsketch." + key;
    auto ce = VROverlay()->CreateOverlay(k.c_str(), name, &o.h);
    // walls are the safety part: when SteamVR is full, give up one of our cosmetic overlays and retry
    for (int tries = 0; ce == VROverlayError_OverlayLimitExceeded && &retry == &retryWall && tries < 4 && evictForWall(); tries++)
        ce = VROverlay()->CreateOverlay(k.c_str(), name, &o.h);
    if (ce == VROverlayError_OverlayLimitExceeded) {
        o.h = k_ulOverlayHandleInvalid;
        gLimitAt = now; retry = now + (&retry == &retryWall ? 250 : 5000);
        if (now >= nextLog) { nextLog = now + 60000; logf("SteamVR overlay limit (128 for all programs) reached: ours %d, cannot create %s", gOvCount, k.c_str()); }
        return false;
    }
    if (ce != VROverlayError_None) {
        VROverlay()->FindOverlay(k.c_str(), &o.h);
        logf("overlay %s create err %d (%s), reuse handle %llu", k.c_str(), (int)ce, VROverlay()->GetOverlayErrorNameFromEnum(ce), (unsigned long long)o.h);
        if (o.h == k_ulOverlayHandleInvalid) return false;
    } else logf("overlay %s created (total %d)", k.c_str(), gOvCount + 1);
    gOvCount++;
    VROverlay()->SetOverlayFlag(o.h, VROverlayFlags_IsPremultiplied, true);
    VROverlay()->SetOverlaySortOrder(o.h, kSort);
    return true;
}
static void ovTex(Ov& o, int w, int h) {
    const int MX = 4096;
    if (w > MX || h > MX) { float k = (float)MX / std::max(w, h); w = (int)(w * k); h = (int)(h * k); }
    w = std::max(4, w); h = std::max(4, h);
    if (o.tex && o.w == w && o.hh == h) return;
    if (o.rtv) o.rtv->Release();
    if (o.tex) o.tex->Release();
    D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = gDev->CreateTexture2D(&td, nullptr, &o.tex);
    if (FAILED(hr) || !o.tex) { logf("texture %dx%d create failed hr=0x%08lx", w, h, (unsigned long)hr); o.tex = nullptr; o.rtv = nullptr; o.w = o.hh = 0; return; }
    gDev->CreateRenderTargetView(o.tex, nullptr, &o.rtv);
    o.w = w; o.hh = h;
}
static void ovSubmit(Ov& o) {
    if (!o.tex) return;
    Texture_t t{(void*)o.tex, TextureType_DirectX, ColorSpace_Auto};
    auto e = VROverlay()->SetOverlayTexture(o.h, &t);
    if (e != VROverlayError_None) logf("SetOverlayTexture err %d (%s)", (int)e, VROverlay()->GetOverlayErrorNameFromEnum(e));
}
static void ovShow(Ov& o, bool s) {
    if (o.h == k_ulOverlayHandleInvalid || s == o.shown) return;
    if (s) VROverlay()->ShowOverlay(o.h); else VROverlay()->HideOverlay(o.h);
    o.shown = s;
    o.hiddenAt = s ? 0 : GetTickCount64();
}
static float gDim = 1.f;
static void ovAlpha(Ov& o, float a) {
    a *= gDim;
    if (std::fabs(a - o.alpha) < 0.004f) return;
    VROverlay()->SetOverlayAlpha(o.h, a); o.alpha = a;
}
static void ovWidth(Ov& o, float w) { if (w != o.width) { VROverlay()->SetOverlayWidthInMeters(o.h, w); o.width = w; } }

static void beginRT(ID3D11RenderTargetView* rtv, int w, int h) {
    float clr[4] = {0, 0, 0, 0};
    gCtx->ClearRenderTargetView(rtv, clr);
    gCtx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp{0, 0, (float)w, (float)h, 0, 1};
    gCtx->RSSetViewports(1, &vp);
    gCtx->RSSetState(gRast);
}
static void drawPatternRT(ID3D11RenderTargetView* rtv, int w, int h, const CB& cb) {
    beginRT(rtv, w, h);
    D3D11_MAPPED_SUBRESOURCE ms;
    gCtx->Map(gCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms); memcpy(ms.pData, &cb, sizeof cb); gCtx->Unmap(gCB, 0);
    gCtx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    gCtx->IASetInputLayout(nullptr);
    gCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gCtx->VSSetShader(gVsFull, nullptr, 0);
    gCtx->PSSetShader(gPsPat, nullptr, 0);
    gCtx->PSSetConstantBuffers(0, 1, &gCB);
    gCtx->PSSetShaderResources(0, 1, &gImgSrv);
    gCtx->PSSetSamplers(0, 1, &gImgSmp);
    gCtx->Draw(3, 0);
}
static void drawPattern(Ov& o, const CB& cb) { drawPatternRT(o.rtv, o.w, o.hh, cb); }

static CB baseCB(const App& a, const std::array<float, 4>& col, int style) {
    CB cb{}; auto& S = a.s;
    memcpy(cb.color, col.data(), 16);
    memcpy(cb.alarmColor, S.alarmColor.data(), 16);
    cb.gridSize = std::max(0.02f, S.gridSize); cb.lineW = S.lineWidth; cb.borderW = S.borderWidth;
    cb.time = 0; cb.fillA = S.fillAlpha; cb.style = style;
    cb.spotR = std::max(0.05f, S.spotRadius); cb.spotOnly = S.spotlight ? 1.f : 0.f; cb.glowBoost = 1.f;
    cb.pat[1] = 1.f;
    if (gImgSrv) { cb.img[1] = S.wallImageH; cb.img[0] = S.wallImageH * gImgAspect; cb.img[2] = 1; cb.img[3] = S.wallImageFit ? 1.f : 0.f; }
    return cb;
}

static ID3D11Texture2D* gImgTex; static int gImgW = 0, gImgH = 0;
void rendSetWallImage(const unsigned char* px, int w, int h) {
    if (gImgSrv && gImgTex && px && w == gImgW && h == gImgH) {   // next GIF frame: no new texture
        gCtx->UpdateSubresource(gImgTex, 0, nullptr, px, w * 4, 0);
        gCtx->GenerateMips(gImgSrv);
        return;
    }
    if (gImgSrv) { gImgSrv->Release(); gImgSrv = nullptr; }
    if (gImgTex) { gImgTex->Release(); gImgTex = nullptr; }
    gImgW = gImgH = 0;
    if (!gDev || !px || w < 1 || h < 1) return;
    // full mip chain: a photo tiled on a far wall would shimmer otherwise
    D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = h; td.MipLevels = 0; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ID3D11Texture2D* t = nullptr;
    if (FAILED(gDev->CreateTexture2D(&td, nullptr, &t)) || !t) { logf("wall image texture %dx%d failed", w, h); return; }
    gCtx->UpdateSubresource(t, 0, nullptr, px, w * 4, 0);
    gDev->CreateShaderResourceView(t, nullptr, &gImgSrv);
    if (gImgSrv) gCtx->GenerateMips(gImgSrv);
    gImgTex = t; gImgW = w; gImgH = h;
    gImgAspect = (float)w / h;
    logf("wall image set %dx%d", w, h);
}
void rendPreview(const App& a, int style, const std::array<float, 4>& color, float wallW, int w, int h,
                 const float glow[][4], int nGlow, std::vector<unsigned char>& out) {
    out.assign((size_t)w * h * 4, 0);
    if (!gDev || w < 4 || h < 4) return;
    D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *rt = nullptr, *st = nullptr; ID3D11RenderTargetView* rtv = nullptr;
    gDev->CreateTexture2D(&td, nullptr, &rt);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    gDev->CreateTexture2D(&td, nullptr, &st);
    if (!rt || !st) { if (rt) rt->Release(); if (st) st->Release(); return; }
    gDev->CreateRenderTargetView(rt, nullptr, &rtv);
    CB cb = baseCB(a, color, style);
    cb.sizeM[0] = wallW; cb.sizeM[1] = wallW * h / w; cb.texPx[0] = (float)w; cb.texPx[1] = (float)h;
    if (cb.img[3] > 0.5f) { cb.img[1] = cb.sizeM[1]; cb.img[0] = cb.sizeM[1] * gImgAspect; }
    cb.nGlow = std::min(nGlow, Seg::kGlow);
    for (int i = 0; i < cb.nGlow; i++) memcpy(cb.glow[i], glow[i], 16);
    drawPatternRT(rtv, w, h, cb);
    gCtx->CopyResource(st, rt);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(gCtx->Map(st, 0, D3D11_MAP_READ, 0, &ms))) {
        for (int y = 0; y < h; y++) memcpy(&out[(size_t)y * w * 4], (char*)ms.pData + (size_t)y * ms.RowPitch, (size_t)w * 4);
        gCtx->Unmap(st, 0);
    }
    rtv->Release(); rt->Release(); st->Release();
}

// UpdateSubresource made the driver keep a new upload buffer for every 5-8 MB dashboard frame (a user's log:
// shared GPU memory 5 -> 199 MB while the dashboard was open, never given back). Two fixed staging textures
// instead; both busy -> false, the caller sends the next frame.
bool rendUpload(TexUp*& tu, VROverlayHandle_t h, const unsigned char* px, int w, int hh) {
    if (!gDev || h == k_ulOverlayHandleInvalid) return false;
    if (!tu) tu = new TexUp();
    if (!tu->t || tu->w != w || tu->h != hh) {
        texUpFree(*tu);
        D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = hh; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        gDev->CreateTexture2D(&td, nullptr, &tu->t);
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        for (auto*& s : tu->st) gDev->CreateTexture2D(&td, nullptr, &s);
        if (!tu->t || !tu->st[0] || !tu->st[1]) { logf("upload textures %dx%d create failed", w, hh); texUpFree(*tu); return false; }
        tu->w = w; tu->h = hh;
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    ID3D11Texture2D* st = nullptr;
    for (int i = 0; i < 2 && !st; i++) {
        ID3D11Texture2D* c = tu->st[(tu->next + i) % 2];
        if (SUCCEEDED(gCtx->Map(c, 0, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms))) { st = c; tu->next = (tu->next + i + 1) % 2; }
    }
    if (!st) { gCtx->Flush(); return false; }
    for (int y = 0; y < hh; y++) memcpy((char*)ms.pData + (size_t)y * ms.RowPitch, px + (size_t)y * w * 4, (size_t)w * 4);
    gCtx->Unmap(st, 0);
    gCtx->CopyResource(tu->t, st);
    Texture_t t{(void*)tu->t, TextureType_DirectX, ColorSpace_Auto};
    auto e = VROverlay()->SetOverlayTexture(h, &t);
    gCtx->Flush();
    return e == VROverlayError_None;
}

// ---------------- line batch (floor) ----------------
struct LVtx { float x, y, ax, ay, r, g, b, a; };
static std::vector<LVtx> gLines;
struct FloorMap { float minx, minz, w, h; } gFM;
static bool gFMmirror = false;   // ceiling seen from below: texture mirrored in x
static void lineSeg(V2 p0, V2 p1, float wid, const float* c) {
    auto toN = [](V2 p) { float x = (p.x - gFM.minx) / gFM.w * 2 - 1; return V2{gFMmirror ? -x : x, 1 - (p.z - gFM.minz) / gFM.h * 2}; };
    float dx = p1.x - p0.x, dz = p1.z - p0.z, l = std::hypot(dx, dz);
    if (l < 1e-5f) return;
    float nx = -dz / l * wid * 0.5f, nz = dx / l * wid * 0.5f;
    float ex = dx / l * wid * 0.5f, ez = dz / l * wid * 0.5f;
    V2 q[4] = {{p0.x - ex + nx, p0.z - ez + nz}, {p0.x - ex - nx, p0.z - ez - nz}, {p1.x + ex + nx, p1.z + ez + nz}, {p1.x + ex - nx, p1.z + ez - nz}};
    float side[4] = {1, -1, 1, -1};
    int idx[6] = {0, 1, 2, 2, 1, 3};
    for (int k : idx) { V2 n = toN(q[k]); gLines.push_back({n.x, n.z, side[k], 0, c[0], c[1], c[2], c[3]}); }
}
static void lineCircle(V2 c, float r, float wid, const float* col, float frac = 1.f) {
    int n = 32; int m = (int)(n * frac);
    for (int i = 0; i < m; i++) {
        float a0 = i * 6.2831853f / n, a1 = (i + 1) * 6.2831853f / n;
        lineSeg({c.x + r * std::cos(a0), c.z + r * std::sin(a0)}, {c.x + r * std::cos(a1), c.z + r * std::sin(a1)}, wid, col);
    }
}
static void flushLines(Ov& o) {
    beginRT(o.rtv, o.w, o.hh);
    if (gLines.empty()) return;
    UINT bytes = (UINT)(gLines.size() * sizeof(LVtx));
    if (bytes > gVBCap) {
        if (gVB) gVB->Release();
        gVBCap = bytes * 2;
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth = gVBCap; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        gDev->CreateBuffer(&bd, nullptr, &gVB);
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    gCtx->Map(gVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms); memcpy(ms.pData, gLines.data(), bytes); gCtx->Unmap(gVB, 0);
    UINT stride = sizeof(LVtx), off = 0;
    gCtx->IASetVertexBuffers(0, 1, &gVB, &stride, &off);
    gCtx->IASetInputLayout(gLayout);
    gCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gCtx->OMSetBlendState(gBlendPremul, nullptr, 0xffffffff);
    gCtx->VSSetShader(gVsLine, nullptr, 0);
    gCtx->PSSetShader(gPsLine, nullptr, 0);
    gCtx->Draw((UINT)gLines.size(), 0);
    gLines.clear();
}

static HmdMatrix34_t roomMat(const App& a, V3 X, V3 Y, V3 Z, V3 P) {
    return makeMat(a.T.rot(X), a.T.rot(Y), a.T.rot(Z), a.T.apply(P));
}
static void placeFloor(const App& a, Ov& o, float y, float yaw = 0) {
    Rigid q; q.yaw = yaw;
    V3 X = q.rot({1, 0, 0}), Y = q.rot({0, 0, -1}), Z(0, 1, 0);
    V3 P(o.fx + o.fw * 0.5f, y, o.fz + o.fh * 0.5f);
    HmdMatrix34_t m = roomMat(a, X, Y, Z, P);
    VROverlay()->SetOverlayTransformAbsolute(o.h, TrackingUniverseStanding, &m);
}

// ---------------- update ----------------
static void updateWalls(App& a) {
    auto& S = a.s;
    if (gWalls.size() < a.segs.size()) gWalls.resize(a.segs.size());
    a.overlayLimitHit = false;
    static unsigned snap = 0;
    if (snap != a.snapVer) { snap = a.snapVer; for (auto& o : gWalls) { o.geom = 0; o.anchor = 0; o.look = 0; } }   // redraw + move every wall now
    // SteamVR overlays are visible only from their front (+Z). Turn every wall to face the headset,
    // otherwise visibility depends on the winding of the marked polygon.
    const Device* hmd = nullptr;
    for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd) hmd = &d;
    for (size_t i = 0; i < gWalls.size(); i++) {
        Ov& o = gWalls[i];
        if (i >= a.segs.size()) { ovDestroy(o); continue; }      // wall no longer exists: give the slot back
        Seg& s = a.segs[i];
        bool vis = s.alpha > 0.004f;
        if (!vis) { ovShow(o, false); continue; }
        if (!ovEnsure(o, "wall" + std::to_string(i), "Zone wall")) { a.overlayLimitHit = true; continue; }
        const ZoneObject& obj = a.room.objs[s.obj];
        int style = obj.style >= 0 ? obj.style : S.style;
        bool geomCh = o.geom != a.geomVer, look = o.look != a.lookVer;
        int flip = o.extra < 0 ? 0 : o.extra;
        if (hmd) {
            float dx = (s.b.x - s.a.x) / s.len, dz = (s.b.z - s.a.z) / s.len;
            float side = (hmd->rpos.x - (s.a.x + s.b.x) * 0.5f) * -dz + (hmd->rpos.z - (s.a.z + s.b.z) * 0.5f) * dx;
            if (side < -0.02f) flip = 1; else if (side > 0.02f) flip = 0;   // small hysteresis
        }
        bool flipCh = flip != o.extra;
        if (flipCh) { o.extra = flip; s.glowDirty = true; }
        if (geomCh || look) {
            ovTex(o, (int)(s.len * S.pxPerMeter), (int)(s.h * S.pxPerMeter));
            ovWidth(o, s.len);
        }
        // a moving light spot redraws and re-sends the whole wall: 45 times a second is enough
        if (geomCh || look || o.alarm != s.alarm || flipCh || (s.glowDirty && a.now >= o.drawAt)) {
            o.drawAt = a.now + 0.021;
            CB cb = baseCB(a, obj.color, style);
            cb.sizeM[0] = s.len;
            cb.sizeM[1] = s.len * (float)o.hh / o.w;
            if (cb.img[3] > 0.5f) { cb.img[1] = s.h; cb.img[0] = s.h * gImgAspect; }   // one picture over the wall height
            cb.texPx[0] = (float)o.w; cb.texPx[1] = (float)o.hh;
            cb.alarmMix = s.mix;
            cb.pat[0] = flip ? s.u0 + s.len : s.u0; cb.pat[1] = flip ? -1.f : 1.f;
            cb.nGlow = s.nGlow;
            memcpy(cb.glow, s.glow, sizeof cb.glow);
            memcpy(cb.reveal, s.rev, sizeof cb.reveal);
            if (flip) { for (int g = 0; g < cb.nGlow; g++) cb.glow[g][0] = s.len - cb.glow[g][0]; cb.reveal[0] = s.len - cb.reveal[0]; }   // mirrored along the wall
            drawPattern(o, cb);
            ovSubmit(o);
            o.alarm = s.alarm; s.glowDirty = false; o.look = a.lookVer;
        }
        if (geomCh || flipCh || o.anchor != a.anchorVer) {
            float dx = (s.b.x - s.a.x) / s.len, dz = (s.b.z - s.a.z) / s.len;
            if (flip) { dx = -dx; dz = -dz; }
            V3 X(dx, 0, dz), Y(0, 1, 0), Z = cross(X, Y);
            float hReal = s.len * (float)o.hh / o.w;
            V3 P((s.a.x + s.b.x) * 0.5f, s.y0 + hReal * 0.5f, (s.a.z + s.b.z) * 0.5f);
            HmdMatrix34_t m = roomMat(a, X, Y, Z, P);
            VROverlay()->SetOverlayTransformAbsolute(o.h, TrackingUniverseStanding, &m);
            o.anchor = a.anchorVer; o.geom = a.geomVer;
        }
        ovAlpha(o, s.alpha);
        ovShow(o, true);
    }
}

// one floor overlay per zone -> independent fade per zone
static void updateFloors(App& a) {
    auto& S = a.s;
    size_t n = a.room.objs.size();
    if (gFloors.size() < n) gFloors.resize(n);
    for (size_t i = 0; i < gFloors.size(); i++) {
        Ov& o = gFloors[i];
        float al = (i < n && i < a.floorAlpha.size() && !a.marking && !a.kpMode) ? a.floorAlpha[i] * S.floorAlpha : 0.f;
        if (i >= n) { ovDestroy(o); continue; }
        if (al <= 0.004f) { ovShow(o, false); continue; }
        auto& obj = a.room.objs[i];
        if (obj.pts.size() < 2) { ovShow(o, false); continue; }
        if (!ovEnsure(o, "floor" + std::to_string(i), "Zone floor")) continue;
        if (o.geom != a.geomVer || o.look != a.lookVer || o.alarm != a.anyAlarm) {
            float mnx = 1e9f, mnz = 1e9f, mxx = -1e9f, mxz = -1e9f;
            for (auto& p : obj.pts) { mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z); }
            float pad = S.floorLineWidth + 0.05f;
            o.fx = mnx - pad; o.fz = mnz - pad; o.fw = mxx - mnx + pad * 2; o.fh = mxz - mnz + pad * 2;
            float ppm = std::min(300.f, 2048.f / std::max(o.fw, o.fh));
            ovTex(o, (int)(o.fw * ppm), (int)(o.fh * ppm));
            o.fh = o.fw * (float)o.hh / o.w;   // keep exact aspect
            gFM = {o.fx, o.fz, o.fw, o.fh};
            float c[4] = {obj.color[0], obj.color[1], obj.color[2], 1};
            size_t pn = obj.pts.size(), m = obj.closed && pn >= 3 ? pn : pn - 1;
            for (size_t k = 0; k < m; k++) lineSeg(obj.pts[k], obj.pts[(k + 1) % pn], S.floorLineWidth, c);
            flushLines(o); ovSubmit(o); ovWidth(o, o.fw);
            o.geom = a.geomVer; o.look = a.lookVer; o.alarm = a.anyAlarm; o.anchor = 0;
        }
        if (o.anchor != a.anchorVer) { placeFloor(a, o, obj.baseY + 0.003f); o.anchor = a.anchorVer; }
        ovAlpha(o, al);
        ovShow(o, true);
    }
}

// filled polygon (ear clipping) into the line batch
static void fillPoly(const std::vector<V2>& P, const float* c) {
    auto toN = [](V2 p) { float x = (p.x - gFM.minx) / gFM.w * 2 - 1; return V2{gFMmirror ? -x : x, 1 - (p.z - gFM.minz) / gFM.h * 2}; };
    auto tri = [&](V2 p0, V2 p1, V2 p2) { for (V2 q : {p0, p1, p2}) { V2 n = toN(q); gLines.push_back({n.x, n.z, 0, 0, c[0], c[1], c[2], c[3]}); } };
    size_t n = P.size(); if (n < 3) return;
    std::vector<int> idx(n); for (size_t i = 0; i < n; i++) idx[i] = (int)i;
    float area = 0; for (size_t i = 0; i < n; i++) { const V2 &p = P[i], &q = P[(i + 1) % n]; area += p.x * q.z - q.x * p.z; }
    if (area < 0) std::reverse(idx.begin(), idx.end());
    auto cr = [](V2 a, V2 b, V2 c) { return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x); };
    while (idx.size() > 3) {
        bool cut = false; size_t m = idx.size();
        for (size_t i = 0; i < m && !cut; i++) {
            int i0 = idx[(i + m - 1) % m], i1 = idx[i], i2 = idx[(i + 1) % m];
            V2 A = P[i0], B = P[i1], C = P[i2];
            if (cr(A, B, C) <= 1e-9f) continue;
            bool inside = false;
            for (int j : idx) { if (j == i0 || j == i1 || j == i2) continue; V2 q = P[j]; if (cr(A, B, q) >= 0 && cr(B, C, q) >= 0 && cr(C, A, q) >= 0) { inside = true; break; } }
            if (inside) continue;
            tri(A, B, C); idx.erase(idx.begin() + i); cut = true;
        }
        if (!cut) break;   // self-intersecting outline: fan the rest
    }
    for (size_t i = 1; i + 1 < idx.size(); i++) tri(P[idx[0]], P[idx[i]], P[idx[i + 1]]);
}

// zone ceiling / floor: one horizontal overlay each, faces the headset (overlays are one-sided)
static void updateCaps(App& a) {
    auto& S = a.s;
    size_t n = a.room.objs.size() * 2;
    if (gCaps.size() < n) gCaps.resize(n);
    const Device* hmd = nullptr;
    for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd) hmd = &d;
    for (size_t i = 0; i < gCaps.size(); i++) {
        Ov& o = gCaps[i];
        size_t oi = i / 2; bool top = i % 2;
        float al = (i < n && i < a.capAlpha.size() && !a.kpMode) ? a.capAlpha[i] : 0.f;
        if (i >= n) { ovDestroy(o); continue; }
        if (al <= 0.004f) { ovShow(o, false); continue; }
        auto& obj = a.room.objs[oi];
        if (obj.pts.size() < 3) { ovShow(o, false); continue; }
        if (!ovEnsure(o, (top ? "ceil" : "bottom") + std::to_string(oi), "Zone cap")) { a.overlayLimitHit = true; continue; }
        float y = obj.baseY + (top ? obj.height : 0.f);
        int flip = o.extra < 0 ? (top ? 1 : 0) : o.extra;
        if (hmd) { float dy = hmd->rpos.y - y; if (dy < -0.02f) flip = 1; else if (dy > 0.02f) flip = 0; }
        bool alarm = oi < a.capAlarm.size() && a.capAlarm[oi];
        bool flipCh = flip != o.extra;
        if (o.geom != a.geomVer || o.look != a.lookVer || o.alarm != alarm || flipCh) {
            float mnx = 1e9f, mnz = 1e9f, mxx = -1e9f, mxz = -1e9f;
            for (auto& p : obj.pts) { mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z); }
            float pad = 0.03f;
            o.fx = mnx - pad; o.fz = mnz - pad; o.fw = mxx - mnx + pad * 2; o.fh = mxz - mnz + pad * 2;
            float ppm = std::min(200.f, 2048.f / std::max(o.fw, o.fh));
            ovTex(o, (int)(o.fw * ppm), (int)(o.fh * ppm));
            o.fh = o.fw * (float)o.hh / o.w;
            gFM = {o.fx, o.fz, o.fw, o.fh}; gFMmirror = flip != 0;
            const float* col = alarm ? S.alarmColor.data() : obj.color.data();
            float fc[4] = {col[0], col[1], col[2], std::max(0.25f, S.fillAlpha * 0.6f)};
            fillPoly(obj.pts, fc);
            // no outline line on caps (Fixes7): the fill alone, the floor outline has its own option
            flushLines(o); gFMmirror = false;
            ovSubmit(o); ovWidth(o, o.fw);
            o.geom = a.geomVer; o.look = a.lookVer; o.alarm = alarm; o.extra = flip; o.anchor = 0;
        }
        if (o.anchor != a.anchorVer) {
            V3 X(flip ? -1.f : 1.f, 0, 0), Y(0, 0, -1), Z(0, flip ? -1.f : 1.f, 0);
            V3 P(o.fx + o.fw * 0.5f, y + (top ? -0.002f : 0.004f), o.fz + o.fh * 0.5f);
            HmdMatrix34_t m = roomMat(a, X, Y, Z, P);
            VROverlay()->SetOverlayTransformAbsolute(o.h, TrackingUniverseStanding, &m);
            o.anchor = a.anchorVer;
        }
        ovAlpha(o, al);
        ovShow(o, true);
    }
}

// play-area center: cross on the floor
static std::vector<unsigned char> gCenterPx; static int gCenterW = 0, gCenterH = 0; static unsigned gCenterVer = 1, gCenterDrawn = 0;
void rendSetCenterImage(const unsigned char* px, int w, int h) {
    if (px && w > 0 && h > 0) { gCenterPx.assign(px, px + (size_t)w * h * 4); gCenterW = w; gCenterH = h; }
    else { gCenterPx.clear(); gCenterW = gCenterH = 0; }
    gCenterVer++;
}
static void updateCenter(App& a) {
    auto& R = a.room;
    float al = (R.hasCenter && !a.marking) ? a.centerAlpha * a.s.floorAlpha : 0.f;
    if (a.marking || a.kpMode) al = R.hasCenter ? 1.f : 0.f;
    if (al <= 0.004f) { ovShow(gCenter, false); return; }
    if (!ovEnsure(gCenter, "center", "Zone center")) return;
    Ov& o = gCenter;
    bool custom = a.s.centerCustom && !gCenterPx.empty();
    if (o.look != a.lookVer || !o.tex || gCenterDrawn != gCenterVer) {
        const float S = a.s.centerSize;
        if (custom) {
            // own picture (GIF: every frame comes here), width S, height by its proportions
            o.fw = S; o.fh = S * gCenterH / gCenterW; o.fx = -o.fw / 2; o.fz = -o.fh / 2;
            ovTex(o, gCenterW, gCenterH);
            if (o.tex) gCtx->UpdateSubresource(o.tex, 0, nullptr, gCenterPx.data(), gCenterW * 4, 0);
            ovSubmit(o); ovWidth(o, S);
        } else {
            // simple plus; the longer arm with a tick points forward
            o.fx = -S / 2; o.fz = -S / 2; o.fw = S; o.fh = S;
            ovTex(o, 256, 256);
            gFM = {o.fx, o.fz, o.fw, o.fh};
            float c[4] = {1, 1, 1, 1}, lw = std::max(0.015f, a.s.floorLineWidth) * S / 0.6f, r = S * 0.4f;
            lineSeg({-r * 0.7f, 0}, {r * 0.7f, 0}, lw, c); lineSeg({0, -r}, {0, r * 0.7f}, lw, c);
            lineSeg({0, -r}, {-r * 0.2f, -r * 0.8f}, lw, c); lineSeg({0, -r}, {r * 0.2f, -r * 0.8f}, lw, c);
            flushLines(o); ovSubmit(o); ovWidth(o, S);
        }
        o.look = a.lookVer; o.anchor = 0; gCenterDrawn = gCenterVer;
    }
    if (o.anchor != a.anchorVer || o.geom != a.geomVer) {
        float sx = o.fx, sz = o.fz;
        o.fx = R.center.x - o.fw / 2; o.fz = R.center.z - o.fh / 2;
        placeFloor(a, o, 0.005f, R.centerYaw);
        o.fx = sx; o.fz = sz;
        o.anchor = a.anchorVer; o.geom = a.geomVer;
    }
    ovAlpha(o, al);
    ovShow(o, true);
}

// marking / key-point helper on the floor
static void updateMarkFloor(App& a) {
    auto& S = a.s;
    bool want = a.marking || a.kpMode;
    if (!want) { ovShow(gMarkFloor, false); return; }
    bool fresh = gMarkFloor.h == k_ulOverlayHandleInvalid;
    if (!ovEnsure(gMarkFloor, "markfloor", "Zone marking")) return;
    float mnx = 1e9f, mnz = 1e9f, mxx = -1e9f, mxz = -1e9f;
    auto inc = [&](V2 p) { mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z); };
    for (auto& o : a.room.objs) if (o.visible) for (auto& p : o.pts) inc(p);
    for (auto& p : a.markPts) inc(p);
    for (auto& k : a.room.keyPts) inc({k.x, k.z});
    if (a.cursorValid) inc({a.cursor.x, a.cursor.z});
    if (mnx > mxx) { mnx = -3; mxx = 3; mnz = -3; mxz = 3; }
    mnx = std::floor(mnx - 1); mnz = std::floor(mnz - 1); mxx = std::ceil(mxx + 1); mxz = std::ceil(mxz + 1);
    Ov& o = gMarkFloor;
    bool boundsCh = fresh || o.fx != mnx || o.fz != mnz || o.fw != mxx - mnx || o.fh != mxz - mnz;
    o.fx = mnx; o.fz = mnz; o.fw = mxx - mnx; o.fh = mxz - mnz;
    static unsigned lastGeom = 0; static size_t lastMark = 0, lastKp = 0; static V3 lastCur; static float lastDwell = -1;
    bool need = boundsCh || lastGeom != a.geomVer || lastMark != a.markPts.size() || lastKp != a.kpMeasured.size() ||
                (a.cursor - lastCur).len() > 0.01f || std::fabs(a.dwellAcc - lastDwell) > 0.05f;
    if (need) {
        float ppm = std::min(200.f, 2048.f / std::max(o.fw, o.fh));
        ovTex(o, (int)(o.fw * ppm), (int)(o.fh * ppm));
        o.fh = o.fw * (float)o.hh / o.w;
        gFM = {o.fx, o.fz, o.fw, o.fh};
        float lw = S.floorLineWidth;
        for (auto& ob : a.room.objs) {
            if (!ob.visible || ob.pts.size() < 2) continue;
            float c[4] = {ob.color[0], ob.color[1], ob.color[2], 0.6f};
            size_t n = ob.pts.size(), m = ob.closed && n >= 3 ? n : n - 1;
            for (size_t i = 0; i < m; i++) lineSeg(ob.pts[i], ob.pts[(i + 1) % n], lw, c);
        }
        float w[4] = {1, 1, 1, 1}, y[4] = {1, 0.9f, 0.2f, 1}, g[4] = {0.2f, 1, 0.3f, 1}, kc[4] = {1, 0.35f, 0.9f, 1};
        if (a.marking) {
            for (size_t i = 1; i < a.markPts.size(); i++) lineSeg(a.markPts[i - 1], a.markPts[i], lw, w);
            for (auto& p : a.markPts) lineCircle(p, 0.04f, 0.012f, w);
        }
        // key points: stored ones as crosses, the next one to touch highlighted
        for (size_t i = 0; i < a.room.keyPts.size(); i++) {
            V2 p{a.room.keyPts[i].x, a.room.keyPts[i].z};
            bool next = a.kpMode == 2 && i == a.kpMeasured.size();
            lineCircle(p, next ? 0.12f : 0.07f, next ? 0.02f : 0.01f, kc);
            lineSeg({p.x - 0.05f, p.z}, {p.x + 0.05f, p.z}, 0.01f, kc); lineSeg({p.x, p.z - 0.05f}, {p.x, p.z + 0.05f}, 0.01f, kc);
        }
        for (auto& wpt : a.kpMeasured) { V3 r = a.Tinv.apply(wpt); lineCircle({r.x, r.z}, 0.05f, 0.015f, g); }
        if (a.cursorValid) {
            V2 c{a.cursor.x, a.cursor.z};
            lineCircle(c, 0.08f, 0.015f, a.nearFloor || a.kpMode ? g : y);
            if (a.marking && a.markMethod == 2 && a.dwellAcc > 0) lineCircle(c, 0.12f, 0.02f, g, std::min(1.f, a.dwellAcc / S.dwellTime));
            if (a.marking && !a.markPts.empty()) { float d[4] = {1, 1, 1, 0.4f}; lineSeg(a.markPts.back(), c, 0.01f, d); }
        }
        flushLines(o); ovSubmit(o); ovWidth(o, o.fw);
        lastGeom = a.geomVer; lastMark = a.markPts.size(); lastKp = a.kpMeasured.size(); lastCur = a.cursor; lastDwell = a.dwellAcc;
    }
    static unsigned lastAnchor = 0;
    if (need || lastAnchor != a.anchorVer) { placeFloor(a, o, 0.004f); lastAnchor = a.anchorVer; }
    ovAlpha(o, 1.f);
    ovShow(o, true);
}

static void updateFrusta(App& a) {
    auto& S = a.s;
    std::map<std::string, bool> used;
    for (int i = 0; i < (int)a.devs.size(); i++) {
        auto& d = a.devs[i];
        if (!d.present || d.kind != DK_Station || !a.frustumOn.count(d.serial)) continue;
        int state = 0;
        for (auto& st : a.room.stations) if (st.serial == d.serial) state = st.dynamic ? 2 : 1;
        for (auto& m : a.movedStations) if (m == d.serial) state = 3;
        static const std::array<float, 4> cols[4] = {{0.7f, 0.7f, 0.7f, 1}, {0.2f, 1, 0.4f, 1}, {1, 0.6f, 0.1f, 1}, {1, 0.15f, 0.15f, 1}};
        auto col = cols[state];
        float fh, fv, R; stationFov(d.lhVer, fh, fv, R);
        float tx = std::tan(fh * 0.5f * 0.0174533f), ty = std::tan(fv * 0.5f * 0.0174533f);
        // corner rays have length R (real reach), not "R along the axis" (that made 150-degree rays ~19 m long)
        V3 B[4] = {norm(V3(-tx, ty, -1)) * R, norm(V3(tx, ty, -1)) * R, norm(V3(tx, -ty, -1)) * R, norm(V3(-tx, -ty, -1)) * R};
        state = state * 4 + d.lhVer;   // rebuild when the version gets detected
        for (int f = 0; f < 4; f++) {
            std::string key = d.serial + "#" + std::to_string(f);
            used[key] = true;
            Ov& fo = gFrusta[key];
            if (!ovEnsure(fo, "fr." + key, "Station FOV")) continue;
            if (fo.look != a.lookVer || fo.extra != state || !fo.tex) {
                // each side face is a circular sector of radius R (not a triangle: its flat far edge reached
                // only ~1.8 m along the middle of the face, rays looked far too short)
                V3 p1 = B[f], p2 = B[(f + 1) % 4];
                V3 Md = norm(p1 + p2), X = norm(p2 - p1), Y = Md * -1.f, Z = cross(X, Y);
                float half = 0.5f * std::acos(clampf(dot(norm(p1), norm(p2)), -1.f, 1.f));
                float wid = 2 * R * std::sin(half), hgt = R;
                // at most 1024 px: 4096 cost up to 84 MB per station (a soft fill and 2 cm lines do not need it)
                const float ppm = std::min(300.f, 1024.f / std::max(wid, hgt));
                int tw = std::max(16, (int)(wid * ppm)), th = std::max(16, (int)(hgt * ppm));
                ovTex(fo, tw, th);
                CB cb = baseCB(a, col, 0);
                cb.shape = 1; cb.sizeM[0] = wid; cb.sizeM[1] = wid * (float)fo.hh / fo.w; cb.texPx[0] = (float)fo.w; cb.texPx[1] = (float)fo.hh;
                cb.fillA = S.frustumAlpha * 0.35f; cb.lineW = 0.02f; cb.spotOnly = 0;
                drawPattern(fo, cb); ovSubmit(fo);
                ovWidth(fo, wid);
                float hReal = wid * (float)fo.hh / fo.w;
                HmdMatrix34_t m = makeMat(X, Y, Z, Md * (hReal * 0.5f));
                VROverlay()->SetOverlayTransformTrackedDeviceRelative(fo.h, i, &m);
                fo.look = a.lookVer; fo.extra = state;
            }
            ovAlpha(fo, std::min(1.f, S.frustumAlpha * 2.5f));
            ovShow(fo, true);
        }
    }
    for (auto& kv : gFrusta) if (!used.count(kv.first)) ovShow(kv.second, false);
}

// ---------------- device models ----------------
// Games often hide trackers/controllers. We load SteamVR's render model of the device, render it from the
// head's point of view into a texture and put it on a head-facing overlay at the device (an "impostor").
static const char* kModelShader = R"(
cbuffer MCB : register(b0) { row_major float4x4 mvp; row_major float4x4 world; float4 toCam; };
Texture2D tex : register(t0); SamplerState smp : register(s0);
struct VI { float3 p : POSITION; float3 n : NORMAL; float2 uv : TEXCOORD0; };
struct VO { float4 p : SV_Position; float3 n : NORMAL; float2 uv : TEXCOORD0; };
VO VSM(VI v) { VO o; o.p = mul(mvp, float4(v.p, 1)); o.n = mul((float3x3)world, v.n); o.uv = v.uv; return o; }
float4 PSM(VO i) : SV_Target {
    float3 c = tex.Sample(smp, i.uv).rgb;
    float l = 0.45 + 0.55 * saturate(dot(normalize(i.n), toCam.xyz));
    return float4(c * l, 1);
}
)";
struct MCB { float mvp[16], world[16], toCam[4]; };
struct RModel {
    int state = 0;            // 0 loading mesh, 1 loading texture, 2 ready, -1 failed
    RenderModel_t* rm = nullptr;
    ID3D11Buffer *vb = nullptr, *ib = nullptr; UINT nIdx = 0;
    ID3D11ShaderResourceView* srv = nullptr;
    V3 center; float radius = 0.1f;
};
static std::map<std::string, RModel> gRModels;
static void freeModels() {
    for (auto& kv : gRModels) { if (kv.second.vb) kv.second.vb->Release(); if (kv.second.ib) kv.second.ib->Release(); if (kv.second.srv) kv.second.srv->Release();
        if (kv.second.rm && VRRenderModels()) VRRenderModels()->FreeRenderModel(kv.second.rm); }
    gRModels.clear();
}
static ID3D11VertexShader* gVsM; static ID3D11PixelShader* gPsM; static ID3D11InputLayout* gLayM;
static ID3D11Buffer* gMCB; static ID3D11SamplerState* gSmp; static ID3D11DepthStencilState* gDS;
static ID3D11Texture2D* gDepthTex; static ID3D11DepthStencilView* gDSV;
static bool gModelInit = false, gModelFail = false;
static const int kMPx = 256;

static bool modelInit() {
    if (gModelInit || gModelFail) return gModelInit;
    ID3DBlob *vb = nullptr, *pb = nullptr, *err = nullptr;
    if (FAILED(D3DCompile(kModelShader, strlen(kModelShader), "model", nullptr, nullptr, "VSM", "vs_5_0", 0, 0, &vb, &err)) ||
        FAILED(D3DCompile(kModelShader, strlen(kModelShader), "model", nullptr, nullptr, "PSM", "ps_5_0", 0, 0, &pb, &err))) {
        logf("model shader compile failed: %s", err ? (char*)err->GetBufferPointer() : "?"); gModelFail = true; return false;
    }
    gDev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &gVsM);
    gDev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &gPsM);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    gDev->CreateInputLayout(il, 3, vb->GetBufferPointer(), vb->GetBufferSize(), &gLayM);
    vb->Release(); pb->Release();
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(MCB); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    gDev->CreateBuffer(&bd, nullptr, &gMCB);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    gDev->CreateSamplerState(&sd, &gSmp);
    D3D11_DEPTH_STENCIL_DESC dd{}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_LESS;
    gDev->CreateDepthStencilState(&dd, &gDS);
    D3D11_TEXTURE2D_DESC td{}; td.Width = td.Height = kMPx; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_D32_FLOAT;
    td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    gDev->CreateTexture2D(&td, nullptr, &gDepthTex);
    gDev->CreateDepthStencilView(gDepthTex, nullptr, &gDSV);
    gModelInit = true;
    logf("device model renderer ready");
    return true;
}

static RModel* getModel(const std::string& name) {
    RModel& m = gRModels[name];
    if (m.state == 0) {
        auto e = VRRenderModels()->LoadRenderModel_Async(name.c_str(), &m.rm);
        if (e == VRRenderModelError_Loading) return nullptr;
        if (e != VRRenderModelError_None || !m.rm) { logf("render model '%s' load failed: %d", name.c_str(), (int)e); m.state = -1; return nullptr; }
        // geometry
        D3D11_BUFFER_DESC bd{}; bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = m.rm->unVertexCount * sizeof(RenderModel_Vertex_t); bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{m.rm->rVertexData};
        gDev->CreateBuffer(&bd, &sd, &m.vb);
        std::vector<uint32_t> idx(m.rm->rIndexData, m.rm->rIndexData + m.rm->unTriangleCount * 3);
        bd.ByteWidth = (UINT)(idx.size() * 4); bd.BindFlags = D3D11_BIND_INDEX_BUFFER; sd.pSysMem = idx.data();
        gDev->CreateBuffer(&bd, &sd, &m.ib); m.nIdx = (UINT)idx.size();
        V3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
        for (uint32_t i = 0; i < m.rm->unVertexCount; i++) {
            auto& v = m.rm->rVertexData[i].vPosition;
            mn = {std::min(mn.x, v.v[0]), std::min(mn.y, v.v[1]), std::min(mn.z, v.v[2])};
            mx = {std::max(mx.x, v.v[0]), std::max(mx.y, v.v[1]), std::max(mx.z, v.v[2])};
        }
        m.center = (mn + mx) * 0.5f; m.radius = std::max(0.02f, (mx - mn).len() * 0.5f);
        logf("render model '%s': %u verts, %u tris, radius %.3f", name.c_str(), m.rm->unVertexCount, m.rm->unTriangleCount, m.radius);
        m.state = 1;
    }
    if (m.state == 1) {
        RenderModel_TextureMap_t* t = nullptr;
        auto e = VRRenderModels()->LoadTexture_Async(m.rm->diffuseTextureId, &t);
        if (e == VRRenderModelError_Loading) return nullptr;
        unsigned char white[4] = {200, 200, 200, 255};
        D3D11_TEXTURE2D_DESC td{}; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{};
        if (e == VRRenderModelError_None && t && t->format == VRRenderModelTextureFormat_RGBA8_SRGB) {
            td.Width = t->unWidth; td.Height = t->unHeight; sd.pSysMem = t->rubTextureMapData; sd.SysMemPitch = t->unWidth * 4;
        } else { logf("render model '%s' texture: err %d, using grey", name.c_str(), (int)e); td.Width = td.Height = 1; sd.pSysMem = white; sd.SysMemPitch = 4; }
        ID3D11Texture2D* tx = nullptr; gDev->CreateTexture2D(&td, &sd, &tx);
        if (tx) { gDev->CreateShaderResourceView(tx, nullptr, &m.srv); tx->Release(); }
        if (t) VRRenderModels()->FreeTexture(t);
        m.state = 2;
    }
    return m.state == 2 ? &m : nullptr;
}

static void mat4Mul(const float* A, const float* B, float* C) { // row-major, C = A*B
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { float s = 0; for (int k = 0; k < 4; k++) s += A[r * 4 + k] * B[k * 4 + c]; C[r * 4 + c] = s; }
}

static void ringFallback(Ov& o, int dev, bool tracker) {
    ovTex(o, 128, 128);
    gFM = {-0.5f, -0.5f, 1, 1};
    float c[4] = {0.12f, 0.78f, 0.69f, 1};
    lineCircle({0, 0}, 0.38f, 0.08f, c); lineCircle({0, 0}, 0.06f, 0.1f, c);
    flushLines(o); ovSubmit(o); ovWidth(o, tracker ? 0.09f : 0.07f);
    HmdMatrix34_t m = makeMat({1, 0, 0}, {0, 0, -1}, {0, 1, 0}, {0, 0, 0});
    VROverlay()->SetOverlayTransformTrackedDeviceRelative(o.h, dev, &m);
}

static void updateModels(App& a) {
    auto& S = a.s;
    std::map<std::string, bool> used;
    if (!(S.showTrackerModels || S.showControllerModels)) { for (auto& kv : gModels) ovShow(kv.second, false); return; }
    const Device* hmd = nullptr;
    for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd) hmd = &d;
    if (!hmd || !VRRenderModels() || !modelInit()) return;
    V3 E = hmd->pos;
    for (int i = 0; i < (int)a.devs.size(); i++) {
        auto& d = a.devs[i];
        if (!d.present || !d.valid || d.serial.empty()) continue;
        bool want = (d.kind == DK_Tracker && S.showTrackerModels) || (d.kind == DK_Controller && S.showControllerModels);
        if (!want) continue;
        used[d.serial] = true;
        Ov& o = gModels[d.serial];
        if (!ovEnsure(o, "model." + d.serial, "Device model")) continue;
        VROverlay()->SetOverlaySortOrder(o.h, kSort + 5);
        char rmName[256] = {0};
        VRSystem()->GetStringTrackedDeviceProperty(i, Prop_RenderModelName_String, rmName, sizeof rmName);
        RModel* rm = rmName[0] ? getModel(rmName) : nullptr;
        bool failed = !rmName[0] || gRModels[rmName].state == -1;
        if (failed) {
            if (o.extra != 0) { ringFallback(o, i, d.kind == DK_Tracker); o.extra = 0; logf("device %s: no render model, ring marker", d.serial.c_str()); }
            ovAlpha(o, S.modelAlpha); ovShow(o, true); continue;
        }
        if (!rm) continue;   // still loading
        o.extra = 1;
        // device world matrix (row-major 4x4)
        const auto& M = d.m.m;
        float W[16] = {M[0][0], M[0][1], M[0][2], M[0][3], M[1][0], M[1][1], M[1][2], M[1][3], M[2][0], M[2][1], M[2][2], M[2][3], 0, 0, 0, 1};
        V3 P(M[0][0] * rm->center.x + M[0][1] * rm->center.y + M[0][2] * rm->center.z + M[0][3],
             M[1][0] * rm->center.x + M[1][1] * rm->center.y + M[1][2] * rm->center.z + M[1][3],
             M[2][0] * rm->center.x + M[2][1] * rm->center.y + M[2][2] * rm->center.z + M[2][3]);
        V3 Z = norm(E - P); if (Z.len() < 0.5f) Z = {0, 0, 1};
        V3 X = norm(cross(V3(0, 1, 0), Z)); if (X.len() < 0.5f) X = {1, 0, 0};
        V3 Y = cross(Z, X);
        float dist = std::max(0.1f, (E - P).len()), size = rm->radius * 2.3f;
        // view: world -> camera at E looking at P
        float V[16] = {X.x, X.y, X.z, -dot(X, E), Y.x, Y.y, Y.z, -dot(Y, E), Z.x, Z.y, Z.z, -dot(Z, E), 0, 0, 0, 1};
        float f = 2 * dist / size, n = std::max(0.01f, dist - rm->radius * 2), fa = dist + rm->radius * 2;
        float Pm[16] = {f, 0, 0, 0, 0, f, 0, 0, 0, 0, fa / (n - fa), n * fa / (n - fa), 0, 0, -1, 0};
        float VW[16], MVP[16]; mat4Mul(V, W, VW); mat4Mul(Pm, VW, MVP);
        MCB cb; memcpy(cb.mvp, MVP, 64); memcpy(cb.world, W, 64); cb.toCam[0] = Z.x; cb.toCam[1] = Z.y; cb.toCam[2] = Z.z; cb.toCam[3] = 0;
        ovTex(o, kMPx, kMPx);
        if (!o.tex) continue;
        if (a.now >= o.drawAt) {   // picture at 30 fps, position (below) every frame
        o.drawAt = a.now + 0.032;
        float clr[4] = {0, 0, 0, 0};
        gCtx->ClearRenderTargetView(o.rtv, clr);
        gCtx->ClearDepthStencilView(gDSV, D3D11_CLEAR_DEPTH, 1, 0);
        gCtx->OMSetRenderTargets(1, &o.rtv, gDSV);
        gCtx->OMSetDepthStencilState(gDS, 0);
        gCtx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        D3D11_VIEWPORT vp{0, 0, (float)kMPx, (float)kMPx, 0, 1}; gCtx->RSSetViewports(1, &vp); gCtx->RSSetState(gRast);
        D3D11_MAPPED_SUBRESOURCE ms; gCtx->Map(gMCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms); memcpy(ms.pData, &cb, sizeof cb); gCtx->Unmap(gMCB, 0);
        UINT stride = sizeof(RenderModel_Vertex_t), off = 0;
        gCtx->IASetVertexBuffers(0, 1, &rm->vb, &stride, &off);
        gCtx->IASetIndexBuffer(rm->ib, DXGI_FORMAT_R32_UINT, 0);
        gCtx->IASetInputLayout(gLayM); gCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        gCtx->VSSetShader(gVsM, nullptr, 0); gCtx->VSSetConstantBuffers(0, 1, &gMCB);
        gCtx->PSSetShader(gPsM, nullptr, 0); gCtx->PSSetShaderResources(0, 1, &rm->srv); gCtx->PSSetSamplers(0, 1, &gSmp);
        gCtx->DrawIndexed(rm->nIdx, 0, 0);
        gCtx->OMSetDepthStencilState(nullptr, 0);
        ID3D11RenderTargetView* none = nullptr; gCtx->OMSetRenderTargets(1, &none, nullptr);
        ovSubmit(o);
        }
        ovWidth(o, size);
        HmdMatrix34_t om = makeMat(X, Y, Z, P);
        VROverlay()->SetOverlayTransformAbsolute(o.h, TrackingUniverseStanding, &om);
        ovAlpha(o, S.modelAlpha);
        ovShow(o, true);
    }
    for (auto& kv : gModels) if (!used.count(kv.first)) ovShow(kv.second, false);
}

// "mini room": the map panel is locked to the headset, below the line of sight (angle / distance / size in settings)
void rendMini(App& a, const unsigned char* px, int w, int h, bool show) {
    if (!a.vrOk || !VROverlay()) return;
    int dev = -1;
    for (int i = 0; i < (int)a.devs.size(); i++) if (a.devs[i].present && a.devs[i].kind == DK_Hmd) { dev = i; break; }
    if (!show || dev < 0 || VROverlay()->IsDashboardVisible()) { ovShow(gHand, false); return; }
    if (!ovEnsure(gHand, "mini", "RoomSketch mini room")) return;
    VROverlay()->SetOverlaySortOrder(gHand.h, kSort + 10);   // UI panel: on top of our zone quads
    if (px) rendUpload(gHandTex, gHand.h, px, w, h);
    ovWidth(gHand, a.s.miniSize);
    float th = a.s.miniTilt * 0.0174533f, c = std::cos(th), sn = std::sin(th), D = a.s.miniDist;
    // centre: D metres from the eyes, miniTilt degrees below straight ahead; the panel faces the eyes
    HmdMatrix34_t m = makeMat({1, 0, 0}, {0, c, -sn}, {0, sn, c}, {0, -sn * D, -c * D});
    VROverlay()->SetOverlayTransformTrackedDeviceRelative(gHand.h, dev, &m);
    VROverlay()->SetOverlayAlpha(gHand.h, 1.f);
    ovShow(gHand, true);
}

// marking / key points: vertical line from the controller tip down to the floor marks
static void updateTipLine(App& a) {
    bool want = (a.marking || a.kpMode) && a.cursorValid;
    const Device* hmd = nullptr;
    for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd) hmd = &d;
    float y0 = 0.004f, H = a.cursor.y - y0;
    if (!want || !hmd || H < 0.02f) { ovShow(gTip, false); return; }
    if (!ovEnsure(gTip, "tipline", "Zone marking line")) return;
    const float W = 0.008f;
    int col = (a.nearFloor || a.kpMode) ? 1 : 0;
    int hq = std::max(1, (int)std::round(H / 0.01f));      // texture height in 1 cm steps
    if (gTip.extra != hq * 2 + col || !gTip.tex) {
        ovTex(gTip, 4, hq * 5);                              // 2 mm texels: 8 mm wide, hq cm tall
        gFM = {-0.5f, 0, 1, 1};
        float g[4] = {0.2f, 1, 0.3f, 1}, y[4] = {1, 0.9f, 0.2f, 1};
        lineSeg({0, 0}, {0, 1}, 0.6f, col ? g : y);
        flushLines(gTip); ovSubmit(gTip);
        gTip.extra = hq * 2 + col;
    }
    float h = hq * 0.01f;
    ovWidth(gTip, W);
    // billboard around the vertical axis, facing the headset
    V3 E = a.Tinv.apply(hmd->pos), P(a.cursor.x, y0 + h * 0.5f, a.cursor.z);
    V3 Z = norm(V3(E.x - P.x, 0, E.z - P.z)); if (Z.len() < 0.5f) Z = {0, 0, 1};
    V3 Y(0, 1, 0), X = cross(Y, Z);
    HmdMatrix34_t m = roomMat(a, X, Y, Z, P);
    VROverlay()->SetOverlayTransformAbsolute(gTip.h, TrackingUniverseStanding, &m);
    ovAlpha(gTip, 0.9f);
    ovShow(gTip, true);
}

static void hideAll() {
    ovShow(gTip, false);
    for (auto& o : gWalls) ovShow(o, false);
    for (auto& o : gFloors) ovShow(o, false);
    for (auto& o : gCaps) ovShow(o, false);
    ovShow(gMarkFloor, false); ovShow(gCenter, false);
    for (auto& kv : gModels) ovShow(kv.second, false);
    for (auto& kv : gFrusta) ovShow(kv.second, false);
}
// Overlays are created when first shown and used to live until exit, so memory only grew.
// Hidden for a while -> destroy (texture here and its copy in the compositor); all update*()
// functions rebuild a default-constructed Ov from scratch.
static const ULONGLONG kFreeHiddenMs = 30000;
static bool ovFreeHidden(Ov& o, ULONGLONG now) {
    // out of slots: give back the ones we do not show right away
    const ULONGLONG keep = gLimitAt && now - gLimitAt < 10000 ? 1000 : kFreeHiddenMs;
    if (o.h == k_ulOverlayHandleInvalid || o.shown || !o.hiddenAt || now - o.hiddenAt < keep) return false;
    ovDestroy(o);
    return true;
}
static void freeHidden() {
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 1000;
    int n = 0;
    // hidden walls / floors / caps give back the whole overlay (SteamVR has 128 for all programs);
    // a wall that is refused later takes a slot from our rays / models (evictForWall)
    for (auto* v : {&gWalls, &gFloors, &gCaps}) for (auto& o : *v) n += ovFreeHidden(o, now);
    for (Ov* o : {&gMarkFloor, &gCenter, &gTip}) n += ovFreeHidden(*o, now);
    for (auto* m : {&gFrusta, &gModels})
        for (auto it = m->begin(); it != m->end();) { if (ovFreeHidden(it->second, now)) { n++; it = m->erase(it); } else ++it; }
    if (n) { gCtx->Flush(); logf("freed %d hidden overlays/textures (overlays left %d)", n, gOvCount); }   // D3D11 destroys released objects on flush
}

// What this process really uses (DXGI counts all its D3D memory, not only our textures).
// The copies SteamVR's compositor keeps for itself belong to vrcompositor.exe and are not included.
MemInfo rendMemory() {
    const double MB = 1048576.0;
    MemInfo r;
    PROCESS_MEMORY_COUNTERS_EX pm{}; pm.cb = sizeof pm;
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof pm)) { r.ram = pm.WorkingSetSize / MB; r.priv = pm.PrivateUsage / MB; }
    IDXGIDevice* dd = nullptr; IDXGIAdapter* ad = nullptr; IDXGIAdapter3* a3 = nullptr;
    if (gDev && SUCCEEDED(gDev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dd)) && SUCCEEDED(dd->GetAdapter(&ad)) &&
        SUCCEEDED(ad->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&a3))) {
        DXGI_QUERY_VIDEO_MEMORY_INFO loc{}, sys{};
        if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &loc))) { r.gpu = loc.CurrentUsage / MB; r.gpuOk = true; }
        if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &sys))) r.gpuShared = sys.CurrentUsage / MB;
    }
    if (a3) a3->Release();
    if (ad) ad->Release();
    if (dd) dd->Release();
    auto sz = [MB](const Ov& o) { return o.tex ? o.w * (double)o.hh * 4 / MB : 0.0; };
    for (auto& o : gWalls) r.walls += sz(o);
    for (auto& o : gFloors) r.floors += sz(o);
    for (auto& o : gCaps) r.floors += sz(o);
    for (auto& kv : gFrusta) r.rays += sz(kv.second);
    for (auto& kv : gModels) r.models += sz(kv.second);
    for (Ov* o : {&gMarkFloor, &gCenter, &gTip}) r.other += sz(*o);
    return r;
}
// once a minute to the log: shows whether our textures grow or something else does
void rendLogMemory() {
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (!gDev || now < next) return;
    next = now + 60000;
    MemInfo m = rendMemory();
    logf("memory: working set %.0f MB, private %.0f MB, gpu %.0f MB, gpu shared %.0f MB | overlays %d, textures MB: walls %.1f floors %.1f rays %.1f models %.1f other %.1f",
         m.ram, m.priv, m.gpu, m.gpuShared, gOvCount, m.walls, m.floors, m.rays, m.models, m.other);
}

void rendUpdate(App& a) {
    if (!a.vrOk || !VROverlay()) return;
    bool dash = VROverlay()->IsDashboardVisible();
    { static int ld = -1; if (ld != (int)dash) { ld = dash; logf("SteamVR dashboard %s (dashMode=%d)", dash ? "opened" : "closed", a.s.dashMode); } }
    if (dash && a.s.dashMode == 0) { hideAll(); freeHidden(); a.overlayCount = gOvCount; return; }
    gDim = (dash && a.s.dashMode == 1) ? a.s.dashDim : 1.f;
    updateWalls(a);
    updateFloors(a);
    updateCaps(a);
    updateMarkFloor(a);
    updateCenter(a);
    updateTipLine(a);
    updateFrusta(a);
    updateModels(a);
    freeHidden();
    a.overlayCount = gOvCount;
}
