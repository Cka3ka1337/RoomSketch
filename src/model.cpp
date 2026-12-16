#include "model.h"
#include "ui/lang.h"
#include "../third_party/json.hpp"
#include <fstream>
#include <filesystem>
#include <cstdlib>

using nlohmann::json;
namespace fs = std::filesystem;

inline void to_json(json& j, const V2& v) { j = json::array({v.x, v.z}); }
inline void from_json(const json& j, V2& v) { v.x = j.at(0).get<float>(); v.z = j.at(1).get<float>(); }
inline void to_json(json& j, const V3& v) { j = json::array({v.x, v.y, v.z}); }
inline void from_json(const json& j, V3& v) { v.x = j.at(0).get<float>(); v.y = j.at(1).get<float>(); v.z = j.at(2).get<float>(); }

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ZoneObject, name, kind, pts, closed, baseY, height, color, style, chill, visible, walls, alarm, side, floorMode, floorNear, top, bottom, capMode, capNear, alarmDist)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StationRef, serial, model, pose, dynamic)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Room, name, objs, stations, anchorMode, keyPts, ptYaw, ptT, hasCenter, center, centerYaw, centerMode, centerNear)
// Settings has more fields than the json macros accept (63): two halves
void to_json(json& nlohmann_json_j, const Settings& nlohmann_json_t) {
    NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_TO, style, gridSize, lineWidth, borderWidth, pxPerMeter, fillAlpha, alarmColor, visMode, alphaMin, alphaMax, fadeFar, fadeNear, predict, fadeSpeed, useHmd, useControllers, useTrackers, ignoredDevs, ignoreIdle, spotlight, spotRadius, showWhenOutside, hapticAlarm, outsideMode, outsideDelay, outsideMargin, floorLineWidth, floorAlpha, frustumAlpha, showTrackerModels, showControllerModels, modelAlpha))
    NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_TO, anchorDeadband, anchorMovedThreshold, movedCheck, lhOverride, autoSelectRoom, syncChaperone, markHand, markFloorHeight, traceStep, dwellTime, dwellTol, simplifyTol, tipOffset, walkInset, walkBins, walkUseHmd, handPanel, handAuto, handSide, handSize, miniTilt, miniDist, miniSize, dashMode, dashDim, accent, accentColor, closeWithSteamVR, dashboard, autostart, lastRoom, wallImage, wallImageH, wallImageFit, uiScale, centerCustom, centerImage, centerSize, keepFloorY, lang))
}
void from_json(const json& nlohmann_json_j, Settings& nlohmann_json_t) {
    const Settings nlohmann_json_default_obj{};
    NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_FROM_WITH_DEFAULT, style, gridSize, lineWidth, borderWidth, pxPerMeter, fillAlpha, alarmColor, visMode, alphaMin, alphaMax, fadeFar, fadeNear, predict, fadeSpeed, useHmd, useControllers, useTrackers, ignoredDevs, ignoreIdle, spotlight, spotRadius, showWhenOutside, hapticAlarm, outsideMode, outsideDelay, outsideMargin, floorLineWidth, floorAlpha, frustumAlpha, showTrackerModels, showControllerModels, modelAlpha))
    NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_FROM_WITH_DEFAULT, anchorDeadband, anchorMovedThreshold, movedCheck, lhOverride, autoSelectRoom, syncChaperone, markHand, markFloorHeight, traceStep, dwellTime, dwellTol, simplifyTol, tipOffset, walkInset, walkBins, walkUseHmd, handPanel, handAuto, handSide, handSize, miniTilt, miniDist, miniSize, dashMode, dashDim, accent, accentColor, closeWithSteamVR, dashboard, autostart, lastRoom, wallImage, wallImageH, wallImageFit, uiScale, centerCustom, centerImage, centerSize, keepFloorY, lang))
}

void sanitize(Settings& s) {
    if (s.lang < 0 || s.lang > 1) s.lang = 0;
    if (s.style < 0 || s.style >= ST_Count) s.style = ST_Grid;
    if (s.style == ST_Image && s.wallImage.empty()) s.style = ST_Grid;
    s.wallImageH = clampf(s.wallImageH, 0.2f, 3.f);
    // values fixed by design (sliders removed)
    s.gridSize = 0.05f; s.lineWidth = 0.002f; s.borderWidth = 0.f;
    s.pxPerMeter = 350.f;   // 500 cost twice the pixels and memory
    s.visMode = VM_Proximity; s.alphaMin = 0.f; s.alphaMax = 1.f;
    s.spotlight = true; s.handAuto = true; s.walkUseHmd = false;
    if (s.dashMode != 2) s.dashMode = 1;
    s.spotRadius = clampf(s.spotRadius, 0.5f, 1.2f);
    s.handSize = clampf(s.handSize, 0.08f, 0.35f);
    s.predict = clampf(s.predict, 0.f, 0.25f);
    s.floorLineWidth = clampf(s.floorLineWidth, 0.005f, 0.02f);
    s.anchorDeadband = clampf(s.anchorDeadband, 0.01f, 0.10f);
    // fixed by design (options removed, Fixes7): height from the SteamVR floor, moved stations always checked,
    // every device kind reveals walls (per device on/off on the tracking page), no head-locked mini room
    s.keepFloorY = true; s.movedCheck = true;
    s.useHmd = s.useControllers = s.useTrackers = true; s.ignoreIdle = true;
    s.handPanel = false; s.miniTilt = 35.f; s.miniDist = 0.6f; s.miniSize = 0.3f;
    s.anchorMovedThreshold = s.anchorDeadband + 0.05f;
    s.dashDim = clampf(s.dashDim, 0.05f, 1.f);
    if (s.accent >= 8) s.accent = 0;
    s.uiScale = std::max(80, std::min(125, s.uiScale));
    s.centerSize = clampf(s.centerSize, 0.2f, 1.5f);
    if (s.centerImage.empty()) s.centerCustom = false;
}
void sanitize(Room& r) {
    for (auto& o : r.objs) {
        if (o.style >= ST_Count) o.style = -1;
        o.closed = true;                       // always closed (option removed)
        if (o.side < 0 || o.side > 2) o.side = WS_Both;
        if (o.floorMode < 0 || o.floorMode > 3) o.floorMode = FM_Off;
        o.floorNear = clampf(o.floorNear, 0.25f, 1.f);
        if (o.capMode < 0 || o.capMode > 3) o.capMode = 0;
        o.capNear = clampf(o.capNear, 0.25f, 1.f);
        o.alarmDist = clampf(o.alarmDist, 0.f, 0.1f);
    }
    if (r.anchorMode < 0 || r.anchorMode > 2) r.anchorMode = AM_Stations;
    r.centerNear = clampf(r.centerNear, 0.25f, 1.f);
}

template <class T> static bool saveJ(const T& v, const std::string& path) {
    try {
        // write aside, then replace: a crash must not leave half a room file
        const fs::path dst = fs::u8path(path), tmp = fs::u8path(path + ".tmp");
        {
            std::ofstream f(tmp, std::ios::binary);
            if (!f) return false;
            f << json(v).dump(1);
            f.close();
            if (!f) return false;
        }
        fs::rename(tmp, dst);
        return true;
    } catch (...) { return false; }
}
template <class T> static bool loadJ(T& v, const std::string& path) {
    try {
        std::ifstream f(fs::u8path(path), std::ios::binary);
        if (!f) return false;
        json j = json::parse(f);
        v = j.get<T>();
        sanitize(v);
        return true;
    } catch (...) { return false; }
}
bool saveRoom(const Room& r, const std::string& p) { return saveJ(r, p); }
bool loadRoom(Room& r, const std::string& p) { return loadJ(r, p); }
bool saveSettings(const Settings& s, const std::string& p) { return saveJ(s, p); }
bool loadSettings(Settings& s, const std::string& p) { return loadJ(s, p); }
std::string settingsJson(const Settings& s) { return json(s).dump(); }

std::string appDir() {
    const char* a = std::getenv("APPDATA");
    fs::path base = fs::path(a ? a : "."), p = base / "RoomSketch";
    std::error_code ec;
    // one-time migration from the old names (EZRoom, Zone Anchor): rooms + settings
    for (const char* old : {"EZRoom", "ZoneAnchor"})
        if (!fs::exists(p, ec) && fs::exists(base / old, ec))
            fs::copy(base / old, p, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
    fs::create_directories(p, ec);
    return p.u8string();
}
std::string roomsDir() {
    fs::path p = fs::u8path(appDir()) / "rooms";
    std::error_code ec; fs::create_directories(p, ec);
    return p.u8string();
}
std::string roomPath(const std::string& name) { return (fs::u8path(roomsDir()) / fs::u8path(name + ".json")).u8string(); }
std::vector<std::string> listRooms() {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(fs::u8path(roomsDir()), ec))
        if (e.path().extension() == ".json") out.push_back(e.path().stem().u8string());
    std::sort(out.begin(), out.end());
    return out;
}
const char* kindName(int k) {
    static const char* n[] = {u8"Граница", u8"Зона отдыха", u8"Препятствие", u8"Другое"};
    return (k >= 0 && k < OK_Count) ? TR(n[k]) : "?";
}
const char* styleName(int s) {
    static const char* n[] = {u8"Сетка", u8"Своя", u8"Заливка", u8"Соты", u8"Точки"};
    return (s >= 0 && s < ST_Count) ? TR(n[s]) : "?";
}
ZoneObject makeObject(int kind) {
    ZoneObject o; o.kind = kind;
    switch (kind) {
    case OK_Boundary: o.name = TR(u8"Граница"); o.color = {0.1f, 0.8f, 1.f, 1}; o.height = 2.2f; o.alarm = true; o.side = WS_Inside; break;
    case OK_Sofa: o.name = TR(u8"Диван"); o.color = {0.7f, 0.3f, 1.f, 1}; o.height = 0.8f; o.chill = true; o.floorMode = FM_Near; break;
    case OK_Obstacle: o.name = TR(u8"Препятствие"); o.color = {1.f, 0.6f, 0.1f, 1}; o.height = 0.9f; o.alarm = true; o.side = WS_Outside; break;
    default: o.name = TR(u8"Объект"); o.color = {0.3f, 1.f, 0.4f, 1}; o.height = 1.0f; break;
    }
    return o;
}
