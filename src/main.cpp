#include "app.h"
#include "ui/lang.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "log.h"
#include <QApplication>
#include <QMessageBox>
#include <QFont>
#include <QFontDatabase>
#include <windows.h>
#include <string>

int main(int argc, char** argv) {
    bool shots = argc >= 3 && std::string(argv[1]) == "--shots";
    HANDLE mtx = nullptr;
    bool restart = argc >= 2 && std::string(argv[1]) == "--restart";
    if (!shots) mtx = CreateMutexW(nullptr, TRUE, L"RoomSketchSingleInstance");
    // restarted from the app (interface scale): wait until the old instance has exited
    for (int i = 0; !shots && restart && i < 60 && GetLastError() == ERROR_ALREADY_EXISTS; i++) {
        CloseHandle(mtx); Sleep(100); mtx = CreateMutexW(nullptr, TRUE, L"RoomSketchSingleInstance");
    }
    if (!shots && GetLastError() == ERROR_ALREADY_EXISTS) {
        // already running (e.g. SteamVR autostart + manual launch): bring it to front instead of failing
        logInit(); logf("second instance -> activating existing and exiting");
        if (HWND h = FindWindowW(nullptr, L"RoomSketch")) { AllowSetForegroundWindow(ASFW_ANY); PostMessageW(h, RegisterWindowMessageW(L"RoomSketchShow"), 0, 0); }
        return 0;
    }
    logInit();
    logf("args: %d, shots=%d, from steamvr=%d", argc, shots, argc >= 2 && std::string(argv[1]) == "--steamvr");
    // started by SteamVR: its environment / working dir are not ours. Qt must load its plugins from our folder only.
    {
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring dir(exe); dir = dir.substr(0, dir.find_last_of(L"\\/"));
        SetCurrentDirectoryW(dir.c_str());
        for (const wchar_t* v : {L"QT_PLUGIN_PATH", L"QT_QPA_PLATFORM_PLUGIN_PATH", L"QT_QPA_PLATFORM", L"QML2_IMPORT_PATH", L"QT_STYLE_OVERRIDE"}) SetEnvironmentVariableW(v, nullptr);
    }
    qInstallMessageHandler([](QtMsgType t, const QMessageLogContext&, const QString& m) { logf("qt[%d] %s", (int)t, m.toUtf8().constData()); });
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication qa(argc, argv);
    // Geologica (ExtraLight + Medium) shipped next to the exe in fonts/
    {
        QString fam[2]; const char* files[2] = {"fonts/Geologica-Medium.ttf", "fonts/Geologica-ExtraLight.ttf"};
        for (int i = 0; i < 2; i++) {
            int id = QFontDatabase::addApplicationFont(QString::fromUtf8(files[i]));
            QStringList fl = id >= 0 ? QFontDatabase::applicationFontFamilies(id) : QStringList();
            if (!fl.isEmpty()) fam[i] = fl.first();
            logf("font %s -> id %d family '%s'", files[i], id, fam[i].toUtf8().constData());
        }
        if (!fam[0].isEmpty()) {
            if (fam[1].isEmpty()) fam[1] = fam[0];
            setFonts(fam[0], 500, fam[1], 200);
            QFont f(fam[0]); f.setWeight(QFont::Medium); f.setPixelSize(14); f.setHintingPreference(QFont::PreferNoHinting); qa.setFont(f);
        } else { QFont f("Segoe UI"); f.setWeight(QFont::DemiBold); f.setPixelSize(13); qa.setFont(f); }
    }

    App a;
    a.fromSteamVR = argc >= 2 && std::string(argv[1]) == "--steamvr";
    qa.setQuitOnLastWindowClosed(false);   // the close button hides to the tray
    bool sl = loadSettings(a.s, appDir() + "/settings.json");
    logf("settings load %s: %s", sl ? "ok" : "missing/failed", settingsJson(a.s).c_str());
    sanitize(a.s);
    setUiK(a.s.uiScale / 100.0);
    uiLang() = a.s.lang;
    applyTheme(a.s.accent, QColor::fromRgbF(a.s.accentColor[0], a.s.accentColor[1], a.s.accentColor[2]));
    if (!a.s.lastRoom.empty() && loadRoom(a.room, roomPath(a.s.lastRoom))) a.roomFile = a.s.lastRoom;
    else a.room.name = TR(u8"Комната");
    roomReplaced(a);
    if (!rendInit()) { QMessageBox::critical(nullptr, "RoomSketch", "D3D11 init failed"); return 1; }

    MainWindow w(a);
    w.show();
    if (shots) { a.selObj = a.room.objs.empty() ? -1 : 0; w.shoot(QString::fromLocal8Bit(argv[2])); return 0; }
    int rc = qa.exec();
    logf("exit rc=%d", rc);
    saveSettings(a.s, appDir() + "/settings.json");
    vrShutdown(a);
    rendShutdown();
    if (mtx) CloseHandle(mtx);
    return rc;
}
