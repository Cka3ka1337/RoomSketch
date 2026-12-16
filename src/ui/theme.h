#pragma once
#include <QColor>
#include <QString>
#include <QWidget>
#include <QStyle>
#include <vector>
#include <utility>
#include <cmath>

QColor mixc(const QColor& a, const QColor& b, double t);
const std::vector<std::pair<QString, QColor>>& accentPresets();
QColor accent();
QColor accentText();
QColor accentBg();
QString themedQss(int accentIdx);
void applyTheme(int accentIdx, const QColor& custom = QColor());   // accentIdx < 0: custom colour
void repolish(QWidget* w);
void setFonts(const QString& mainFamily, int mainWeight, const QString& lightFamily, int lightWeight);
// interface scale (live): k = uiScale / 100; px() scales a size in pixels, scaleCss() every "Npx" in a style sheet
void setUiK(double k);
double uiK();
int px(double v);
QString scaleCss(const QString& css);
