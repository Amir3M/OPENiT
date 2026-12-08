#pragma once

class QApplication;
class QString;

// Apply before creating application widgets. Document text direction is a separate setting.
void applyInterfaceLanguage(QApplication &app, const QString &language);
