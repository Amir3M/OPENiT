#pragma once

#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>

struct PdfAnnotation
{
    enum class Kind { Highlight, FreeText };

    Kind kind;
    int page;
    QSizeF pageSize;
    QList<QRectF> regions;
    QString text;
    QColor color;
};

QString pdfAnnotationExecutable();
bool writePdfAnnotation(const QString &executable, const QString &source, const QString &destination,
                        const PdfAnnotation &annotation, QString *error);
