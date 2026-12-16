#include "mapview.h"
#include "lang.h"
#include "theme.h"
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QMenu>
#include <QToolTip>
#include <cstring>

static QColor qc(const std::array<float, 4>& c, float am = 1.f) { return QColor::fromRgbF(c[0], c[1], c[2], clampf(c[3] * am, 0, 1)); }

MapView::MapView(App& app, QWidget* p) : QWidget(p), a(app) {
    setMouseTracking(true); setMinimumSize(200, 200);
    setContextMenuPolicy(Qt::PreventContextMenu);
}
void MapView::centerView() {
    float mnx = 1e9f, mxx = -1e9f, mnz = 1e9f, mxz = -1e9f;
    for (auto& o : a.room.objs) for (auto& p : o.pts) { mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z); }
    if (mnx <= mxx) {
        cx = (mnx + mxx) / 2; cz = (mnz + mxz) / 2;
        float span = std::max(mxx - mnx, mxz - mnz) + 1.0f;
        sc = clampf(std::min(width(), height()) * 0.85f / span, 10, 600);
        dist = clampf(span * 1.6f, 2, 40);
    }
    update();
}
QPointF MapView::toS(V2 p) const { QPointF c = r_.center(); return {c.x() + (p.x - cx) * sc, c.y() + (p.z - cz) * sc}; }
V2 MapView::toW(QPointF s) const { QPointF c = r_.center(); return {(float)((s.x() - c.x()) / sc + cx), (float)((s.y() - c.y()) / sc + cz)}; }
int MapView::nearPoint(QPointF s) const {
    if (a.selObj < 0 || a.selObj >= (int)a.room.objs.size()) return -1;
    auto& o = a.room.objs[a.selObj]; int r = -1;
    for (int i = 0; i < (int)o.pts.size(); i++) { QPointF q = toS(o.pts[i]); if (std::hypot(q.x() - s.x(), q.y() - s.y()) < 9) r = i; }
    return r;
}

void MapView::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    QRectF r = rect();
    QPainterPath clip; clip.addRoundedRect(r, 12, 12);
    p.setClipPath(clip);
    paintTo(p, r);
}
void MapView::paintTo(QPainter& p, const QRectF& r) {
    r_ = r;
    p.fillRect(r, QColor("#181818"));
    if (is3d) paint3D(p, r); else paint2D(p, r);
}

static void label(QPainter& p, QPointF s, const QString& t, QColor c) {
    QFontMetricsF fm(p.font()); QSizeF ts = fm.size(0, t);
    QRectF b(s.x() + 10, s.y() - ts.height() - 4, ts.width() + 8, ts.height() + 2);
    p.setPen(Qt::NoPen); p.setBrush(QColor(0, 0, 0, 150)); p.drawRoundedRect(b, 4, 4);
    p.setPen(c); p.drawText(b, Qt::AlignCenter, t);
}
static QString devName(const Device& d) {
    QString tail = QString::fromStdString(d.serial.size() > 6 ? d.serial.substr(d.serial.size() - 6) : d.serial);
    switch (d.kind) {
    case DK_Hmd: return TR(u8"Шлем");
    case DK_Controller: return d.role == 1 ? TR(u8"Левый") : d.role == 2 ? TR(u8"Правый") : TR(u8"Контроллер ") + tail;
    case DK_Tracker: return TR(u8"Трекер ") + tail;
    case DK_Station: return QString::fromStdString(d.serial);
    default: return QString::fromStdString(d.model);
    }
}

void MapView::paint2D(QPainter& p, const QRectF& r) {
    QFont f = p.font(); f.setPixelSize(compact ? 18 : px(11)); p.setFont(f);
    // grid
    V2 w0 = toW(r.topLeft()), w1 = toW(r.bottomRight());
    for (float x = std::floor(w0.x); x <= w1.x; x += 1) { p.setPen(QPen(x == 0 ? QColor("#3a3a3a") : QColor("#232323"), 1)); p.drawLine(toS({x, w0.z}), toS({x, w1.z})); }
    for (float z = std::floor(w0.z); z <= w1.z; z += 1) { p.setPen(QPen(z == 0 ? QColor("#3a3a3a") : QColor("#232323"), 1)); p.drawLine(toS({w0.x, z}), toS({w1.x, z})); }

    // objects
    for (int oi = 0; oi < (int)a.room.objs.size(); oi++) {
        auto& o = a.room.objs[oi];
        if (o.pts.empty()) continue;
        QPolygonF poly; for (auto& q : o.pts) poly << toS(q);
        float am = o.visible ? 1.f : 0.3f;
        bool sel = oi == a.selObj && !compact;
        p.setBrush(o.closed && poly.size() >= 3 ? QBrush(qc(o.color, 0.12f * am)) : Qt::NoBrush);
        p.setPen(QPen(qc(o.color, am), sel ? 3 : 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (o.closed && poly.size() >= 3) p.drawPolygon(poly); else p.drawPolyline(poly);
        if (sel) { p.setPen(Qt::NoPen); p.setBrush(Qt::white); for (auto& s : poly) p.drawEllipse(s, 4, 4); }
    }
    // live wall alphas
    if (a.vrOk && !compact)
        for (auto& s : a.segs) if (s.alpha > 0.01f) {
            p.setPen(QPen(s.alarm ? qc(a.s.alarmColor) : QColor(255, 255, 255, (int)(s.alpha * 170)), 5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(toS(s.a), toS(s.b));
        }
    // center cross
    if (a.room.hasCenter) {
        QPointF c = toS(a.room.center); float L = std::max(8.f, 0.25f * sc);
        p.setPen(QPen(QColor("#f0f0f0"), 2));
        Rigid q; q.yaw = a.room.centerYaw;
        auto at = [&](float x, float z) { V3 v = q.rot({x, 0, z}); return c + QPointF(v.x * L, v.z * L); };
        p.drawLine(at(-1, 0), at(1, 0)); p.drawLine(at(0, -1), at(0, 1));
        p.drawLine(at(0, -1), at(-0.25f, -0.7f)); p.drawLine(at(0, -1), at(0.25f, -0.7f));
        p.setBrush(Qt::NoBrush); p.drawEllipse(c, L * 0.32, L * 0.32);
    }
    // key points
    for (size_t i = 0; i < a.room.keyPts.size(); i++) {
        QPointF s = toS({a.room.keyPts[i].x, a.room.keyPts[i].z});
        bool next = a.kpMode == 2 && i == a.kpMeasured.size();
        p.setPen(QPen(QColor("#FF5C9A"), next ? 3 : 2)); p.setBrush(Qt::NoBrush);
        p.drawEllipse(s, next ? 10 : 7, next ? 10 : 7);
        if (!compact) label(p, s, QString::number(i + 1), QColor("#FF5C9A"));
    }
    for (auto& w : a.kpMeasured) { V3 q = a.Tinv.apply(w); p.setPen(Qt::NoPen); p.setBrush(QColor("#22C55E")); p.drawEllipse(toS({q.x, q.z}), 5, 5); }
    // marking path
    if (a.marking) {
        QPolygonF poly; for (auto& q : a.markPts) poly << toS(q);
        p.setPen(QPen(Qt::white, 2)); p.setBrush(Qt::NoBrush); p.drawPolyline(poly);
        for (auto& s : poly) p.drawEllipse(s, 3.5, 3.5);
        if (a.markMethod == 1) { p.setPen(Qt::NoPen); p.setBrush(QColor(255, 255, 255, 60)); for (auto& q : a.walkSamples) p.drawEllipse(toS(q), 1.5, 1.5); }
    }
    if (a.cursorValid && (a.marking || a.kpMode || compact)) {
        p.setPen(QPen(a.nearFloor || a.kpMode ? QColor("#22C55E") : QColor("#F59E0B"), 2)); p.setBrush(Qt::NoBrush);
        p.drawEllipse(toS({a.cursor.x, a.cursor.z}), 8, 8);
    }
    // devices
    for (auto& d : a.devs) {
        if (!d.present || !d.valid) continue;
        if (d.kind == DK_Station) {
            if (compact) continue;
            V3 q = a.Tinv.apply(d.pos), fw = a.Tinv.rot(matCol(d.m, 2) * -1.f);
            float yw = std::atan2(fw.z, fw.x);
            QPointF s = toS({q.x, q.z});
            bool bound = false, dyn = false, mv = false;
            for (auto& st : a.room.stations) if (st.serial == d.serial) { bound = true; dyn = st.dynamic; }
            for (auto& m : a.movedStations) if (m == d.serial) mv = true;
            QColor col = mv ? QColor("#EF4444") : dyn ? QColor("#F59E0B") : bound ? QColor("#22C55E") : QColor("#8a8a8a");
            if (a.frustumOn.count(d.serial)) {
                float fh, fv, rng; stationFov(d.lhVer, fh, fv, rng);
                float h = fh * 0.5f * 0.0174533f, L = rng * sc;
                QPainterPath path; path.moveTo(s);
                QRectF arc(s.x() - L, s.y() - L, 2 * L, 2 * L);
                path.arcTo(arc, -(yw - h) * 57.2958, -(2 * h) * 57.2958); path.closeSubpath();
                QColor fc = col; fc.setAlpha(28); QColor lc = col; lc.setAlpha(110);
                p.setPen(QPen(lc, 1)); p.setBrush(fc); p.drawPath(path);
            }
            QPolygonF tri; tri << QPointF(s.x() + std::cos(yw) * 12, s.y() + std::sin(yw) * 12) << QPointF(s.x() + std::cos(yw + 2.4f) * 9, s.y() + std::sin(yw + 2.4f) * 9)
                               << QPointF(s.x() + std::cos(yw - 2.4f) * 9, s.y() + std::sin(yw - 2.4f) * 9);
            p.setPen(Qt::NoPen); p.setBrush(col); p.drawPolygon(tri);
            label(p, s, devName(d) + (dyn ? TR(u8" (динам.)") : mv ? TR(u8" (сдвинута)") : ""), col);
        } else {
            QPointF s = toS({d.rpos.x, d.rpos.z});
            QColor c = Qt::white;
            if (d.kind == DK_Hmd) {
                V3 fw = a.Tinv.rot(matCol(d.m, 2) * -1.f); float l = std::hypot(fw.x, fw.z) + 1e-6f;
                p.setPen(Qt::NoPen); p.setBrush(c); p.drawEllipse(s, compact ? 10 : 7, compact ? 10 : 7);
                p.setPen(QPen(c, 2)); p.drawLine(s, s + QPointF(fw.x / l * 22, fw.z / l * 22));
            } else if (d.kind == DK_Controller) { c = d.role == 1 ? QColor("#3B9EFF") : QColor("#FF5A5A"); p.setPen(Qt::NoPen); p.setBrush(c); p.drawEllipse(s, 5, 5); }
            else if (d.kind == DK_Tracker) { c = QColor("#1FC7B0"); p.setPen(Qt::NoPen); p.setBrush(c); p.drawRect(QRectF(s.x() - 4, s.y() - 4, 8, 8)); }
            else continue;
            if (!compact) label(p, s, devName(d), c);
        }
    }
    if (!compact) {
        p.setPen(QColor("#6a6a6a"));
        p.drawText(r.adjusted(10, 0, 0, -8), Qt::AlignBottom | Qt::AlignLeft, TR(u8"клетка 100 см · колесо — зум · ПКМ/СКМ — сдвиг · ПКМ по точке — удалить · Ctrl+ЛКМ — точка · 2×ЛКМ по ребру — вставить"));
        int y = 10;
        if (a.chill) { p.setPen(QColor("#A06CFF")); p.drawText(QPointF(r.left() + 12, r.top() + (y += 14)), TR(u8"РЕЖИМ ОТДЫХА")); }
        if (a.anyAlarm) {
            std::string zn; for (auto& sg : a.segs) if (sg.alarm && sg.obj < (int)a.room.objs.size()) { zn = a.room.objs[sg.obj].name; break; }
            p.setPen(qc(a.s.alarmColor)); p.drawText(QPointF(r.left() + 12, r.top() + (y += 14)), QString::fromUtf8(TR(u8"ТРЕВОГА: ")) + QString::fromUtf8(zn.c_str()));
        }
    }
}

void MapView::paint3D(QPainter& p, const QRectF& r) {
    QPointF c = r.center();
    V3 eye(cx + dist * std::cos(pitch) * std::sin(yaw), dist * std::sin(pitch), cz + dist * std::cos(pitch) * std::cos(yaw));
    V3 tgt(cx, 0.8f, cz), f = norm(tgt - eye), rr = norm(cross(f, V3(0, 1, 0))), u = cross(rr, f);
    float fl = r.height() * 0.9f;
    auto proj = [&](V3 q, QPointF& out) { V3 d = q - eye; float z = dot(d, f); if (z < 0.1f) return false; out = QPointF(c.x() + dot(d, rr) / z * fl, c.y() - dot(d, u) / z * fl); return true; };
    auto line = [&](V3 a3, V3 b3, QColor col, float t = 1) { QPointF A, B; if (proj(a3, A) && proj(b3, B)) { p.setPen(QPen(col, t)); p.drawLine(A, B); } };
    for (int i = -5; i <= 5; i++) { line({cx + i, 0, cz - 5}, {cx + i, 0, cz + 5}, QColor("#262626")); line({cx - 5, 0, cz + i}, {cx + 5, 0, cz + i}, QColor("#262626")); }
    for (auto& o : a.room.objs) {
        if (!o.visible || o.pts.size() < 2) continue;
        QColor col = qc(o.color);
        size_t n = o.pts.size(), m = o.closed && n >= 3 ? n : n - 1;
        for (size_t i = 0; i < m; i++) {
            V2 q0 = o.pts[i], q1 = o.pts[(i + 1) % n];
            float y0 = o.baseY, y1 = o.baseY + (o.walls ? o.height : 0);
            line({q0.x, y0, q0.z}, {q1.x, y0, q1.z}, col, 2); line({q0.x, y1, q0.z}, {q1.x, y1, q1.z}, col); line({q0.x, y0, q0.z}, {q0.x, y1, q0.z}, col);
        }
    }
    if (a.room.hasCenter) { V2 q = a.room.center; Rigid cr; cr.yaw = a.room.centerYaw;
        auto at = [&](float x, float z) { V3 v = cr.rot({x, 0, z}); return V3(q.x + v.x, 0, q.z + v.z); };
        line(at(-.25f, 0), at(.25f, 0), Qt::white, 2); line(at(0, -.25f), at(0, .25f), Qt::white, 2);
        line(at(0, -.25f), at(-.06f, -.18f), Qt::white, 2); line(at(0, -.25f), at(.06f, -.18f), Qt::white, 2); }
    QFont ft = p.font(); ft.setPixelSize(px(11)); p.setFont(ft);
    for (auto& d : a.devs) {
        if (!d.present || !d.valid) continue;
        V3 q = d.kind == DK_Station ? a.Tinv.apply(d.pos) : d.rpos; QPointF s;
        if (proj(q, s)) {
            QColor col = d.kind == DK_Station ? QColor("#22C55E") : QColor("#f0f0f0");
            p.setPen(Qt::NoPen); p.setBrush(col); p.drawEllipse(s, d.kind == DK_Hmd ? 6 : 4, d.kind == DK_Hmd ? 6 : 4);
            label(p, s, devName(d), col);
        }
    }
    p.setPen(QColor("#6a6a6a"));
    p.drawText(r.adjusted(10, 0, 0, -8), Qt::AlignBottom | Qt::AlignLeft, TR(u8"тяни мышью — вращать · колесо — зум"));
}

void MapView::mousePressEvent(QMouseEvent* e) {
    last = e->position(); btn = e->button(); moved = false;
    if (is3d || compact) return;
    int ni = nearPoint(e->position());
    bool canEdit = a.selObj >= 0 && a.selObj < (int)a.room.objs.size() && !a.marking;
    if (e->button() == Qt::LeftButton && canEdit) {
        if (ni >= 0) drag = ni;
        else if (e->modifiers() & Qt::ControlModifier) { a.room.objs[a.selObj].pts.push_back(toW(e->position())); a.geomVer++; a.roomDirty = true; if (onEdited) onEdited(); }
    }
}
void MapView::mouseMoveEvent(QMouseEvent* e) {
    QPointF d = e->position() - last; last = e->position();
    if (std::abs(d.x()) + std::abs(d.y()) > 0) moved = true;
    if (is3d) {
        if (e->buttons() & (Qt::LeftButton | Qt::RightButton)) { yaw += d.x() * 0.01f; pitch = clampf(pitch + d.y() * 0.01f, 0.05f, 1.5f); update(); }
        return;
    }
    if (drag >= 0 && (e->buttons() & Qt::LeftButton) && a.selObj >= 0 && a.selObj < (int)a.room.objs.size()) {
        auto& o = a.room.objs[a.selObj];
        if (drag < (int)o.pts.size()) {
            V2 w = toW(e->position());
            if (e->modifiers() & Qt::ShiftModifier) { w.x = std::round(w.x * 20) / 20; w.z = std::round(w.z * 20) / 20; }
            o.pts[drag] = w; a.geomVer++; a.roomDirty = true; if (onEdited) onEdited();
            QToolTip::showText(e->globalPosition().toPoint(), QString::asprintf("%.2f, %.2f", w.x, w.z), this);
        }
        update(); return;
    }
    if (e->buttons() & (Qt::RightButton | Qt::MiddleButton)) { cx -= d.x() / sc; cz -= d.y() / sc; update(); return; }
    int ni = nearPoint(e->position());
    setCursor(ni >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
}
void MapView::mouseReleaseEvent(QMouseEvent* e) {
    drag = -1;
    if (is3d || compact) return;
    if (e->button() == Qt::RightButton && !moved) {
        int ni = nearPoint(e->position());
        if (ni >= 0 && !a.marking) { a.room.objs[a.selObj].pts.erase(a.room.objs[a.selObj].pts.begin() + ni); a.geomVer++; a.roomDirty = true; if (onEdited) onEdited(); update(); return; }
        V2 w = toW(e->position());
        QMenu m(this);
        m.addAction(TR(u8"Центр зоны здесь"), [&] { a.room.hasCenter = true; a.room.center = w; a.roomDirty = true; a.geomVer++; if (onEdited) onEdited(); });
        if (a.room.hasCenter) m.addAction(TR(u8"Убрать центр"), [&] { a.room.hasCenter = false; a.roomDirty = true; a.geomVer++; if (onEdited) onEdited(); });
        m.addSeparator();
        m.addAction(TR(u8"Центрировать вид"), [&] { centerView(); });
        m.exec(e->globalPosition().toPoint());
        update();
    }
}
void MapView::mouseDoubleClickEvent(QMouseEvent* e) {
    if (is3d || compact || a.marking || a.selObj < 0 || a.selObj >= (int)a.room.objs.size()) return;
    auto& o = a.room.objs[a.selObj];
    if (nearPoint(e->position()) >= 0 || o.pts.size() < 2) return;
    V2 m = toW(e->position()); size_t n = o.pts.size(), cnt = o.closed ? n : n - 1;
    float best = 1e9f; size_t bi = 0;
    for (size_t i = 0; i < cnt; i++) { float d = distSeg2(m, o.pts[i], o.pts[(i + 1) % n]); if (d < best) { best = d; bi = i; } }
    if (best * sc < 12) { o.pts.insert(o.pts.begin() + bi + 1, m); a.geomVer++; a.roomDirty = true; if (onEdited) onEdited(); update(); }
}
void MapView::wheelEvent(QWheelEvent* e) {
    float k = e->angleDelta().y() > 0 ? 1.15f : 1 / 1.15f;
    if (is3d) { dist = clampf(dist / k, 1.f, 40.f); update(); return; }
    V2 before = toW(e->position());
    sc = clampf(sc * k, 10.f, 600.f);
    V2 after = toW(e->position()); cx += before.x - after.x; cz += before.z - after.z;
    update();
}
