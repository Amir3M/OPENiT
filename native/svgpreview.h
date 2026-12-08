#pragma once

#include <QWidget>

class QLabel;
class QListWidget;
class QScrollArea;
class QSvgRenderer;
class QToolButton;

class SvgPreview final : public QWidget {
public:
    explicit SvgPreview(QWidget *parent = nullptr);

    void setSource(const QString &source);
    bool isValid() const { return m_valid; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class Canvas;
    void selectImage();
    void changeZoom(qreal scale);
    void updateCanvas();

    QListWidget *m_gallery;
    QScrollArea *m_scroll;
    Canvas *m_canvas;
    QLabel *m_status;
    QToolButton *m_zoomOut;
    QToolButton *m_zoomIn;
    QToolButton *m_fit;
    QSvgRenderer *m_documentRenderer;
    QSvgRenderer *m_symbolRenderer;
    QString m_source;
    qreal m_zoom = 1;
    bool m_valid = false;
};
