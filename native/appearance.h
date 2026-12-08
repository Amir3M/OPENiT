#pragma once

#include "theme.h"
#include <QFont>

class QSettings;
class QWidget;

void registerOpenitFonts();
QFont openitReadingFont(const QString &latin = {}, const QString &persian = {});
QFont openitFixedFont();
bool chooseAppearance(QSettings &settings, QWidget *parent);
AppTheme savedOpenitTheme(const QString &preference, const QSettings &settings);
