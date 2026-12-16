#pragma once
#include <string>
#include <vector>
#include <set>
#include <map>
#include "model.h"

enum DevKind { DK_None = 0, DK_Hmd, DK_Controller, DK_Tracker, DK_Station, DK_Other };

struct Device {
    bool present = false, valid = false;
    int kind = DK_None, role = 0; // role 1 left 2 right
    int tracking = 0;              // ETrackingResult
    bool poseValidRaw = false;
    std::string serial, model, driver;
    int lhVer = 0, lhAuto = 0;     // base station: 1 = Lighthouse 1.0, 2 = 2.0 (lhAuto = detected, lhVer = after user override)
    vr::HmdMatrix34_t m{};
    V3 pos, vel, acc;              // world (standing)
    V3 rpos, rvel, racc;           // room space
    uint64_t prevButtons = 0, buttons = 0;
    float hapticT = 0;
    bool wasOutside = false;
    V3 prevPos, dvel; bool havePrev = false, velDerived = false;   // own velocity: some tracker drivers report 0
    V3 idleRef; double idleSince = 0; bool idle = false;   // lying still (table, charger)
};

struct Seg {                       // one wall segment
    int obj = 0, i = 0;
    V2 a, b; float y0 = 0, h = 1, len = 1;
    V2 in;                         // unit normal towards polygon interior (0 for open)
    float u0 = 0;                  // distance along the outline to a (pattern continues across corners)
    float target = 0, alpha = 0;
    bool alarm = false; float mix = 0;   // alarm colour, faded
    static const int kGlow = 16;
    float glow[kGlow][4]{}; int nGlow = 0;
    float revR = 0; float rev[4]{}; // alarm reveal: u along wall, y, perpendicular dist, radius
    bool glowDirty = false;
};

// "Look" mode: shows after looking for 1 s, hides 1 s after looking away (fading is done by alpha)
struct LookTimer {
    double since = -1, last = -1e9; bool on = false;
    bool update(bool see, double now) {
        if (see) { if (since < 0) since = now; last = now; } else since = -1;
        if (!on) on = see && now - since >= 1.0; else on = now - last < 1.0;
        return on;
    }
};

struct App {
    Settings s;
    Room room;
    std::string roomFile;
    bool roomDirty = false;
    int selObj = -1;
    unsigned snapVer = 0;              // walls must be redrawn and moved at once (zone restored)
    unsigned geomVer = 1, lookVer = 1, anchorVer = 1, roomVer = 1; // roomVer: whole room replaced

    // VR
    bool vrOk = false;
    bool fromSteamVR = false;       // started by SteamVR (--steamvr): it is already up, connect at once
    double vrRetryAt = 0;
    std::vector<Device> devs = std::vector<Device>(vr::k_unMaxTrackedDeviceCount);
    Rigid noneT;                   // "no anchor": follows headset recentres (session only)
    Rigid T, Tinv;                 // room -> world
    int anchorUsed = 0;
    bool anchorMulti = false;      // T was found from 2+ stations: one station alone must not move it
    std::string anchorSet; double anchorSetAt = -1e9;   // stations in use and when that set appeared
    // station tracking by steps: the zone follows only sudden rigid shifts of all stations (recenter, space
    // calibration); slow drift and one station re-solving itself are ignored
    struct StPrev { V3 p; float yaw = 0; };
    std::map<std::string, StPrev> anchorPrev; bool anchorInit = false; int anchorInitN = 0;
    float anchorYBias = 0; bool anchorYBiasSet = false;   // station Y error at first solve (SpaceSync); later Y changes = space drag
    Rigid anchorPend; bool anchorPending = false; double anchorQuietAt = 0;
    // Fixes7: absolute solve against the learned station layout. While the headset is worn the layout is
    // learned (first minute of good data, at most 5 min) and saved; the zone follows the solve only when it is
    // off by more than the dead zone, smoothly (anchorGoal); after the headset was taken off it snaps back.
    struct StLearn { V3 sum; float n = 0; };
    std::map<std::string, StLearn> learn; double learnGood = 0, learnSince = -1; bool learned = false;
    bool hmdActive = true; double hmdActiveSince = -1e9; V3 hmdOffPos; bool anchorSnap = true;
    Rigid anchorGoal; bool anchorFollow = false;
    void anchorReset() { anchorMulti = false; anchorSet.clear(); anchorSetAt = -1e9; anchorPrev.clear(); anchorInit = false; anchorInitN = 0; anchorYBiasSet = false; anchorPending = false; anchorPend = Rigid();
                         learn.clear(); learnGood = 0; learnSince = -1; learned = false; anchorSnap = true; anchorFollow = false; }
    struct AlarmHold { double until = -1; std::vector<V3> pts; };
    std::vector<AlarmHold> alarmHold;   // per object
    std::vector<std::string> movedStations;
    std::string anchorMsg; int anchorState = 0; // 0 none/raw, 1 ok, 2 warn, 3 lost
    bool autoSelected = false;
    double vrStartTime = 0, serialCheckAt = 0;
    bool forceAnchor = false;
    double chapSyncAt = 0; std::string chapSig;
    bool autostartKnown = false;

    // state
    std::vector<Seg> segs;
    unsigned segsGeomVer = 0;
    std::vector<float> floorAlpha;  // per object
    std::vector<float> capAlpha;    // per object x2: [2i] bottom, [2i+1] top
    std::vector<char> capAlarm;     // per object
    std::vector<LookTimer> lookHold, capLook;
    float centerAlpha = 0; LookTimer centerLook;
    bool chill = false; float chillAcc = 0;
    bool anyAlarm = false;

    // marking
    bool marking = false;
    int markObj = -1;
    int markMethod = 1;            // 0 trace, 1 walk-farthest, 2 dwell corners, 3 manual
    std::vector<V2> walkSamples, walkRaw; double walkNext = 0;
    std::vector<V2> markPts;
    bool cursorValid = false; V3 cursor; int cursorDev = -1;
    V3 cursorWorld;
    float dwellAcc = 0; V3 dwellRef; bool nearFloor = false;

    // key points calibration
    int kpMode = 0;                // 0 off, 1 capture (remember), 2 restore
    std::vector<V3> kpMeasured;    // world positions

    std::set<std::string> frustumOn;
    bool hideSteamChaperone = false; int savedChapAlpha = -1;

    std::string status; double statusAt = 0;
    double now = 0;
    int overlayCount = 0; bool overlayLimitHit = false; int ovOthers = -1, ovNet = 0, ovNetAtProbe = 0, ovOursAtProbe = 0;

    void setStatus(const std::string& s) { status = s; statusAt = now; }
};

// vrsys.cpp
bool vrInit(App& a);
void vrShutdown(App& a);
void vrPoll(App& a, float dt);
void bindStations(App& a);
void syncChaperone(App& a, bool automatic = false);
void setHideChaperone(App& a, bool hide);
void setAutostart(App& a, bool on);
bool readAutostart(App& a, bool& on);
void markStart(App& a, int obj);
void markAddCursor(App& a);
void markUndo(App& a);
void markFinish(App& a, bool apply);
void markSetHeight(App& a);
void markSetBase(App& a);
void setCenterFromController(App& a);
void kpStart(App& a, int mode);
void kpAdd(App& a);
void kpUndo(App& a);
void kpFinish(App& a, bool apply);
std::vector<V2> walkSimplify(const std::vector<V2>& raw);
std::vector<V2> simplifyPoly(const std::vector<V2>& p, float tol, bool closed);
void rebuildSegs(App& a);
void hmdActivity(App& a, bool active);
int stationVersion(const std::string& model, const std::string& modeLabel, const std::string& maker);
void stationFov(int ver, float& h, float& v, float& range);
void autoSelectRoom(App& a);
void roomReplaced(App& a);
bool deviceIgnored(const App& a, const std::string& serial);

// overlays.cpp
bool rendInit();
void rendUpdate(App& a);
struct MemInfo {                   // MB
    double ram = 0, priv = 0, gpu = 0, gpuShared = 0; bool gpuOk = false;
    double walls = 0, floors = 0, rays = 0, models = 0, other = 0;   // our textures
};
MemInfo rendMemory();
int rendOtherOverlays();   // overlays of other programs (-1 = no SteamVR)
void rendLogMemory();
void rendDestroyOverlays();
void rendShutdown();
// RGBA premultiplied preview of a wall pattern (w x h px, wall sizeM x sizeM*h/w)
void rendPreview(const App& a, int style, const std::array<float, 4>& color, float wallW, int w, int h,
                 const float glow[][4], int nGlow, std::vector<unsigned char>& out);
// custom wall picture, RGBA8 straight alpha (nullptr = none); same size = updated in place (GIF frames)
void rendSetWallImage(const unsigned char* px, int w, int h);
// custom center cross picture, RGBA8 premultiplied (nullptr = built-in cross)
void rendSetCenterImage(const unsigned char* px, int w, int h);
// upload RGBA8 premultiplied image into an overlay
struct TexUp;
bool rendUpload(TexUp*& tu, vr::VROverlayHandle_t h, const unsigned char* px, int w, int hh);
// head-locked "mini room" panel
void rendMini(App& a, const unsigned char* px, int w, int h, bool show);
