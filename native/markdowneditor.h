#pragma once

#include <QPlainTextEdit>

class QMimeData;

struct MarkdownPaste
{
    QString text;
    int skippedImages = 0;
};

MarkdownPaste markdownFromClipboard(const QMimeData &source);

class MarkdownEditor : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit MarkdownEditor(QWidget *parent = nullptr);
    void setRichMarkdownPasteEnabled(bool enabled);
    void setSourceTabWidth(int spaces);

signals:
    void clipboardImagesSkipped(int count);

protected:
    bool canInsertFromMimeData(const QMimeData *source) const override;
    void insertFromMimeData(const QMimeData *source) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    class LineNumbers;
    void updateNumberWidth();
    void updateTabStops();
    void drawLineNumbers(QPaintEvent *event);
    LineNumbers *numbers = nullptr;
    int tabWidth = 0;
    bool richMarkdownPasteEnabled_ = true;
};
