#include "mainwindow.h"
#include "lang.h"
#include "theme.h"
#include "../log.h"
#include <QApplication>
#include <QScrollArea>
#include <QGridLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWindow>
#include <QGraphicsOpacityEffect>
#include <QVariantAnimation>
#include <QImageReader>
#include <QProcess>
#include <QSystemTrayIcon>
#include <QMovie>
#include <QShortcut>
#include <QFileDialog>
#include <QFile>
#include "../../third_party/json.hpp"
#include <QInputDialog>
#include <QMessageBox>
#include <QDesktopServices>
#include <QUrl>
#include <QPainter>
#include <QPainterPath>
#include <QCloseEvent>
#include <QPointer>
#include <QAbstractSlider>
#include <QScrollBar>
#include <QAbstractScrollArea>
#include <filesystem>
#include <cstring>
#include <windows.h>
#include <windowsx.h>
#include <tlhelp32.h>

// =====================================================================
// binding helpers
// =====================================================================
using FPtr = std::function<float*()>;
using BPtr = std::function<bool*()>;
using IPtr = std::function<int*()>;

static FSlider* fsl(Binder& b, FPtr p, float mn, float mx, float st, const char* fmt, std::function<void()> after = {}) {
    auto* w = new FSlider(mn, mx, st, QString::fromUtf8(fmt));
    w->onChange = [=](float x) { if (float* v = p()) { *v = x; if (after) after(); } };
    b.add([=] { float* v = p(); w->setEnabled(v != nullptr); if (v) w->setValue(*v); });
    return w;
}
// same, model value in metres, shown in centimetres
static FSlider* fcm(Binder& b, FPtr p, float mn, float mx, float st, const char* fmt, std::function<void()> after = {}) {
    auto* w = new FSlider(mn, mx, st, QString::fromUtf8(fmt), 100.f);
    w->onChange = [=](float x) { if (float* v = p()) { *v = x; if (after) after(); } };
    b.add([=] { float* v = p(); w->setEnabled(v != nullptr); if (v) w->setValue(*v); });
    return w;
}
static QAbstractScrollArea* scrollParent(QWidget* w) {
    for (; w; w = w->parentWidget())
        if (auto* sa = qobject_cast<QAbstractScrollArea*>(w)) if (sa->verticalScrollBar() && sa->verticalScrollBar()->maximum() > 0) return sa;
    return nullptr;
}
static Toggle* tgl(Binder& b, BPtr p, std::function<void()> after = {}) {
    auto* w = new Toggle;
    QObject::connect(w, &QAbstractButton::toggled, w, [=](bool on) { if (bool* v = p()) { if (*v != on) { *v = on; if (after) after(); } } });
    QPointer<Toggle> g(w);   // may live in a row that gets rebuilt (stations)
    b.add([=] { if (!g) return; bool* v = p(); g->setEnabled(v != nullptr); if (v && g->isChecked() != *v) { QSignalBlocker bl(g); g->setChecked(*v); g->update(); } });
    return w;
}
// segmented bound to int with optional value mapping (index -> value)
static Segmented* seg(Binder& b, const QStringList& items, IPtr p, std::vector<int> vals = {}, std::function<void()> after = {}) {
    if (vals.empty()) for (int i = 0; i < items.size(); i++) vals.push_back(i);
    auto* w = new Segmented(items);
    w->onChange = [=](int i) { if (int* v = p()) { *v = vals[i]; if (after) after(); } };
    b.add([=] {
        int* v = p(); w->setEnabled(v != nullptr); if (!v) return;
        for (int i = 0; i < (int)vals.size(); i++) if (vals[i] == *v) w->setIndex(i);
    });
    return w;
}
static QWidget* hbox(std::initializer_list<QWidget*> ws, int spacing = 8) {
    auto* r = new QWidget; auto* l = new QHBoxLayout(r); l->setContentsMargins(0, 0, 0, 0); l->setSpacing(px(spacing));
    for (auto* w : ws) { if (w) l->addWidget(w); else l->addStretch(1); }
    return r;
}
static QScrollArea* scrollWrap(QWidget* inner) {
    auto* s = new QScrollArea; s->setObjectName("pageScroll"); s->setWidgetResizable(true); s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);   // big scale in a small window: scroll instead of clipping
    inner->setObjectName("page"); s->setWidget(inner);
    return s;
}
static QString qs(const std::string& s) { return QString::fromUtf8(s.c_str()); }
static std::string ss(const QString& s) { return s.toUtf8().toStdString(); }

// =====================================================================
// wall preview: renders the real pixel shader over a fake "scene"
// =====================================================================
class WallPreview : public QWidget {
public:
    WallPreview(App& a) : a(a) { setMouseTracking(true); setMinimumHeight(::px(260)); }
    void refresh() { if (lastLook != a.lookVer || lastSel != a.selObj) { dirty = true; update(); } }
protected:
    void mouseMoveEvent(QMouseEvent* e) override { hand = e->position(); hasHand = true; dirty = true; update(); }
    void leaveEvent(QEvent*) override { hasHand = false; dirty = true; update(); }
    void resizeEvent(QResizeEvent*) override { dirty = true; }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip; clip.addRoundedRect(rect(), 12, 12); p.setClipPath(clip);
        // "virtual scene" behind the wall: gradient + two windows, to judge transparency
        QLinearGradient g(0, 0, 0, height()); g.setColorAt(0, QColor("#2b3440")); g.setColorAt(1, QColor("#14171b"));
        p.fillRect(rect(), g);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#3B82F6")); p.drawRoundedRect(QRectF(width() * 0.12, height() * 0.18, width() * 0.3, height() * 0.38), 8, 8);
        p.setBrush(QColor("#e6e6e6")); p.drawRoundedRect(QRectF(width() * 0.55, height() * 0.32, width() * 0.28, height() * 0.3), 8, 8);
        p.setPen(QColor("#111111")); QFont f = p.font(); f.setPixelSize(::px(12)); p.setFont(f);
        p.drawText(QRectF(width() * 0.55, height() * 0.32, width() * 0.28, height() * 0.3), Qt::AlignCenter, TR(u8"окно другого\nприложения"));
        // floor line
        p.setPen(QPen(QColor(255, 255, 255, 30), 1)); p.drawLine(QPointF(0, height() * 0.86), QPointF(width(), height() * 0.86));
        // wall
        int w = width(), h = (int)(height() * 0.86);
        if (dirty) {
            float wallW = 3.0f;
            float gl[1][4]; int ng = 0;
            if (hasHand && hand.y() < h) { gl[0][0] = (float)(hand.x() / w * wallW); gl[0][1] = (float)((h - hand.y()) / w * wallW); gl[0][2] = 0.05f; gl[0][3] = 0; ng = 1; }
            std::array<float, 4> col{0.1f, 0.8f, 1.f, 1};
            int style = a.s.style;
            if (a.selObj >= 0 && a.selObj < (int)a.room.objs.size()) { col = a.room.objs[a.selObj].color; if (a.room.objs[a.selObj].style >= 0) style = a.room.objs[a.selObj].style; }
            else for (auto& o : a.room.objs) if (o.kind == OK_Boundary) { col = o.color; break; }
            App& ca = a; (void)ca;
            rendPreview(a, style, col, wallW, std::max(4, w), std::max(4, h), gl, ng, px);
            img = QImage(px.data(), std::max(4, w), std::max(4, h), QImage::Format_RGBA8888_Premultiplied).copy();
            lastLook = a.lookVer; lastSel = a.selObj; dirty = false;
        }
        p.drawImage(0, 0, img);
        p.setOpacity(1);
        p.setPen(QColor(255, 255, 255, 150));
        p.drawText(rect().adjusted(12, 0, -12, -8), Qt::AlignBottom | Qt::AlignLeft,
                   TR(u8"Наведите мышь — это ваша рука"));
    }
private:
    App& a; QImage img; std::vector<unsigned char> px;
    QPointF hand; bool hasHand = false, dirty = true; unsigned lastLook = 0; int lastSel = -2;
};

// =====================================================================
// SteamVR dashboard: mirror the window into a dashboard overlay
// =====================================================================
// RoomSketch icon: dark rounded tile, accent room outline with a cross
QImage ezIconImage(int n) {
    QImage t(n, n, QImage::Format_RGBA8888_Premultiplied); t.fill(Qt::transparent);
    QPainter p(&t); p.setRenderHint(QPainter::Antialiasing); p.scale(n / 128.0, n / 128.0);
    p.setPen(Qt::NoPen); p.setBrush(QColor("#1f1f1f")); p.drawRoundedRect(QRectF(4, 4, 120, 120), 24, 24);
    p.setPen(QPen(accent(), 8)); p.setBrush(Qt::NoBrush); p.drawRoundedRect(QRectF(28, 34, 72, 60), 6, 6);
    p.drawLine(64, 50, 64, 78); p.drawLine(50, 64, 78, 64);
    return t;
}
static QIcon ezIcon() { QIcon ic; for (int n : {16, 20, 24, 32, 48, 64, 128, 256}) ic.addPixmap(QPixmap::fromImage(ezIconImage(n))); return ic; }

class DashLink {
public:
    explicit DashLink(QWidget* r) : root(r) {}
    vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid, thumb = vr::k_ulOverlayHandleInvalid;
    TexUp *tu = nullptr, *tuThumb = nullptr;
    QPointer<QWidget> grabber; Qt::MouseButtons btns;
    double nextFrame = 0;
    void create() {
        if (h != vr::k_ulOverlayHandleInvalid || !vr::VROverlay()) return;
        auto ce = vr::VROverlay()->CreateDashboardOverlay("roomsketch.dash", "RoomSketch", &h, &thumb);
        logf("dashboard overlay create err %d", (int)ce);
        if (ce != vr::VROverlayError_None) { h = thumb = vr::k_ulOverlayHandleInvalid; return; }
        vr::VROverlay()->SetOverlayWidthInMeters(h, 2.4f);
        vr::VROverlay()->SetOverlayInputMethod(h, vr::VROverlayInputMethod_Mouse);
        vr::VROverlay()->SetOverlayFlag(h, vr::VROverlayFlags_SendVRSmoothScrollEvents, true);
        QImage t = ezIconImage(128);
        rendUpload(tuThumb, thumb, t.constBits(), 128, 128);
    }
    void reset() { sent = QImage(); h = thumb = vr::k_ulOverlayHandleInvalid; grabber = nullptr; }
    void setRoot(QWidget* r) { root = r; grabber = nullptr; sent = QImage(); }
    // open menu / combo-box list: a separate top-level window, invisible in the dashboard texture otherwise
    QWidget* popup() const { QWidget* p = QApplication::activePopupWidget(); return p && p->isVisible() ? p : nullptr; }
    QRect popupRect(QWidget* p) const { return QRect(root->mapFromGlobal(p->mapToGlobal(QPoint(0, 0))), p->size()); }
    void send(QEvent::Type t, QPointF pt, Qt::MouseButton b) {
        QWidget* target = nullptr;
        QPointF global;
        if (QWidget* pp = popup()) {
            QRect pr = popupRect(pp);
            if (!grabber && !pr.contains(pt.toPoint())) {
                if (t == QEvent::MouseButtonPress) pp->close();   // click outside closes it, like on the desktop
                return;
            }
            QPointF inPop = pt - QPointF(pr.topLeft());
            if (!grabber) { target = pp->childAt(inPop.toPoint()); if (!target) target = pp; }
            else target = grabber.data();
            global = pp->mapToGlobal(inPop);
        } else {
            target = grabber ? grabber.data() : root->childAt(pt.toPoint());
            if (!target) target = root;
            global = root->mapToGlobal(pt);
        }
        QPointF local = target->mapFromGlobal(global);
        QMouseEvent ev(t, local, global, global, b, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &ev);
        if (t == QEvent::MouseButtonPress) grabber = target;
    }
    bool update(double now) {
        if (h == vr::k_ulOverlayHandleInvalid || !vr::VROverlay()) return false;
        vr::VREvent_t e; QSize sz = root->size();
        while (vr::VROverlay()->PollNextOverlayEvent(h, &e, sizeof e)) {
            if (e.eventType == vr::VREvent_MouseMove || e.eventType == vr::VREvent_MouseButtonDown || e.eventType == vr::VREvent_MouseButtonUp ||
                e.eventType == vr::VREvent_ScrollSmooth || e.eventType == vr::VREvent_ScrollDiscrete) { lastInput = now; nextFrame = std::min(nextFrame, now + 1.0 / 30); }
            QPointF pt(e.data.mouse.x, sz.height() - e.data.mouse.y);
            Qt::MouseButton b = e.data.mouse.button == vr::VRMouseButton_Right ? Qt::RightButton : Qt::LeftButton;
            switch (e.eventType) {
            case vr::VREvent_MouseMove: send(QEvent::MouseMove, pt, Qt::NoButton); break;
            case vr::VREvent_MouseButtonDown: btns |= b; send(QEvent::MouseButtonPress, pt, b); break;
            case vr::VREvent_MouseButtonUp: btns &= ~b; send(QEvent::MouseButtonRelease, pt, b); grabber = nullptr; checkKeyboard(); break;
            case vr::VREvent_KeyboardDone: {
                // SteamVR keyboard closed with "Done": put the text into the field and confirm it like Enter
                char buf[512] = {0}; vr::VROverlay()->GetKeyboardText(buf, sizeof buf);
                if (QLineEdit* le = kb.data()) {
                    le->setText(QString::fromUtf8(buf));
                    QKeyEvent kp(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier), kr(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(le, &kp); QCoreApplication::sendEvent(le, &kr);
                    if (QLineEdit* l2 = kb.data()) l2->clearFocus();
                }
                logf("dash keyboard: done");
                kb = nullptr; nextFrame = 0;
            } break;
            case vr::VREvent_KeyboardClosed:
                if (QLineEdit* le = kb.data()) le->clearFocus();
                kb = nullptr; nextFrame = 0;
                break;
            case vr::VREvent_ScrollSmooth: case vr::VREvent_ScrollDiscrete: {
                // stick / touchpad in the SteamVR dashboard: scroll the page under the laser directly
                float k = e.eventType == vr::VREvent_ScrollDiscrete ? 90.f : 360.f;
                { static int n = 0; if (n++ < 5) logf("dash scroll %s dx=%.3f dy=%.3f", e.eventType == vr::VREvent_ScrollDiscrete ? "discrete" : "smooth", e.data.scroll.xdelta, e.data.scroll.ydelta); }
                QWidget* t = root->childAt(lastPt.toPoint()); if (!t) t = root;
                if (auto* sa = scrollParent(t)) {
                    acc += e.data.scroll.ydelta * k;
                    int d = (int)acc; acc -= d;
                    if (d) sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->value() - d);
                } else {
                    QPointF local = t->mapFrom(root, lastPt);
                    QWheelEvent we(local, t->mapToGlobal(local), QPoint(), QPoint((int)(e.data.scroll.xdelta * k), (int)(e.data.scroll.ydelta * k)), btns, Qt::NoModifier, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(t, &we);
                }
            } break;
            }
            if (e.eventType == vr::VREvent_MouseMove) lastPt = pt;
        }
        bool vis = vr::VROverlay()->IsOverlayVisible(h);
        if (vis && now >= nextFrame) {
            nextFrame = now + (now - lastInput < 1.5 ? 1.0 / 30 : 1.0 / 8);   // idle dashboard: 8 fps
            QImage img = root->grab().toImage().convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            if (QWidget* pp = popup()) {
                // keep the popup inside the mirrored window, then paint it on top
                QRect pr = popupRect(pp), in = pr;
                if (in.right() > sz.width() - 1) in.moveRight(sz.width() - 1);
                if (in.bottom() > sz.height() - 1) in.moveBottom(sz.height() - 1);
                if (in.left() < 0) in.moveLeft(0);
                if (in.top() < 0) in.moveTop(0);
                if (in.topLeft() != pr.topLeft()) { pp->move(root->mapToGlobal(in.topLeft())); pr = in; }
                QPainter pn(&img);
                pn.drawPixmap(pr.topLeft(), pp->grab());
            }
            vr::HmdVector2_t sc{(float)sz.width(), (float)sz.height()};
            vr::VROverlay()->SetOverlayMouseScale(h, &sc);
            if (img != sent && rendUpload(tu, h, img.constBits(), img.width(), img.height())) sent = img;
        }
        if (!vis && !sent.isNull()) sent = QImage();   // do not keep 4-5 MB while closed
        return vis;
    }
private:
    // a text field got focus from a dashboard click: open the SteamVR keyboard for it (no PC keyboard in VR)
    QPointer<QLineEdit> kb;
    void checkKeyboard() {
        auto* le = qobject_cast<QLineEdit*>(QApplication::focusWidget());
        if (!le || le == kb.data() || le->isReadOnly()) return;
        kb = le;
        QByteArray cur = le->text().toUtf8();
        // number fields: start empty (the shown text has units), names: edit the current text
        if (le->objectName() == "valueEdit") cur.clear();
        auto e = vr::VROverlay()->ShowKeyboardForOverlay(h, vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeSingleLine,
                                                         vr::KeyboardFlag_Modal, "RoomSketch", 256, cur.constData(), 0);
        logf("dash keyboard: show for '%s' -> err %d", le->objectName().toUtf8().constData(), (int)e);
        if (e != vr::VROverlayError_None) kb = nullptr;
    }
    QWidget* root; QPointF lastPt; float acc = 0;
    double lastInput = -10; QImage sent;
};

class OptCard : public QFrame {
public:
    OptCard(const QString& t, const QString& d) {
        setObjectName("opt"); setCursor(Qt::PointingHandCursor);
        auto* l = new QVBoxLayout(this); l->setContentsMargins(px(14), px(12), px(14), px(12)); l->setSpacing(px(4));
        title = new QLabel(t); title->setObjectName("optTitle");
        auto* dl = new QLabel(d); dl->setObjectName("hint"); dl->setWordWrap(true);
        l->addWidget(title); l->addWidget(dl); l->addStretch(1);
    }
    void setSelected(bool s) { if (property("selected").toBool() == s) return; setProperty("selected", s); repolish(this); repolish(title); }
    std::function<void()> onClick;
protected:
    void mousePressEvent(QMouseEvent* e) override { if (e->button() == Qt::LeftButton && onClick) onClick(); }
private:
    QLabel* title;
};

// cards in 2 columns, 1 column when two do not fit (large interface scale in a small window)
class FlowGrid : public QWidget {
public:
    // two independent columns (masonry): a tall card no longer leaves a hole in the other column
    FlowGrid() {
        h = new QHBoxLayout(this); h->setContentsMargins(0, 0, px(8), 0); h->setSpacing(px(10));
        for (auto*& c : col) { c = new QVBoxLayout; c->setContentsMargins(0, 0, 0, 0); c->setSpacing(px(10)); h->addLayout(c, 1); }
    }
    void add(QWidget* w) { cards.push_back(w); cols = 0; place(); }
protected:
    void resizeEvent(QResizeEvent* e) override { QWidget::resizeEvent(e); place(); }
    QSize minimumSizeHint() const override { int m = 0; for (auto* c : cards) m = std::max(m, c->minimumSizeHint().width()); return {m + px(8), 0}; }
private:
    QHBoxLayout* h; QVBoxLayout* col[2]; std::vector<QWidget*> cards; int cols = 0;
    void place() {
        int need = 0; for (auto* c : cards) need = std::max(need, c->minimumSizeHint().width());
        int nc = width() >= need * 2 + px(18) ? 2 : 1;
        if (nc == cols) return;
        cols = nc;
        for (auto* c : col) while (QLayoutItem* it = c->takeAt(0)) delete it;   // widgets stay children of this
        int hgt[2] = {0, 0};
        for (auto* w : cards) {                          // each card goes to the currently shorter column
            int k = nc == 2 && hgt[1] < hgt[0] ? 1 : 0;
            col[k]->addWidget(w); hgt[k] += w->sizeHint().height() + px(10);
        }
        for (auto* c : col) c->addStretch(1);
        h->setStretch(1, nc == 2 ? 1 : 0);
    }
};

class RoomCombo : public QComboBox {
public:
    std::function<void()> beforePopup;
    void showPopup() override { if (beforePopup) beforePopup(); QComboBox::showPopup(); }
};

static bool processRunning(const wchar_t* exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe; bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) found = _wcsicmp(pe.szExeFile, exe) == 0;
    CloseHandle(snap);
    return found;
}

// =====================================================================
// window
// =====================================================================
MainWindow::MainWindow(App& app) : a(app) {
    setWindowFlags(Qt::FramelessWindowHint | Qt::Window);
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle("RoomSketch");
    resize(1360, 860); setMinimumSize(700, 480);
    auto* outer = new QVBoxLayout(this); outer->setContentsMargins(0, 0, 0, 0);
    handMap = new MapView(a); handMap->compact = true; handMap->hide();
    buildUi();
    dash = new DashLink(root);

    // keyboard
    auto sc = [this](const QKeySequence& k, std::function<void()> f) { auto* s = new QShortcut(k, this); connect(s, &QShortcut::activated, this, f); };
    sc(QKeySequence::Save, [this] { saveCurrent(); });
    sc(Qt::Key_Space, [this] { if (a.marking) markAddCursor(a); else if (a.kpMode) kpAdd(a); });
    sc(Qt::Key_Backspace, [this] { if (a.marking) markUndo(a); else if (a.kpMode) kpUndo(a); });
    sc(Qt::Key_Return, [this] { if (a.marking) markFinish(a, true); else if (a.kpMode) kpFinish(a, true); bind.sync(); });
    sc(Qt::Key_Escape, [this] { if (a.marking) markFinish(a, false); else if (a.kpMode) kpFinish(a, false); bind.sync(); });
    // Ctrl + / Ctrl - / Ctrl 0: interface scale
    static const int kScales[] = {80, 90, 100, 110, 125};
    auto step = [this](int d) {
        int i = 0; for (int k = 0; k < 5; k++) if (kScales[k] <= a.s.uiScale) i = k;
        setScale(kScales[std::max(0, std::min(4, i + d))]);
    };
    sc(QKeySequence(Qt::CTRL | Qt::Key_Equal), [step] { step(1); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Plus), [step] { step(1); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Minus), [step] { step(-1); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_0), [this] { setScale(100); });
    setupTray();

    qApp->installEventFilter(this);
    bind.sync();
    clock.start();
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, [this] { tick(); });
    timer.start(11);
    QTimer::singleShot(50, this, [this] { map->centerView(); });
}

// the whole interface, built at the current scale. Run again on a scale change: the old one is deleted,
// the window keeps its size and position.
void MainWindow::buildUi() {
    int page = stack ? stack->currentIndex() : 0;
    QWidget* old = root;
    bind.fns.clear(); side.clear(); stack = nullptr; pageAnim = nullptr;
    zoneSig = devSig = stSig = fovSig = "-";
    root = new QWidget; root->setObjectName("root"); root->setAttribute(Qt::WA_StyledBackground, true);
    if (old) { layout()->replaceWidget(old, root); old->hide(); old->deleteLater(); }
    else layout()->addWidget(root);
    auto* rl = new QVBoxLayout(root); rl->setContentsMargins(px(2), px(2), px(2), px(2)); rl->setSpacing(0);
    rl->addWidget(buildTitle());

    auto* body = new QWidget; auto* bl = new QHBoxLayout(body); bl->setContentsMargins(px(10), px(10), px(12), px(10)); bl->setSpacing(px(12));
    auto* sb = new QWidget; sb->setObjectName("sidebar"); sb->setFixedWidth(px(190));
    auto* sl = new QVBoxLayout(sb); sl->setContentsMargins(0, 0, 0, 0); sl->setSpacing(px(2));
    // "Привязка" + "Устройства" = one page "Отслеживание" (Fixes7)
    struct P { const char* t; int icon; } pages[] = {{TR(u8"Зоны"), 0}, {TR(u8"Отображение"), 1}, {TR(u8"Отслеживание"), 2}, {TR(u8"Прочее"), 4}};
    if (!imagesLoaded) { imagesLoaded = true; loadWallImage(); loadCrossImage(); }
    stack = new QStackedWidget;
    for (int i = 0; i < 4; i++) {
        auto* b = new SideButton(pages[i].t, pages[i].icon); side.push_back(b); sl->addWidget(b);
        connect(b, &QAbstractButton::clicked, this, [this, i] { goPage(i); });
    }
    sl->addStretch(1);
    statusLbl = new QLabel; statusLbl->setObjectName("hint"); statusLbl->setWordWrap(true); statusLbl->setContentsMargins(px(8), 0, px(8), px(6));
    memLbl = new QLabel; memLbl->setObjectName("hint");
    sl->addWidget(statusLbl);
    auto* logo = new QLabel("RoomSketch"); logo->setObjectName("logo"); logo->setContentsMargins(px(8), px(4), 0, px(6));
    sl->addWidget(logo);
    stack->addWidget(buildZones());
    stack->addWidget(buildDisplay());
    stack->addWidget(buildAnchor());
    stack->addWidget(buildMisc());
    bl->addWidget(sb); bl->addWidget(stack, 1);
    rl->addWidget(body, 1);
    bool an = animate; animate = false; goPage(page); animate = an;
    if (dash) dash->setRoot(root);
    nextMem = 0;
}

void MainWindow::setScale(int pct) {
    if (pct == a.s.uiScale && std::fabs(uiK() - pct / 100.0) < 1e-6) return;
    a.s.uiScale = pct;
    logf("ui: scale %d%%", pct);
    // deferred: usually called from a widget of the interface that is about to be replaced
    QTimer::singleShot(0, this, [this] {
        setUiK(a.s.uiScale / 100.0);
        applyTheme(a.s.accent, QColor::fromRgbF(a.s.accentColor[0], a.s.accentColor[1], a.s.accentColor[2]));
        buildUi();
        bind.sync();
        QTimer::singleShot(30, this, [this] { if (map) map->centerView(); });
    });
}
MainWindow::~MainWindow() { delete dash; }

void MainWindow::goPage(int i) {
    for (int k = 0; k < (int)side.size(); k++) { QSignalBlocker b(side[k]); side[k]->setChecked(k == i); side[k]->update(); }
    // toggled is blocked -> trigger animation manually
    for (auto* s : side) emit s->toggled(s->isChecked());
    int prev = stack->currentIndex();
    if (pageAnim) { pageAnim->stop(); }
    if (QWidget* w = stack->currentWidget()) { w->setGraphicsEffect(nullptr); w->move(0, 0); }
    stack->setCurrentIndex(i);
    if (prev == i || !animate) return;
    // fade + short slide up, 140 ms: quick enough not to wait after a mis-click
    QWidget* w = stack->currentWidget();
    auto* eff = new QGraphicsOpacityEffect(w); eff->setOpacity(0); w->setGraphicsEffect(eff);
    auto* an = new QVariantAnimation(w); an->setDuration(140); an->setStartValue(0.0); an->setEndValue(1.0); an->setEasingCurve(QEasingCurve::OutCubic);
    QPointer<QGraphicsOpacityEffect> pe(eff);
    connect(an, &QVariantAnimation::valueChanged, w, [w, pe](const QVariant& v) {
        double t = v.toDouble(); if (pe) pe->setOpacity(t); w->move(0, (int)std::lround((1 - t) * 16));
    });
    connect(an, &QVariantAnimation::finished, w, [w] { w->move(0, 0); w->setGraphicsEffect(nullptr); });
    pageAnim = an;
    an->start(QAbstractAnimation::DeleteWhenStopped);
}

// resize from any edge / corner of the frameless window
bool MainWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    MSG* m = static_cast<MSG*>(message);
    auto edgeAt = [&](LPARAM lp) -> int {
        if (isMaximized() || isFullScreen()) return HTNOWHERE;
        RECT r; GetWindowRect(m->hwnd, &r);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), b = (int)std::lround(7 * devicePixelRatioF());
        bool L = x < r.left + b, R = x >= r.right - b, T = y < r.top + b, B = y >= r.bottom - b;
        if (T && L) return HTTOPLEFT; if (T && R) return HTTOPRIGHT; if (B && L) return HTBOTTOMLEFT; if (B && R) return HTBOTTOMRIGHT;
        if (L) return HTLEFT; if (R) return HTRIGHT; if (T) return HTTOP; if (B) return HTBOTTOM;
        return HTNOWHERE;
    };
    static const UINT kShow = RegisterWindowMessageW(L"RoomSketchShow");
    if (m->message == kShow) { showFromTray(); *result = 0; return true; }
    if (m->message == WM_NCHITTEST) {
        int h = edgeAt(m->lParam);
        if (h != HTNOWHERE) { *result = h; return true; }
    }
    if (m->message == WM_NCLBUTTONDOWN && m->wParam >= HTLEFT && m->wParam <= HTBOTTOMRIGHT) {
        Qt::Edges e;
        switch (m->wParam) {
        case HTLEFT: e = Qt::LeftEdge; break; case HTRIGHT: e = Qt::RightEdge; break;
        case HTTOP: e = Qt::TopEdge; break; case HTBOTTOM: e = Qt::BottomEdge; break;
        case HTTOPLEFT: e = Qt::TopEdge | Qt::LeftEdge; break; case HTTOPRIGHT: e = Qt::TopEdge | Qt::RightEdge; break;
        case HTBOTTOMLEFT: e = Qt::BottomEdge | Qt::LeftEdge; break; default: e = Qt::BottomEdge | Qt::RightEdge; break;
        }
        if (windowHandle() && windowHandle()->startSystemResize(e)) { *result = 0; return true; }
    }
    return QWidget::nativeEvent(type, message, result);
}

// custom wall picture: copy kept in %APPDATA%/RoomSketch/walls, sent to the renderer as RGBA (max 1024 px)
// all frames of a picture (GIF: up to 300 frames), at most maxPx on the long side
static bool readFrames(const QString& path, int maxPx, QImage::Format fmt, ImgAnim& out) {
    out = ImgAnim();
    QImageReader rd(path);
    for (int i = 0; i < 300; i++) {
        QImage f = rd.read();
        if (f.isNull()) break;
        if (f.width() > maxPx || f.height() > maxPx) f = f.scaled(maxPx, maxPx, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        out.frames.push_back(f.convertToFormat(fmt));
        int d = rd.nextImageDelay(); out.delays.push_back(std::max(20, d > 0 ? d : 100) / 1000.0);
        if (!rd.supportsAnimation() || rd.imageCount() == 1) break;
    }
    if (out.frames.empty()) { logf("picture '%s' load failed: %s", path.toUtf8().constData(), rd.errorString().toUtf8().constData()); return false; }
    // all frames the size of the first one (a GIF frame may be smaller)
    for (auto& f : out.frames) if (f.size() != out.frames[0].size()) f = f.scaled(out.frames[0].size()).convertToFormat(fmt);
    logf("picture '%s': %dx%d, frames %d", path.toUtf8().constData(), out.frames[0].width(), out.frames[0].height(), (int)out.frames.size());
    return true;
}
void MainWindow::loadWallImage() {
    wallAnim = ImgAnim();
    // animated: smaller frames (each one goes to the GPU and redraws the visible walls)
    if (a.s.wallImage.empty() || !readFrames(qs(appDir() + "/walls/" + a.s.wallImage), 1024, QImage::Format_RGBA8888, wallAnim)) { rendSetWallImage(nullptr, 0, 0); look(); return; }
    if (wallAnim.frames.size() > 1) for (auto& f : wallAnim.frames) if (f.width() > 512 || f.height() > 512) f = f.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QImage& f = wallAnim.frames[0];
    rendSetWallImage(nullptr, 0, 0);
    rendSetWallImage(f.constBits(), f.width(), f.height());
    wallAnim.nextAt = a.now + wallAnim.delays[0];
    look();
}
void MainWindow::loadCrossImage() {
    crossAnim = ImgAnim();
    if (a.s.centerImage.empty() || !readFrames(qs(appDir() + "/cross/" + a.s.centerImage), 512, QImage::Format_RGBA8888_Premultiplied, crossAnim)) { rendSetCenterImage(nullptr, 0, 0); return; }
    const QImage& f = crossAnim.frames[0];
    rendSetCenterImage(f.constBits(), f.width(), f.height());
    crossAnim.nextAt = a.now + crossAnim.delays[0];
}
// copies the chosen file to %APPDATA%/RoomSketch/<sub>; returns its file name or "" (cancelled / failed)
std::string MainWindow::pickImage(const char* sub, const QString& title) {
    QString p = QFileDialog::getOpenFileName(this, title, {}, TR(u8"Картинки (*.jpg *.jpeg *.png *.gif)"));
    if (p.isEmpty()) return {};
    if (QImageReader(p).read().isNull()) { a.setStatus(TR(u8"Не удалось открыть картинку")); return {}; }
    std::filesystem::path dir = std::filesystem::u8path(appDir() + "/" + sub);
    std::error_code ec; std::filesystem::create_directories(dir, ec);
    std::filesystem::path src = std::filesystem::u8path(ss(p)), dst = dir / src.filename();
    if (std::filesystem::absolute(src, ec) != std::filesystem::absolute(dst, ec)) std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { logf("picture copy failed: %s", ec.message().c_str()); a.setStatus(TR(u8"Не удалось скопировать картинку")); return {}; }
    logf("ui: picture %s/'%s'", sub, dst.filename().u8string().c_str());
    return dst.filename().u8string();
}
bool MainWindow::pickWallImage() {
    std::string n = pickImage("walls", TR(u8"Картинка для стен"));
    if (n.empty()) return false;
    a.s.wallImage = n; loadWallImage();
    return true;
}
bool MainWindow::pickCrossImage() {
    std::string n = pickImage("cross", TR(u8"Картинка для крестика"));
    if (n.empty()) return false;
    a.s.centerImage = n; loadCrossImage();
    return true;
}
// ---- visual presets: one .rspreset (JSON) with the look settings and the pictures inside (base64) ----
static QByteArray readAll(const std::string& p) { QFile f(qs(p)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
void MainWindow::savePreset() {
    QString p = QFileDialog::getSaveFileName(this, TR(u8"Поделиться пресетом"), qs(a.room.name) + ".rspreset", TR(u8"Пресет RoomSketch (*.rspreset)"));
    if (p.isEmpty()) return;
    const Settings& s = a.s;
    nlohmann::json j = {
        {"roomsketchPreset", 1},
        {"style", s.style}, {"fillAlpha", s.fillAlpha}, {"alarmColor", s.alarmColor}, {"spotRadius", s.spotRadius},
        {"predict", s.predict}, {"fadeSpeed", s.fadeSpeed}, {"outsideMode", s.outsideMode}, {"floorLineWidth", s.floorLineWidth},
        {"floorAlpha", s.floorAlpha}, {"frustumAlpha", s.frustumAlpha}, {"modelAlpha", s.modelAlpha},
        {"wallImageH", s.wallImageH}, {"wallImageFit", s.wallImageFit}, {"centerCustom", s.centerCustom}, {"centerSize", s.centerSize},
        {"accent", s.accent}, {"accentColor", s.accentColor}, {"dashDim", s.dashDim}};
    auto pic = [&](const char* key, const char* sub, const std::string& name) {
        if (name.empty()) return;
        QByteArray d = readAll(appDir() + "/" + sub + "/" + name);
        if (!d.isEmpty()) j[key] = {{"name", name}, {"data", d.toBase64().toStdString()}};
    };
    pic("wallImage", "walls", s.wallImage);
    pic("centerImage", "cross", s.centerImage);
    QFile f(p);
    if (!f.open(QIODevice::WriteOnly)) { a.setStatus(TR(u8"Не удалось сохранить пресет")); return; }
    f.write(QByteArray::fromStdString(j.dump(1)));
    logf("ui: preset saved to %s", ss(p).c_str());
    a.setStatus(TR(u8"Пресет сохранён — отправьте файл другу"));
}
void MainWindow::loadPreset() {
    QString p = QFileDialog::getOpenFileName(this, TR(u8"Загрузить пресет"), {}, TR(u8"Пресет RoomSketch (*.rspreset *.json)"));
    if (p.isEmpty()) return;
    nlohmann::json j = nlohmann::json::parse(readAll(ss(p)).toStdString(), nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("roomsketchPreset")) { a.setStatus(TR(u8"Это не пресет RoomSketch")); return; }
    Settings& s = a.s;
    auto get = [&](const char* k, auto& v) { try { if (j.contains(k)) j.at(k).get_to(v); } catch (...) {} };
    get("style", s.style); get("fillAlpha", s.fillAlpha); get("alarmColor", s.alarmColor); get("spotRadius", s.spotRadius);
    get("predict", s.predict); get("fadeSpeed", s.fadeSpeed); get("outsideMode", s.outsideMode); get("floorLineWidth", s.floorLineWidth);
    get("floorAlpha", s.floorAlpha); get("frustumAlpha", s.frustumAlpha); get("modelAlpha", s.modelAlpha);
    get("wallImageH", s.wallImageH); get("wallImageFit", s.wallImageFit); get("centerCustom", s.centerCustom); get("centerSize", s.centerSize);
    get("accent", s.accent); get("accentColor", s.accentColor); get("dashDim", s.dashDim);
    // pictures: written to our folders under their own (sanitized) file name
    auto pic = [&](const char* key, const char* sub, std::string& name) {
        if (!j.contains(key) || !j[key].is_object()) return;
        std::string n = std::filesystem::u8path(j[key].value("name", std::string("picture.png"))).filename().u8string();
        QByteArray d = QByteArray::fromBase64(QByteArray::fromStdString(j[key].value("data", std::string())));
        if (n.empty() || d.isEmpty() || QImage::fromData(d).isNull()) return;
        std::filesystem::path dir = std::filesystem::u8path(appDir() + "/" + sub);
        std::error_code ec; std::filesystem::create_directories(dir, ec);
        QFile f(qs((dir / std::filesystem::u8path(n)).u8string()));
        if (f.open(QIODevice::WriteOnly)) { f.write(d); name = n; }
    };
    pic("wallImage", "walls", s.wallImage);
    pic("centerImage", "cross", s.centerImage);
    if (s.style == ST_Image && s.wallImage.empty()) s.style = ST_Grid;
    if (s.centerImage.empty()) s.centerCustom = false;
    sanitize(s);
    applyTheme(0); loadWallImage(); loadCrossImage(); look(); bind.sync();
    logf("ui: preset loaded from %s", ss(p).c_str());
    a.setStatus(TR(u8"Пресет применён"));
}

// "2y4t987yh2qwe8r7t6y.jpeg" ->"2y4t987yh2qwe8r...jpeg": a long name stretched the whole column
QString elideName(const std::string& n) {
    QString s = qs(n); int dot = s.lastIndexOf('.');
    QString base = dot > 0 ? s.left(dot) : s, ext = dot > 0 ? s.mid(dot + 1) : QString();
    if (base.size() <= 15) return s;
    return base.left(15) + "..." + ext;
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Wheel && o->isWidgetType()) {
        // a page scroll passing over a combo box / slider used to change it silently (e.g. zone type -> rest zone)
        bool value = qobject_cast<QComboBox*>(o) || (qobject_cast<QAbstractSlider*>(o) && !qobject_cast<QScrollBar*>(o));
        if (value) {
            if (auto* sa = scrollParent(static_cast<QWidget*>(o))) QCoreApplication::sendEvent(sa->verticalScrollBar(), e);
            return true;
        }
    }
    if (o->objectName() == "titlebar") {
        if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) { windowHandle()->startSystemMove(); return true; }
        if (e->type() == QEvent::MouseButtonDblClick) { isMaximized() ? showNormal() : showMaximized(); return true; }
    }
    return QWidget::eventFilter(o, e);
}
void MainWindow::closeEvent(QCloseEvent* e) {
    if (!quitting && !autoQuit && tray && QSystemTrayIcon::isSystemTrayAvailable()) {
        // the cross hides the window: walls keep working, the tray icon brings it back
        e->ignore(); hide();
        if (!trayHinted) { trayHinted = true; tray->showMessage("RoomSketch", TR(u8"RoomSketch работает в трее. Выход — правый клик по значку."), ezIcon(), 3000); }
        return;
    }
    if (a.roomDirty && !autoQuit) {
        auto r = QMessageBox::question(this, "RoomSketch", TR(u8"Сохранить изменения комнаты?"), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (r == QMessageBox::Cancel) { e->ignore(); quitting = false; return; }
        if (r == QMessageBox::Save) saveCurrent();
    }
    e->accept();
    if (tray) tray->hide();
    QTimer::singleShot(0, qApp, [] { qApp->quit(); });
}
void MainWindow::showFromTray() {
    if (isMinimized()) showNormal(); else show();
    raise(); activateWindow();
}
void MainWindow::quitApp() { quitting = true; if (!isVisible()) showFromTray(); close(); }
void MainWindow::setupTray() {
    setWindowIcon(ezIcon()); qApp->setWindowIcon(ezIcon());
    tray = new QSystemTrayIcon(ezIcon(), this);
    tray->setToolTip("RoomSketch");
    auto* m = new QMenu(this);
    m->addAction(TR(u8"Открыть RoomSketch"), [this] { showFromTray(); });
    m->addSeparator();
    m->addAction(TR(u8"Выход"), [this] { quitApp(); });
    tray->setContextMenu(m);
    connect(tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) showFromTray();
    });
    tray->show();
}

// ---------------- room ops ----------------
void MainWindow::saveCurrent() {
    if (a.roomFile.empty()) {
        bool ok; QString n = QInputDialog::getText(this, TR(u8"Сохранить комнату"), TR(u8"Название:"), QLineEdit::Normal, qs(a.room.name), &ok);
        if (!ok || n.trimmed().isEmpty()) return;
        a.roomFile = ss(n.trimmed()); a.room.name = a.roomFile;
    }
    logf("room save '%s' -> %s", a.roomFile.c_str(), roomPath(a.roomFile).c_str());
    if (saveRoom(a.room, roomPath(a.roomFile))) { noAutosave = false; a.roomDirty = false; a.s.lastRoom = a.roomFile; a.setStatus(TR(u8"Сохранено: ") + a.roomFile); }
    else a.setStatus(TR(u8"Ошибка сохранения"));
    bind.sync();
}
void MainWindow::loadRoomByName(const std::string& r) {
    logf("room load '%s'", r.c_str());
    Room nr; if (!loadRoom(nr, roomPath(r))) { logf("room load FAILED"); a.setStatus(TR(u8"Не удалось открыть ") + r); return; }
    noAutosave = false;
    a.room = nr; a.roomFile = r; a.s.lastRoom = r; a.roomDirty = false; roomReplaced(a);
    map->centerView(); bind.sync();
}
void MainWindow::newRoom() {
    a.room = Room(); a.room.name = TR(u8"Комната"); a.roomFile.clear(); a.roomDirty = false; roomReplaced(a); bind.sync();
}

// ---------------- title bar ----------------
QWidget* MainWindow::buildTitle() {
    auto* t = new QWidget; t->setObjectName("titlebar"); t->setAttribute(Qt::WA_StyledBackground, true); t->setFixedHeight(px(48));
    t->installEventFilter(this);
    auto* l = new QHBoxLayout(t); l->setContentsMargins(px(10), 0, px(8), 0); l->setSpacing(px(8));

    auto* rc = new RoomCombo; rc->setMinimumWidth(px(220)); rc->setToolTip(TR(u8"Ваша комната — набор зон"));
    auto fill = [this, rc] {
        QSignalBlocker b(rc); rc->clear();
        for (auto& r : listRooms()) rc->addItem(qs(r));
        QString cur = a.roomFile.empty() ? TR(u8"(новая комната)") : qs(a.roomFile);
        int i = rc->findText(cur); if (i < 0) { rc->insertItem(0, cur); i = 0; }
        rc->setCurrentIndex(i);
    };
    rc->beforePopup = fill;
    connect(rc, &QComboBox::activated, this, [this, rc](int i) {
        std::string n = ss(rc->itemText(i));
        if (n == a.roomFile || n.rfind("(", 0) == 0) return;
        if (a.roomDirty && QMessageBox::question(this, "RoomSketch", TR(u8"Текущая комната не сохранена. Открыть другую без сохранения?")) != QMessageBox::Yes) return;
        loadRoomByName(n);
    });
    l->addWidget(rc);
    auto* save = button(TR(u8"Сохранить"), "accent"); save->setToolTip("Ctrl+S");
    connect(save, &QPushButton::clicked, this, [this] { saveCurrent(); });
    l->addWidget(save);
    auto* more = new IconButton(0); more->setToolTip(TR(u8"Комната: новая, импорт, экспорт"));
    auto* menu = new QMenu(more);
    menu->addAction(TR(u8"Новая комната"), [this] {
        if (a.roomDirty && QMessageBox::question(this, "RoomSketch", TR(u8"Текущая комната не сохранена. Продолжить?")) != QMessageBox::Yes) return;
        newRoom();
    });
    menu->addAction(TR(u8"Сохранить как…"), [this] {
        bool ok; QString n = QInputDialog::getText(this, TR(u8"Сохранить как"), TR(u8"Название:"), QLineEdit::Normal, qs(a.room.name), &ok);
        if (ok && !n.trimmed().isEmpty()) { a.roomFile = ss(n.trimmed()); a.room.name = a.roomFile; saveCurrent(); }
    });
    menu->addSeparator();
    menu->addAction(TR(u8"Экспорт в файл…"), [this] {
        QString p = QFileDialog::getSaveFileName(this, TR(u8"Экспорт"), qs(a.room.name) + ".json", "Zone room (*.json)");
        if (!p.isEmpty()) a.setStatus(saveRoom(a.room, ss(p)) ? TR(u8"Экспортировано") : TR(u8"Ошибка экспорта"));
    });
    menu->addAction(TR(u8"Импорт из файла…"), [this] {
        QString p = QFileDialog::getOpenFileName(this, TR(u8"Импорт"), {}, "Zone room (*.json)");
        if (p.isEmpty()) return;
        Room nr; if (!loadRoom(nr, ss(p))) { a.setStatus(TR(u8"Не удалось прочитать файл")); return; }
        a.room = nr; a.roomFile = std::filesystem::u8path(ss(p)).stem().u8string(); a.roomDirty = true; noAutosave = true; roomReplaced(a);
        a.setStatus(TR(u8"Импортировано — не забудьте сохранить")); map->centerView(); bind.sync();
    });
    menu->addSeparator();
    menu->addAction(TR(u8"Открыть папку комнат"), [] { QDesktopServices::openUrl(QUrl::fromLocalFile(qs(roomsDir()))); });
    menu->addAction(TR(u8"Удалить текущую…"), [this] {
        if (a.roomFile.empty()) return;
        if (QMessageBox::question(this, "RoomSketch", TR(u8"Удалить файл комнаты «") + qs(a.roomFile) + u8"»?") != QMessageBox::Yes) return;
        std::error_code ec; std::filesystem::remove(std::filesystem::u8path(roomPath(a.roomFile)), ec); newRoom();
    });
    connect(more, &QPushButton::clicked, this, [more, menu] { menu->popup(more->mapToGlobal(QPoint(0, more->height() + 4))); });
    l->addWidget(more);
    l->addStretch(1);

    auto* vrChip = button("", "chip");
    auto* anChip = button("", "chip"); anChip->setToolTip(TR(u8"Привязка зоны — открыть"));
    connect(anChip, &QPushButton::clicked, this, [this] { goPage(2); });
    l->addWidget(anChip); l->addWidget(vrChip); l->addSpacing(px(10));
    bind.add([this, vrChip, anChip, save, fill] {
        vrChip->setText(a.vrOk ? u8"● SteamVR" : TR(u8"○ SteamVR не обнаружен"));
        vrChip->setProperty("state", a.vrOk ? "ok" : "warn"); repolish(vrChip);
        const char* st = a.anchorState == 1 ? "ok" : a.anchorState == 0 ? "" : a.anchorState == 2 ? "warn" : "bad";
        QString at = a.room.anchorMode == AM_Stations ? (a.room.stations.empty() ? TR(u8"Не привязано") : QString(TR(u8"Станций: %1")).arg(a.anchorUsed))
                   : a.room.anchorMode == AM_Points ? (a.room.keyPts.size() >= 2 ? TR(u8"Автономное отслеживание") : TR(u8"Точки не заданы")) : TR(u8"Без привязки");
        anChip->setText(at); anChip->setProperty("state", st); repolish(anChip);
        save->setProperty("kind", a.roomDirty ? "accent" : ""); repolish(save);
        fill();
    });

    auto* mn = new IconButton(1); connect(mn, &QPushButton::clicked, this, [this] { showMinimized(); });
    auto* mx = new IconButton(2); connect(mx, &QPushButton::clicked, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    auto* cl = new IconButton(3); connect(cl, &QPushButton::clicked, this, [this] { close(); });
    l->addWidget(mn); l->addWidget(mx); l->addWidget(cl);
    return t;
}

// =====================================================================
// ZONES page
// =====================================================================
QWidget* MainWindow::buildZones() {
    auto* page = new QWidget; auto* pl = new QHBoxLayout(page); pl->setContentsMargins(0, 0, 0, 0); pl->setSpacing(px(12));
    auto* left = new QWidget; auto* ll = new QVBoxLayout(left); ll->setContentsMargins(0, 0, px(8), 0); ll->setSpacing(px(10));
    auto Z = [this]() -> ZoneObject* { return (a.selObj >= 0 && a.selObj < (int)a.room.objs.size()) ? &a.room.objs[a.selObj] : nullptr; };
    auto G = [this] { geom(); };

    // --- list
    QVBoxLayout* cb; auto* listCard = makeCard({}, cb);
    auto* addBtn = button(TR(u8"Добавить зону"), "accent");
    auto* addMenu = new QMenu(addBtn);
    for (int k = 0; k < OK_Count; k++)
        addMenu->addAction(qs(kindName(k)), [this, k] { a.room.objs.push_back(makeObject(k)); a.selObj = (int)a.room.objs.size() - 1; geom(); bind.sync(); });
    connect(addBtn, &QPushButton::clicked, this, [addBtn, addMenu] { addMenu->popup(addBtn->mapToGlobal(QPoint(0, addBtn->height() + 4))); });
    cb->addWidget(hbox({sectionLabel(TR(u8"Границы VR")), nullptr, addBtn}));
    zoneList = new QListWidget; zoneList->setMinimumHeight(px(40)); zoneList->setMaximumHeight(px(220));
    zoneList->setIconSize(QSize(px(12), px(12)));
    connect(zoneList, &QListWidget::currentRowChanged, this, [this](int r) { if (r != a.selObj) { a.selObj = r; bind.sync(); map->update(); } });
    cb->addWidget(zoneList);
    auto* emptyHint = hintLabel(TR(u8"Комната пуста. Добавьте «Границу» — это стены вашей игровой зоны."));
    cb->addWidget(emptyHint);
    ll->addWidget(listCard);
    bind.add([this, emptyHint] { rebuildZoneList(); emptyHint->setVisible(a.room.objs.empty()); zoneList->setVisible(!a.room.objs.empty()); });

    // --- marking
    QVBoxLayout* mb; auto* markCard = makeCard(TR(u8"Разметка VR"), mb);
    auto* meth = new Segmented({TR(u8"Обход"), TR(u8"Ручная")});
    const int mmap[] = {1, 3};
    meth->onChange = [this, mmap](int i) { a.markMethod = mmap[i]; if (a.marking) { a.markPts.clear(); a.walkSamples.clear(); } bind.sync(); };
    meth->setToolTip(TR(u8"Обход — зажмите курок и пройдитесь вдоль стен, граница соберётся сама.\nРучная — ставьте углы курком (или Пробелом)."));
    mb->addWidget(meth);
    auto* inset = row(TR(u8"Отступ внутрь"), fcm(bind, [this] { return &a.s.walkInset; }, -0.3f, 0.5f, 0.01f, TR(u8"%.0f см")));
    mb->addWidget(inset);
    auto* startBtn = button(TR(u8"Начать разметку"), "accent"); startBtn->setMinimumHeight(px(36));
    connect(startBtn, &QPushButton::clicked, this, [this] { if (a.selObj >= 0 && a.selObj < (int)a.room.objs.size()) { markStart(a, a.selObj); bind.sync(); } });
    mb->addWidget(startBtn);
    auto* markLive = new QWidget; auto* mll = new QVBoxLayout(markLive); mll->setContentsMargins(0, 0, 0, 0); mll->setSpacing(px(8));
    auto* markState = new QLabel; markState->setObjectName("value"); markState->setWordWrap(true);
    mll->addWidget(markState);
    auto* bDone = button(TR(u8"Готово  ⏎"), "accent"); auto* bPt = button(TR(u8"Точка  ␣")); auto* bBack = button(TR(u8"Назад")); auto* bAgain = button(TR(u8"Заново")); auto* bCancel = button(TR(u8"Отмена"), "danger");
    connect(bDone, &QPushButton::clicked, this, [this] { markFinish(a, true); bind.sync(); });
    connect(bPt, &QPushButton::clicked, this, [this] { markAddCursor(a); });
    connect(bBack, &QPushButton::clicked, this, [this] { markUndo(a); });
    connect(bAgain, &QPushButton::clicked, this, [this] { a.markPts.clear(); a.walkSamples.clear(); });
    connect(bCancel, &QPushButton::clicked, this, [this] { markFinish(a, false); bind.sync(); });
    mll->addWidget(hbox({bDone, bPt, bBack, bAgain, bCancel}, 6));
    mb->addWidget(markLive);
    ll->addWidget(markCard);
    bind.add([=] {
        if (a.markMethod != 1 && a.markMethod != 3) a.markMethod = 1;
        for (int i = 0; i < 2; i++) if (mmap[i] == a.markMethod) meth->setIndex(i);
        inset->setVisible(a.markMethod == 1);
        bool can = Z() != nullptr;
        startBtn->setVisible(!a.marking); startBtn->setEnabled(can && !a.kpMode);
        startBtn->setText(can ? TR(u8"Начать разметку") : TR(u8"Выберите зону"));
        markLive->setVisible(a.marking);
        bPt->setVisible(a.markMethod >= 2); bBack->setVisible(a.markMethod != 1);
        if (a.marking && a.markObj >= 0 && a.markObj < (int)a.room.objs.size())
            markState->setText(qs(a.room.objs[a.markObj].name) + QString(TR(u8"  ·  точек: %1")).arg(a.markPts.size()) +
                               (!a.cursorValid ? TR(u8"  ·  контроллер не виден") : "") +
                               (a.markMethod == 1 ? TR(u8"\nЗажмите курок и ведите контроллер вдоль стен — граница строится, пока курок нажат") : TR(u8"\nКурок или Пробел — угол, grip или Backspace — назад")));
    });

    // --- selected zone
    QVBoxLayout* zb; auto* zoneCard = makeCard({}, zb);
    auto* zTitle = sectionLabel(TR(u8"Выбранная граница"));
    zb->addWidget(zTitle);
    auto* name = new QLineEdit;
    connect(name, &QLineEdit::textEdited, this, [this, Z](const QString& t) { if (auto* z = Z()) { z->name = ss(t); a.roomDirty = true; rebuildZoneList(); } });
    auto* col = new ColorButton; col->setToolTip(TR(u8"Цвет зоны")); col->onChange = [this, Z](const std::array<float, 4>& c) { if (auto* z = Z()) { z->color = c; geom(); look(); rebuildZoneList(); } };
    auto* vis = tgl(bind, [Z]() -> bool* { auto* z = Z(); return z ? &z->visible : nullptr; }, G); vis->setToolTip(TR(u8"Показывать зону"));
    zb->addWidget(hbox({name, col, vis}));
    zb->addWidget(col->panel());
    auto* kind = new QComboBox; for (int k = 0; k < OK_Count; k++) kind->addItem(qs(kindName(k)));
    connect(kind, &QComboBox::activated, this, [this, Z](int k) {
        auto* z = Z(); if (!z || z->kind == k) return;
        // the type defines the behaviour: take its alarm / rest / wall-side defaults (name, colour, outline stay)
        ZoneObject d = makeObject(k);
        z->kind = k; z->alarm = d.alarm; z->chill = d.chill; z->side = d.side;
        geom(); bind.sync();
    });
    zb->addWidget(row(TR(u8"Тип границы"), kind));
    auto* hSl = fcm(bind, [Z]() -> float* { auto* z = Z(); return z ? &z->height : nullptr; }, 0.05f, 3.f, 0.01f, TR(u8"%.0f см"), G);
    auto* hBtn = button(TR(u8"По контроллеру"), "small"); hBtn->setToolTip(TR(u8"Высота = где сейчас нижний контроллер"));
    connect(hBtn, &QPushButton::clicked, this, [this] { markSetHeight(a); bind.sync(); });
    zb->addWidget(row(TR(u8"Высота стены"), hbox({hSl, hBtn})));
    auto* bSl = fcm(bind, [Z]() -> float* { auto* z = Z(); return z ? &z->baseY : nullptr; }, -0.5f, 2.f, 0.01f, TR(u8"%.0f см"), G);
    auto* bBtn = button(TR(u8"По контроллеру"), "small"); bBtn->setToolTip(TR(u8"Начало = где сейчас нижний контроллер, верх стены остаётся на месте"));
    connect(bBtn, &QPushButton::clicked, this, [this] { markSetBase(a); bind.sync(); });
    zb->addWidget(row(TR(u8"Начало стены"), hbox({bSl, bBtn})));
    static const int kStyles[] = {-1, ST_Grid, ST_Solid, ST_Hex, ST_Dots, ST_Image};
    auto* style = new QComboBox; style->addItem(TR(u8"По умолчанию")); for (int i = 1; i < 6; i++) style->addItem(qs(styleName(kStyles[i])));
    connect(style, &QComboBox::activated, this, [this, Z](int i) {
        if (kStyles[i] == ST_Image && a.s.wallImage.empty() && !pickWallImage()) { bind.sync(); return; }
        if (auto* z = Z()) { z->style = kStyles[i]; geom(); look(); }
    });
    zb->addWidget(row(TR(u8"Стиль"), style));
    zb->addWidget(row(TR(u8"Стены видно"), seg(bind, {TR(u8"Внутри"), TR(u8"Снаружи"), TR(u8"Везде")}, [Z]() -> int* { auto* z = Z(); return z ? &z->side : nullptr; }, {WS_Inside, WS_Outside, WS_Both}, G)));
    zb->addWidget(row(TR(u8"Отображение контура"), seg(bind, {TR(u8"Нет"), TR(u8"Всегда"), TR(u8"Рядом"), TR(u8"Взгляд")}, [Z]() -> int* { auto* z = Z(); return z ? &z->floorMode : nullptr; }, {}, G)));
    auto* fNear = row(TR(u8"Радиус контура"), fcm(bind, [Z]() -> float* { auto* z = Z(); return z ? &z->floorNear : nullptr; }, 0.25f, 1.f, 0.05f, TR(u8"%.0f см"), [this] { a.roomDirty = true; }));
    zb->addWidget(fNear);
    bind.add([=] { auto* z = Z(); fNear->setVisible(z && z->floorMode == FM_Near); });
    {
        // on/off switches in a compact grid: label + switch side by side, no wide empty label column
        auto* tg = new QWidget; auto* gl = new QGridLayout(tg); gl->setContentsMargins(0, px(2), 0, px(2)); gl->setHorizontalSpacing(px(10)); gl->setVerticalSpacing(px(8));
        auto put = [&](int r, int c, const QString& t, BPtr p) {
            auto* lb = new QLabel(t); auto* w = tgl(bind, p, G);
            QString h = helpText(t); lb->setToolTip(h); w->setToolTip(h);
            gl->addWidget(lb, r, c * 2); gl->addWidget(w, r, c * 2 + 1, Qt::AlignLeft);
        };
        put(0, 0, TR(u8"Стены"), [Z]() -> bool* { auto* z = Z(); return z ? &z->walls : nullptr; });
        put(0, 1, TR(u8"Потолок"), [Z]() -> bool* { auto* z = Z(); return z ? &z->top : nullptr; });
        put(0, 2, TR(u8"Дно"), [Z]() -> bool* { auto* z = Z(); return z ? &z->bottom : nullptr; });
        put(1, 0, TR(u8"Зона отдыха"), [Z]() -> bool* { auto* z = Z(); return z ? &z->chill : nullptr; });
        put(1, 1, TR(u8"Тревога"), [Z]() -> bool* { auto* z = Z(); return z ? &z->alarm : nullptr; });
        gl->setColumnStretch(6, 1);
        zb->addWidget(tg);
    }
    auto* aDist = row(TR(u8"Дистанция тревоги"), fcm(bind, [Z]() -> float* { auto* z = Z(); return z ? &z->alarmDist : nullptr; }, 0.f, 0.1f, 0.005f, TR(u8"%.1f см"), [this] { a.roomDirty = true; }));
    zb->addWidget(aDist);
    auto* capM = row(TR(u8"Показ потолка и дна"), seg(bind, {TR(u8"Фонарик"), TR(u8"Всегда"), TR(u8"Рядом"), TR(u8"Взгляд")}, [Z]() -> int* { auto* z = Z(); return z ? &z->capMode : nullptr; },
                                                    {0, FM_Always, FM_Near, FM_Look}, [this] { a.roomDirty = true; bind.sync(); }));
    zb->addWidget(capM);
    auto* capN = row(TR(u8"Радиус потолка и дна"), fcm(bind, [Z]() -> float* { auto* z = Z(); return z ? &z->capNear : nullptr; }, 0.25f, 1.f, 0.05f, TR(u8"%.0f см"), [this] { a.roomDirty = true; }));
    zb->addWidget(capN);
    bind.add([=] {
        auto* z = Z();
        aDist->setVisible(z && z->alarm && z->kind != OK_Sofa);
        capM->setVisible(z && (z->top || z->bottom));
        capN->setVisible(z && (z->top || z->bottom) && z->capMode == FM_Near);
    });
    auto* bDup = button(TR(u8"Копия"), "small"); auto* bClr = button(TR(u8"Очистить"), "small"); auto* bDel = button(TR(u8"Удалить"), "small");
    bDel->setProperty("kind", "danger"); bDel->setStyleSheet(scaleCss("min-height:26px; padding:0 10px; border-radius:8px; font-size:12px;"));
    bDup->setToolTip(TR(u8"Копия этой зоны")); bClr->setToolTip(TR(u8"Стереть точки, оставить настройки"));
    connect(bDup, &QPushButton::clicked, this, [this, Z] { if (auto* z = Z()) { auto c = *z; c.name += " 2"; a.room.objs.push_back(c); a.selObj = (int)a.room.objs.size() - 1; geom(); bind.sync(); } });
    connect(bClr, &QPushButton::clicked, this, [this, Z] { if (auto* z = Z()) { z->pts.clear(); geom(); bind.sync(); } });
    connect(bDel, &QPushButton::clicked, this, [this, Z] { if (Z() && !a.marking) { a.room.objs.erase(a.room.objs.begin() + a.selObj); a.selObj = -1; geom(); bind.sync(); } });
    zb->addWidget(hbox({bDup, bClr, bDel, nullptr}, 6));
    ll->addWidget(zoneCard);
    bind.add([=] {
        auto* z = Z(); zoneCard->setVisible(z != nullptr);
        if (!z) return;
        zTitle->setText(qs(z->kind == OK_Boundary ? TR(u8"ВЫБРАННАЯ ГРАНИЦА") : z->kind == OK_Sofa ? TR(u8"ВЫБРАННЫЙ ДИВАН") : z->kind == OK_Obstacle ? TR(u8"ВЫБРАННОЕ ПРЕПЯТСТВИЕ") : TR(u8"ВЫБРАННАЯ ЗОНА")));
        if (!name->hasFocus()) name->setText(qs(z->name));
        col->setColor(z->color);
        kind->setCurrentIndex(z->kind);
        for (int i = 0; i < 6; i++) if (kStyles[i] == z->style) style->setCurrentIndex(i);
        hBtn->setEnabled(a.cursorValid); bBtn->setEnabled(a.cursorValid);
    });

    // --- center
    QVBoxLayout* cbx; auto* cCard = makeCard(TR(u8"Центр игровой зоны"), cbx);
    cbx->addWidget(hintLabel(TR(u8"Поставьте контроллер на пол для размещения крестика.")));
    auto* cSet = button(TR(u8"Отметить контроллером")); auto* cDel = button(TR(u8"Убрать"), "small");
    cSet->setToolTip(TR(u8"Крестик встанет под контроллером. Ещё можно ПКМ по карте"));
    connect(cSet, &QPushButton::clicked, this, [this] { setCenterFromController(a); bind.sync(); });
    connect(cDel, &QPushButton::clicked, this, [this] { a.room.hasCenter = false; geom(); bind.sync(); });
    cbx->addWidget(hbox({cSet, nullptr, cDel}));
    auto* cMode = seg(bind, {TR(u8"Всегда"), TR(u8"Рядом"), TR(u8"Взгляд")}, [this] { return &a.room.centerMode; }, {FM_Always, FM_Near, FM_Look}, [this] { a.roomDirty = true; bind.sync(); });
    cbx->addWidget(row(TR(u8"Показывать крестик"), cMode));
    {
        auto* cLook = new Segmented({TR(u8"Обычный"), TR(u8"Своя картинка")});
        cLook->onChange = [this](int i) {
            if (i == 1 && a.s.centerImage.empty() && !pickCrossImage()) { bind.sync(); return; }
            a.s.centerCustom = i == 1; look(); bind.sync();
        };
        cbx->addWidget(row(TR(u8"Вид крестика"), cLook));
        auto* cName = new QLabel; cName->setObjectName("value");
        cName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); cName->setMinimumWidth(px(40));
        auto* cPick = button(TR(u8"Выбрать…"), "small"); cPick->setToolTip(TR(u8"JPG, PNG или GIF (GIF анимируется). Верх картинки — вперёд"));
        connect(cPick, &QPushButton::clicked, this, [this] { if (pickCrossImage()) { a.s.centerCustom = true; look(); bind.sync(); } });
        auto* cImg = row(TR(u8"Картинка"), [&] { auto* h = hbox({cName, cPick}); static_cast<QHBoxLayout*>(h->layout())->setStretch(0, 1); return h; }());
        cbx->addWidget(cImg);
        cbx->addWidget(row(TR(u8"Размер крестика"), fcm(bind, [this] { return &a.s.centerSize; }, 0.2f, 1.5f, 0.05f, TR(u8"%.0f см"), [this] { look(); })));
        bind.add([=] {
            cLook->setIndex(a.s.centerCustom ? 1 : 0);
            cImg->setVisible(a.s.centerCustom);
            cName->setText(a.s.centerImage.empty() ? TR(u8"не выбрана") : elideName(a.s.centerImage)); cName->setToolTip(qs(a.s.centerImage));
        });
    }
    auto* cNear = row(TR(u8"Радиус крестика"), fcm(bind, [this] { return &a.room.centerNear; }, 0.25f, 1.f, 0.05f, TR(u8"%.0f см"), [this] { a.roomDirty = true; }));
    cbx->addWidget(cNear);
    ll->addWidget(cCard);
    bind.add([=] { cSet->setEnabled(a.cursorValid); cDel->setVisible(a.room.hasCenter); cMode->setEnabled(a.room.hasCenter);
                   cNear->setVisible(a.room.centerMode == FM_Near); cNear->setEnabled(a.room.hasCenter); });
    ll->addStretch(1);

    auto* ls = scrollWrap(left); ls->setFixedWidth(std::max(px(470), left->minimumSizeHint().width() + px(16)));
    pl->addWidget(ls);

    // --- map
    auto* right = new QWidget; auto* rl = new QVBoxLayout(right); rl->setContentsMargins(0, 0, 0, 0); rl->setSpacing(px(8));
    map = new MapView(a);
    map->onEdited = [this] { bind.sync(); };
    auto* mode = new Segmented({"2D", "3D"}); mode->setIndex(0); mode->setFixedWidth(px(120));
    mode->onChange = [this](int i) { map->is3d = i == 1; map->update(); };
    auto* ctr = button(TR(u8"Центрировать"), "outline"); connect(ctr, &QPushButton::clicked, this, [this] { map->centerView(); });
    rl->addWidget(hbox({mode, nullptr, ctr}));
    rl->addWidget(map, 1);
    pl->addWidget(right, 1);
    return page;
}

void MainWindow::rebuildZoneList() {
    std::string sig;
    for (auto& o : a.room.objs) { char b[64]; snprintf(b, sizeof b, "|%d%.2f%.2f%.2f%zu", o.visible, o.color[0], o.color[1], o.color[2], o.pts.size()); sig += o.name + b; }
    sig += "#" + std::to_string(a.selObj);
    if (sig == zoneSig) return;
    zoneSig = sig;
    QSignalBlocker b(zoneList);
    zoneList->clear();
    for (auto& o : a.room.objs) {
        QPixmap pm(12, 12); pm.fill(Qt::transparent);
        { QPainter p(&pm); p.setRenderHint(QPainter::Antialiasing); p.setPen(Qt::NoPen); p.setBrush(QColor::fromRgbF(o.color[0], o.color[1], o.color[2], o.visible ? 1 : 0.3)); p.drawEllipse(0, 0, 12, 12); }
        auto* it = new QListWidgetItem(QIcon(pm), qs(o.name) + QString(TR(u8" · %1 т.")).arg(o.pts.size()) + (o.visible ? "" : TR(u8"  (скрыта)")));
        zoneList->addItem(it);
    }
    zoneList->setCurrentRow(a.selObj);
    zoneList->setFixedHeight(std::min(px(220), std::max(px(1), (int)a.room.objs.size()) * px(34) + px(6)));
}

// =====================================================================
// DISPLAY page
// =====================================================================
QWidget* MainWindow::buildDisplay() {
    auto* page = new QWidget; auto* pl = new QHBoxLayout(page); pl->setContentsMargins(0, 0, 0, 0); pl->setSpacing(px(12));
    auto* left = new QWidget; auto* ll = new QVBoxLayout(left); ll->setContentsMargins(0, 0, px(8), 0); ll->setSpacing(px(10));
    auto L = [this] { look(); };
    auto S = [this](auto m) { return [this, m] { return &(a.s.*m); }; };

    QVBoxLayout* b1; auto* c1 = makeCard(TR(u8"Стиль стен"), b1);
    {
        const std::vector<int> vals = {ST_Grid, ST_Solid, ST_Hex, ST_Dots, ST_Image};
        auto* st = new Segmented({qs(styleName(ST_Grid)), qs(styleName(ST_Solid)), qs(styleName(ST_Hex)), qs(styleName(ST_Dots)), qs(styleName(ST_Image))});
        st->onChange = [this, vals](int i) {
            if (vals[i] == ST_Image && a.s.wallImage.empty() && !pickWallImage()) { bind.sync(); return; }
            a.s.style = vals[i]; look(); bind.sync();
        };
        bind.add([this, st, vals] { for (int i = 0; i < (int)vals.size(); i++) if (vals[i] == a.s.style) st->setIndex(i); });
        b1->addWidget(st);
    }
    // custom picture
    auto* imgBox = new QWidget; auto* ib = new QVBoxLayout(imgBox); ib->setContentsMargins(0, 0, 0, 0); ib->setSpacing(px(8));
    auto* imgName = new QLabel; imgName->setObjectName("value");
    imgName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); imgName->setMinimumWidth(px(40));
    auto* imgPick = button(TR(u8"Выбрать…"), "small"); imgPick->setToolTip(TR(u8"JPG, PNG или GIF (GIF анимируется)"));
    connect(imgPick, &QPushButton::clicked, this, [this] { if (pickWallImage()) { a.s.style = ST_Image; bind.sync(); } });
    ib->addWidget(row(TR(u8"Картинка"), [&] { auto* h = hbox({imgName, imgPick}); static_cast<QHBoxLayout*>(h->layout())->setStretch(0, 1); return h; }()));
    auto* imgH = row(TR(u8"Высота картинки"), fcm(bind, S(&Settings::wallImageH), 0.2f, 3.f, 0.05f, TR(u8"%.0f см"), L));
    ib->addWidget(imgH);
    ib->addWidget(row(TR(u8"По высоте стены"), tgl(bind, S(&Settings::wallImageFit), L)));
    b1->addWidget(imgBox);
    bind.add([=] {
        bool img = a.s.style == ST_Image;
        for (auto& o : a.room.objs) if (o.style == ST_Image) img = true;
        imgBox->setVisible(img);
        imgName->setText(a.s.wallImage.empty() ? TR(u8"не выбрана") : elideName(a.s.wallImage));
        imgName->setToolTip(qs(a.s.wallImage));
        imgH->setVisible(!a.s.wallImageFit);
    });
    b1->addWidget(row(TR(u8"Фон"), fsl(bind, S(&Settings::fillAlpha), 0.f, 0.7f, 0.01f, "%.2f", L)));
    auto* ac = new ColorButton; ac->onChange = [this](const std::array<float, 4>& c) { a.s.alarmColor = c; look(); };
    bind.add([this, ac] { ac->setColor(a.s.alarmColor); });
    b1->addWidget(row(TR(u8"Цвет тревоги"), ac));
    b1->addWidget(ac->panel());
    ll->addWidget(c1);

    QVBoxLayout* b2; auto* c2 = makeCard(TR(u8"Появление стен"), b2);
    b2->addWidget(row(TR(u8"Радиус фонарика"), fcm(bind, S(&Settings::spotRadius), 0.5f, 1.2f, 0.05f, TR(u8"%.0f см"), L)));
    b2->addWidget(row(TR(u8"Упреждение"), fsl(bind, S(&Settings::predict), 0.f, 0.25f, 0.01f, TR(u8"%.2f с"), L)));
    b2->addWidget(row(TR(u8"Вибрация"), tgl(bind, S(&Settings::hapticAlarm))));
    ll->addWidget(c2);

    QVBoxLayout* b4; auto* c4 = makeCard(TR(u8"Вне комнаты и на диване"), b4);
    auto* om = seg(bind, {TR(u8"Линия на полу"), TR(u8"Скрыть"), TR(u8"Приглушить"), TR(u8"Как есть")}, S(&Settings::outsideMode), {}, L);
    om->setToolTip(TR(u8"Что делать со стенами, когда вы вышли за границу или сидите на диване"));
    b4->addWidget(om);
    b4->addWidget(row(TR(u8"Толщина линии"), fcm(bind, S(&Settings::floorLineWidth), 0.005f, 0.02f, 0.001f, TR(u8"%.1f см"), L)));
    b4->addWidget(row(TR(u8"Яркость линии"), fsl(bind, S(&Settings::floorAlpha), 0.05f, 1.f, 0.05f, "%.2f", L)));
    ll->addWidget(c4);

    QVBoxLayout* b5; auto* c5 = makeCard(TR(u8"Пресет визуала"), b5);
    auto* pSave = button(TR(u8"Поделиться…"), "small");
    pSave->setToolTip(TR(u8"Сохранить стиль стен, цвета, картинки и крестик в один файл .rspreset — его можно отправить другу"));
    auto* pLoad = button(TR(u8"Загрузить…"), "small");
    pLoad->setToolTip(TR(u8"Применить файл .rspreset. Комнаты, привязка и устройства не меняются"));
    connect(pSave, &QPushButton::clicked, this, [this] { savePreset(); });
    connect(pLoad, &QPushButton::clicked, this, [this] { loadPreset(); });
    b5->addWidget(hbox({pSave, pLoad, nullptr}));
    ll->addWidget(c5);
    ll->addStretch(1);
    auto* ls = scrollWrap(left); ls->setFixedWidth(std::max(px(480), left->minimumSizeHint().width() + px(16)));
    pl->addWidget(ls);

    auto* right = new QWidget; auto* rl = new QVBoxLayout(right); rl->setContentsMargins(0, 0, 0, 0); rl->setSpacing(px(8));
    rl->addWidget(sectionLabel(TR(u8"Предпросмотр")));
    preview = new WallPreview(a);
    preview->setToolTip(TR(u8"Тот же шейдер, что и в VR. Цвет — выбранной зоны"));
    rl->addWidget(preview, 1);
    pl->addWidget(right, 1);
    return page;
}

// =====================================================================
// ANCHOR page
// =====================================================================
QWidget* MainWindow::buildAnchor() {
    auto* inner = new QWidget; auto* l = new QVBoxLayout(inner); l->setContentsMargins(0, 0, px(8), 0); l->setSpacing(px(12));

    auto* hero = new QFrame; hero->setObjectName("hero");
    auto* hl = new QVBoxLayout(hero); hl->setContentsMargins(px(20), px(16), px(20), px(16)); hl->setSpacing(px(4));
    auto* hTitle = new QLabel; hTitle->setObjectName("big");
    auto* hText = new QLabel; hText->setObjectName("value"); hText->setWordWrap(true);
    hl->addWidget(hTitle); hl->addWidget(hText);
    l->addWidget(hero);

    // mode selector
    l->addWidget(sectionLabel(TR(u8"Чем держать комнату")));
    auto* modes = new QWidget; auto* ml = new QHBoxLayout(modes); ml->setContentsMargins(0, 0, 0, 0); ml->setSpacing(px(10));
    struct M { int m; const char* t; const char* d; } md[] = {
        {AM_Stations, TR(u8"Базовые станции"), TR(u8"Комната держится за станции Lighthouse.")},
        {AM_Points, TR(u8"Автономное отслеживание"), TR(u8"Метки на полу — для Quest, Pico, WMR.")},
        {AM_None, TR(u8"Без привязки"), TR(u8"Если пространство никогда не съезжает.")}};
    std::vector<OptCard*> mbtn;
    for (auto& m : md) {
        auto* b = new OptCard(QString::fromUtf8(m.t), QString::fromUtf8(m.d));
        int mm = m.m;
        b->onClick = [this, mm] {
            if (a.room.anchorMode == mm) { bind.sync(); return; }
            // keep the zone where it is when switching
            if (mm == AM_Points) { a.room.ptYaw = a.T.yaw; a.room.ptT = a.T.t; }
            else if (mm == AM_None && (a.T.t.len() > 1e-4f || std::fabs(a.T.yaw) > 1e-5f)) {
                Rigid r = a.T;
                for (auto& o : a.room.objs) { for (auto& p : o.pts) { V3 w = r.apply({p.x, 0, p.z}); p = {w.x, w.z}; } o.baseY += r.t.y; }
                for (auto& k : a.room.keyPts) k = r.apply(k);
                V3 c = r.apply({a.room.center.x, 0, a.room.center.z}); a.room.center = {c.x, c.z}; a.room.centerYaw = angWrap(a.room.centerYaw + r.yaw);
            } else if (mm == AM_Stations && !a.room.stations.empty()) {
                a.setStatus(TR(u8"Режим станций: если зона сместилась — нажмите «Перепривязать»"));
            }
            logf("ui: anchor mode %d -> %d", a.room.anchorMode, mm);
            a.room.anchorMode = mm; a.roomDirty = true; a.forceAnchor = true; geom(); a.anchorVer++;
            if (mm != AM_Stations) { Rigid r; if (mm == AM_Points) { r.yaw = a.room.ptYaw; r.t = a.room.ptT; } a.T = r; a.Tinv = r.inv(); }
            bind.sync();
        };
        mbtn.push_back(b); ml->addWidget(b, 1);
    }
    l->addWidget(modes);

    // stations card
    QVBoxLayout* sb; auto* stCard = makeCard(TR(u8"Базовые станции"), sb);
    sb->addWidget(hintLabel(TR(u8"Включите станции → разметьте зоны → «Привязать».")));
    auto* bindBtn = button(TR(u8"Привязать к станциям"), "accent"); bindBtn->setMinimumHeight(px(40));
    connect(bindBtn, &QPushButton::clicked, this, [this] { bindStations(a); bind.sync(); });
    sb->addWidget(bindBtn);
    stBox = new QWidget; new QVBoxLayout(stBox); stBox->layout()->setContentsMargins(0, 0, 0, 0); stBox->layout()->setSpacing(px(4));
    sb->addWidget(stBox);
    auto* moved = new QFrame; moved->setObjectName("banner"); auto* mvl = new QVBoxLayout(moved); mvl->setContentsMargins(px(12), px(8), px(12), px(8));
    auto* movedL = new QLabel; movedL->setWordWrap(true); mvl->addWidget(movedL);
    sb->addWidget(moved);
    sb->addWidget(row(TR(u8"Мёртвая зона"), fcm(bind, [this] { return &a.s.anchorDeadband; }, 0.01f, 0.10f, 0.001f, TR(u8"%.1f см"), [this] { a.s.anchorMovedThreshold = a.s.anchorDeadband + 0.05f; })));
    // station view pyramids (was a separate card "Обзор станций" on "Устройства")
    {
        auto* all = button(TR(u8"Все"), "small"); auto* none = button(TR(u8"Ни одной"), "small");
        all->setToolTip(TR(u8"Показать в VR пирамиды обзора всех станций: ищите «слепые» углы комнаты"));
        connect(all, &QPushButton::clicked, this, [this] { for (auto& d : a.devs) if (d.present && d.kind == DK_Station) a.frustumOn.insert(d.serial); bind.sync(); });
        connect(none, &QPushButton::clicked, this, [this] { a.frustumOn.clear(); bind.sync(); });
        sb->addWidget(row(TR(u8"Обзор станций"), hbox({all, none, nullptr}), TR(u8"Пирамида — то, что видит станция. 1.0 — 120°×120°, 500 см; 2.0 — 150°×110°, 700 см. Версия определяется сама, справа у станции можно поправить")));
        sb->addWidget(row(TR(u8"Яркость пирамид"), fsl(bind, [this] { return &a.s.frustumAlpha; }, 0.05f, 1.f, 0.05f, "%.2f", [this] { look(); })));
    }
    l->addWidget(stCard);

    // key points card
    QVBoxLayout* kb; auto* kpCard = makeCard(TR(u8"Автономное отслеживание"), kb);
    auto* kpIntro = hintLabel("");
    kb->addWidget(kpIntro);
    auto* kpInfo = new QLabel; kpInfo->setObjectName("value");
    kb->addWidget(kpInfo);
    auto* kpRem = button(TR(u8"Запомнить метки")); auto* kpRes = button(TR(u8"Вернуть комнату на место"), "accent");
    connect(kpRem, &QPushButton::clicked, this, [this] { kpStart(a, 1); bind.sync(); });
    connect(kpRes, &QPushButton::clicked, this, [this] { kpStart(a, 2); bind.sync(); });
    auto* kpIdle = hbox({kpRem, kpRes, nullptr});
    kb->addWidget(kpIdle);
    auto* kpLive = new QWidget; auto* kll = new QVBoxLayout(kpLive); kll->setContentsMargins(0, 0, 0, 0); kll->setSpacing(px(8));
    auto* kpState = new QLabel; kpState->setObjectName("big"); kpState->setWordWrap(true);
    auto* kpSub = hintLabel(TR(u8"Низ контроллера на метку → курок (или Пробел). Grip — назад."));
    kll->addWidget(kpState); kll->addWidget(kpSub);
    auto* kAdd = button(TR(u8"Точка  ␣")); auto* kBack = button(TR(u8"Назад")); auto* kDone = button(TR(u8"Готово  ⏎"), "accent"); auto* kCancel = button(TR(u8"Отмена"), "danger");
    connect(kAdd, &QPushButton::clicked, this, [this] { kpAdd(a); bind.sync(); });
    connect(kBack, &QPushButton::clicked, this, [this] { kpUndo(a); });
    connect(kDone, &QPushButton::clicked, this, [this] { kpFinish(a, true); bind.sync(); });
    connect(kCancel, &QPushButton::clicked, this, [this] { kpFinish(a, false); bind.sync(); });
    kll->addWidget(hbox({kAdd, kBack, kDone, nullptr, kCancel}, 6));
    kb->addWidget(kpLive);
    l->addWidget(kpCard);

    QVBoxLayout* nb; auto* noneCard = makeCard(TR(u8"Без привязки"), nb);
    nb->addWidget(hintLabel(TR(u8"Съехало пространство? «Автономное отслеживание» вернёт комнату на место и здесь.")));
    l->addWidget(noneCard);
    l->addWidget(buildDevices());
    l->addStretch(1);

    bind.add([=] {
        for (int i = 0; i < 3; i++) mbtn[i]->setSelected(md[i].m == a.room.anchorMode);
        // hero
        QString title, text; const char* st = "";
        if (a.room.anchorMode == AM_Stations) {
            if (a.room.stations.empty()) { title = TR(u8"Комната не привязана"); text = TR(u8"Уедет при сбросе центра SteamVR. Нажмите «Привязать к станциям»."); st = "warn"; }
            else if (a.anchorState == 1) {
                title = TR(u8"Комната на месте ✓"); text = qs(a.anchorMsg);
                if (!a.learned && a.vrOk) text += QString(TR(u8" · изучаю расположение станций: %1%")).arg((int)std::min(99.0, a.learnGood / 60.0 * 100));
                else if (a.learned) text += TR(u8" · расположение станций изучено");
            }
            else if (a.anchorState == 2) { title = TR(u8"Закреплена, но есть сдвинутые станции"); text = qs(a.anchorMsg); st = "warn"; }
            else { title = TR(u8"Станции не видны"); text = a.vrOk ? qs(a.anchorMsg) : TR(u8"SteamVR не запущен."); st = "bad"; }
        } else if (a.room.anchorMode == AM_Points) {
            if (a.room.keyPts.size() < 2) { title = TR(u8"Метки не заданы"); text = TR(u8"Наклейте 2–3 метки на пол подальше друг от друга и нажмите «Запомнить метки»."); st = "warn"; }
            else { title = TR(u8"Комната по меткам ✓"); text = TR(u8"Съехало пространство — «Вернуть комнату на место»."); }
        } else { title = TR(u8"Без привязки"); text = TR(u8"Комната в координатах SteamVR."); }
        hTitle->setText(title); hText->setText(text);
        hero->setProperty("state", st); repolish(hero);
        stCard->setVisible(a.room.anchorMode == AM_Stations);
        noneCard->setVisible(a.room.anchorMode == AM_None);
        bindBtn->setText(a.room.stations.empty() ? TR(u8"Привязать к станциям") : TR(u8"Перепривязать к текущим станциям"));
        bindBtn->setEnabled(a.vrOk);
        moved->setVisible(!a.movedStations.empty());
        movedL->setText(QString(TR(u8"Сдвинуто станций: %1 — не учитываются. Двигали специально? Нажмите «Перепривязать».")).arg(a.movedStations.size()));
        rebuildStations();
        // key points
        kpIntro->setText(a.room.anchorMode == AM_Stations
            ? TR(u8"Страховка: после перекалибровки коснитесь меток — комната вернётся, станции перепривяжутся.")
            : TR(u8"«Запомнить» — один раз, пока комната на месте. «Вернуть» — когда пространство съехало."));
        kpInfo->setText(a.room.keyPts.empty() ? TR(u8"Меток нет") : QString(TR(u8"Меток: %1")).arg(a.room.keyPts.size()));
        kpIdle->setVisible(!a.kpMode); kpLive->setVisible(a.kpMode != 0);
        kpRes->setEnabled(a.room.keyPts.size() >= 2 && a.vrOk); kpRem->setEnabled(a.vrOk);
        if (a.kpMode == 1) kpState->setText(QString(TR(u8"Метка %1")).arg(a.kpMeasured.size() + 1));
        else if (a.kpMode == 2) kpState->setText(QString(TR(u8"Коснитесь метки %1 из %2")).arg(a.kpMeasured.size() + 1).arg(a.room.keyPts.size()));
        kDone->setVisible(a.kpMode == 1); kDone->setEnabled(a.kpMeasured.size() >= 2);
        kAdd->setEnabled(a.cursorValid);
    });
    return scrollWrap(inner);
}

void MainWindow::rebuildStations() {
    std::string sig;
    std::vector<std::pair<std::string, std::string>> list; std::set<std::string> seen;
    for (auto& d : a.devs) if (d.present && d.kind == DK_Station) { list.push_back({d.serial, d.model}); seen.insert(d.serial); sig += std::to_string(d.lhAuto); }
    for (auto& s : a.room.stations) if (!seen.count(s.serial)) list.push_back({s.serial, s.model});
    for (auto& p : list) sig += p.first + (seen.count(p.first) ? "+" : "-") + ";";
    sig += std::to_string(a.roomVer);
    auto* lay = stBox->layout();
    if (sig != stSig) {
        stSig = sig;
        while (auto* it = lay->takeAt(0)) { delete it->widget(); delete it; }
        for (auto& p : list) {
            std::string serial = p.first;
            auto* r = new QWidget; auto* rl = new QHBoxLayout(r); rl->setContentsMargins(0, 0, 0, 0); rl->setSpacing(px(10));
            auto* nm = new QLabel(qs(serial)); nm->setObjectName("value"); nm->setMinimumWidth(px(150));
            auto* stt = new QLabel; stt->setObjectName("st"); stt->setMinimumWidth(px(110));
            auto* dyn = tgl(bind, [this, serial]() -> bool* { for (auto& s : a.room.stations) if (s.serial == serial) return &s.dynamic; return nullptr; },
                            [this] { a.roomDirty = true; a.forceAnchor = true; });
            rl->addWidget(nm); rl->addWidget(stt); rl->addStretch(1); auto* dl = new QLabel(TR(u8"Подвижная")); dl->setToolTip(TR(u8"Станция на штативе, который переносят: учитывается слабее, её место подстраивается")); dyn->setToolTip(dl->toolTip());
            rl->addWidget(dl); rl->addWidget(dyn);
            if (seen.count(serial)) {
                // version: detected automatically, the user can correct it (saved per serial)
                auto* ver = new Segmented({"1.0", "2.0"}); ver->setFixedWidth(px(96)); ver->setToolTip(TR(u8"Версия станции (для пирамиды обзора)"));
                ver->onChange = [this, serial](int i) {
                    int v = i + 1, det = 0; for (auto& x : a.devs) if (x.present && x.serial == serial) det = x.lhAuto;
                    if (v == det) a.s.lhOverride.erase(serial); else a.s.lhOverride[serial] = v;
                    logf("ui: station %s version set %d (detected %d)", serial.c_str(), v, det);
                };
                bind.add([this, ver = QPointer<Segmented>(ver), serial] { if (!ver) return; for (auto& x : a.devs) if (x.present && x.serial == serial && x.lhVer) ver->setIndex(x.lhVer - 1); });
                auto* ft = new Toggle; ft->setToolTip(TR(u8"Пирамида обзора этой станции в VR"));
                connect(ft, &QAbstractButton::toggled, this, [this, serial](bool v) { if (v) a.frustumOn.insert(serial); else a.frustumOn.erase(serial); });
                bind.add([this, t = QPointer<Toggle>(ft), serial] { if (!t) return; bool v = a.frustumOn.count(serial) > 0; if (t->isChecked() != v) { QSignalBlocker b(t); t->setChecked(v); t->update(); } });
                auto* fl = new QLabel(TR(u8"Обзор")); fl->setToolTip(ft->toolTip());
                rl->addSpacing(px(8)); rl->addWidget(ver); rl->addWidget(fl); rl->addWidget(ft);
            }
            lay->addWidget(r);
        }
    }
    // live statuses
    for (int i = 0; i < lay->count(); i++) {
        auto* w = lay->itemAt(i)->widget(); if (!w || i >= (int)list.size()) continue;
        auto* stt = w->findChild<QLabel*>("st"); if (!stt) continue;
        const std::string& serial = list[i].first;
        bool present = false, valid = false; for (auto& d : a.devs) if (d.present && d.serial == serial) { present = true; valid = d.valid; }
        bool ref = false; for (auto& s : a.room.stations) if (s.serial == serial) ref = true;
        bool mv = std::find(a.movedStations.begin(), a.movedStations.end(), serial) != a.movedStations.end();
        QString t; QString c;
        if (mv) { t = TR(u8"● сдвинута"); c = "#EF4444"; }
        else if (!present) { t = TR(u8"○ нет связи"); c = "#6a6a6a"; }
        else if (!valid) { t = TR(u8"○ не отслеживается"); c = "#F59E0B"; }
        else if (ref) { t = TR(u8"● якорь"); c = "#22C55E"; }
        else { t = TR(u8"○ не привязана"); c = "#7E7E7E"; }
        if (stt->text() != t) { stt->setText(t); stt->setStyleSheet("color:" + c); }
    }
}

// =====================================================================
// DEVICES page
// =====================================================================
QWidget* MainWindow::buildDevices() {
    // part of the "Отслеживание" page, under the anchoring cards
    auto* inner = new QWidget; auto* l = new QVBoxLayout(inner); l->setContentsMargins(0, 0, 0, 0); l->setSpacing(px(12));
    auto* warn = new QFrame; warn->setObjectName("banner"); auto* wl = new QVBoxLayout(warn); wl->setContentsMargins(px(12), px(10), px(12), px(10));
    auto* warnL = new QLabel; warnL->setWordWrap(true); wl->addWidget(warnL);
    l->addWidget(warn);
    QVBoxLayout* db; auto* dc = makeCard(TR(u8"Кто проявляет стены"), db);
    dc->setToolTip(TR(u8"Выключите лишнее, например дубли виртуальных трекеров"));
    devBox = new QWidget; new QVBoxLayout(devBox); devBox->layout()->setContentsMargins(0, 0, 0, 0); devBox->layout()->setSpacing(px(4));
    db->addWidget(devBox);
    l->addWidget(dc);

    QVBoxLayout* vb; auto* vc = makeCard(TR(u8"Устройства поверх игры"), vb);
    vc->setToolTip(TR(u8"Игры часто прячут трекеры и контроллеры. Нет модели — будет бирюзовое кольцо"));
    vb->addWidget(row(TR(u8"Трекеры"), tgl(bind, [this] { return &a.s.showTrackerModels; })));
    vb->addWidget(row(TR(u8"Контроллеры"), tgl(bind, [this] { return &a.s.showControllerModels; })));
    vb->addWidget(row(TR(u8"Прозрачность"), fsl(bind, [this] { return &a.s.modelAlpha; }, 0.1f, 1.f, 0.05f, "%.2f")));
    l->addWidget(vc);

    bind.add([=] {
        rebuildDevices();
        int hidden = 0;
        for (auto& d : a.devs) if (d.present && (d.kind == DK_Tracker || d.kind == DK_Controller) && !d.poseValidRaw) hidden++;
        warn->setVisible(hidden > 0);
        warnL->setText(QString(TR(u8"Устройств без позиции: %1 — стены на них не реагируют. Обычно это Standable прячет настоящие трекеры: проверьте его настройку скрытия трекеров.")).arg(hidden));
    });
    return inner;
}

void MainWindow::rebuildDevices() {
    std::string sig;
    for (int i = 0; i < (int)a.devs.size(); i++) { auto& d = a.devs[i]; if (d.present && d.kind != DK_Station) sig += std::to_string(i) + d.serial + ";"; }
    auto* lay = devBox->layout();
    if (sig != devSig) {
        devSig = sig;
        while (auto* it = lay->takeAt(0)) { delete it->widget(); delete it; }
        if (sig.empty()) lay->addWidget(hintLabel(a.vrOk ? TR(u8"Нет устройств") : TR(u8"SteamVR не запущен")));
        for (int i = 0; i < (int)a.devs.size(); i++) {
            auto& d = a.devs[i]; if (!d.present || d.kind == DK_Station) continue;
            std::string serial = d.serial;
            auto* r = new QWidget; r->setProperty("dev", i); auto* rl = new QHBoxLayout(r); rl->setContentsMargins(0, px(2), 0, px(2)); rl->setSpacing(px(10));
            const char* kn = d.kind == DK_Hmd ? TR(u8"Шлем") : d.kind == DK_Controller ? (d.role == 1 ? TR(u8"Левый контроллер") : d.role == 2 ? TR(u8"Правый контроллер") : TR(u8"Контроллер"))
                           : d.kind == DK_Tracker ? TR(u8"Трекер") : TR(u8"Другое");
            auto* nm = new QLabel(QString::fromUtf8(kn)); nm->setObjectName("value"); nm->setMinimumWidth(px(140));
            auto* info = new QLabel(qs(d.serial + "  ·  " + d.driver)); info->setObjectName("hint");
            auto* stt = new QLabel; stt->setObjectName("st"); stt->setMinimumWidth(px(170));
            auto* on = new Toggle; on->setChecked(!deviceIgnored(a, serial)); on->setToolTip(TR(u8"Учитывать для появления стен"));
            connect(on, &QAbstractButton::toggled, this, [this, serial](bool v) {
                auto& ig = a.s.ignoredDevs; ig.erase(std::remove(ig.begin(), ig.end(), serial), ig.end());
                if (!v) ig.push_back(serial);
            });
            rl->addWidget(nm); rl->addWidget(info, 1); rl->addWidget(stt); rl->addWidget(on);
            lay->addWidget(r);
        }
    }
    for (int k = 0; k < lay->count(); k++) {
        auto* w = lay->itemAt(k)->widget(); if (!w || !w->property("dev").isValid()) continue;
        auto& d = a.devs[w->property("dev").toInt()];
        auto* stt = w->findChild<QLabel*>("st"); if (!stt) continue;
        QString t, c;
        if (!d.poseValidRaw) { t = TR(u8"○ нет позы"); c = "#F59E0B"; }
        else if (d.idle && a.s.ignoreIdle && d.kind != DK_Hmd) { t = TR(u8"○ лежит — не учитывается"); c = "#7E7E7E"; }
        else if (d.tracking == vr::TrackingResult_Running_OK) { t = TR(u8"● отслеживается"); c = "#22C55E"; }
        else { t = TR(u8"● неточно"); c = "#F59E0B"; }
        if (stt->text() != t) { stt->setText(t); stt->setStyleSheet("color:" + c); }
    }
}

// =====================================================================
// MISC page
// =====================================================================
QWidget* MainWindow::buildMisc() {
    auto* inner = new FlowGrid;
    auto S = [this](auto m) { return [this, m] { return &(a.s.*m); }; };

    QVBoxLayout* b1; auto* c1 = makeCard(TR(u8"Внешний вид"), b1);
    auto* acc = new QWidget; auto* al = new QHBoxLayout(acc); al->setContentsMargins(0, 0, 0, 0); al->setSpacing(px(6));
    for (int i = 0; i < (int)accentPresets().size(); i++) {
        auto* b = new QPushButton; b->setFixedSize(px(22), px(22)); b->setCursor(Qt::PointingHandCursor); b->setToolTip(TR(accentPresets()[i].first));
        b->setStyleSheet(scaleCss("QPushButton{background:" + accentPresets()[i].second.name() + ";border-radius:11px;min-height:0;padding:0;border:2px solid #242424;} QPushButton:hover{border-color:#f0f0f0;}"));
        connect(b, &QPushButton::clicked, this, [this, i] { a.s.accent = i; applyTheme(i); });
        al->addWidget(b);
    }
    al->addStretch(1);
    auto* accC = new ColorButton; accC->setToolTip(TR(u8"Свой цвет"));
    accC->onChange = [this](const std::array<float, 4>& c) { a.s.accent = -1; a.s.accentColor = c; applyTheme(-1, QColor::fromRgbF(c[0], c[1], c[2])); };
    bind.add([this, accC] { accC->setColor(a.s.accentColor); });
    al->addWidget(accC);
    b1->addWidget(row(TR(u8"Акцент"), acc));
    b1->addWidget(accC->panel());
    {
        const std::vector<int> sc = {80, 90, 100, 110, 125};
        auto* s = new Segmented({"80%", "90%", "100%", "110%", "125%"});
        s->onChange = [this, sc](int i) { setScale(sc[i]); };
        bind.add([this, s, sc] { for (int i = 0; i < (int)sc.size(); i++) if (sc[i] == a.s.uiScale) s->setIndex(i); });
        b1->addWidget(row(TR(u8"Масштаб"), s));
    }
    {
        // language names are not translated: each one is written in its own language
        auto* lg = new Segmented({u8"Русский", "English"});
        lg->onChange = [this](int i) {
            if (i == a.s.lang) return;
            a.s.lang = i; uiLang() = i;
            logf("ui: language %d", i);
            QTimer::singleShot(0, this, [this] { buildUi(); bind.sync(); QTimer::singleShot(30, this, [this] { if (map) map->centerView(); }); });
        };
        bind.add([this, lg] { lg->setIndex(a.s.lang); });
        b1->addWidget(row(TR(u8"Язык"), lg));
    }
    b1->addWidget(row(TR(u8"При открытом меню"), seg(bind, {TR(u8"Приглушать"), TR(u8"Не трогать")}, S(&Settings::dashMode), {1, 2})));
    auto* dim = row(TR(u8"Яркость стен"), fsl(bind, S(&Settings::dashDim), 0.05f, 1.f, 0.05f, "%.2f"));
    b1->addWidget(dim);
    bind.add([this, dim] { dim->setVisible(a.s.dashMode == 1); });
    inner->add(c1);

    QVBoxLayout* b4; auto* c4 = makeCard(TR(u8"Комната и отдых"), b4);
    b4->addWidget(row(TR(u8"Автовыбор комнаты"), tgl(bind, S(&Settings::autoSelectRoom))));
    b4->addWidget(row(TR(u8"Задержка отдыха"), fsl(bind, S(&Settings::outsideDelay), 0.f, 5.f, 0.1f, TR(u8"%.1f с"))));
    b4->addWidget(row(TR(u8"Запас за границей"), fcm(bind, S(&Settings::outsideMargin), 0.f, 1.f, 0.05f, TR(u8"%.0f см"))));
    b4->addWidget(row(TR(u8"Скорость появления"), fsl(bind, S(&Settings::fadeSpeed), 1.f, 30.f, 0.5f, "%.1f")));
    inner->add(c4);

    QVBoxLayout* b5; auto* c5 = makeCard(TR(u8"Тонкая разметка"), b5);
    b5->addWidget(row(TR(u8"Контроллер"), seg(bind, {TR(u8"Нижний"), TR(u8"Левый"), TR(u8"Правый")}, S(&Settings::markHand))));
    b5->addWidget(row(TR(u8"Смещение кончика"), fcm(bind, S(&Settings::tipOffset), -0.1f, 0.2f, 0.01f, TR(u8"%.0f см"))));
    inner->add(c5);

    QVBoxLayout* b6; auto* c6 = makeCard(u8"SteamVR", b6);
    auto* auto_ = new Toggle;
    connect(auto_, &QAbstractButton::toggled, this, [this](bool on) { setAutostart(a, on); bind.sync(); });
    bind.add([this, auto_] { auto_->setEnabled(a.vrOk); if (auto_->isChecked() != a.s.autostart) { QSignalBlocker b(auto_); auto_->setChecked(a.s.autostart); auto_->update(); } });
    b6->addWidget(row(TR(u8"Запускать со SteamVR"), auto_));
    b6->addWidget(row(TR(u8"Панель в меню SteamVR"), tgl(bind, S(&Settings::dashboard))));
    auto* chap = button(TR(u8"Записать границу в Chaperone"));
    chap->setToolTip(TR(u8"Копирует вашу «Границу» в штатную сетку SteamVR — игры узнают размер комнаты"));
    connect(chap, &QPushButton::clicked, this, [this] { syncChaperone(a); });
    b6->addWidget(chap);
    b6->addWidget(row(TR(u8"Писать при сдвиге"), tgl(bind, S(&Settings::syncChaperone))));
    auto* hide = new Toggle;
    connect(hide, &QAbstractButton::toggled, this, [this](bool on) { setHideChaperone(a, on); });
    bind.add([this, hide] { hide->setEnabled(a.vrOk); if (hide->isChecked() != a.hideSteamChaperone) { QSignalBlocker b(hide); hide->setChecked(a.hideSteamChaperone); hide->update(); } });
    b6->addWidget(row(TR(u8"Скрыть Chaperone"), hide));
    inner->add(c6);

    QVBoxLayout* b7; auto* c7 = makeCard(TR(u8"Служебное"), b7);
    auto* info = new QLabel; info->setObjectName("hint"); info->setWordWrap(true);
    bind.add([this, info] {
        int oth = a.ovOthers < 0 ? -1 : std::max(0, a.ovOthers + (a.ovNet - a.ovNetAtProbe) - (a.overlayCount - a.ovOursAtProbe));
        QString others = oth < 0 ? QString() : QString(TR(u8" (+%1 других, свободно %2)")).arg(oth).arg(std::max(0, 128 - a.overlayCount - oth));
        info->setText(QString(TR(u8"Оверлеев: %1%2 / 128%3 · стен: %4\nФайлы: %5")).arg(a.overlayCount).arg(others)
                      .arg(a.overlayLimitHit ? TR(u8" — ЛИМИТ SteamVR, закройте лишние оверлеи") : "").arg(a.segs.size()).arg(qs(appDir()))); });
    b7->addWidget(info);
    b7->addWidget(memLbl);
    auto* openLog = button(TR(u8"Лог"), "small");
    connect(openLog, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(qs(logPath()))); });
    auto* open = button(TR(u8"Папка"), "small"); auto* reset = button(TR(u8"Сбросить настройки"), "small");
    reset->setToolTip(TR(u8"Комнаты и зоны не трогаются"));
    connect(open, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(qs(appDir()))); });
    connect(reset, &QPushButton::clicked, this, [this] {
        logf("ui: reset settings requested");
        if (QMessageBox::question(this, "RoomSketch", TR(u8"Сбросить все настройки? Комнаты останутся.")) != QMessageBox::Yes) return;
        std::string lr = a.s.lastRoom; bool as = a.s.autostart; a.s = Settings(); a.s.lastRoom = lr; a.s.autostart = as; a.s.lang = uiLang(); sanitize(a.s); applyTheme(0); loadWallImage(); look(); bind.sync();
    });
    b7->addWidget(hbox({openLog, open, reset, nullptr}));
    inner->add(c7);
    return scrollWrap(inner);
}

// =====================================================================
// hand panel (rendered with QPainter, uploaded as overlay texture)
// =====================================================================
void MainWindow::renderHand() {
    const int W = 512, H = 400;
    QImage img(W, H, QImage::Format_RGBA8888_Premultiplied); img.fill(Qt::transparent);
    QPainter p(&img); p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#404040"), 3)); p.setBrush(QColor(20, 20, 20, 235));
    p.drawRoundedRect(QRectF(2, 2, W - 4, H - 4), 26, 26);
    QFont f("Segoe UI"); f.setWeight(QFont::Bold); f.setPixelSize(30); p.setFont(f);
    QString title, sub;
    if (a.marking && a.markObj >= 0 && a.markObj < (int)a.room.objs.size()) {
        title = qs(a.room.objs[a.markObj].name); sub = QString(TR(u8"точек: %1  ·  %2")).arg(a.markPts.size()).arg(a.nearFloor ? TR(u8"у пола") : TR(u8"высоко"));
    } else if (a.kpMode) {
        title = a.kpMode == 1 ? QString(TR(u8"Запомнить: точка %1")).arg(a.kpMeasured.size() + 1) : QString(TR(u8"Метка %1 из %2")).arg(a.kpMeasured.size() + 1).arg(a.room.keyPts.size());
        sub = TR(u8"низ контроллера на метку");
    } else { title = "RoomSketch"; sub = a.chill ? TR(u8"режим отдыха") : qs(a.anchorMsg); }
    p.setPen(QColor("#f0f0f0")); p.drawText(QRectF(24, 14, W - 48, 40), Qt::AlignLeft | Qt::AlignVCenter, title);
    f.setPixelSize(20); f.setWeight(QFont::DemiBold); p.setFont(f);
    p.setPen(QColor("#a8a8a8")); p.drawText(QRectF(24, 52, W - 48, 28), Qt::AlignLeft | Qt::AlignVCenter, sub);
    QRectF mr(16, 88, W - 32, H - 88 - 52);
    // follow the head, rotate so that "up" on the map = where the head looks
    float cx = 0, cz = 0, rot = 0;
    for (auto& d : a.devs) if (d.present && d.valid && d.kind == DK_Hmd) {
        cx = d.rpos.x; cz = d.rpos.z;
        V3 f = a.Tinv.rot(matCol(d.m, 2) * -1.f);
        if (std::fabs(f.x) + std::fabs(f.z) > 0.05f) rot = -90.f - std::atan2(f.z, f.x) * 57.29578f;
    }
    handMap->setView(cx, cz, 48);
    p.save();
    QPainterPath clip; clip.addRoundedRect(mr, 14, 14); p.setClipPath(clip);
    double big = std::hypot(mr.width(), mr.height());
    QRectF mr2(mr.center().x() - big / 2, mr.center().y() - big / 2, big, big);   // rotated map still fills the panel
    p.translate(mr.center()); p.rotate(rot); p.translate(-mr.center());
    handMap->paintTo(p, mr2);
    p.restore();
    // "you" marker: arrow pointing up (= gaze direction)
    p.setPen(Qt::NoPen); p.setBrush(QColor("#f0f0f0"));
    QPointF mc = mr.center();
    p.drawPolygon(QPolygonF({mc + QPointF(0, -12), mc + QPointF(8, 8), mc + QPointF(0, 3), mc + QPointF(-8, 8)}));
    f.setPixelSize(18); p.setFont(f); p.setPen(QColor("#7E7E7E"));
    QString hint = (a.marking || a.kpMode) ? TR(u8"Курок — точка   ·   Grip — отмена") : u8"";
    p.drawText(QRectF(24, H - 48, W - 48, 36), Qt::AlignCenter, hint);
    p.end();
    rendMini(a, img.constBits(), W, H, true);
}

// =====================================================================
// main loop tick
// =====================================================================
void MainWindow::tick() {
    static double prev = 0;
    a.now = clock.elapsed() / 1000.0;
    float dt = (float)std::min(0.1, a.now - prev); prev = a.now;

    if (!a.vrOk && a.now >= a.vrRetryAt) {
        a.vrRetryAt = a.now + 3;
        // never let VR_Init spawn vrserver itself (blocks ~6 s and breaks SteamVR's own startup):
        // connect only to a SteamVR that has already been running for a few seconds
        static double serverSeen = -1;
        bool up = processRunning(L"vrserver.exe") && processRunning(L"vrmonitor.exe");
        if (!up) serverSeen = -1; else if (serverSeen < 0) serverSeen = a.now;
        double wait = a.fromSteamVR && !vrEverOk ? 0.0 : 5.0;
        if (up && a.now - serverSeen >= wait && vrInit(a)) { vrEverOk = true; if (a.s.dashboard) dash->create(); bind.sync(); }
    }
    if (a.vrOk) {
        vr::VREvent_t e;
        while (vr::VRSystem() && vr::VRSystem()->PollNextEvent(&e, sizeof e)) {
            const char* en = vr::VRSystem()->GetEventTypeNameFromEnum((vr::EVREventType)e.eventType);
            // haptics and unnamed events come by tens of thousands, each was flushed to disk
            if (e.eventType != vr::VREvent_Input_HapticVibration && e.eventType != vr::VREvent_OverlayCreated &&
                e.eventType != vr::VREvent_OverlayDestroyed && strncmp(en, "Unknown", 7) != 0)
                logf("vr event %s (%u) dev %u", en, e.eventType, e.trackedDeviceIndex);
            if (e.eventType == vr::VREvent_TrackedDeviceActivated || e.eventType == vr::VREvent_TrackedDeviceDeactivated || e.eventType == vr::VREvent_TrackedDeviceUpdated) {
                if (e.trackedDeviceIndex < a.devs.size()) a.devs[e.trackedDeviceIndex].serial.clear();
                a.forceAnchor = true;
            }
            if (e.eventType == vr::VREvent_ChaperoneUniverseHasChanged || e.eventType == vr::VREvent_ChaperoneDataHasChanged ||
                e.eventType == vr::VREvent_SeatedZeroPoseReset || e.eventType == vr::VREvent_StandingZeroPoseReset) { a.forceAnchor = true; a.serialCheckAt = 0; }
            // headset put on / taken off (proximity sensor): the zone is held while off, re-solved when back
            if (e.trackedDeviceIndex == vr::k_unTrackedDeviceIndex_Hmd && e.eventType == vr::VREvent_TrackedDeviceUserInteractionStarted) hmdActivity(a, true);
            if (e.trackedDeviceIndex == vr::k_unTrackedDeviceIndex_Hmd && e.eventType == vr::VREvent_TrackedDeviceUserInteractionEnded) hmdActivity(a, false);
            if (e.eventType == vr::VREvent_OverlayCreated) a.ovNet++;
            if (e.eventType == vr::VREvent_OverlayDestroyed) a.ovNet--;
            if (e.eventType == vr::VREvent_Quit) {
                logf("SteamVR quit (closeWithSteamVR=%d)", closeVR());
                vr::VRSystem()->AcknowledgeQuit_Exiting();
                vrShutdown(a); dash->reset();
                if (closeVR()) {
                    // nobody to ask: keep a named room's edits, then exit
                    if (a.roomDirty && !a.roomFile.empty()) saveCurrent();
                    autoQuit = true;
                    QTimer::singleShot(0, this, [this] { close(); qApp->quit(); });
                    return;
                }
                a.vrRetryAt = a.now + 10;
                a.setStatus(TR(u8"SteamVR закрыт"));
                break;
            }
        }
    }
    if (a.vrOk) {
        // overlays of other programs: probe the free slots now and then, follow create/destroy events between
        static double probeAt = 0;
        if (a.now >= probeAt) { probeAt = a.now + 30; a.ovOthers = rendOtherOverlays(); a.ovNetAtProbe = a.ovNet; a.ovOursAtProbe = a.overlayCount; }
    } else a.ovOthers = -1;
    if (a.vrOk && a.now >= vrAliveCheck) {
        // SteamVR closed without a Quit event (crash, killed, closed too fast): treat it as a quit
        vrAliveCheck = a.now + 2;
        if (!processRunning(L"vrserver.exe")) {
            logf("vrserver.exe is gone -> SteamVR closed (closeWithSteamVR=%d)", closeVR());
            vrShutdown(a); dash->reset();
            if (closeVR()) {
                if (a.roomDirty && !a.roomFile.empty()) saveCurrent();
                autoQuit = true;
                QTimer::singleShot(0, this, [this] { close(); qApp->quit(); });
                return;
            }
            a.vrRetryAt = a.now + 10; a.setStatus(TR(u8"SteamVR закрыт"));
        }
    }
    if (a.vrOk) { vrPoll(a, dt); rendUpdate(a); }
    rendLogMemory();
    if (a.vrOk) dashVis = dash->update(a.now); else dashVis = false;

    bool handOn = a.vrOk && (a.marking || a.kpMode);   // map at the head: only while marking (option removed)
    if (a.now >= nextHand) {
        nextHand = a.now + 1.0 / 15;
        if (handOn) renderHand(); else if (a.vrOk) rendMini(a, nullptr, 0, 0, false);
    }
    if (a.now >= nextMap) {
        nextMap = a.now + 1.0 / 30;
        if (stack->currentIndex() == 0 && ((isVisible() && !isMinimized()) || dashVis)) map->update();
        if (stack->currentIndex() == 1) preview->refresh();
    }
    for (auto* an : {&wallAnim, &crossAnim}) {
        if (an->frames.size() < 2 || a.now < an->nextAt) continue;
        an->idx = (an->idx + 1) % an->frames.size();
        an->nextAt = a.now + an->delays[an->idx];
        const QImage& f = an->frames[an->idx];
        if (an == &wallAnim) { rendSetWallImage(f.constBits(), f.width(), f.height()); look(); }
        else rendSetCenterImage(f.constBits(), f.width(), f.height());
    }
    if (a.now >= nextUi) {
        nextUi = a.now + 0.2;
        bind.sync();
        statusLbl->setText(a.now - a.statusAt < 8 ? qs(a.status) : "");
    }
    if (a.now >= nextMem) {
        nextMem = a.now + 2;
        MemInfo m = rendMemory();
        double tex = m.walls + m.floors + m.rays + m.models + m.other;
        memLbl->setText(QString(TR(u8"Видеопамять: %1 · ОЗУ: %2 МБ")).arg(m.gpuOk ? QString(TR(u8"%1 МБ")).arg(m.gpu, 0, 'f', 0) : QString(TR(u8"нет данных"))).arg(m.ram, 0, 'f', 0));
        memLbl->setToolTip(QString(TR(u8"Память, которую занимает сам RoomSketch.\nНаши текстуры: %1 МБ (стены %2, пол %3, лучи %4, модели %5, прочее %6)\nОбщая память видеокарты: %7 МБ\nКопии внутри SteamVR (vrcompositor) сюда не входят."))
            .arg(tex, 0, 'f', 1).arg(m.walls, 0, 'f', 1).arg(m.floors, 0, 'f', 1).arg(m.rays, 0, 'f', 1).arg(m.models, 0, 'f', 1).arg(m.other, 0, 'f', 1).arg(m.gpuShared, 0, 'f', 0));
    }
    if (a.now >= nextSave) {
        nextSave = a.now + 2;
        // autosave: only a room that already has its own file, not in the middle of marking or dragging
        bool busy = a.marking || a.kpMode || QApplication::mouseButtons() != Qt::NoButton;
        if (!a.roomDirty || a.roomFile.empty() || noAutosave || busy) dirtySince = -1;
        else if (dirtySince < 0) dirtySince = a.now;
        else if (a.now - dirtySince >= 4) { dirtySince = a.now + 10; saveCurrent(); }   // failed: next try later
        std::string cur = settingsJson(a.s);
        if (cur != savedSettings) { logf("settings changed: %s", cur.c_str()); savedSettings = cur; saveSettings(a.s, appDir() + "/settings.json"); }
    }
}

void MainWindow::shoot(const QString& dir) {
    timer.stop();
    animate = false;
    // ROOMSKETCH_SCALE=125: check the live re-scale (rebuilds the interface like a click in "Масштаб" does)
    if (int sc = qEnvironmentVariableIntValue("ROOMSKETCH_SCALE")) { setScale(sc); for (int k = 0; k < 5; k++) QApplication::processEvents(); }
    for (int i = 0; i < stack->count(); i++) {
        goPage(i); bind.sync();
        QApplication::processEvents();
        if (i == 0) map->centerView();
        grab().save(dir + QString("/page%1.png").arg(i));
        // lower part of long pages
        if (auto* sa = stack->currentWidget()->findChild<QScrollArea*>(); sa || (sa = qobject_cast<QScrollArea*>(stack->currentWidget()))) {
            if (sa->verticalScrollBar()->maximum() > 0) {
                sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum()); QApplication::processEvents();
                grab().save(dir + QString("/page%1b.png").arg(i)); sa->verticalScrollBar()->setValue(0);
            }
        }
    }
}
