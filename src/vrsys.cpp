#include "app.h"
#include "ui/lang.h"
#include "log.h"
#include <cstring>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <windows.h>

using namespace vr;

static std::string devStr(TrackedDeviceIndex_t i, ETrackedDeviceProperty p) {
    char buf[256] = {0};
    VRSystem()->GetStringTrackedDeviceProperty(i, p, buf, sizeof buf);
    return buf;
}

// Lighthouse version. The model string is the reliable part: 1.0 = "HTC V2-XD/XE" (made by HTC),
// 2.0 = "Valve SR Imp" (made by Valve, also sold by HTC). The mode label (channel) is only a fallback:
// 1.0 stations were seen reporting digits too, so digits alone no longer mean 2.0.
int stationVersion(const std::string& model, const std::string& modeLabel, const std::string& maker) {
    auto has = [](const std::string& s, const char* t) {
        std::string a = s, b = t;
        for (auto& c : a) c = (char)tolower((unsigned char)c);
        for (auto& c : b) c = (char)tolower((unsigned char)c);
        return a.find(b) != std::string::npos;
    };
    if (has(model, "SR Imp") || has(model, "2.0") || has(model, "Valve")) return 2;
    if (has(model, "V2-XD") || has(model, "V2-XE") || has(model, "XD/XE") || has(model, "HTC")) return 1;
    if (has(maker, "Valve")) return 2;
    if (has(maker, "HTC")) return 1;
    if (modeLabel.size() == 1 && isalpha((unsigned char)modeLabel[0])) return 1;   // A / B / C
    if (!modeLabel.empty()) {
        bool digits = true; for (char c : modeLabel) if (c < '0' || c > '9') digits = false;
        int ch = digits ? atoi(modeLabel.c_str()) : 0;
        if (digits && ch > 3) return 2;          // channels 4..16 exist only on 2.0
    }
    return 1;
}
// FOV (deg) and tracking range (m, measured along every ray) per version: 1.0 120x120 / 5 m, 2.0 150x110 / 7 m
void stationFov(int ver, float& h, float& v, float& range) {
    if (ver == 2) { h = 150; v = 110; range = 7.f; }
    else { h = 120; v = 120; range = 5.f; }
}

bool vrInit(App& a) {
    EVRInitError err = VRInitError_None;
    VR_Init(&err, VRApplication_Overlay);
    if (err != VRInitError_None) { logf("VR_Init failed: %d %s", (int)err, VR_GetVRInitErrorAsEnglishDescription(err)); a.status = std::string("SteamVR: ") + VR_GetVRInitErrorAsEnglishDescription(err); return false; }
    a.vrOk = true; a.vrStartTime = a.now; a.autoSelected = false;
    a.anchorReset();   // a new session may have a new origin
    a.status = TR(u8"SteamVR подключён");
    { char rt[512] = {0}; uint32_t n = 0; VR_GetRuntimePath(rt, sizeof rt, &n); logf("VR_Init OK (overlay app). runtime=%s", rt); }
    for (auto& d : a.devs) d = Device();
    // never overwrite SteamVR's own autostart choice: only mirror it
    bool on = false;
    a.autostartKnown = readAutostart(a, on);
    if (a.autostartKnown) a.s.autostart = on;
    logf("autostart: known=%d steamvr_flag=%d", a.autostartKnown, on);
    return true;
}

void vrShutdown(App& a) {
    if (!a.vrOk) return;
    logf("VR shutdown");
    if (a.hideSteamChaperone) setHideChaperone(a, false);
    rendDestroyOverlays();
    VR_Shutdown();
    a.vrOk = false;
}

// ---------------- anchoring ----------------
static Rigid lockY(const App& a, Rigid r) { if (a.s.keepFloorY) r.t.y = 0; return r; }
// stations: the first solve's height error is the floor (SpaceSync offset), later vertical moves (space drag) follow
static Rigid lockYSt(App& a, Rigid r) {
    if (!a.s.keepFloorY) return r;
    if (!a.anchorYBiasSet) { a.anchorYBias = r.t.y - a.T.t.y; a.anchorYBiasSet = true; logf("anchor: floor bias %.4f m", a.anchorYBias); }
    r.t.y -= a.anchorYBias; return r;
}
static void setT(App& a, const Rigid& r0) {
    Rigid r = r0;
    if (std::fabs(angWrap(r.yaw - a.T.yaw)) > 1e-6f || (r.t - a.T.t).len() > 1e-6f) { a.T = r; a.Tinv = r.inv(); a.anchorVer++; }
}
struct FitPair { V3 s, c; float ys, yc; float w = 1.f; };
static Rigid fitRigid(const std::vector<FitPair>& P) {
    Rigid r;
    V3 cs, cc; float W = 0;
    for (auto& p : P) { cs = cs + p.s * p.w; cc = cc + p.c * p.w; W += p.w; }
    if (W <= 0) return r;
    cs = cs * (1.f / W); cc = cc * (1.f / W);
    float num = 0, den = 0, spread = 0;
    for (auto& p : P) {
        V3 s = p.s - cs, c = p.c - cc;
        num += p.w * (c.x * s.z - c.z * s.x); den += p.w * (c.x * s.x + c.z * s.z);
        spread += p.w * (s.x * s.x + s.z * s.z);
    }
    if (P.size() >= 2 && spread > 0.05f) r.yaw = std::atan2(num, den);
    else {
        float sx = 0, sy = 0;
        for (auto& p : P) { float d = angWrap(p.yc - p.ys); sx += p.w * std::cos(d); sy += p.w * std::sin(d); }
        r.yaw = std::atan2(sy, sx);
    }
    r.t = cc - r.rot(cs);
    return r;
}

// The headset recentred / relocalised its own space: HMD and controllers jump together in one frame.
// Move the zone by the same jump so it stays where it was in the room (key points, no anchor, or
// station mode with no station in view; visible stations fix it by themselves).
static void detectRecenter(App& a) {
    struct Prev { bool ok = false; V3 p; float yaw = 0; };
    static Prev prev[k_unMaxTrackedDeviceCount];
    static double prevAt = 0;
    Prev cur[k_unMaxTrackedDeviceCount];
    int hmd = -1;
    for (int i = 0; i < (int)a.devs.size() && i < (int)k_unMaxTrackedDeviceCount; i++) {
        auto& d = a.devs[i];
        if (!d.present || !d.valid || (d.kind != DK_Hmd && d.kind != DK_Controller)) continue;
        cur[i] = {true, d.pos, matYaw(d.m)};
        if (d.kind == DK_Hmd) hmd = i;
    }
    bool recent = a.now - prevAt < 0.15;
    if (hmd >= 0 && prev[hmd].ok && recent) {
        Rigid D; D.yaw = angWrap(cur[hmd].yaw - prev[hmd].yaw);
        float dp = std::hypot(cur[hmd].p.x - prev[hmd].p.x, cur[hmd].p.z - prev[hmd].p.z);
        if (dp > 0.3f || std::fabs(D.yaw) > 0.7f) {
            D.t = cur[hmd].p - D.rot(prev[hmd].p);
            D.t.y = 0;
            int agree = 0, disagree = 0;
            for (int i = 0; i < (int)k_unMaxTrackedDeviceCount; i++) {
                if (i == hmd || !cur[i].ok || !prev[i].ok) continue;
                V3 e = D.apply(prev[i].p) - cur[i].p;
                (std::hypot(e.x, e.z) < 0.2f ? agree : disagree)++;
            }
            bool apply = disagree == 0 && (a.room.anchorMode != AM_Stations || a.anchorUsed == 0);
            logf("hmd jump %.2f m %.1f deg (controllers agree %d, disagree %d) -> %s", dp, D.yaw * 57.2958f, agree, disagree, apply ? "zone follows" : "ignored");
            if (apply) {
                Rigid T; T.yaw = a.T.yaw + D.yaw; T.t = D.rot(a.T.t) + D.t;
                if (a.room.anchorMode == AM_Points) { a.room.ptYaw = T.yaw; a.room.ptT = T.t; a.roomDirty = true; }
                if (a.room.anchorMode == AM_None) a.noneT = T;
                setT(a, T);
                a.setStatus(TR(u8"Шлем сбросил позицию — зона возвращена на место"));
            }
        }
    }
    for (int i = 0; i < (int)k_unMaxTrackedDeviceCount; i++) prev[i] = cur[i];
    prevAt = a.now;
}

static void computeAnchor(App& a) {
    a.movedStations.clear();
    if (a.room.anchorMode == AM_None) {
        a.anchorUsed = 0; a.anchorState = 0; a.anchorMsg = TR(u8"Без привязки: зона в координатах SteamVR");
        setT(a, lockY(a, a.noneT)); return;
    }
    if (a.room.anchorMode == AM_Points) {
        Rigid r; r.yaw = a.room.ptYaw; r.t = a.room.ptT;
        setT(a, lockY(a, r));
        a.anchorUsed = (int)a.room.keyPts.size();
        a.anchorState = a.room.keyPts.size() >= 2 ? 1 : 2;
        a.anchorMsg = a.room.keyPts.size() >= 2 ? TR(u8"Автономное отслеживание, меток: ") + std::to_string(a.room.keyPts.size()) + TR(u8" шт.") : TR(u8"Метки не заданы");
        return;
    }
    struct Pair { V3 s, c; float ys, yc; const StationRef* ref; };
    std::vector<Pair> pairs, dyn;
    for (auto& st : a.room.stations) {
        for (auto& d : a.devs) {
            if (!d.present || !d.valid || d.kind != DK_Station || d.serial != st.serial) continue;
            HmdMatrix34_t sm; memcpy(&sm, st.pose.data(), sizeof sm);
            (st.dynamic ? dyn : pairs).push_back({matPos(sm), d.pos, matYaw(sm), matYaw(d.m), &st});
        }
    }
    if (a.room.stations.empty()) {
        a.anchorUsed = 0; a.anchorState = 0; a.anchorMsg = TR(u8"Станции ещё не привязаны");
        setT(a, Rigid());
        return;
    }
    if (pairs.empty() && dyn.empty()) { if (a.anchorState != 3) logf("anchor: no bound stations visible, holding last T"); a.anchorUsed = 0; a.anchorState = 3; a.anchorMsg = TR(u8"Привязанные станции не видны — держу последнее положение"); return; }

    auto fit = [](const std::vector<Pair>& P, const std::vector<Pair>* D = nullptr, float wd = 0.2f) {
        std::vector<FitPair> f; for (auto& p : P) f.push_back({p.s, p.c, p.ys, p.yc, 1.f});
        if (D) for (auto& p : *D) f.push_back({p.s, p.c, p.ys, p.yc, P.empty() ? 1.f : wd});
        return fitRigid(f);
    };
    auto resid = [](const Rigid& r, const Pair& p) { return (r.apply(p.s) - p.c).len(); };

    Rigid r = fit(pairs.empty() ? dyn : pairs);
    // outlier rejection (moved stations): deadband + 5 cm, always on
    const float thr = a.s.anchorDeadband + 0.05f;
    a.s.anchorMovedThreshold = thr;
    while (pairs.size() >= 3) {
        size_t worst = 0; float wr = 0;
        for (size_t i = 0; i < pairs.size(); i++) { float e = resid(r, pairs[i]); if (e > wr) { wr = e; worst = i; } }
        if (wr < thr) break;
        a.movedStations.push_back(pairs[worst].ref->serial);
        pairs.erase(pairs.begin() + worst);
        r = fit(pairs);
    }
    if (pairs.size() == 2 && resid(r, pairs[0]) > thr) {
        // ambiguous: keep the station that agrees with current transform
        float e0 = (a.T.apply(pairs[0].s) - pairs[0].c).len(), e1 = (a.T.apply(pairs[1].s) - pairs[1].c).len();
        int bad = e0 > e1 ? 0 : 1;
        a.movedStations.push_back(pairs[bad].ref->serial);
        pairs.erase(pairs.begin() + bad);
        r = fit(pairs);
    }
    // "movable" stations: counted with a small weight while they agree with the fixed ones, their place floats
    std::vector<Pair> dynOk;
    if (pairs.empty()) dynOk = dyn;
    else for (auto& p : dyn) if (resid(r, p) < thr * 2) dynOk.push_back(p);
    if (!dynOk.empty()) r = fit(pairs, &dynOk);
    const int nStatic = (int)pairs.size();
    float maxRes = 0; for (auto& p : pairs) maxRes = std::max(maxRes, resid(r, p));
    {
        static double nextDump = 0; static size_t lastMoved = 0;
        if (a.now >= nextDump || a.movedStations.size() != lastMoved) {
            nextDump = a.now + 30; lastMoved = a.movedStations.size();
            for (auto& p : pairs) logf("anchor: station %s residual %.4f m", p.ref->serial.c_str(), resid(r, p));
            for (auto& p : dynOk) logf("anchor: movable station %s residual %.4f m", p.ref->serial.c_str(), resid(r, p));
            for (auto& m : a.movedStations) logf("anchor: station %s EXCLUDED as moved (threshold %.3f)", m.c_str(), thr);
        }
    }
    a.anchorUsed = nStatic + (int)dynOk.size();
    a.anchorState = a.movedStations.empty() ? 1 : 2;
    char buf[200];
    snprintf(buf, sizeof buf, TR(u8"Держится за %d ст.%s"), a.anchorUsed, a.movedStations.empty() ? "" : TR(u8" (часть станций сдвинута)"));
    a.anchorMsg = buf;
    std::vector<std::string> used; for (auto& p : pairs) used.push_back(p.ref->serial); for (auto& p : dynOk) used.push_back(p.ref->serial + "(m)");
    std::sort(used.begin(), used.end());
    std::string set; for (auto& u : used) set += u + ";";
    if (set != a.anchorSet) { logf("anchor: stations in use %d: %s", (int)used.size(), set.c_str()); a.anchorSet = set; a.anchorSetAt = a.now; }

    // headset off the head: SteamVR / SpaceSync may re-centre or lose the space; hold, snap back when it is on again
    if (!a.hmdActive) {
        a.anchorFollow = false; a.anchorSnap = true;
        a.anchorState = 2; a.anchorMsg = TR(u8"Шлем снят — держу положение, вернёт по станциям");
        return;
    }
    if (a.anchorSnap) {
        if (a.now - a.hmdActiveSince < 1.5) return;   // let the tracking settle after putting the headset on
        Rigid rl = lockYSt(a, r);
        logf("anchor: solve from %d stations (+%d movable): yaw %.3f deg t (%.4f %.4f %.4f), was yaw %.3f t (%.4f %.4f %.4f)", nStatic, (int)dynOk.size(),
             r.yaw * 57.2958f, rl.t.x, rl.t.y, rl.t.z, a.T.yaw * 57.2958f, a.T.t.x, a.T.t.y, a.T.t.z);
        setT(a, rl);
        a.anchorSnap = false; a.anchorFollow = false; a.anchorInit = true;
        a.anchorMulti = nStatic >= 2;
        if (a.s.syncChaperone) a.chapSyncAt = a.now + 2.0;
        return;
    }
    if (a.anchorMulti && nStatic < 2 && dynOk.empty()) {
        // one station alone cannot tell its own correction from a shift of the whole space
        a.anchorState = 2; a.anchorMsg = TR(u8"Видна 1 станция — держу последнее положение");
        return;
    }
    if (nStatic >= 2) a.anchorMulti = true;
    // absolute: the zone is where the learned layout says; it moves only when off by more than the dead zone
    // (nothing accumulates: small errors are never added up, the solve is always against the same layout)
    Rigid rl = lockYSt(a, r);
    float off = (rl.t - a.T.t).len() + std::fabs(angWrap(rl.yaw - a.T.yaw)) * 2.f;   // rotation counted at 2 m
    if (a.anchorFollow || off > a.s.anchorDeadband) {
        if (!a.anchorFollow) logf("anchor: zone off by %.3f m (dead zone %.3f) -> follows, stations %d", off, a.s.anchorDeadband, a.anchorUsed);
        a.anchorGoal = rl; a.anchorFollow = true;
        if (off > 0.3f) { setT(a, rl); a.anchorFollow = false; if (a.s.syncChaperone) a.chapSyncAt = a.now + 2.0; }   // jump: space drag / re-centre
    }
    // learn the layout: average where every station is in room space (SteamVR keeps refining station poses,
    // the bound snapshot is one noisy moment); after 1 min of good data (at most 5 min) it is stored in the room
    if (nStatic >= 2 && maxRes < 0.03f && !a.anchorFollow) {
        Rigid ri = r.inv();
        for (auto& p : dynOk) {
            // floating station: its place follows slowly (it gets carried around)
            float* m = const_cast<StationRef*>(p.ref)->pose.data();
            V3 q = ri.apply(p.c), o(m[3], m[7], m[11]), nq = o + (q - o) * 0.05f;
            m[3] = nq.x; m[7] = nq.y; m[11] = nq.z;
        }
        if (!a.learned) {
            if (a.learnSince < 0) { a.learnSince = a.now; logf("anchor: learning station layout"); }
            for (auto& p : pairs) { auto& L = a.learn[p.ref->serial]; L.sum = L.sum + ri.apply(p.c); L.n += 1; }
            a.learnGood += 0.25;
            if (a.learnGood >= 60 || (a.now - a.learnSince >= 300 && a.learnGood >= 20)) {
                a.learned = true;
                for (auto& st : a.room.stations) {
                    auto it = a.learn.find(st.serial);
                    if (st.dynamic || it == a.learn.end() || it->second.n < 40) continue;
                    V3 q = it->second.sum * (1.f / it->second.n);
                    float* m = st.pose.data();
                    logf("anchor: learned %s (%d samples): moved %.4f m", st.serial.c_str(), (int)it->second.n, (q - V3(m[3], m[7], m[11])).len());
                    m[3] = q.x; m[7] = q.y; m[11] = q.z;
                }
                a.roomDirty = true;
                a.setStatus(TR(u8"Расположение станций изучено и сохранено"));
            }
        }
    }
}

void bindStations(App& a) {
    // bake current transform into geometry so the zone stays where it is
    for (auto& o : a.room.objs)
        for (auto& p : o.pts) { V3 w = a.T.apply({p.x, 0, p.z}); p = {w.x, w.z}; }
    float dy = a.T.t.y;
    for (auto& o : a.room.objs) o.baseY += dy;
    for (auto& k : a.room.keyPts) k = a.T.apply(k);
    { V3 c = a.T.apply({a.room.center.x, 0, a.room.center.z}); a.room.center = {c.x, c.z}; a.room.centerYaw = angWrap(a.room.centerYaw + a.T.yaw); }
    std::vector<StationRef> old = a.room.stations;
    a.room.stations.clear();
    for (auto& o : old) {
        bool seen = false;
        for (auto& d : a.devs) if (d.present && d.kind == DK_Station && d.valid && d.serial == o.serial) seen = true;
        if (seen) continue;
        StationRef r = o; float* m = r.pose.data();
        for (int c = 0; c < 3; c++) { V3 v = a.T.rot({m[c], m[4 + c], m[8 + c]}); m[c] = v.x; m[4 + c] = v.y; m[8 + c] = v.z; }
        V3 p = a.T.apply({m[3], m[7], m[11]}); m[3] = p.x; m[7] = p.y; m[11] = p.z;
        a.room.stations.push_back(r);
        logf("bind: station %s not visible, kept (moved with the zone)", r.serial.c_str());
    }
    for (auto& d : a.devs) {
        if (!d.present || d.kind != DK_Station || !d.valid) continue;
        StationRef r; r.serial = d.serial; r.model = d.model;
        memcpy(r.pose.data(), &d.m, sizeof d.m);
        for (auto& o : old) if (o.serial == d.serial) r.dynamic = o.dynamic;
        a.room.stations.push_back(r);
    }
    for (auto& st : a.room.stations) logf("bind: station %s model=%s pos=(%.3f %.3f %.3f) dynamic=%d", st.serial.c_str(), st.model.c_str(), st.pose[3], st.pose[7], st.pose[11], st.dynamic);
    logf("bind: baked T yaw %.3f deg t (%.4f %.4f %.4f) into geometry, %d stations", a.T.yaw * 57.2958f, a.T.t.x, a.T.t.y, a.T.t.z, (int)a.room.stations.size());
    a.T = Rigid(); a.Tinv = Rigid();
    a.anchorReset();
    a.geomVer++; a.anchorVer++; a.roomDirty = true;
    a.setStatus(TR(u8"Станции привязаны: ") + std::to_string(a.room.stations.size()));
}

void hmdActivity(App& a, bool active) {
    if (active == a.hmdActive) return;
    a.hmdActive = active;
    if (active) a.hmdActiveSince = a.now;
    else for (auto& d : a.devs) if (d.present && d.kind == DK_Hmd) a.hmdOffPos = d.pos;
    logf("hmd: %s", active ? "put on -> zone will be re-solved from stations" : "taken off -> zone held");
    a.forceAnchor = true;
}

void roomReplaced(App& a) {
    logf("room replaced: '%s' file='%s' objs=%d stations=%d anchorMode=%d keyPts=%d center=%d", a.room.name.c_str(), a.roomFile.c_str(),
         (int)a.room.objs.size(), (int)a.room.stations.size(), a.room.anchorMode, (int)a.room.keyPts.size(), a.room.hasCenter);
    a.selObj = -1; a.geomVer++; a.anchorVer++; a.roomVer++; a.forceAnchor = true;
    a.anchorReset(); a.alarmHold.clear();
    if (a.marking) { a.marking = false; a.markPts.clear(); }
    a.kpMode = 0; a.kpMeasured.clear();
    Rigid r; if (a.room.anchorMode == AM_Points) { r.yaw = a.room.ptYaw; r.t = a.room.ptT; }
    a.T = r; a.Tinv = r.inv();
}
bool deviceIgnored(const App& a, const std::string& serial) {
    for (auto& s : a.s.ignoredDevs) if (s == serial) return true;
    return false;
}

// ---------------- key points ----------------
void kpStart(App& a, int mode) {
    if (a.marking) markFinish(a, false);
    a.kpMode = mode; a.kpMeasured.clear();
    logf("keypoints: start mode=%d (1 capture, 2 restore), stored=%d", mode, (int)a.room.keyPts.size());
    a.setStatus(mode == 1 ? TR(u8"Автономное отслеживание: касайтесь меток и жмите курок") : TR(u8"Восстановление: касайтесь меток в том же порядке"));
}
void kpAdd(App& a) {
    if (!a.kpMode || !a.cursorValid) return;
    a.kpMeasured.push_back(a.cursorWorld);
    logf("keypoints: #%d world=(%.4f %.4f %.4f) dev=%d", (int)a.kpMeasured.size(), a.cursorWorld.x, a.cursorWorld.y, a.cursorWorld.z, a.cursorDev);
    if (a.cursorDev >= 0) a.devs[a.cursorDev].hapticT = 0.08f;
    if (a.kpMode == 2 && a.kpMeasured.size() >= a.room.keyPts.size()) kpFinish(a, true);
}
void kpUndo(App& a) { if (a.kpMode && !a.kpMeasured.empty()) a.kpMeasured.pop_back(); }
void kpFinish(App& a, bool apply) {
    int mode = a.kpMode; a.kpMode = 0;
    if (!apply) { logf("keypoints: cancelled"); a.kpMeasured.clear(); a.setStatus(TR(u8"Отменено")); return; }
    if (mode == 1) {
        if (a.kpMeasured.size() < 2) { a.setStatus(TR(u8"Нужно минимум 2 точки")); a.kpMeasured.clear(); return; }
        a.room.keyPts.clear();
        for (auto& w : a.kpMeasured) a.room.keyPts.push_back(a.Tinv.apply(w));
        if (a.room.anchorMode == AM_Points) { a.room.ptYaw = a.T.yaw; a.room.ptT = a.T.t; }
        a.roomDirty = true; a.geomVer++;
        a.setStatus(TR(u8"Запомнено меток: ") + std::to_string(a.room.keyPts.size()));
        for (auto& k : a.room.keyPts) logf("keypoints: stored room=(%.4f %.4f %.4f)", k.x, k.y, k.z);
    } else if (mode == 2) {
        size_t n = std::min(a.kpMeasured.size(), a.room.keyPts.size());
        if (n < 2) { a.setStatus(TR(u8"Нужно минимум 2 точки")); a.kpMeasured.clear(); return; }
        std::vector<FitPair> P;
        for (size_t i = 0; i < n; i++) P.push_back({a.room.keyPts[i], a.kpMeasured[i], 0, 0, 1.f});
        Rigid r = lockY(a, fitRigid(P));
        float err = 0; for (auto& p : P) err = std::max(err, (r.apply(p.s) - p.c).len());
        for (size_t i = 0; i < n; i++) logf("keypoints: pair %d room=(%.3f %.3f %.3f) world=(%.3f %.3f %.3f) residual %.4f", (int)i, P[i].s.x, P[i].s.y, P[i].s.z, P[i].c.x, P[i].c.y, P[i].c.z, (r.apply(P[i].s) - P[i].c).len());
        logf("keypoints: restore fit yaw %.3f deg t (%.4f %.4f %.4f) max err %.4f m, anchorMode=%d", r.yaw * 57.2958f, r.t.x, r.t.y, r.t.z, err, a.room.anchorMode);
        if (a.room.anchorMode == AM_Points) { a.room.ptYaw = r.yaw; a.room.ptT = r.t; a.T = r; a.Tinv = r.inv(); a.anchorVer++; }
        else if (a.room.anchorMode == AM_Stations) { a.T = r; a.Tinv = r.inv(); bindStations(a); }
        else {
            for (auto& o : a.room.objs) { for (auto& p : o.pts) { V3 w = r.apply({p.x, 0, p.z}); p = {w.x, w.z}; } o.baseY += r.t.y; }
            for (auto& k : a.room.keyPts) k = r.apply(k);
            { V3 c = r.apply({a.room.center.x, 0, a.room.center.z}); a.room.center = {c.x, c.z}; a.room.centerYaw = angWrap(a.room.centerYaw + r.yaw); }
            a.anchorVer++;
        }
        a.roomDirty = true; a.geomVer++; a.forceAnchor = true; a.snapVer++;
        char b[160]; snprintf(b, sizeof b, TR(u8"Зона восстановлена по %d точкам, расхождение %.1f см"), (int)n, err * 100);
        a.setStatus(b);
    }
    a.kpMeasured.clear();
}

void autoSelectRoom(App& a) {
    int best = 0; std::string bestName;
    for (auto& n : listRooms()) {
        Room r; if (!loadRoom(r, roomPath(n))) continue;
        int m = 0;
        for (auto& st : r.stations)
            for (auto& d : a.devs) if (d.present && d.kind == DK_Station && d.serial == st.serial) m++;
        if (m > best) { best = m; bestName = n; }
    }
    if (best > 0 && bestName != a.roomFile && !a.roomDirty) {
        Room r; loadRoom(r, roomPath(bestName));
        int cur = 0;
        for (auto& st : a.room.stations)
            for (auto& d : a.devs) if (d.present && d.kind == DK_Station && d.serial == st.serial) cur++;
        logf("autoSelectRoom: best '%s' matches %d, current matches %d", bestName.c_str(), best, cur);
        if (best > cur) {
            a.room = r; a.roomFile = bestName; a.s.lastRoom = bestName;
            roomReplaced(a); a.setStatus(TR(u8"Автовыбор комнаты: ") + bestName);
        }
    }
}

// ---------------- chaperone ----------------
void syncChaperone(App& a, bool automatic) {
    if (!a.vrOk || !VRChaperoneSetup()) return;
    const ZoneObject* b = nullptr;
    for (auto& o : a.room.objs) if (o.kind == OK_Boundary && o.pts.size() >= 3) { b = &o; break; }
    if (!b) { a.setStatus(TR(u8"Нет объекта-границы для Chaperone")); return; }
    std::vector<HmdQuad_t> q;
    float mnx = 1e9f, mxx = -1e9f, mnz = 1e9f, mxz = -1e9f;
    size_t n = b->pts.size();
    for (size_t i = 0; i < n; i++) {
        V2 p0 = b->pts[i], p1 = b->pts[(i + 1) % n];
        V3 w0 = a.T.apply({p0.x, b->baseY, p0.z}), w1 = a.T.apply({p1.x, b->baseY, p1.z});
        HmdQuad_t h;
        h.vCorners[0] = {w0.x, w0.y, w0.z};
        h.vCorners[1] = {w1.x, w1.y, w1.z};
        h.vCorners[2] = {w1.x, w1.y + b->height, w1.z};
        h.vCorners[3] = {w0.x, w0.y + b->height, w0.z};
        q.push_back(h);
        mnx = std::min(mnx, w0.x); mxx = std::max(mxx, w0.x); mnz = std::min(mnz, w0.z); mxz = std::max(mxz, w0.z);
    }
    auto* cs = VRChaperoneSetup();
    // automatic: same bounds as last time -> nothing to do (don't fight other tools over the working copy)
    std::string sig; for (auto& h : q) for (auto& c : h.vCorners) { char b[48]; snprintf(b, sizeof b, "%.3f,%.3f,%.3f;", c.v[0], c.v[1], c.v[2]); sig += b; }
    if (automatic && sig == a.chapSig) return;
    a.chapSig = sig;
    cs->RevertWorkingCopy();   // pick up the live calibration (incl. space offsets of other tools) before committing
    cs->SetWorkingCollisionBoundsInfo(q.data(), (uint32_t)q.size());
    cs->SetWorkingPlayAreaSize(mxx - mnx, mxz - mnz);
    bool ok = cs->CommitWorkingCopy(EChaperoneConfigFile_Live);
    logf("chaperone: wrote %d quads, play area %.2fx%.2f, commit=%d", (int)q.size(), mxx - mnx, mxz - mnz, ok);
    a.setStatus(TR(u8"Граница записана в SteamVR Chaperone"));
}

void setHideChaperone(App& a, bool hide) {
    if (!a.vrOk) return;
    EVRSettingsError e;
    if (hide) {
        int v = VRSettings()->GetInt32(k_pch_CollisionBounds_Section, k_pch_CollisionBounds_ColorGammaA_Int32, &e);
        if (a.savedChapAlpha < 0) a.savedChapAlpha = (e == VRSettingsError_None && v > 0) ? v : 255;
        VRSettings()->SetInt32(k_pch_CollisionBounds_Section, k_pch_CollisionBounds_ColorGammaA_Int32, 0, &e);
    } else if (a.savedChapAlpha >= 0) {
        VRSettings()->SetInt32(k_pch_CollisionBounds_Section, k_pch_CollisionBounds_ColorGammaA_Int32, a.savedChapAlpha, &e);
        a.savedChapAlpha = -1;
    }
    a.hideSteamChaperone = hide;
    logf("chaperone: hide=%d savedAlpha=%d", hide, a.savedChapAlpha);
}

static const char* kAppKey = "local.roomsketch";
static void ensureManifest() {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::filesystem::path p(exe);
    auto man = p.parent_path() / "roomsketch.vrmanifest";
    // old names (EZRoom, Zone Anchor): unregister, carry over the user's autostart choice once
    bool oldAuto = false, hadOld = false;
    for (const char* old : {"ezroom", "zoneanchor"}) {
        std::string key = std::string("local.") + old;
        auto oldMan = p.parent_path() / (std::string(old) + ".vrmanifest");
        std::error_code ec;
        bool inst = VRApplications()->IsApplicationInstalled(key.c_str());
        if (inst) { hadOld = true; oldAuto = oldAuto || VRApplications()->GetApplicationAutoLaunch(key.c_str()); }
        if (inst || std::filesystem::exists(oldMan, ec)) VRApplications()->RemoveApplicationManifest(oldMan.u8string().c_str());
        if (std::filesystem::exists(oldMan, ec)) std::filesystem::remove(oldMan, ec);
    }
    // binary_path_windows is resolved relative to the manifest's folder (an absolute path there = SteamVR never starts us)
    std::string bin = p.filename().u8string();
    std::string want = std::string("{\"source\":\"builtin\",\"applications\":[{\"app_key\":\"") + kAppKey + "\",\"launch_type\":\"binary\","
        "\"binary_path_windows\":\"" + bin + "\",\"arguments\":\"--steamvr\",\"is_dashboard_overlay\":true,"
        "\"strings\":{\"en_us\":{\"name\":\"RoomSketch\",\"description\":\"Custom anchored play zone\"}}}]}";
    std::string cur;
    { std::ifstream f(man, std::ios::binary); if (f) cur.assign(std::istreambuf_iterator<char>(f), {}); }
    if (cur != want) { std::ofstream f(man, std::ios::binary); f << want; }
    if (cur != want || !VRApplications()->IsApplicationInstalled(kAppKey)) {
        auto e = VRApplications()->AddApplicationManifest(man.u8string().c_str(), false);
        logf("manifest: registered %s -> err %d (changed=%d)", man.u8string().c_str(), (int)e, cur != want);
    }
    if (hadOld && oldAuto) { VRApplications()->SetApplicationAutoLaunch(kAppKey, true); logf("autostart: migrated from old app key"); }
}
bool readAutostart(App& a, bool& on) {
    if (!a.vrOk || !VRApplications()) return false;
    ensureManifest();   // registers app so it is listed in SteamVR startup apps; never touches the flag
    if (!VRApplications()->IsApplicationInstalled(kAppKey)) return false;
    on = VRApplications()->GetApplicationAutoLaunch(kAppKey);
    return true;
}
void setAutostart(App& a, bool on) {
    if (!a.vrOk || !VRApplications()) return;
    ensureManifest();
    auto e = VRApplications()->SetApplicationAutoLaunch(kAppKey, on);
    logf("autostart: user set %d -> err %d", on, (int)e);
    a.s.autostart = VRApplications()->GetApplicationAutoLaunch(kAppKey);
    a.autostartKnown = true;
}

// ---------------- marking ----------------
static void haptic(App& a, int dev, float sec) { if (dev >= 0) a.devs[dev].hapticT = std::max(a.devs[dev].hapticT, sec); }

void markStart(App& a, int obj) {
    logf("marking: start obj=%d method=%d", obj, a.markMethod);
    a.marking = true; a.markObj = obj; a.markPts.clear(); a.dwellAcc = 0; a.walkSamples.clear();
    if (a.kpMode) kpFinish(a, false);
    a.setStatus(TR(u8"Разметка: ") + a.room.objs[obj].name);
}
void markAddCursor(App& a) {
    if (!a.marking || !a.cursorValid) return;
    a.markPts.push_back({a.cursor.x, a.cursor.z});
    haptic(a, a.cursorDev, 0.05f);
}
void markUndo(App& a) { if (a.marking && !a.markPts.empty()) a.markPts.pop_back(); }
void markFinish(App& a, bool apply) {
    logf("marking: finish apply=%d raw points=%d", apply, (int)a.markPts.size());
    if (apply && a.markObj >= 0 && a.markObj < (int)a.room.objs.size() && a.markPts.size() >= 2) {
        auto& o = a.room.objs[a.markObj];
        o.pts = a.markMethod <= 1 ? walkSimplify(a.markPts) : a.markPts;
        a.roomDirty = true; a.geomVer++;
        a.setStatus(TR(u8"Разметка применена: ") + std::to_string(o.pts.size()) + TR(u8" точек"));
    }
    a.marking = false; a.markPts.clear();
}
void setCenterFromController(App& a) {
    if (!a.cursorValid) { a.setStatus(TR(u8"Контроллер не виден")); return; }
    a.room.hasCenter = true; a.room.center = {a.cursor.x, a.cursor.z};
    if (a.cursorDev >= 0) {
        // heading = where the controller points; held vertically -> its top side
        const auto& m = a.devs[a.cursorDev].m;
        V3 f = a.Tinv.rot(matCol(m, 2) * -1.f);
        if (std::hypot(f.x, f.z) < 0.35f) f = a.Tinv.rot(matCol(m, 1)) * (f.y < 0 ? 1.f : -1.f);
        if (std::hypot(f.x, f.z) > 0.1f) a.room.centerYaw = std::atan2(-f.x, -f.z);
    }
    a.roomDirty = true; a.geomVer++;
    if (a.cursorDev >= 0) a.devs[a.cursorDev].hapticT = 0.1f;
    a.setStatus(TR(u8"Центр зоны отмечен"));
}
void markSetHeight(App& a) {
    if (!a.cursorValid || a.selObj < 0 || a.selObj >= (int)a.room.objs.size()) return;
    auto& o = a.room.objs[a.selObj];
    o.height = std::max(0.05f, a.cursor.y - o.baseY);
    a.roomDirty = true; a.geomVer++;
}

void markSetBase(App& a) {
    if (!a.cursorValid || a.selObj < 0 || a.selObj >= (int)a.room.objs.size()) return;
    auto& o = a.room.objs[a.selObj];
    float top = o.baseY + o.height;                 // the top of the wall stays where it was
    o.baseY = a.cursor.y;
    o.height = std::max(0.05f, top - o.baseY);
    a.roomDirty = true; a.geomVer++;
}

static void dpRec(const std::vector<V2>& p, size_t i0, size_t i1, float tol, std::vector<char>& keep) {
    float best = -1; size_t bi = 0;
    for (size_t i = i0 + 1; i < i1; i++) { float d = distSeg2(p[i], p[i0], p[i1]); if (d > best) { best = d; bi = i; } }
    if (best > tol) { keep[bi] = 1; dpRec(p, i0, bi, tol, keep); dpRec(p, bi, i1, tol, keep); }
}
std::vector<V2> simplifyPoly(const std::vector<V2>& p, float tol, bool closed) {
    if (p.size() < 4) return p;
    // closed: split at the point farthest from the first
    size_t farI = 0; float fd = 0;
    for (size_t i = 1; i < p.size(); i++) { float d = std::hypot(p[i].x - p[0].x, p[i].z - p[0].z); if (d > fd) { fd = d; farI = i; } }
    std::vector<char> keep(p.size(), 0);
    keep[0] = 1; keep.back() = 1;
    if (closed && farI > 0) { keep[farI] = 1; dpRec(p, 0, farI, tol, keep); dpRec(p, farI, p.size() - 1, tol, keep); }
    else dpRec(p, 0, p.size() - 1, tol, keep);
    std::vector<V2> out;
    for (size_t i = 0; i < p.size(); i++) if (keep[i]) out.push_back(p[i]);
    if (closed && out.size() > 3 && std::hypot(out.back().x - out[0].x, out.back().z - out[0].z) < tol * 2) out.pop_back();
    return out;
}


// automatic simplification of a walked outline: no point count / smoothing to tune. Douglas-Peucker at 3.5 cm
// (hand tremor and the angular bins are below it), then vertices that barely turn (< 10 deg) are dropped:
// a straight wall ends up as one segment instead of ten points along it
std::vector<V2> walkSimplify(const std::vector<V2>& raw) {
    std::vector<V2> p = simplifyPoly(raw, 0.035f, true);
    for (bool again = true; again && p.size() > 3;) {
        again = false;
        for (size_t i = 0; i < p.size() && p.size() > 3; i++) {
            const V2 &A = p[(i + p.size() - 1) % p.size()], &B = p[i], &C = p[(i + 1) % p.size()];
            float ux = B.x - A.x, uz = B.z - A.z, vx = C.x - B.x, vz = C.z - B.z;
            float lu = std::hypot(ux, uz), lv = std::hypot(vx, vz);
            if (lu < 1e-4f || lv < 1e-4f) { p.erase(p.begin() + i); again = true; break; }
            float c = (ux * vx + uz * vz) / (lu * lv);
            if (c > 0.985f && distSeg2(B, A, C) < 0.06f) { p.erase(p.begin() + i); again = true; break; }
        }
    }
    return p;
}

// "walk the edge": collect HMD/controller positions, keep the farthest sample per angular bin around the center
static void updateWalk(App& a) {
    for (auto& d : a.devs) {
        if (!d.present || !d.valid) continue;
        if (d.kind != DK_Controller) continue;
        if (a.s.markHand == 1 && d.role != 1) continue;   // only the controller chosen in settings
        if (a.s.markHand == 2 && d.role != 2) continue;
        if (!(d.buttons & ButtonMaskFromId(k_EButton_SteamVR_Trigger))) continue;   // drawn only while the trigger is held
        V2 p{d.rpos.x, d.rpos.z};
        bool far_ = true;
        for (size_t k = a.walkSamples.size() > 40 ? a.walkSamples.size() - 40 : 0; k < a.walkSamples.size(); k++)
            if (std::hypot(a.walkSamples[k].x - p.x, a.walkSamples[k].z - p.z) < 0.03f) { far_ = false; break; }
        if (far_) a.walkSamples.push_back(p);
    }
    if (a.now < a.walkNext || a.walkSamples.size() < 3) return;
    a.walkNext = a.now + 0.2;
    float mnx = 1e9f, mxx = -1e9f, mnz = 1e9f, mxz = -1e9f;
    for (auto& p : a.walkSamples) { mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z); }
    V2 c{(mnx + mxx) / 2, (mnz + mxz) / 2};
    // bins by the size of the walked area: about one per 4 cm of outline
    float rr = 0; for (auto& p : a.walkSamples) rr += std::hypot(p.x - c.x, p.z - c.z);
    rr /= a.walkSamples.size();
    int nb = std::max(24, std::min(720, (int)(6.2831853f * rr / 0.04f)));
    std::vector<float> best(nb, -1); std::vector<V2> bp(nb);
    for (auto& p : a.walkSamples) {
        float dx = p.x - c.x, dz = p.z - c.z, r = std::hypot(dx, dz);
        int b = (int)((std::atan2(dz, dx) + 3.14159265f) / 6.2831853f * nb) % nb;
        if (r > best[b]) { best[b] = r; bp[b] = p; }
    }
    a.walkRaw.clear();
    for (int b = 0; b < nb; b++) if (best[b] > 0) {
        V2 p = bp[b];
        if (a.s.walkInset != 0) { float k = std::max(0.f, best[b] - a.s.walkInset) / best[b]; p = {c.x + (p.x - c.x) * k, c.z + (p.z - c.z) * k}; }
        a.walkRaw.push_back(p);
    }
    a.markPts = walkSimplify(a.walkRaw);
}

static void updateMarking(App& a, float dt) {
    // pick controller
    int best = -1; float by = 1e9f;
    for (int i = 0; i < (int)a.devs.size(); i++) {
        auto& d = a.devs[i];
        if (!d.present || !d.valid || d.kind != DK_Controller) continue;
        if (a.s.markHand == 1 && d.role != 1) continue;
        if (a.s.markHand == 2 && d.role != 2) continue;
        V3 tip = d.pos + matCol(d.m, 2) * (-a.s.tipOffset);
        if (tip.y < by) { by = tip.y; best = i; }
    }
    a.cursorValid = best >= 0; a.cursorDev = best;
    if (best < 0) return;
    auto& d = a.devs[best];
    a.cursorWorld = d.pos + matCol(d.m, 2) * (-a.s.tipOffset);
    a.cursor = a.Tinv.apply(a.cursorWorld);
    float base = (a.markObj >= 0 && a.markObj < (int)a.room.objs.size()) ? a.room.objs[a.markObj].baseY : 0.f;
    a.nearFloor = a.cursor.y < base + a.s.markFloorHeight;

    // trigger / grip on any controller (legacy state; may be blocked by some games)
    for (int i = 0; i < (int)a.devs.size(); i++) {
        auto& c = a.devs[i];
        if (!c.present || c.kind != DK_Controller) continue;
        VRControllerState_t st;
        if (!VRSystem()->GetControllerState(i, &st, sizeof st)) continue;
        uint64_t trig = ButtonMaskFromId(k_EButton_SteamVR_Trigger), grip = ButtonMaskFromId(k_EButton_Grip);
        c.buttons = st.ulButtonPressed;
        if (a.marking && a.markMethod != 1 && (st.ulButtonPressed & trig) && !(c.prevButtons & trig)) markAddCursor(a);
        if (a.marking && (st.ulButtonPressed & grip) && !(c.prevButtons & grip)) { markUndo(a); haptic(a, i, 0.1f); }
        if (a.kpMode && (st.ulButtonPressed & trig) && !(c.prevButtons & trig)) kpAdd(a);
        if (a.kpMode && (st.ulButtonPressed & grip) && !(c.prevButtons & grip)) { kpUndo(a); haptic(a, i, 0.1f); }
        c.prevButtons = st.ulButtonPressed;
    }
    if (!a.marking) return;
    V2 cp{a.cursor.x, a.cursor.z};
    auto lastDist = [&]() { return a.markPts.empty() ? 1e9f : std::hypot(cp.x - a.markPts.back().x, cp.z - a.markPts.back().z); };
    if (a.markMethod == 0 && a.nearFloor && lastDist() > a.s.traceStep) a.markPts.push_back(cp);
    if (a.markMethod == 1) updateWalk(a);
    if (a.markMethod == 2) {
        if (a.nearFloor) {
            if ((a.cursor - a.dwellRef).len() > a.s.dwellTol) { a.dwellRef = a.cursor; a.dwellAcc = 0; }
            else a.dwellAcc += dt;
            if (a.dwellAcc >= a.s.dwellTime && lastDist() > 0.15f) { a.markPts.push_back(cp); haptic(a, best, 0.08f); a.dwellAcc = -1e9f; }
        } else a.dwellAcc = 0;
    }
}

// ---------------- segments / visibility ----------------
void rebuildSegs(App& a) {
    // keep fade / alarm state of walls that still exist: a full reset made every wall fade in again and
    // flash after "restore by key points" (the outline was already in place, the walls were not)
    std::map<std::pair<int, int>, Seg> old;
    for (auto& s : a.segs) old[{s.obj, s.i}] = s;
    a.segs.clear();
    for (int oi = 0; oi < (int)a.room.objs.size(); oi++) {
        auto& o = a.room.objs[oi];
        if (!o.visible || !o.walls || o.pts.size() < 2) continue;
        size_t n = o.pts.size(), m = o.closed && n >= 3 ? n : n - 1;
        float u = 0;
        for (size_t i = 0; i < m; i++) {
            Seg s; s.obj = oi; s.i = (int)i; s.a = o.pts[i]; s.b = o.pts[(i + 1) % n];
            s.y0 = o.baseY; s.h = o.height; s.len = std::hypot(s.b.x - s.a.x, s.b.z - s.a.z);
            s.u0 = u; u += s.len;
            if (s.len < 0.02f) continue;
            if (o.closed && n >= 3) {
                float dx = (s.b.x - s.a.x) / s.len, dz = (s.b.z - s.a.z) / s.len;
                V2 nrm{-dz, dx}, mid{(s.a.x + s.b.x) * 0.5f, (s.a.z + s.b.z) * 0.5f};
                V2 probe{mid.x + nrm.x * 0.01f, mid.z + nrm.z * 0.01f};
                if (!pointInPoly(probe, o.pts)) nrm = {-nrm.x, -nrm.z};
                s.in = nrm;
            }
            auto it = old.find({oi, (int)i});
            if (it != old.end()) { s.alpha = it->second.alpha; s.target = it->second.target; s.mix = it->second.mix; s.alarm = it->second.alarm; }
            s.glowDirty = true;
            a.segs.push_back(s);
        }
    }
    a.segsGeomVer = a.geomVer;
}

static void updateVisibility(App& a, float dt) {
    auto& S = a.s;
    struct DP { V3 p, pred; float mul; int idx; bool ctrl; };
    std::vector<DP> dps;
    const Device* hmd = nullptr;
    for (int i = 0; i < (int)a.devs.size(); i++) {
        auto& d = a.devs[i];
        if (!d.present || !d.valid) continue;
        if (d.kind == DK_Hmd) hmd = &d;
        if (deviceIgnored(a, d.serial)) continue;
        if (S.ignoreIdle && d.idle && d.kind != DK_Hmd) continue;
        float mul = 0;
        if (d.kind == DK_Hmd && S.useHmd) mul = 1;
        else if (d.kind == DK_Controller && S.useControllers) mul = 1;
        else if ((d.kind == DK_Tracker || d.kind == DK_Other) && S.useTrackers) mul = 1;
        if (mul <= 0) continue;
        float L = S.predict;
        V3 pred = d.rpos + d.rvel * L + d.racc * (0.25f * L * L);
        dps.push_back({d.rpos, pred, mul, i, d.kind == DK_Controller});
    }

    // chill detection
    const ZoneObject* bnd = nullptr;
    for (auto& o : a.room.objs) if (o.kind == OK_Boundary && o.visible && o.closed && o.pts.size() >= 3) { bnd = &o; break; }
    bool rawChill = false;
    if (hmd) {
        V2 h{hmd->rpos.x, hmd->rpos.z};
        if (bnd && !pointInPoly(h, bnd->pts)) {
            float md = 1e9f; size_t n = bnd->pts.size();
            for (size_t i = 0; i < n; i++) md = std::min(md, distSeg2(h, bnd->pts[i], bnd->pts[(i + 1) % n]));
            if (md > S.outsideMargin) rawChill = true;
        }
        for (auto& o : a.room.objs) if (o.chill && o.visible && o.closed && o.pts.size() >= 3 && pointInPoly(h, o.pts)) rawChill = true;
    }
    if (rawChill != a.chill) { a.chillAcc += dt; if (a.chillAcc >= S.outsideDelay) { a.chill = rawChill; a.chillAcc = 0; logf("rest mode: %d", a.chill); } }
    else a.chillAcc = 0;

    // per-device outside boundary / inside alarm objects
    std::vector<char> objAlarm(a.room.objs.size(), 0);
    std::vector<std::vector<V3>> alarmPts(a.room.objs.size());   // where the offending devices are
    a.anyAlarm = false;
    for (auto& dp : dps) {
        V2 p{dp.p.x, dp.p.z};
        bool bad = false;
        for (size_t oi = 0; oi < a.room.objs.size(); oi++) {
            auto& o = a.room.objs[oi];
            if (!o.visible || !o.alarm || !o.closed || o.pts.size() < 3) continue;
            if (o.kind == OK_Sofa) continue;                          // rest zone: being inside is the point, never an alarm
            if ((a.marking && (int)oi == a.markObj) || a.kpMode) continue;   // outline is being redrawn right now
            bool in = pointInPoly(p, o.pts);
            // alarmDist: the alarm starts that far before the wall (inside a boundary / outside an obstacle)
            bool nearEdge = false;
            if (o.alarmDist > 0.001f) {
                size_t n = o.pts.size(); float md = 1e9f;
                for (size_t i = 0; i < n; i++) md = std::min(md, distSeg2(p, o.pts[i], o.pts[(i + 1) % n]));
                nearEdge = md < o.alarmDist;
            }
            bool inY = dp.p.y < o.baseY + o.height + o.alarmDist && dp.p.y > o.baseY - 0.1f - o.alarmDist;
            bool hit = o.kind == OK_Boundary ? (!in || nearEdge) : ((in || nearEdge) && inY);
            if (hit && !a.chill) { objAlarm[oi] = 1; alarmPts[oi].push_back(dp.p); bad = true; }
        }
        auto& d = a.devs[dp.idx];
        if (bad != d.wasOutside) logf("alarm: device %s (%s) %s", d.serial.c_str(), d.kind == DK_Hmd ? "hmd" : d.kind == DK_Controller ? "controller" : "tracker", bad ? "ENTER" : "leave");
        if (bad && !d.wasOutside && dp.ctrl && S.hapticAlarm) d.hapticT = 0.25f;
        d.wasOutside = bad;
        a.anyAlarm |= bad;
    }
    // a hand trembling on the border switched the alarm on and off: keep the walls for 0.4 s after the touch
    a.alarmHold.resize(a.room.objs.size());
    for (size_t oi = 0; oi < a.alarmHold.size(); oi++) {
        auto& h = a.alarmHold[oi];
        if (objAlarm[oi]) { h.until = a.now + 0.4; h.pts = alarmPts[oi]; }
        else if (a.now < h.until && !a.chill && a.room.objs[oi].visible && a.room.objs[oi].alarm) { objAlarm[oi] = 1; alarmPts[oi] = h.pts; }
    }

    for (auto& s : a.segs) {
        float dmin = 1e9f;
        // candidate light spots: every device and its predicted position near this wall; the nearest kGlow win
        // (a fixed small cap made spots of some devices vanish when many trackers came close, e.g. Standable)
        struct Gc { float d; float v[4]; };
        Gc gc[64]; int nc = 0;
        for (auto& dp : dps) {
            for (int k = 0; k < 2; k++) {
                V3 q = k ? dp.pred : dp.p;
                float t; float dh = distSeg2({q.x, q.z}, s.a, s.b, &t);
                float dv = q.y < s.y0 ? s.y0 - q.y : (q.y > s.y0 + s.h ? q.y - s.y0 - s.h : 0);
                float d = std::sqrt(dh * dh + dv * dv) / dp.mul;
                dmin = std::min(dmin, d);
                // the predicted spot coincides with the real one when standing still: skip only true duplicates
                // (a 5 cm cut-off here made the second spot pop in and out = walls flashing abruptly)
                if (k == 1 && (dp.pred - dp.p).len() < 0.01f) continue;
                if (dh < S.spotRadius * 1.5f && nc < 64) { gc[nc].d = dh; gc[nc].v[0] = t * s.len; gc[nc].v[1] = q.y - s.y0; gc[nc].v[2] = dh; gc[nc].v[3] = 0; nc++; }
            }
        }
        if (nc > Seg::kGlow) std::partial_sort(gc, gc + Seg::kGlow, gc + nc, [](const Gc& x, const Gc& y) { return x.d < y.d; });
        int ng = std::min(nc, Seg::kGlow); float g[Seg::kGlow][4];
        for (int i = 0; i < ng; i++) memcpy(g[i], gc[i].v, sizeof g[i]);
        // The light spot reaches the wall at spotRadius, but the fade used to start at 1.5 of it and was over before
        // anything could be seen. Start it when the spot touches the wall; brightness at a given distance is the same.
        float tgt = dmin < S.spotRadius ? smooth01(S.spotRadius * 1.5f, S.spotRadius * 0.5f, dmin) : 0.f;
        // alarm: every wall of the zone shows up, revealed by a sphere growing from the touch point
        bool al = false; const V3* contact = nullptr; float cbest = 1e9f;
        if (objAlarm[s.obj]) for (auto& q : alarmPts[s.obj]) { float dd = distSeg2({q.x, q.z}, s.a, s.b); if (dd < cbest) { cbest = dd; contact = &q; al = true; } }
        if (al) tgt = 1;
        if (al && contact) {
            float dx = (s.b.x - s.a.x) / s.len, dz = (s.b.z - s.a.z) / s.len;
            float u = (contact->x - s.a.x) * dx + (contact->z - s.a.z) * dz;   // may lie beyond the wall: exact 3D distance
            float dpp = std::fabs((contact->x - s.a.x) * -dz + (contact->z - s.a.z) * dx);
            float ry = contact->y - s.y0;
            // the nearest contact may switch to another device: glide there instead of jumping
            if (s.revR > 0.05f) { float k = std::min(1.f, dt * 10); u = s.rev[0] + (u - s.rev[0]) * k; ry = s.rev[1] + (ry - s.rev[1]) * k; dpp = s.rev[2] + (dpp - s.rev[2]) * k; }
            if (std::fabs(u - s.rev[0]) > 0.002f || std::fabs(ry - s.rev[1]) > 0.002f || std::fabs(dpp - s.rev[2]) > 0.002f) { s.rev[0] = u; s.rev[1] = ry; s.rev[2] = dpp; s.glowDirty = true; }
            s.revR = std::min(14.f, s.revR + dt * 3.5f);
        } else s.revR = std::max(0.f, s.revR - dt * 4.f);
        // alarm colour fades in/out instead of switching in one frame
        float mixT = al ? 1.f : 0.f;
        if (s.mix != mixT) {
            float nm = s.mix + (mixT - s.mix) * std::min(1.f, dt * 6.f);
            if (std::fabs(nm - mixT) < 0.02f) nm = mixT;
            if (std::fabs(nm - s.mix) > 0.01f || nm == mixT) { s.mix = nm; s.glowDirty = true; }
        }
        if (std::fabs(s.revR - s.rev[3]) > 0.03f || ((s.revR == 0) != (s.rev[3] == 0))) { s.rev[3] = s.revR; s.glowDirty = true; }
        if (a.chill) {
            if (S.outsideMode == OM_FloorLine || S.outsideMode == OM_Hide) tgt = 0;
            else if (S.outsideMode == OM_Dim) tgt *= 0.25f;
        }
        if (!al && s.revR > 0 && !a.chill) tgt = std::max(tgt, smooth01(0.f, 1.5f, s.revR));   // fade out together with the reveal
        if (a.marking) tgt = std::max(tgt, 0.35f);
        const ZoneObject& so = a.room.objs[s.obj];
        if (so.side != WS_Both && hmd && (s.in.x != 0 || s.in.z != 0) && !al && s.revR <= 0) {
            float side = (hmd->rpos.x - (s.a.x + s.b.x) * 0.5f) * s.in.x + (hmd->rpos.z - (s.a.z + s.b.z) * 0.5f) * s.in.z;
            bool viewerInside = side > 0;
            if ((so.side == WS_Inside) != viewerInside) tgt = 0;
        }
        s.target = tgt;
        s.alpha += (tgt - s.alpha) * std::min(1.f, dt * S.fadeSpeed);
        if (std::fabs(s.alpha - tgt) < 0.003f) s.alpha = tgt;
        if (al != s.alarm) { s.alarm = al; s.glowDirty = true; }
        // glow change detection (quantized)
        bool ch = ng != s.nGlow;
        for (int i = 0; i < ng && !ch; i++) for (int j = 0; j < 3; j++) if (std::fabs(g[i][j] - s.glow[i][j]) > 0.01f) ch = true;
        if (ch) { s.nGlow = ng; memcpy(s.glow, g, sizeof g); s.glowDirty = true; }
    }

    // floor outlines per object
    size_t no = a.room.objs.size();
    a.floorAlpha.resize(no, 0.f); a.lookHold.resize(no);
    const float kLookCos = 0.866f;   // 60 degree cone = 30 to each side of the gaze
    V3 eye, fwd; bool haveEye = false;
    if (hmd) { eye = hmd->rpos; fwd = norm(a.Tinv.rot(matCol(hmd->m, 2) * -1.f)); haveEye = true; }
    for (size_t oi = 0; oi < no; oi++) {
        auto& o = a.room.objs[oi];
        float tgt = 0;
        if (o.visible && o.pts.size() >= 2) {
            size_t n = o.pts.size(), m = o.closed && n >= 3 ? n : n - 1;
            if (o.floorMode == FM_Always) tgt = 1;
            else if (o.floorMode == FM_Near) {
                float dmin = 1e9f;
                for (auto& dp : dps) for (size_t i = 0; i < m; i++) dmin = std::min(dmin, distSeg2({dp.p.x, dp.p.z}, o.pts[i], o.pts[(i + 1) % n]));
                tgt = smooth01(o.floorNear + 0.15f, o.floorNear, dmin);   // same rule as the center mark
            } else if (o.floorMode == FM_Look && haveEye) {
                // angle between gaze and the nearest outline point (sampled)
                float best = -1;
                for (size_t i = 0; i < m; i++) {
                    V2 p0 = o.pts[i], p1 = o.pts[(i + 1) % n];
                    float L = std::hypot(p1.x - p0.x, p1.z - p0.z); int k = std::max(1, (int)(L / 0.2f));
                    for (int j = 0; j <= k; j++) {
                        float t = (float)j / k;
                        V3 q(p0.x + (p1.x - p0.x) * t, o.baseY, p0.z + (p1.z - p0.z) * t);
                        best = std::max(best, dot(norm(q - eye), fwd));
                    }
                }
                tgt = a.lookHold[oi].update(best > kLookCos, a.now) ? 1.f : 0.f;
            }
            if (a.chill && S.outsideMode == OM_FloorLine) tgt = 1;
        }
        a.floorAlpha[oi] += (tgt - a.floorAlpha[oi]) * std::min(1.f, dt * S.fadeSpeed);
        if (std::fabs(a.floorAlpha[oi] - tgt) < 0.003f) a.floorAlpha[oi] = tgt;
    }
    a.capAlpha.resize(no * 2, 0.f); a.capAlarm.assign(no, 0);
    for (size_t oi = 0; oi < no; oi++) {
        auto& o = a.room.objs[oi];
        a.capAlarm[oi] = objAlarm[oi];
        for (int k = 0; k < 2; k++) {
            float tgt = 0;
            if (o.visible && o.pts.size() >= 3 && (k ? o.top : o.bottom)) {
                float y = o.baseY + (k ? o.height : 0.f), dmin = 1e9f; size_t n = o.pts.size();
                for (auto& dp : dps) {
                    V2 p{dp.p.x, dp.p.z}; float dh = 0;
                    if (!pointInPoly(p, o.pts)) { dh = 1e9f; for (size_t i = 0; i < n; i++) dh = std::min(dh, distSeg2(p, o.pts[i], o.pts[(i + 1) % n])); }
                    float dv = dp.p.y - y;
                    dmin = std::min(dmin, std::sqrt(dh * dh + dv * dv) / dp.mul);
                }
                if (o.capMode == FM_Always) tgt = 1;
                else if (o.capMode == FM_Near) tgt = smooth01(o.capNear + 0.15f, o.capNear, dmin);
                else if (o.capMode == FM_Look && haveEye) {
                    // gaze at the cap: its corners and centre, sampled
                    float best = -1; V3 cen;
                    for (auto& q : o.pts) { V3 w(q.x, y, q.z); cen = cen + w; best = std::max(best, dot(norm(w - eye), fwd)); }
                    cen = cen * (1.f / n); best = std::max(best, dot(norm(cen - eye), fwd));
                    if (a.capLook.size() < no * 2) a.capLook.resize(no * 2);
                    tgt = a.capLook[oi * 2 + k].update(best > kLookCos, a.now) ? 1.f : 0.f;
                } else tgt = dmin < S.spotRadius ? smooth01(S.spotRadius * 1.5f, S.spotRadius * 0.5f, dmin) : 0.f;
                if (objAlarm[oi]) tgt = 1;
                if (a.chill) { if (S.outsideMode == OM_FloorLine || S.outsideMode == OM_Hide) tgt = 0; else if (S.outsideMode == OM_Dim) tgt *= 0.25f; }
                if (a.marking) tgt = std::max(tgt, 0.35f);
            }
            float& al = a.capAlpha[oi * 2 + k];
            al += (tgt - al) * std::min(1.f, dt * S.fadeSpeed);
            if (std::fabs(al - tgt) < 0.003f) al = tgt;
        }
    }
    {
        float tgt = 0; const Room& R = a.room;
        if (R.hasCenter) {
            if (R.centerMode == FM_Always) tgt = 1;
            else if (R.centerMode == FM_Near) {
                float dmin = 1e9f;
                for (auto& dp : dps) dmin = std::min(dmin, std::hypot(dp.p.x - R.center.x, dp.p.z - R.center.z));
                tgt = smooth01(R.centerNear + 0.15f, R.centerNear, dmin);   // fully visible inside the radius, fades 15 cm beyond
            } else if (R.centerMode == FM_Look && haveEye) {
                tgt = a.centerLook.update(dot(norm(V3(R.center.x, 0, R.center.z) - eye), fwd) > kLookCos, a.now) ? 1.f : 0.f;
            }
        }
        a.centerAlpha += (tgt - a.centerAlpha) * std::min(1.f, dt * S.fadeSpeed);
        if (std::fabs(a.centerAlpha - tgt) < 0.003f) a.centerAlpha = tgt;
    }
}

void vrPoll(App& a, float dt) {
    if (!a.vrOk) return;
    TrackedDevicePose_t poses[k_unMaxTrackedDeviceCount];
    float secs = 0.011f;
    VRSystem()->GetDeviceToAbsoluteTrackingPose(TrackingUniverseStanding, secs, poses, k_unMaxTrackedDeviceCount);
    for (uint32_t i = 0; i < k_unMaxTrackedDeviceCount; i++) {
        auto& d = a.devs[i];
        auto cls = VRSystem()->GetTrackedDeviceClass(i);
        bool present = cls != TrackedDeviceClass_Invalid && VRSystem()->IsTrackedDeviceConnected(i);
        if (present && (!d.present || d.serial.empty() || a.now >= a.serialCheckAt)) {
            d.serial = devStr(i, Prop_SerialNumber_String);
            d.model = devStr(i, Prop_ModelNumber_String);
            d.driver = devStr(i, Prop_TrackingSystemName_String);
            if (cls == TrackedDeviceClass_TrackingReference) {
                std::string ml = devStr(i, Prop_ModeLabel_String), mk = devStr(i, Prop_ManufacturerName_String);
                int v = stationVersion(d.model, ml, mk);
                if (v != d.lhAuto) logf("station %s: model='%s' maker='%s' mode='%s' fw='%s' -> LH %d.0", d.serial.c_str(), d.model.c_str(), mk.c_str(), ml.c_str(),
                                        devStr(i, Prop_TrackingFirmwareVersion_String).c_str(), v);
                d.lhAuto = v;
            }
            if (!d.present) logf("device %u connected: class=%d serial=%s model=%s system=%s manufacturer=%s", i, (int)cls, d.serial.c_str(), d.model.c_str(), d.driver.c_str(), devStr(i, Prop_ManufacturerName_String).c_str());
            d.kind = cls == TrackedDeviceClass_HMD ? DK_Hmd : cls == TrackedDeviceClass_Controller ? DK_Controller
                   : cls == TrackedDeviceClass_GenericTracker ? DK_Tracker : cls == TrackedDeviceClass_TrackingReference ? DK_Station : DK_Other;
        }
        if (d.present && !present) logf("device %u disconnected: %s", i, d.serial.c_str());
        d.present = present;
        if (!present) { d.valid = false; continue; }
        if (d.kind == DK_Station) { auto it = a.s.lhOverride.find(d.serial); d.lhVer = it != a.s.lhOverride.end() ? it->second : d.lhAuto; }
        if (d.kind == DK_Controller) {
            auto r = VRSystem()->GetControllerRoleForTrackedDeviceIndex(i);
            d.role = r == TrackedControllerRole_LeftHand ? 1 : r == TrackedControllerRole_RightHand ? 2 : 0;
        }
        if (d.poseValidRaw != poses[i].bPoseIsValid || d.tracking != poses[i].eTrackingResult)
            logf("device %u %s: poseValid %d->%d tracking %d->%d", i, d.serial.c_str(), d.poseValidRaw, poses[i].bPoseIsValid, d.tracking, (int)poses[i].eTrackingResult);
        d.poseValidRaw = poses[i].bPoseIsValid; d.tracking = poses[i].eTrackingResult;
        d.valid = poses[i].bPoseIsValid && (d.kind != DK_Station || poses[i].eTrackingResult == TrackingResult_Running_OK);
        if (!d.valid) { d.havePrev = false; d.dvel = V3(); continue; }
        d.m = poses[i].mDeviceToAbsoluteTracking;
        d.pos = matPos(d.m);
        V3 v(poses[i].vVelocity.v[0], poses[i].vVelocity.v[1], poses[i].vVelocity.v[2]);
        // drivers of virtual trackers may report zero velocity: take it from the positions then
        if (dt > 0.001f && d.havePrev) {
            V3 step = d.pos - d.prevPos;
            if (step.len() > 0.5f) d.dvel = V3();                     // teleport / recalibration
            else d.dvel = d.dvel + (step * (1.f / dt) - d.dvel) * std::min(1.f, dt * 20);
        }
        d.prevPos = d.pos; d.havePrev = true;
        if (v.len() > 0.02f) d.velDerived = false;
        else if (!d.velDerived && d.dvel.len() > 0.3f) { d.velDerived = true; logf("device %s reports no velocity while moving: using positions", d.serial.c_str()); }
        if (d.velDerived) { v = d.dvel; d.acc = V3(); }
        else if (dt > 0) { V3 acc = (v - d.vel) * (1.f / dt); float k = std::min(1.f, dt * 10); d.acc = d.acc + (acc - d.acc) * k; }
        d.vel = v;
        if ((d.pos - d.idleRef).len() > 0.03f) { d.idleRef = d.pos; d.idleSince = a.now; }
        bool idle = a.now - d.idleSince > 10.0;
        if (idle && d.kind != DK_Hmd) {
            // a still tracker on a foot / controller in a hand is near the head: not "lying" (Standable, standing still)
            for (auto& h : a.devs) if (h.present && h.valid && h.kind == DK_Hmd && std::hypot(h.pos.x - d.pos.x, h.pos.z - d.pos.z) < 1.2f) { idle = false; d.idleSince = a.now - 10.0; }
        }
        if (idle != d.idle) { d.idle = idle; logf("device %s %s", d.serial.c_str(), idle ? "lying still -> ignored for zone" : "moving again"); }
        if (d.hapticT > 0 && d.kind == DK_Controller) { VRSystem()->TriggerHapticPulse(i, 0, 3000); d.hapticT -= dt; }
    }
    if (a.now >= a.serialCheckAt) a.serialCheckAt = a.now + 2.0;
    {
        static double nextSnap = 0;
        if (a.now >= nextSnap) {
            nextSnap = a.now + 15;
            for (uint32_t i = 0; i < k_unMaxTrackedDeviceCount; i++) {
                auto& d = a.devs[i]; if (!d.present) continue;
                logf("snapshot dev %u kind=%d %s valid=%d trk=%d world=(%.3f %.3f %.3f) room=(%.3f %.3f %.3f) ignored=%d", i, d.kind, d.serial.c_str(), d.valid, d.tracking,
                     d.pos.x, d.pos.y, d.pos.z, d.rpos.x, d.rpos.y, d.rpos.z, deviceIgnored(a, d.serial));
            }
            logf("snapshot T yaw %.3f deg t (%.4f %.4f %.4f) anchor='%s' segs=%d overlays=%d chill=%d alarm=%d", a.T.yaw * 57.2958f, a.T.t.x, a.T.t.y, a.T.t.z,
                 a.anchorMsg.c_str(), (int)a.segs.size(), a.overlayCount, a.chill, a.anyAlarm);
        }
    }
    if (a.anchorFollow) {
        // glide to the solve (~0.4 s) instead of jumping
        const Rigid& g = a.anchorGoal; float k = std::min(1.f, dt * 6.f);
        Rigid n; n.yaw = angWrap(a.T.yaw + angWrap(g.yaw - a.T.yaw) * k); n.t = a.T.t + (g.t - a.T.t) * k;
        if ((g.t - n.t).len() < 0.002f && std::fabs(angWrap(g.yaw - n.yaw)) < 0.0005f) {
            n = g; a.anchorFollow = false;
            if (a.s.syncChaperone) a.chapSyncAt = a.now + 2.0;
        }
        setT(a, n);
    }
    // headset back on without an event (some drivers): it moved away from where it was taken off
    if (!a.hmdActive) for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd && (d.pos - a.hmdOffPos).len() > 0.4f) hmdActivity(a, true);
    static double nextAnchor = 0;
    if (a.forceAnchor) { nextAnchor = 0; a.forceAnchor = false; }
    detectRecenter(a);
    if (a.now >= nextAnchor) { computeAnchor(a); nextAnchor = a.now + 0.25; }
    if (a.chapSyncAt > 0 && a.now >= a.chapSyncAt) { a.chapSyncAt = 0; if (a.s.syncChaperone) syncChaperone(a, true); }
    if (!a.autoSelected && a.now - a.vrStartTime > 3.0) {
        a.autoSelected = true;
        if (a.s.autoSelectRoom) autoSelectRoom(a);
    }
    for (auto& d : a.devs) if (d.present && d.valid) { d.rpos = a.Tinv.apply(d.pos); d.rvel = a.Tinv.rot(d.vel); d.racc = a.Tinv.rot(d.acc); }
    if (a.segsGeomVer != a.geomVer) rebuildSegs(a);
    updateMarking(a, dt);
    updateVisibility(a, dt);
}
