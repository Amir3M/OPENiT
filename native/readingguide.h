#pragma once

#include <QObject>
#include <QPoint>
#include <QRectF>
#include <QString>
#include <optional>

class QLabel;
class QSettings;
class QTextBlock;
class QTextBrowser;
class QToolButton;

QPoint previewDocumentOffset(const QTextBrowser &preview);
QRectF previewTaskMarkerRect(const QTextBrowser &preview, const QTextBlock &block);

class ReadingGuide final : public QObject {
public:
    explicit ReadingGuide(QTextBrowser *preview, QSettings &settings);

    void setPath(const QString &path);
    void setGuideEnabled(bool enabled);
    void setActive(bool active);
    void showBookmarksMenu();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class Canvas;
    struct Line {
        QRectF bounds;
        QRectF taskMarker;
        int position = -1;
        int end = -1;
        int number = 0;
        bool rtl = false;
        bool valid() const { return position >= 0; }
    };
    struct Anchor {
        int position = -1;
        QString before;
        QString after;
        QByteArray revision;
    };

    bool available() const;
    void cacheText();
    Line lineAt(int position) const;
    Line lineAt(const QPoint &point) const;
    Line nextLine(const Line &current) const;
    Anchor anchorFor(const Line &line);
    int resolve(const Anchor &anchor);
    void schedule();
    void paint();
    void toggleBookmark();
    bool saveBookmarks(const QList<Anchor> &bookmarks);
    void jump(const Anchor &anchor);

    QTextBrowser *m_preview;
    QSettings &m_settings;
    Canvas *m_canvas;
    QToolButton *m_bookmark;
    QLabel *m_status;
    QString m_key;
    QString m_text;
    QByteArray m_revision;
    QList<Anchor> m_bookmarks;
    std::optional<Anchor> m_current;
    QPoint m_press;
    int m_hover = -1;
    int m_buttonLine = -1;
    bool m_pending = false;
    bool m_enabled = false;
    bool m_active = true;
    bool m_storageReadable = true;
};
