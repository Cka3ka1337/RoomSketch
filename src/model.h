#pragma once
#include <string>
#include <vector>
#include <array>
#include <map>
#include "mathx.h"

enum ObjKind { OK_Boundary = 0, OK_Sofa, OK_Obstacle, OK_Custom, OK_Count };
enum Style { ST_Grid = 0, ST_Image, ST_Solid, ST_Hex, ST_Dots, ST_Count };
enum VisMode { VM_Always = 0, VM_Proximity, VM_Never };
enum OutsideMode { OM_FloorLine = 0, OM_Hide, OM_Dim, OM_Nothing };
enum WallSide { WS_Both = 0, WS_Inside, WS_Outside };          // from which side walls are visible
enum FloorMode { FM_Off = 0, FM_Always, FM_Near, FM_Look };    // floor outline per zone
enum AnchorMode { AM_Stations = 0, AM_Points, AM_None };

struct ZoneObject {
    std::string name = "Object";
    int kind = OK_Obstacle;
    std::vector<V2> pts;          // x,z in room (anchor) space
    bool closed = true;
    float baseY = 0.f;             // bottom of walls
    float height = 1.0f;           // wall height
    std::array<float, 4> color{1, 0.6f, 0.1f, 1};
    int style = -1;                // -1 = global
    bool chill = false;            // being inside => rest mode
    bool visible = true;
    bool walls = true;             // render vertical walls
    bool alarm = false;            // touching triggers alarm color + haptics
    int side = WS_Both;            // winding-independent
    int floorMode = FM_Off;
    float floorNear = 0.5f;        // FM_Near: outline visible when a device is closer than this (m)
    bool top = false, bottom = false;   // horizontal caps: ceiling at baseY+height, floor at baseY
    int capMode = 0;               // caps visibility: 0 like walls (light spot), FM_Always, FM_Near, FM_Look
    float capNear = 0.5f;          // capMode FM_Near radius (m)
    float alarmDist = 0.f;         // alarm starts this far before the wall (m, 0..0.1)
};

struct StationRef {
    std::string serial, model;
    std::array<float, 12> pose{};  // saved HmdMatrix34 (standing) at binding time
    bool dynamic = false;          // ignore for anchoring
};

struct Room {
    std::string name = "Room";
    std::vector<ZoneObject> objs;
    std::vector<StationRef> stations;
    int anchorMode = AM_Stations;
    std::vector<V3> keyPts;        // room-space reference points (controller touches)
    float ptYaw = 0; V3 ptT;       // AM_Points: current room->world transform
    bool hasCenter = false; V2 center; float centerYaw = 0; int centerMode = FM_Always; // play-area center cross
    float centerNear = 0.5f;        // FM_Near: visible when a device is closer than this (m)
};

struct Settings {
    // look
    int style = ST_Grid;
    float gridSize = 0.05f, lineWidth = 0.002f, borderWidth = 0.0f;   // fixed (sanitize)
    float pxPerMeter = 350.f;
    float fillAlpha = 0.08f;
    std::array<float, 4> alarmColor{1, 0.1f, 0.1f, 1};
    // visibility
    int visMode = VM_Proximity;
    float alphaMin = 0.f, alphaMax = 1.f;
    float fadeFar = 0.8f, fadeNear = 0.25f;  // meters
    float predict = 0.15f;                   // seconds of motion prediction (velocity + acceleration)
    float fadeSpeed = 8.f;
    bool useHmd = true, useControllers = true, useTrackers = true;
    std::vector<std::string> ignoredDevs;
    bool ignoreIdle = true;                  // skip devices lying still > 10 s (except HMD)    // serials excluded from proximity
    bool spotlight = true;                   // fixed on
    float spotRadius = 0.6f;
    std::string wallImage;                   // custom wall picture (file in appDir()/walls)
    float wallImageH = 1.0f; bool wallImageFit = false;   // tile height (m) or fit to the wall height
    bool centerCustom = false; std::string centerImage;  // own picture for the center cross (appDir()/cross)
    float centerSize = 0.6f;                              // cross / picture width, m
    bool showWhenOutside = true;
    bool hapticAlarm = true;
    // rest / outside
    int outsideMode = OM_FloorLine;
    float outsideDelay = 0.6f, outsideMargin = 0.15f;
    float floorLineWidth = 0.015f, floorAlpha = 0.8f;
    // stations
    float frustumAlpha = 0.25f;
    // always-visible device models (games often hide trackers / controllers)
    bool showTrackerModels = false, showControllerModels = false;
    float modelAlpha = 0.8f;
    // anchoring
    float anchorDeadband = 0.01f, anchorMovedThreshold = 0.06f;   // threshold = deadband + 5 cm (derived)
    bool movedCheck = true;                // exclude stations that moved
    bool keepFloorY = true;                // zone height follows the SteamVR floor, never the stations
    std::map<std::string, int> lhOverride; // serial -> 1/2 (station version set by user)
    bool autoSelectRoom = true;
    bool syncChaperone = false;
    // marking
    int markHand = 0;            // 0 any(lowest), 1 left, 2 right
    float markFloorHeight = 0.12f, traceStep = 0.08f, dwellTime = 1.0f, dwellTol = 0.02f, simplifyTol = 0.03f;
    float tipOffset = 0.0f;
    float walkInset = 0.0f; int walkBins = 120; bool walkUseHmd = false; // HMD: removed (inaccurate)
    // mini room (head-locked map). handPanel = on
    bool handPanel = false; bool handAuto = true; int handSide = 0; float handSize = 0.16f;
    float miniTilt = 35.f, miniDist = 0.6f, miniSize = 0.3f;   // deg below gaze, m from eyes, m wide
    // steamvr dashboard
    int dashMode = 1; float dashDim = 0.15f;  // 1 dim, 2 keep (0 hide: removed)
    // misc
    int accent = 0;              // -1 = custom (accentColor)
    std::array<float, 4> accentColor{0.5f, 0.73f, 0.02f, 1};
    bool closeWithSteamVR = true;
    int lang = 0;                // interface language: 0 Russian, 1 English
    int uiScale = 100;           // interface scale, % (applied at start: QT_SCALE_FACTOR)
    bool dashboard = true;
    bool autostart = false;      // mirror of SteamVR state, not authoritative
    std::string lastRoom;
};

bool saveRoom(const Room& r, const std::string& path);
bool loadRoom(Room& r, const std::string& path);
bool saveSettings(const Settings& s, const std::string& path);
bool loadSettings(Settings& s, const std::string& path);
std::string settingsJson(const Settings& s);
std::string appDir();      // %APPDATA%/RoomSketch
std::string roomsDir();
std::vector<std::string> listRooms();
std::string roomPath(const std::string& name);
const char* kindName(int k);
const char* styleName(int s);
ZoneObject makeObject(int kind);
void sanitize(Settings& s);
void sanitize(Room& r);
