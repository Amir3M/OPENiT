#pragma once

#include <QLabel>
#include <QPainter>
#include <QStyle>

class ElidingLabel final : public QLabel {
public:
    using QLabel::QLabel;
    Qt::TextElideMode elideMode = Qt::ElideRight;

    QSize minimumSizeHint() const override
    {
        return {0, QLabel::minimumSizeHint().height()};
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        const QRect area = contentsRect();
        const QString textToDraw = fontMetrics().elidedText(text(), elideMode, area.width());
        const int flags = QStyle::visualAlignment(layoutDirection(), alignment()).toInt() | Qt::TextSingleLine;
        QPainter painter(this);
        style()->drawItemText(&painter, area, flags, palette(), isEnabled(), textToDraw, QPalette::WindowText);
    }
};
