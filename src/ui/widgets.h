#pragma once
#include <QAbstractButton>
#include <QPushButton>
#include <QFrame>
#include <QLabel>
#include <QVariantAnimation>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSlider>
#include <QLineEdit>
#include <functional>
#include <vector>
#include <array>
#include "theme.h"

// Keeps widgets in sync with App state that may change elsewhere (VR, file load).
struct Binder {
    std::vector<std::function<void()>> fns;
    void add(std::function<void()> f) { fns.push_back(std::move(f)); }
    // sync lambdas may add new ones (station / device rows are rebuilt inside sync): the vector can reallocate,
    // so iterate by index and call a copy (a range-for here crashed with 2+ stations)
    void sync() { for (size_t i = 0; i < fns.size(); i++) { auto f = fns[i]; f(); } }
};

class Toggle : public QAbstractButton {
public:
    explicit Toggle(QWidget* p = nullptr);
    QSize sizeHint() const override { return {px(38), px(22)}; }
protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { hover_ = true; update(); }
    void leaveEvent(QEvent*) override { hover_ = false; update(); }
private:
    QVariantAnimation anim_; double t_ = 0; bool hover_ = false;
};

class SideButton : public QAbstractButton {
public:
    SideButton(const QString& text, int icon, QWidget* p = nullptr);
    QSize sizeHint() const override { return {px(200), px(46)}; }
protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
private:
    void animTo();
    int icon_;
    QVariantAnimation anim_; double hv_ = 0, act_ = 0; bool hover_ = false;
};

// 30x30 title-bar style button with a painted icon: 0 more, 1 minimize, 2 maximize, 3 close
class IconButton : public QPushButton {
public:
    IconButton(int icon, QWidget* p = nullptr);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    int icon_;
};

class Segmented : public QWidget {
public:
    Segmented(const QStringList& items, QWidget* p = nullptr);
    void setIndex(int i);
    int index() const;
    std::function<void(int)> onChange;
private:
    QButtonGroup grp_;
};

class ColorPanel;
// colour swatch; click opens an inline panel (not a separate window: works in the SteamVR dashboard too).
// The caller puts panel() into its layout (usually right under the row with the button).
class ColorButton : public QPushButton {
public:
    explicit ColorButton(QWidget* p = nullptr);
    void setColor(const std::array<float, 4>& c);
    QWidget* panel();
    std::function<void(const std::array<float, 4>&)> onChange;
protected:
    void paintEvent(QPaintEvent*) override;
private:
    std::array<float, 4> c_{1, 1, 1, 1};
    ColorPanel* panel_ = nullptr;
};

// float slider with value label
class FSlider : public QWidget {
public:
    // values are stored in model units (metres); 'disp' scales only what is shown (100 = centimetres)
    FSlider(float mn, float mx, float step, const QString& fmt, float disp = 1.f, QWidget* p = nullptr);
    void setValue(float v);
    float value() const;
    std::function<void(float)> onChange;
private:
    QSlider* s_; QLineEdit* v_; float mn_, mx_, step_; QString fmt_; float disp_ = 1.f;
    bool exact_ = false; float ev_ = 0;   // typed value (not on the slider grid)
    void showText();
};

QFrame* makeCard(const QString& title, QVBoxLayout*& body, QWidget* parent = nullptr);
QLabel* sectionLabel(const QString& t);
QLabel* hintLabel(const QString& t);
QPushButton* button(const QString& t, const char* kind = nullptr);
// "label   [widget]" row; help text goes to the tooltip, showHelp also prints it under the label
constexpr int kLabelW = 170;
QWidget* row(const QString& label, QWidget* w, const QString& tip = {}, bool showHelp = false);
QString helpText(const QString& label);
