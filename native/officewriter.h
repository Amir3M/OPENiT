#pragma once

#include "officepackage.h"

bool validOfficeSheetName(const QString &name);
QString officeColumnName(int column);
bool writeOfficeWorkbook(const QString &destination, const QList<OfficeSheet> &sheets, QString *error);
bool writeOfficeDocument(const QString &destination, const QString &text, QString *error);
