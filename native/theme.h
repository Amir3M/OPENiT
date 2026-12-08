#pragma once

#include <QColor>
#include <QString>

class QWidget;
class QComboBox;
class QPainter;
class QPointF;

struct AppTheme {
    QColor window, paper, surface, raised, text, muted, border, accent, focus, selection;
    QColor selectionText, code, error, warning;
    QColor editor, dialog;
    bool dark = false;

    bool operator==(const AppTheme &) const = default;
};

AppTheme openitTheme(const QString &preference);
void applyOpenitTheme(const AppTheme &theme, QWidget *window);
QComboBox *createOpenitChoice(QWidget *parent);
void drawOpenitChevron(QPainter &painter, const QPointF &center, const QColor &color, bool expanded = false);
