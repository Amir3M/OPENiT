#pragma once

#include "theme.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <QSettings>
#include <optional>

class QAction;
class AssistantApi;
struct AssistantHistoryChat;
class ChatGptAuth;
class ChatGptResponses;
class ChatGptSidebar;
class CopilotProvider;
class DocumentRail;
class DocumentToolbar;
class HorizontalTabs;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QShortcut;
class MarkdownPane;
class OpenitTitleBar;
class QStackedWidget;
class QSplitter;
class QTabWidget;
class QTextCursor;
class QTimer;
class QVBoxLayout;
class WorkspaceSelector;

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QString profileDirectory = {});
    bool openDocument(const QString &path);
    MarkdownPane *activeMarkdown() const;
    void setAppearance(const QString &preference);
    void restoreSession();
    void newDocument();
    bool saveDocument(MarkdownPane *pane, bool saveAs = false);
    bool closeAllDocuments();

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
#endif

private:
    void buildActions();
    void buildContent();
    void buildAssistant(QWidget *parent);
    void updateAssistantLayout();
    void updateAssistantContext();
    void watchAssistantSelection(MarkdownPane *pane);
    QTextCursor assistantSelection() const;
    void generateWithAssistant(const QString &prompt, bool contentMode);
    void sendAssistantRequest(const QByteArray &token);
    void finishAssistantRequest(const QString &output, bool completed);
    void updateAssistantProvider();
    void connectAssistantProvider(const QString &id);
    void stopAssistantRequest();
    void clearAssistantChat();
    void resetAssistantChat();
    void restoreAssistantChat(const AssistantHistoryChat &chat);
    void openSavedAssistantChat(const QString &id);
    void syncAssistantHistoryScope();
    void queueAssistantHistorySave();
    bool saveAssistantHistory();
    void chooseAssistantAttachments();
    void refreshAssistantAttachments();
    void updateAssistantWorkbookActions();
    void applyAssistantWorkbook();
    void saveAssistantWorkbook();
    void insertPane(MarkdownPane *pane, const QString &source, bool modified);
    bool openFileViewer(const QString &path, const QString &alias = {}, const QJsonObject &draft = {});
    bool confirmClose(QWidget *page);
    bool closeDocument(int index);
    void openDialog();
    void reloadDocument();
    void refreshState();
    void updateRenderStatus();
    void updateStatusLayout();
    void updateTab(MarkdownPane *pane);
    void synchronizeTabs();
    void restoreDocumentRailWidth();
    void renameTab(int index);
    void changeView(int mode);
    void setReadingFocus(bool enabled);
    void changeTextSize(int delta);
    void openSample();
    void choosePreviewFormat();
    void openAppearance();
    void applyPaneAppearance(MarkdownPane *pane);
    void exportHtml();
    void chooseComparison();
    void loadLinkedDocument(MarkdownPane *pane, const QString &path, const QString &fragment);
    bool replaceLinkedDocument(MarkdownPane *pane, const QString &path);
    void stepHistory(int offset);
    bool moveActiveTab(const QString &destination);
    void browseAllTabs();
    void recordRecent(const QString &path);
    void refreshRecent();
    void showFind();
    void find(bool backwards);
    void showAbout();
    void queueRecovery();
    bool writeRecovery();
    void deferMessage(const QString &message);
    QString displayName(const MarkdownPane *pane) const;
    QString recoveryPath() const;

    QSettings settings;
    QString profile;
    QString appearance;
    AppTheme theme;
    Qt::LayoutDirection documentDirection = Qt::LayoutDirectionAuto;
    QTabWidget *tabs;
    HorizontalTabs *titleTabs;
    DocumentRail *documentRail = nullptr;
    OpenitTitleBar *titleBar = nullptr;
    QStackedWidget *pages;
    QSplitter *workspaceViews = nullptr;
    QSplitter *documentColumns = nullptr;
    QSplitter *assistantColumns = nullptr;
    QFrame *documentIsland = nullptr;
    ChatGptAuth *chatGptAuth = nullptr;
    ChatGptResponses *chatGptResponses = nullptr;
    ChatGptSidebar *chatGptSidebar = nullptr;
    AssistantApi *assistantApi = nullptr;
    CopilotProvider *copilotProvider = nullptr;
    bool copilotConnected = false;
    QString copilotAccount;
    QAction *chatGptAction = nullptr;
    struct AssistantTurn {
        QString prompt;
        QString input;
        QString output;
        QJsonArray attachments;
        qsizetype attachmentBytes = 0;
    };
    struct AssistantRequest {
        QString provider;
        QString prompt;
        QString input;
        QString instructions;
        bool useWeb;
        QJsonArray attachments;
        qsizetype attachmentBytes = 0;
        QPointer<QWidget> workbook;
        quint64 workbookRevision = 0;
    };
    struct AssistantAttachment {
        QString id;
        QString name;
        QJsonObject part;
        qsizetype bytes;
        QString label;
    };
    QList<AssistantTurn> assistantTurns;
    QList<AssistantAttachment> assistantAttachments;
    std::optional<AssistantRequest> assistantRequest;
    QPointer<QWidget> assistantContextDocument;
    QPointer<QWidget> assistantWorkbookTarget;
    quint64 assistantWorkbookRevision = 0;
    QString assistantWorkbookOperations;
    QTimer *assistantHistoryTimer = nullptr;
    QString assistantHistoryWorkspace;
    QString assistantHistoryProvider;
    QString assistantChatId;
    QList<QPair<QString, QString>> assistantChatEntries;
    bool assistantHistoryDirty = false;
    bool assistantUsedContext = false;
    MarkdownPane *comparison = nullptr;
    DocumentToolbar *tools;
    WorkspaceSelector *workspaceSelector = nullptr;
    QFrame *findBar;
    QLineEdit *findInput;
    QLabel *findCount;
    QLabel *positionLabel;
    QLabel *formatLabel;
    QLabel *statusFile = nullptr;
    QLabel *statusCount = nullptr;
    QLabel *statusTaskCount = nullptr;
    QLabel *statusLanguage = nullptr;
    QLabel *statusGlobe = nullptr;
    QLabel *statusTiming = nullptr;
    QLabel *textSizeLabel;
    QWidget *recentFiles;
    QVBoxLayout *recentCards;
    QShortcut *escapeShortcut;
    QTimer *draftTimer = nullptr;
    QAction *saveAction, *saveAsAction, *closeAction, *reloadAction, *findAction;
    QAction *undoAction, *redoAction, *outlineAction, *syncAction, *tasksAction;
    QAction *focusAction, *newAction, *openAction, *tabLayoutAction, *wrapAction;
    QAction *lineGuideAction, *bookmarksAction;
    QAction *previewFormatAction, *exportAction;
    QAction *comparisonAction, *backAction, *forwardAction;
    QList<QAction *> markdownTools;
    QPushButton *leaveFocus;
    QAction *modeActions[3] = {};
    int viewMode = 2;
    int textSize = 16;
    bool verticalTabs = true;
    bool restoring = false;
    bool readingFocus = false;
    bool recoveryWritable = true;
};
