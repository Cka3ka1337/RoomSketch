#pragma once
#include <QWidget>
#include <QStackedWidget>
#include <QLabel>
#include <QListWidget>
#include <QComboBox>
#include <QElapsedTimer>
#include <QTimer>
#include <QPointer>
#include <QVariantAnimation>
#include "widgets.h"
#include "mapview.h"

class WallPreview;
class QSystemTrayIcon;
// picture frames (GIF animation); one frame = still picture
struct ImgAnim { std::vector<QImage> frames; std::vector<double> delays; size_t idx = 0; double nextAt = 0; };
class DashLink;

class MainWindow : public QWidget {
public:
    explicit MainWindow(App& a);
    ~MainWindow() override;
    void tick();
    void shoot(const QString& dir);
protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    void closeEvent(QCloseEvent* e) override;
private:
    QWidget* buildTitle();
    QWidget* buildZones();
    QWidget* buildDisplay();
    QWidget* buildAnchor();
    QWidget* buildDevices();
    QWidget* buildMisc();
    void goPage(int i);
    void saveCurrent();
    void loadRoomByName(const std::string& r);
    void newRoom();
    void rebuildZoneList();
    void rebuildDevices();
    void rebuildStations();
    void renderHand();
    void buildUi();
    void setScale(int pct);
    void loadWallImage();
    bool pickWallImage();
    bool pickCrossImage();
    void savePreset();
    void loadPreset();
    void loadCrossImage();
    std::string pickImage(const char* sub, const QString& title);
    void setupTray();
    void showFromTray();
    void quitApp();
    void look() { a.lookVer++; }
    // "Запускать со SteamVR" also means "close with it" (one option, Fixes7); started by SteamVR -> close with it too
    bool closeVR() const { return a.s.autostart || a.fromSteamVR; }
    void geom() { a.geomVer++; a.roomDirty = true; }

    App& a;
    Binder bind;
    QWidget* root = nullptr;
    QStackedWidget* stack = nullptr;
    std::vector<SideButton*> side;
    MapView* map = nullptr;
    MapView* handMap = nullptr;
    WallPreview* preview = nullptr;
    DashLink* dash = nullptr;
    QListWidget* zoneList = nullptr;
    QWidget *devBox = nullptr, *stBox = nullptr, *fovBox = nullptr;
    std::string zoneSig = "-", devSig = "-", stSig = "-", fovSig = "-";
    QLabel *statusLbl = nullptr, *memLbl = nullptr;
    QElapsedTimer clock;
    QTimer timer;
    double nextUi = 0, nextMap = 0, nextHand = 0, nextSave = 0, nextMem = 0, dirtySince = -1;
    bool noAutosave = false; // imported room: its name may belong to another saved room
    bool autoQuit = false;   // closing because SteamVR quit: no questions
    std::string savedSettings;
    std::vector<unsigned char> handPx;
    QPointer<QVariantAnimation> pageAnim; bool animate = true;
    ImgAnim wallAnim, crossAnim; bool imagesLoaded = false;
    QSystemTrayIcon* tray = nullptr; bool quitting = false, trayHinted = false;
    bool vrEverOk = false, dashVis = false; double vrAliveCheck = 0;

};
