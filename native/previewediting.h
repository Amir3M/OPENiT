#pragma once

#include <QObject>
#include <QPoint>
#include <QString>
#include <functional>

class QMimeData;
class QPlainTextEdit;
class QTextBrowser;

class PreviewEditing final : public QObject {
public:
    PreviewEditing(QTextBrowser *preview, QPlainTextEdit *source);

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }
    bool isForwardingEdit() const { return m_forwardingEdit; }
    void beginRebuild();
    void endRebuild();
    bool pasteLinks(const QMimeData *mime);

    std::function<void()> requestRebuild;
    std::function<void(const QString &)> rejected;
    std::function<void(const QPoint &)> slashRequested;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Point {
        int block = 0;
        int offset = 0;
    };
    Point locate(int position) const;
    int resolve(Point point) const;
    void remember();
    void forwardEdit(int position, int removed, int added);
    void rejectEdit(const QString &reason);

    QTextBrowser *m_preview;
    QPlainTextEdit *m_source;
    Qt::TextInteractionFlags m_readInteraction;
    QString m_previewText;
    QString m_sourceText;
    Point m_caret;
    Point m_anchor;
    int m_rebuildDepth = 0;
    bool m_acceptRichText;
    bool m_enabled = false;
    bool m_forwardingEdit = false;
    bool m_groupingInput = false;
    bool m_repairPending = false;
};
