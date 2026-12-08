#pragma once

#include <QObject>
#include <QList>
#include <QString>

class QSettings;
class QTextBrowser;

class ReadingMarks final : public QObject {
public:
    enum class Style { Clear = 0, Highlight = 1, Underline = 2, Strikethrough = 4 };

    explicit ReadingMarks(QTextBrowser *preview, QSettings &settings);

    void setPath(const QString &path);
    void refresh();
    void applyToSelection(Style style);
    void undo();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Anchor {
        int position;
        QString quote;
        QString before;
        QString after;
        QByteArray revision;
        int styles;
    };

    struct Span {
        int start = -1;
        int end = -1;
    };

    static Anchor anchor(const QString &rendered, const QByteArray &revision, Span span, int styles);
    static Span locate(const QString &rendered, const QByteArray &revision, const Anchor &anchor);
    void scheduleRefresh();
    void apply(const Anchor &selection, Style style);
    bool persist(const QList<Anchor> &marks);

    QTextBrowser *m_preview;
    QSettings &m_settings;
    QString m_key;
    QList<Anchor> m_marks;
    QList<QList<Anchor>> m_undo;
    bool m_refreshPending = false;
    bool m_storageReadable = true;
};
