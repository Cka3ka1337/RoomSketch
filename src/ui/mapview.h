#pragma once
#include <QWidget>
#include <functional>
#include <QPainter>
#include "../app.h"

class MapView : public QWidget {
public:
    MapView(App& a, QWidget* p = nullptr);
    bool is3d = false;
    bool compact = false;            // no editing, no labels (used for hand panel)
    void centerView();
    std::function<void()> onEdited;  // geometry changed via mouse
    void paintTo(QPainter& p, const QRectF& r);
    void setView(float x, float z, float scale) { cx = x; cz = z; sc = scale; }
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    QPointF toS(V2 p) const;
    V2 toW(QPointF s) const;
    int nearPoint(QPointF s) const;
    void paint2D(QPainter& p, const QRectF& r);
    void paint3D(QPainter& p, const QRectF& r);
    App& a;
    float cx = 0, cz = 0, sc = 80, yaw = 0.6f, pitch = 0.7f, dist = 8;
    QRectF r_;
    int drag = -1; QPointF last; Qt::MouseButton btn = Qt::NoButton; bool moved = false;
};
