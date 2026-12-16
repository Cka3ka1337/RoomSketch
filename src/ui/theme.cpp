#include "theme.h"
#include <QRegularExpression>
#include <QApplication>
#include <QFont>

static QColor gAccent("#7FBB06");
static double gK = 1.0;
void setUiK(double k) { gK = k; }
double uiK() { return gK; }
int px(double v) { return (int)std::lround(v * gK); }
QString scaleCss(const QString& css) {
    if (gK == 1.0) return css;
    QString out; QRegularExpression re("(\\d+(?:\\.\\d+)?)px"); int pos = 0;
    auto it = re.globalMatch(css);
    while (it.hasNext()) {
        auto m = it.next();
        out += css.mid(pos, m.capturedStart() - pos);
        double v = m.captured(1).toDouble();
        // radii round down: a radius above half the (rounded) height makes Qt draw a square
        bool radius = css.mid(std::max(0, (int)m.capturedStart() - 16), std::min(16, (int)m.capturedStart())).contains("radius");
        long sv = radius ? (long)std::floor(v * gK) : std::lround(v * gK);
        out += QString::number(v == 0 ? 0 : std::max(1L, sv)) + "px";
        pos = m.capturedEnd();
    }
    return out + css.mid(pos);
}
QColor mixc(const QColor& a, const QColor& b, double t) {
    return QColor((int)std::round(a.red() + (b.red() - a.red()) * t), (int)std::round(a.green() + (b.green() - a.green()) * t),
                  (int)std::round(a.blue() + (b.blue() - a.blue()) * t));
}
const std::vector<std::pair<QString, QColor>>& accentPresets() {
    static std::vector<std::pair<QString, QColor>> p = {
        {u8"Зелёный", QColor("#7FBB06")}, {u8"Синий", QColor("#3B9EFF")}, {u8"Бирюзовый", QColor("#1FC7B0")}, {u8"Фиолетовый", QColor("#A06CFF")},
        {u8"Розовый", QColor("#FF5C9A")}, {u8"Оранжевый", QColor("#FF8A3D")}, {u8"Жёлтый", QColor("#E8C21A")}, {u8"Красный", QColor("#FF5A5A")}};
    return p;
}
QColor accent() { return gAccent; }
QColor accentText() { return mixc(gAccent, Qt::white, .45); }
QColor accentBg() { return mixc(gAccent, QColor("#1c1c1c"), .82); }

static const char* kQss = R"(
* { @MAIN; font-size: 14px; color: #d0d0d0; }
QWidget#root { background: #141414; border: 2px solid #404040; border-radius: 10px; }
QWidget#titlebar { background: #1f1f1f; border-top-left-radius: 10px; border-top-right-radius: 10px; }
QLabel#appTitle { font-size: 15px; color: #f0f0f0; }
QLabel#logo { font-size: 26px; color: #f0f0f0; letter-spacing: -1px; }
QWidget#sidebar { background: transparent; }
QWidget#page, QScrollArea#pageScroll, QScrollArea#pageScroll > QWidget > QWidget { background: transparent; }
QScrollArea { border: none; background: transparent; }

QLabel { color: #a8a8a8; background: transparent; }
QLabel#h1 { font-size: 17px; color: #f0f0f0; }
QLabel#section { font-size: 16px; color: #8A8A8A; letter-spacing: 0.5px; }
QLabel#hint { @LIGHT; color: #9A9A9A; font-size: 12px; }
QLabel#value { color: #e6e6e6; font-size: 13px; }
QLabel#big { font-size: 20px; color: #f0f0f0; }

QFrame#card { background: #1f1f1f; border: 1px solid #2a2a2a; border-radius: 12px; }
QFrame#card:hover { border-color: #3a3a3a; }
QFrame#hero { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #222a17, stop:.35 #1e1e1e); border: 1px solid #2f2f2f; border-radius: 14px; }
QFrame#hero[state='warn'] { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #2a2418, stop:.35 #1e1e1e); border-color: #3d3220; }
QFrame#hero[state='bad'] { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #3a2020, stop:.35 #1e1e1e); border-color: #4a2a2a; }
QFrame#opt { background: #242424; border: 1px solid #2e2e2e; border-radius: 12px; }
QFrame#opt:hover { border-color: #3a3a3a; }
QFrame#opt[selected='true'] { background: #2c2c2c; border: 1px solid #7FBB06; }
QLabel#optTitle { color: #dcdcdc; font-size: 15px; }
QFrame#opt[selected='true'] QLabel#optTitle { color: #c6ef6e; }
QFrame#banner { background: #2a2418; border: 1px solid #3d3220; border-radius: 10px; }
QFrame#banner QLabel { color: #F5B54B; }
QFrame#note { background: #1c1c1c; border-left: 3px solid #3a3a3a; border-radius: 6px; }

QPushButton { background: #2c2c2c; color: #e0e0e0; border: none; border-radius: 10px; padding: 0 14px; min-height: 32px; }
QPushButton:hover { background: #3b3b3b; }
QPushButton:pressed { background: #363636; }
QPushButton:disabled { background: #2a2a2a; color: #5a5a5a; }
QPushButton[kind='accent'] { background: #7FBB06; color: #111111; }
QPushButton[kind='accent']:hover { background: #92d40a; }
QPushButton[kind='accent']:disabled { background: #2a2a2a; color: #5a5a5a; }
QPushButton[kind='danger'] { background: #3a2020; color: #ff8080; }
QPushButton[kind='danger']:hover { background: #552626; color: #ffaaaa; }
QPushButton[kind='outline'] { background: #1a1a1a; border: 1px solid #2f2f2f; color: #bdbdbd; }
QPushButton[kind='outline']:hover { border-color: #4a4a4a; color: #ffffff; }
QPushButton[kind='small'] { min-height: 26px; padding: 0 10px; border-radius: 8px; font-size: 12px; }
QPushButton[kind='tb'] { background: transparent; min-height: 30px; min-width: 30px; max-width: 30px; padding: 0; border-radius: 8px; color: #a8a8a8; }
QPushButton[kind='tb']:hover { background: #363636; color: #f0f0f0; }
QPushButton[kind='tb']:pressed { background: #4c4c4c; }
QPushButton[kind='close']:hover { background: #e81123; color: #ffffff; }
QPushButton[kind='close'] { background: transparent; min-height: 30px; min-width: 30px; max-width: 30px; padding: 0; border-radius: 8px; color: #a8a8a8; }
QPushButton[kind='chip'] { background: #262626; color: #bdbdbd; border-radius: 13px; min-height: 26px; padding: 0 12px; font-size: 12px; }
QPushButton[kind='chip']:hover { background: #333333; }
QPushButton[kind='chip'][state='ok'] { background: #2a3320; color: #c6ef6e; }
QPushButton[kind='chip'][state='warn'] { background: #2a2418; color: #F5B54B; }
QPushButton[kind='chip'][state='bad'] { background: #3a2020; color: #ff8080; }

QWidget#seg { background: #171717; border: 1px solid #2a2a2a; border-radius: 10px; }
QPushButton#segBtn { background: transparent; color: #7E7E7E; border-radius: 7px; min-height: 26px; max-height: 26px; padding: 0 8px; }
QPushButton#segBtn:hover { color: #BDBDBD; }
QPushButton#segBtn:checked { background: #333333; color: #F0F0F0; }

QLineEdit, QSpinBox, QDoubleSpinBox { background: #1a1a1a; border: 1px solid #2f2f2f; border-radius: 10px; padding: 4px 8px; color: #e6e6e6; min-height: 22px; selection-background-color: #7FBB06; selection-color: #111111; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color: #4a4a4a; }
QLineEdit#valueEdit { background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 0 3px; min-height: 0; color: #e6e6e6; font-size: 13px; }
QLineEdit#valueEdit:hover { border-color: #2f2f2f; }
QLineEdit#valueEdit:focus { background: #1a1a1a; border-color: #4a4a4a; }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { width: 0; border: none; }

QComboBox { background: #1a1a1a; border: 1px solid #2f2f2f; border-radius: 10px; padding: 4px 10px; color: #e6e6e6; min-height: 22px; }
QComboBox:hover { border-color: #4a4a4a; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView { background: #242424; border: 1px solid #3a3a3a; border-radius: 10px; padding: 6px; outline: none; selection-background-color: #333333; }

QMenu { background: #242424; border: 1px solid #3a3a3a; border-radius: 10px; padding: 6px; }
QMenu::item { padding: 6px 18px; border-radius: 6px; color: #dcdcdc; }
QMenu::item:selected { background: #333333; }
QMenu::item:disabled { color: #5A5A5A; }
QMenu::separator { height: 1px; background: #333333; margin: 4px 6px; }

QSlider::groove:horizontal { height: 4px; background: #2c2c2c; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #7FBB06; border-radius: 2px; }
QSlider::handle:horizontal { background: #D6D6D6; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:hover { background: #ffffff; }

QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { padding: 7px 8px; border-radius: 8px; color: #d0d0d0; }
QListWidget::item:hover { background: #262626; }
QListWidget::item:selected { background: #2a3320; color: #c6ef6e; }

QScrollBar:vertical { background: transparent; width: 6px; margin: 0; }
QScrollBar::handle:vertical { background: #3a3a3a; border-radius: 3px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: #4a4a4a; }
QScrollBar:horizontal { background: transparent; height: 6px; margin: 0; }
QScrollBar::handle:horizontal { background: #3a3a3a; border-radius: 3px; min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QToolTip { @LIGHT; font-size: 13px; background: #242424; color: #e6e6e6; border: 1px solid #3a3a3a; border-radius: 6px; padding: 4px 8px; }
QColorDialog { background: #232323; }
)";

static QString gMain = "font-family: 'Segoe UI'; font-weight: 600", gLight = "font-family: 'Segoe UI'; font-weight: 400";
void setFonts(const QString& mainFamily, int mainWeight, const QString& lightFamily, int lightWeight) {
    gMain = QString("font-family: '%1'; font-weight: %2").arg(mainFamily).arg(mainWeight);
    gLight = QString("font-family: '%1'; font-weight: %2").arg(lightFamily).arg(lightWeight);
}
QString themedQss(int accentIdx) {
    auto& p = accentPresets();
    if (accentIdx >= 0) gAccent = p[accentIdx < (int)p.size() ? accentIdx : 0].second;
    QString q = QString::fromUtf8(kQss);
    q.replace("@MAIN", gMain); q.replace("@LIGHT", gLight);
    q = scaleCss(q);
    {   // slider knob: rounded sizes must stay consistent (odd height -> radius too big -> square knob)
        int h = std::max(8, (int)std::lround(14 * gK)) & ~1, g = std::max(2, (int)std::lround(4 * gK)) & ~1;
        QRegularExpression re("QSlider::handle:horizontal \{[^}]*\}");
        q.replace(re, QString("QSlider::handle:horizontal { background: #D6D6D6; width: %1px; height: %1px; margin: -%2px 0; border-radius: %3px; }").arg(h).arg((h - g) / 2).arg(h / 2));
        QRegularExpression rg("QSlider::groove:horizontal \{ height: \d+px;");
        q.replace(rg, QString("QSlider::groove:horizontal { height: %1px;").arg(g));
    }
    QColor base("#1c1c1c");
    struct R { const char* from; QColor to; } map[] = {
        {"#7FBB06", gAccent}, {"#92d40a", mixc(gAccent, Qt::white, .15)}, {"#c6ef6e", accentText()},
        {"#2a3320", accentBg()}, {"#222a17", mixc(gAccent, base, .87)}};
    for (auto& r : map) q.replace(QString(r.from), r.to.name(), Qt::CaseInsensitive);
    // dark custom accent: light text on accent buttons
    if (0.2126 * gAccent.redF() + 0.7152 * gAccent.greenF() + 0.0722 * gAccent.blueF() < 0.4) q.replace("#111111", "#f5f5f5");
    return q;
}
void applyTheme(int accentIdx, const QColor& custom) {
    if (accentIdx < 0) gAccent = custom.isValid() ? custom : accentPresets()[0].second;
    qApp->setStyleSheet(themedQss(accentIdx));
}
void repolish(QWidget* w) {
    w->style()->unpolish(w); w->style()->polish(w); w->update();
}
