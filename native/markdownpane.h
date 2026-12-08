#pragma once

#include "document.h"
#include "theme.h"

#include <QFont>
#include <QHash>
#include <QWidget>
#include <functional>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QShowEvent;
class QSplitter;
class QStackedWidget;
class QTextBrowser;
class QTimer;
class QUrl;
class ReadingMarks;
class ReadingGuide;
class MarkdownCommands;
class PreviewEditing;
class SourcePreview;
class SvgPreview;

class MarkdownPane : public QWidget {
public:
    explicit MarkdownPane(QWidget *parent = nullptr);
    ~MarkdownPane() override;

    MarkdownDocument file;
    QPlainTextEdit *editor;
    QTextBrowser *preview;
    ReadingMarks *readingMarks = nullptr;
    ReadingGuide *readingGuide = nullptr;
    MarkdownCommands *commands = nullptr;
    std::function<void()> changed;
    std::function<void()> renderFinished;
    std::function<void(int)> outlineResized;
    std::function<void(const QUrl &)> openLink;
    std::function<void(const QString &)> previewRejected;

    QString source() const;
    void setSource(const QString &source, bool modified);
    void setFileType(const QString &suffix);
    QString formatLabel() const;
    bool renderedHtml() const;
    qint64 renderMilliseconds() const { return lastRenderMs; }
    void setView(int mode, bool outlineVisible);
    void setAppearance(const AppTheme &theme, int textSize, const QString &sourceFont, int sourceTabWidth,
                       const QString &readingFont, const QString &persianFont, int readingWidth, int lineSpacing);
    void setDirection(Qt::LayoutDirection direction);
    void setTextSize(int size);
    void setWrap(bool enabled);
    void setSyncScroll(bool enabled);
    void setTasksEnabled(bool enabled);
    void setPreviewFormat(const QString &format);
    QString previewFormat() const;
    void rebuild();
    bool find(const QString &term, bool backwards);
    void clearFind();
    int splitPosition() const;
    void setSplitPosition(int position);
    void setOutlineWidth(int width);
    void goToFragment(const QString &fragment);
    void focusOutlineFilter();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void jumpHeading(int row);
    void filterOutline();
    void synchronizeScroll(bool fromEditor);
    void toggleTask(int previewPosition);
    void switchPreview();
    void applySourceLayout();
    bool applyReadingFont();
    void updatePreviewAppearance();

    QListWidget *outline;
    QLabel *sourceCount, *outlineEmpty;
    QLineEdit *outlineFilter;
    QWidget *outlinePane, *sourcePane, *previewPane;
    QSplitter *splitter, *contentsSplitter;
    QStackedWidget *readingViews;
    QTimer *renderTimer;
    PreviewEditing *editing;
    SourcePreview *sourceView = nullptr;
    SvgPreview *svgView = nullptr;
    AppTheme theme;
    QList<int> headingSourceBlocks;
    QList<int> headingPreviewPositions;
    QHash<int, MarkdownTask> tasksByPreviewPosition;
    QString fileType;
    QString formatOverride;
    QString sourceFontFamily;
    QString readingFontFamily;
    QString persianFontFamily;
    QFont configuredReadingFont;
    qint64 lastRenderMs = 0;
    int textSize = 16;
    int previewZoomSteps = 0;
    int sourceTabWidth = 0;
    int outlineWidth = 210;
    int readingWidth = 0;
    int readingLineSpacing = 100;
    Qt::LayoutDirection direction = Qt::LayoutDirectionAuto;
    bool syncScroll = false;
    bool scrolling = false;
    bool tasksEnabled = true;
    bool previewLayoutPending = false;
    bool previewColorsPending = false;
    int viewMode = 2;
};
