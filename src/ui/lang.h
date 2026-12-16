#pragma once
#include <QString>
// interface language: 0 = Russian (source strings), 1 = English (table in lang.cpp, tools/make_lang.py)
int& uiLang();
const char* TR(const char* ru);
QString TR(const QString& ru);
