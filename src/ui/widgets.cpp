#include "widgets.h"
#include "lang.h"
#include "theme.h"
#include <QPainter>
#include <QPainterPath>
#include <QEasingCurve>
#include <map>
#include <QRegularExpression>

// ---------------- Toggle (monochrome, per guide) ----------------
Toggle::Toggle(QWidget* p) : QAbstractButton(p) {
    setCheckable(true); setCursor(Qt::PointingHandCursor);
    setFixedSize(px(38), px(22));
    anim_.setDuration(160); anim_.setEasingCurve(QEasingCurve::InOutQuad);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { t_ = v.toDouble(); update(); });
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        anim_.stop(); anim_.setStartValue(t_); anim_.setEndValue(on ? 1.0 : 0.0); anim_.start();
    });
}
void Toggle::paintEvent(QPaintEvent*) {
    if (anim_.state() != QAbstractAnimation::Running) t_ = isChecked() ? 1 : 0;
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    p.scale(width() / 38.0, height() / 22.0);
    const QRect rc(0, 0, 38, 22);
    QColor track = mixc(QColor("#333333"), QColor("#D6D6D6"), t_);
    if (hover_) track = track.lighter(125);
    if (!isEnabled()) track = QColor("#2a2a2a");
    p.setPen(Qt::NoPen); p.setBrush(track);
    p.drawRoundedRect(rc, 11, 11);
    QColor knob = mixc(QColor("#8A8A8A"), QColor("#1C1C1C"), t_);
    double x = 3 + t_ * (38 - 22);
    p.setBrush(knob); p.drawEllipse(QRectF(x, 3, 16, 16));
}

// ---------------- Sidebar button ----------------
SideButton::SideButton(const QString& text, int icon, QWidget* p) : QAbstractButton(p), icon_(icon) {
    setText(text); setCheckable(true); setCursor(Qt::PointingHandCursor);
    setMinimumHeight(px(46));
    anim_.setDuration(180); anim_.setEasingCurve(QEasingCurve::InOutQuad);
    anim_.setStartValue(0.0); anim_.setEndValue(1.0);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant&) { update(); });
    connect(this, &QAbstractButton::toggled, this, [this](bool) { animTo(); });
}
void SideButton::enterEvent(QEnterEvent*) { hover_ = true; animTo(); }
void SideButton::leaveEvent(QEvent*) { hover_ = false; animTo(); }
void SideButton::animTo() {
    double h0 = hv_, a0 = act_, h1 = hover_ ? 1 : 0, a1 = isChecked() ? 1 : 0;
    anim_.stop();
    disconnect(&anim_, &QVariantAnimation::valueChanged, this, nullptr);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [=](const QVariant& v) {
        double t = v.toDouble(); hv_ = h0 + (h1 - h0) * t; act_ = a0 + (a1 - a0) * t; update();
    });
    anim_.start();
}
void SideButton::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    const double k = uiK(); p.scale(k, k);
    const QRect rect(0, 0, (int)std::lround(width() / k), (int)std::lround(height() / k));
    auto height = [&] { return rect.height(); };
    QColor bg(36, 36, 36, (int)(110 * hv_ * (1 - act_) + 255 * act_));
    p.setPen(Qt::NoPen); p.setBrush(bg);
    p.drawRoundedRect(rect.adjusted(0, 2, 0, -2), 10, 10);
    QColor fg = mixc(mixc(QColor("#5A5A5A"), QColor("#7C7C7C"), hv_), QColor("#D6D6D6"), act_);
    if (act_ > 0.01) { QColor bar("#E6E6E6"); bar.setAlphaF(act_); p.setBrush(bar); p.drawRoundedRect(QRectF(0, height() / 2.0 - 9, 2.5, 18), 1, 1); }
    QFont f = font();
    // vector icons, 20x20 box
    p.save();
    p.translate(14, height() / 2.0 - 10);
    p.setPen(QPen(fg, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
    switch (icon_) {
    case 0: { QPolygonF g; g << QPointF(3, 5) << QPointF(12, 2) << QPointF(17, 9) << QPointF(14, 17) << QPointF(4, 15); p.drawPolygon(g);
              p.setBrush(fg); p.drawEllipse(QPointF(10, 10), 1.6, 1.6); } break;               // zone outline
    case 1: { QPainterPath e; e.moveTo(1.5, 10); e.quadTo(10, 1, 18.5, 10); e.quadTo(10, 19, 1.5, 10); p.drawPath(e);
              p.drawEllipse(QPointF(10, 10), 3, 3); } break;                                      // eye
    case 2: { p.drawEllipse(QPointF(10, 4), 2.2, 2.2); p.drawLine(QPointF(10, 6.2), QPointF(10, 18));
              p.drawLine(QPointF(6, 9), QPointF(14, 9)); QPainterPath a; a.moveTo(3.5, 12.5); a.quadTo(4.5, 18, 10, 18); a.quadTo(15.5, 18, 16.5, 12.5); p.drawPath(a); } break; // anchor
    case 3: { p.drawRoundedRect(QRectF(3, 6, 14, 9), 4.5, 4.5); p.drawLine(QPointF(10, 6), QPointF(10, 2.5));
              p.setBrush(fg); p.drawEllipse(QPointF(10, 10.5), 1.6, 1.6); } break;              // device puck
    default: { for (int i = 0; i < 3; i++) { float y = 4.5f + i * 5.5f, k = i == 1 ? 13.f : 7.f; p.drawLine(QPointF(2.5, y), QPointF(17.5, y));
              p.setBrush(QColor("#141414")); p.drawEllipse(QPointF(k, y), 2.2, 2.2); p.setBrush(Qt::NoBrush); } } break; // sliders
    }
    p.restore();
    p.setPen(fg);
    f.setPixelSize(15); p.setFont(f);
    p.drawText(rect.adjusted(44, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
}

// ---------------- IconButton ----------------
IconButton::IconButton(int icon, QWidget* p) : QPushButton(p), icon_(icon) {
    setFixedSize(px(32), px(30)); setCursor(Qt::PointingHandCursor);
    setStyleSheet("QPushButton{background:transparent;border:none;min-height:0;padding:0;}");
}
void IconButton::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    p.scale(width() / 32.0, height() / 30.0);
    const QRect rect(0, 0, 32, 30);
    bool hov = underMouse(), down = isDown();
    if (hov || down) {
        p.setPen(Qt::NoPen);
        p.setBrush(icon_ == 3 ? QColor(down ? "#f1707a" : "#e81123") : QColor(down ? "#4c4c4c" : "#363636"));
        p.drawRoundedRect(QRectF(rect), 8, 8);
    }
    QColor fg = hov ? QColor("#f0f0f0") : QColor("#a8a8a8");
    QPointF c = QRectF(rect).center();
    p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
    switch (icon_) {
    case 0: p.setPen(Qt::NoPen); p.setBrush(fg); for (int i = -1; i <= 1; i++) p.drawEllipse(c + QPointF(i * 5.5, 0), 1.9, 1.9); break;
    case 1: p.drawLine(c + QPointF(-5, 0), c + QPointF(5, 0)); break;
    case 2: p.drawRoundedRect(QRectF(c.x() - 5, c.y() - 5, 10, 10), 2, 2); break;
    default: p.drawLine(c + QPointF(-5, -5), c + QPointF(5, 5)); p.drawLine(c + QPointF(-5, 5), c + QPointF(5, -5)); break;
    }
}

// ---------------- Segmented ----------------
Segmented::Segmented(const QStringList& items, QWidget* p) : QWidget(p) {
    setObjectName("seg"); setAttribute(Qt::WA_StyledBackground, true);
    // same frame everywhere: fixed height, never stretched by a tall label next to it
    setFixedHeight(px(34)); setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto* l = new QHBoxLayout(this); l->setContentsMargins(px(3), px(3), px(3), px(3)); l->setSpacing(px(2));
    for (int i = 0; i < items.size(); i++) {
        auto* b = new QPushButton(items[i]); b->setObjectName("segBtn"); b->setCheckable(true); b->setCursor(Qt::PointingHandCursor);
        grp_.addButton(b, i); l->addWidget(b, 1);
    }
    grp_.setExclusive(true);
    connect(&grp_, &QButtonGroup::idClicked, this, [this](int id) { if (onChange) onChange(id); });
}
void Segmented::setIndex(int i) { if (auto* b = grp_.button(i)) { if (!b->isChecked()) b->setChecked(true); } }
int Segmented::index() const { return grp_.checkedId(); }

// ---------------- ColorButton + inline ColorPanel ----------------
class ColorPanel : public QFrame {
public:
    std::function<void(const std::array<float, 4>&)> onPick;
    ColorPanel() {
        setObjectName("colorPanel"); setAttribute(Qt::WA_StyledBackground, true);
        setStyleSheet(scaleCss("#colorPanel{background:#1a1a1a;border:1px solid #2f2f2f;border-radius:10px;}"));
        auto* l = new QVBoxLayout(this); l->setContentsMargins(px(12), px(10), px(12), px(10)); l->setSpacing(px(8));
        static const char* presets[] = {"#1AC8FF", "#3B82F6", "#22C55E", "#7FBB06", "#1FC7B0", "#A06CFF",
                                        "#FF5C9A", "#FF5A5A", "#FF8A3D", "#E8C21A", "#F0F0F0", "#8A8A8A"};
        auto* sw = new QWidget; auto* sl = new QHBoxLayout(sw); sl->setContentsMargins(0, 0, 0, 0); sl->setSpacing(px(6));
        for (auto* hex : presets) {
            auto* b = new QPushButton; b->setFixedSize(px(22), px(22)); b->setCursor(Qt::PointingHandCursor);
            b->setStyleSheet(scaleCss(QString("QPushButton{background:%1;border-radius:11px;min-height:0;padding:0;border:2px solid #242424;} QPushButton:hover{border-color:#f0f0f0;}").arg(hex)));
            QColor qc(hex);
            connect(b, &QPushButton::clicked, this, [this, qc] { set({(float)qc.redF(), (float)qc.greenF(), (float)qc.blueF(), c_[3]}, true); });
            sl->addWidget(b);
        }
        sl->addStretch(1);
        l->addWidget(sw);
        const char* names[] = {TR(u8"Тон"), TR(u8"Насыщенность"), TR(u8"Яркость"), TR(u8"Непрозрачность")};
        for (int i = 0; i < 4; i++) {
            auto* r = new QWidget; auto* rl = new QHBoxLayout(r); rl->setContentsMargins(0, 0, 0, 0); rl->setSpacing(px(10));
            auto* lb = new QLabel(QString::fromUtf8(names[i])); lb->setMinimumWidth(px(110));
            s_[i] = new QSlider(Qt::Horizontal); s_[i]->setRange(0, i == 0 ? 359 : 100);
            connect(s_[i], &QSlider::valueChanged, this, [this](int) { if (!guard_) fromSliders(); });
            rl->addWidget(lb); rl->addWidget(s_[i], 1);
            l->addWidget(r);
        }
        hide();
    }
    void set(const std::array<float, 4>& c, bool emitIt) {
        c_ = c;
        QColor q = QColor::fromRgbF(c[0], c[1], c[2]);
        guard_ = true;
        int h = q.hsvHue(); if (h >= 0) s_[0]->setValue(h);   // grey: keep the hue slider where it is
        s_[1]->setValue(qRound(q.hsvSaturationF() * 100)); s_[2]->setValue(qRound(q.valueF() * 100)); s_[3]->setValue(qRound(c[3] * 100));
        guard_ = false;
        if (emitIt && onPick) onPick(c_);
    }
private:
    void fromSliders() {
        QColor q = QColor::fromHsvF(s_[0]->value() / 360.0, s_[1]->value() / 100.0, s_[2]->value() / 100.0);
        c_ = {(float)q.redF(), (float)q.greenF(), (float)q.blueF(), std::max(0.05f, s_[3]->value() / 100.f)};
        if (onPick) onPick(c_);
    }
    QSlider* s_[4]; bool guard_ = false; std::array<float, 4> c_{1, 1, 1, 1};
};

ColorButton::ColorButton(QWidget* p) : QPushButton(p) {
    setFixedSize(px(44), px(30)); setCursor(Qt::PointingHandCursor); setCheckable(true);
    panel_ = new ColorPanel;
    panel_->onPick = [this](const std::array<float, 4>& c) { c_ = c; update(); if (onChange) onChange(c_); };
    connect(this, &QPushButton::toggled, this, [this](bool on) { if (on) panel_->set(c_, false); panel_->setVisible(on); });
}
QWidget* ColorButton::panel() { return panel_; }
void ColorButton::setColor(const std::array<float, 4>& c) {
    bool same = true; for (int i = 0; i < 4; i++) if (std::fabs(c[i] - c_[i]) > 1e-4f) same = false;
    if (same) return;
    c_ = c; update();
    if (panel_->isVisible()) panel_->set(c_, false);
}
void ColorButton::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(underMouse() || isChecked() ? "#4a4a4a" : "#2f2f2f"), 1)); p.setBrush(QColor("#1a1a1a"));
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 10, 10);
    p.setPen(Qt::NoPen); p.setBrush(QColor::fromRgbF(c_[0], c_[1], c_[2]));
    p.drawRoundedRect(QRectF(rect()).adjusted(6, 6, -6, -6), 6, 6);
}

// ---------------- FSlider ----------------
// the number is editable: click it, type a value (units optional, comma or dot), Enter
FSlider::FSlider(float mn, float mx, float step, const QString& fmt, float disp, QWidget* p) : QWidget(p), mn_(mn), mx_(mx), step_(step), fmt_(fmt), disp_(disp) {
    auto* l = new QHBoxLayout(this); l->setContentsMargins(0, 0, 0, 0); l->setSpacing(px(10));
    s_ = new QSlider(Qt::Horizontal); s_->setRange(0, (int)std::round((mx - mn) / step)); s_->setMinimumWidth(px(70));
    v_ = new QLineEdit; v_->setObjectName("valueEdit"); v_->setFixedWidth(px(64)); v_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    v_->setToolTip(QString::fromUtf8(TR(u8"Нажмите, чтобы ввести число")));
    l->addWidget(s_, 1); l->addWidget(v_);
    connect(s_, &QSlider::valueChanged, this, [this](int) {
        exact_ = false; showText();
        if (onChange) onChange(value());
    });
    connect(v_, &QLineEdit::editingFinished, this, [this] {
        QString t = v_->text(); t.replace(',', '.');
        QRegularExpressionMatch m = QRegularExpression(R"([-+]?\d*\.?\d+)").match(t);
        if (m.hasMatch()) {
            float v = std::max(mn_, std::min(mx_, m.captured(0).toFloat() / disp_));
            exact_ = true; ev_ = v;
            { QSignalBlocker b(s_); s_->setValue((int)std::round((v - mn_) / step_)); }
            if (onChange) onChange(value());
        }
        showText(); v_->clearFocus();
    });
}
void FSlider::showText() { if (!v_->hasFocus()) v_->setText(QString::asprintf(fmt_.toUtf8().constData(), value() * disp_)); }
void FSlider::setValue(float v) {
    if (exact_ && std::fabs(v - ev_) < 1e-6f) { showText(); return; }
    exact_ = false;
    int iv = (int)std::round((v - mn_) / step_);
    if (s_->value() != iv) { QSignalBlocker b(s_); s_->setValue(iv); }
    // a typed value between the slider steps is kept exactly
    if (std::fabs(mn_ + iv * step_ - v) > 1e-6f && v >= mn_ && v <= mx_) { exact_ = true; ev_ = v; }
    showText();
}
float FSlider::value() const { if (exact_) return ev_; float v = mn_ + s_->value() * step_; return std::fabs(v) < step_ * 0.5f ? 0.f : v; }

// ---------------- helpers ----------------
QLabel* sectionLabel(const QString& t) { auto* l = new QLabel(t.toUpper()); l->setObjectName("section"); return l; }
QLabel* hintLabel(const QString& t) { auto* l = new QLabel(t); l->setObjectName("hint"); l->setWordWrap(true); return l; }
QPushButton* button(const QString& t, const char* kind) {
    auto* b = new QPushButton(t); b->setCursor(Qt::PointingHandCursor);
    if (kind) b->setProperty("kind", kind);
    return b;
}
QFrame* makeCard(const QString& title, QVBoxLayout*& body, QWidget* parent) {
    auto* f = new QFrame(parent); f->setObjectName("card");
    body = new QVBoxLayout(f); body->setContentsMargins(px(16), px(12), px(16), px(14)); body->setSpacing(px(8));
    if (!title.isEmpty()) body->addWidget(sectionLabel(title));
    return f;
}
static const std::map<QString, QString>& helpTexts() {
    // shown only as a tooltip (hover): the label itself should already say what the option does
    static std::map<QString, QString> m = {
        {u8"Отступ внутрь", u8"Сдвигает найденную границу внутрь комнаты — запас до настоящих стен"},
        {u8"Наклон", u8"На сколько градусов ниже взгляда висит карта"},
        {u8"Расстояние", u8"Как далеко от глаз висит карта"},
        {u8"Размер", u8"Ширина карты"},
        {u8"Радиус крестика", u8"Крестик появляется, когда шлем, рука или нога ближе этого расстояния"},
        {u8"Радиус контура", u8"Контур появляется, когда устройство ближе этого расстояния"},
        {u8"Следить за станциями", u8"Станцию, уехавшую дальше мёртвой зоны + 5 см, перестаём учитывать"},
        {u8"Закрывать со SteamVR", u8"RoomSketch закрывается сам, когда вы выходите из SteamVR"},
        {u8"Запускать со SteamVR", u8"RoomSketch стартует и закрывается вместе со SteamVR (та же галочка, что в настройках SteamVR)"},
        {u8"Дистанция тревоги", u8"Тревога включается, когда до стены осталось столько (0 — только при касании)"},
        {u8"Показ потолка и дна", u8"Фонарик — как стены, у руки или головы. Всегда, Рядом — при приближении, Взгляд — если смотреть 1 с"},
        {u8"Радиус потолка и дна", u8"Потолок и дно появляются, когда устройство ближе этого расстояния"},
        {u8"Высота стены", u8"Высота стен этой зоны"},
        {u8"Начало стены", u8"С какой высоты начинается стена (0 — от пола)"},
        {u8"Стиль", u8"Узор стен этой зоны. «По умолчанию» — как во вкладке «Отображение»"},
        {u8"Тип границы", u8"Граница — тревога при выходе. Диван — внутри стены гаснут. Препятствие — тревога при заходе внутрь"},
        {u8"Стены видно", u8"С какой стороны видны стены. Не зависит от направления разметки"},
        {u8"Отображение контура", u8"Линия на полу по краю зоны. Рядом — при приближении, Взгляд — если смотреть на неё 1 с"},
        {u8"Зона отдыха", u8"Пока шлем внутри — стены гаснут (диван, кресло)"},
        {u8"Тревога", u8"Красные стены и вибрация при касании"},
        {u8"Стены", u8"Рисовать стены, а не только контур на полу"},
        {u8"Потолок", u8"Горизонтальная крышка зоны на высоте верха стены (стол, полка, низкий потолок). Проявляется, когда рядом рука или голова"},
        {u8"Дно", u8"Горизонтальная плоскость зоны на уровне начала стены. Проявляется, когда рядом рука или нога"},
        {u8"Высота по полу", u8"Станции двигают зону только по горизонтали, высоту держит пол SteamVR. Иначе при каждом запуске зоны могли подниматься или опускаться на несколько см"},
        {u8"Показывать крестик", u8"Рядом — при приближении, Взгляд — если смотреть на него 1 с"},
        {u8"Фон", u8"Полупрозрачная заливка между линиями узора"},
        {u8"Цвет тревоги", u8"Цвет стены, которой вы коснулись"},
        {u8"Упреждение", u8"Стены проявляются заранее при резком движении (секунды вперёд)"},
        {u8"Радиус фонарика", u8"Размер светлого пятна на стене вокруг руки, ноги или головы"},
        {u8"Вибрация", u8"Контроллер вибрирует при касании стены"},
        {u8"Лежащие не в счёт", u8"Устройства, которые не двигаются 10 с (на столе, на зарядке), стены не проявляют"},
        {u8"Толщина линии", u8"Толщина линии на полу"},
        {u8"Яркость линии", u8"Насколько заметна линия на полу"},
        {u8"Яркость пирамид", u8"Насколько заметны пирамиды обзора станций"},
        {u8"Масштаб", u8"Размер всего интерфейса. Ctrl + / Ctrl − / Ctrl 0"},
        {u8"Вид крестика", u8"Обычный крестик или своя картинка (верх картинки смотрит вперёд)"},
        {u8"Размер крестика", u8"Ширина крестика или картинки на полу"},
        {u8"Акцент", u8"Цвет кнопок и выделения. Справа — свой цвет"},
        {u8"При открытом меню", u8"Что делать со стенами, когда открыто меню SteamVR"},
        {u8"Яркость стен", u8"Яркость стен при открытом меню SteamVR"},
        {u8"Мёртвая зона", u8"Зона сдвигается, только если разошлась со станциями больше этого. Ошибки не накапливаются: положение всегда считается по сохранённому расположению станций"},
        {u8"Автовыбор комнаты", u8"При запуске открыть комнату под видимые станции"},
        {u8"Задержка отдыха", u8"Через сколько секунд включается режим отдыха"},
        {u8"Запас за границей", u8"На сколько можно выйти за границу, прежде чем включится режим отдыха"},
        {u8"Скорость появления", u8"Как быстро стены проявляются и гаснут"},
        {u8"Контроллер", u8"Каким контроллером размечать"},
        {u8"Сглаживание", u8"Убирает лишние точки после обхода: больше — ровнее линии"},
        {u8"Точек обхода", u8"Детализация границы при обходе"},
        {u8"Смещение кончика", u8"Сдвиг точки от центра контроллера к его кончику"},
        {u8"Панель в меню SteamVR", u8"Окно RoomSketch внутри меню SteamVR (после перезапуска)"},
        {u8"Писать при сдвиге", u8"Обновлять Chaperone, когда зона сдвинулась"},
        {u8"Скрыть Chaperone", u8"Спрятать штатную сетку SteamVR, пока работает RoomSketch"},
        {u8"Высота картинки", u8"Высота одной картинки на стене; ширина — по её пропорциям, без растягивания"},
        {u8"По высоте стены", u8"Одна картинка на всю высоту стены, по ширине повторяется"},
        {u8"Прозрачность", u8"1 — модель видна полностью"},
    };
    return m;
}
QString helpText(const QString& label) {
    // the label may already be translated: compare with each key in the current language
    QString l = label.trimmed();
    for (auto& kv : helpTexts()) if (kv.first == l || TR(kv.first) == l) return TR(kv.second);
    return QString();
}
QWidget* row(const QString& label, QWidget* w, const QString& tip, bool showHelp) {
    auto* r = new QWidget; auto* l = new QHBoxLayout(r); l->setContentsMargins(0, 0, 0, 0); l->setSpacing(px(12));
    QString help = tip;
    if (help.isEmpty()) { auto it = helpTexts().find(label.trimmed()); if (it != helpTexts().end()) help = it->second; }
    auto* lw = new QWidget; auto* lv = new QVBoxLayout(lw); lv->setContentsMargins(0, 0, 0, 0); lv->setSpacing(px(1));
    auto* lb = new QLabel(label); lb->setWordWrap(true); lv->addWidget(lb);
    if (!help.isEmpty()) {
        if (showHelp) { auto* h = new QLabel(help); h->setObjectName("hint"); h->setWordWrap(true); lv->addWidget(h); }
        lw->setToolTip(help); w->setToolTip(help);
    }
    bool small = dynamic_cast<Toggle*>(w) || dynamic_cast<ColorButton*>(w);
    if (showHelp) { l->addWidget(lw, 1); l->addWidget(w, 0, Qt::AlignVCenter); return r; }   // long text: control on the right
    lw->setFixedWidth(px(kLabelW));
    l->addWidget(lw, 0, Qt::AlignVCenter);
    if (small) { l->addWidget(w, 0, Qt::AlignVCenter); l->addStretch(1); }
    else l->addWidget(w, 1, Qt::AlignVCenter);
    return r;
}
