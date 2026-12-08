#pragma once

#include <QImage>
#include <QByteArray>
#include <QPalette>
#include <QString>

// Render the supported Mermaid syntax locally; null keeps the original fenced source visible.
QImage renderMermaid(const QString &source, const QPalette &palette, QString *error = nullptr);
QByteArray renderMermaidSvg(const QString &source, const QPalette &palette, QString *error = nullptr);
