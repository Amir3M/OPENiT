#pragma once

#include <QObject>
#include <QPoint>
#include <QTextCursor>
#include <functional>

class QPlainTextEdit;
class QWidget;

class MarkdownCommands final : public QObject {
public:
    enum class Tool { Table, CustomTable, Todo, Code, Link, InlineCode };

    explicit MarkdownCommands(QPlainTextEdit *source);
    void popup();
    void popupAfterSlash(const QPoint &globalPosition);
    void insert(Tool tool);
    void addTableRow();
    void addTableColumn();
    void deleteBlock();

    std::function<void(const QString &)> rejected;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void popupAt(QTextCursor cursor, const QPoint &globalPosition, QWidget *returnFocus = nullptr);
    void insertAt(Tool tool, QTextCursor cursor);
    void replace(QTextCursor cursor, const QString &text, int caretOffset);

    QPlainTextEdit *m_source;
};
