#pragma once

#include <QList>
#include <QPair>
#include <QWidget>

class QLabel;
class QCheckBox;
class QFrame;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTextBrowser;
class QToolButton;
class QVBoxLayout;

class ChatGptSidebar final : public QWidget {
    Q_OBJECT

public:
    explicit ChatGptSidebar(QWidget *parent = nullptr);
    QSize sizeHint() const override;

    void setAccount(const QString &label, bool signedIn, bool signingIn);
    void setSavedAccounts(const QList<QPair<QString, QString>> &accounts);
    QString providerId() const;
    void setProviderId(const QString &id);
    void setProviderConnection(const QString &label, bool ready, bool pending = false);
    void setProviderCapabilities(bool webRetrieval, bool fileAttachments, const QString &attachmentHint = {});
    void setContext(const QString &selectedText, const QString &documentName, bool canInsert);
    void setCanReplaceSelection(bool allowed);
    void setWorkbookActions(bool canApply, bool canCreate);
    void setAttachments(const QList<QPair<QString, QString>> &files);
    void setConversation(const QList<QPair<QString, QString>> &turns);
    void setSavedChats(const QList<QPair<QString, QString>> &chats, const QString &active);
    void setPdfAvailable(bool available);
    void clearPdfAttachment();
    bool includePdf() const;
    void setWorkbookContextAvailable(bool available);
    void clearWorkbookAttachment();
    bool includeWorkbook() const;
    bool useWeb() const;
    void clearPrompt();
    void restoreDraft(const QString &draft, bool content);
    QString draftPrompt() const;
    bool isContentMode() const;
    void setGenerating(bool active);
    void setOutput(const QString &markdown, bool complete);
    void setStatus(const QString &message, bool error = false);
    QString outputMarkdown() const;
    QString completedOutput() const;

signals:
    void providerChanged(const QString &id);
    void providerConnectRequested(const QString &id);
    void providerDisconnectRequested(const QString &id);
    void signInRequested();
    void signOutRequested();
    void savedAccountRequested(const QString &id);
    void closeRequested();
    void generationRequested(const QString &prompt, bool content);
    void cancelRequested();
    void insertRequested();
    void replaceSelectionRequested();
    void newDocumentRequested();
    void newChatRequested();
    void savedChatRequested(const QString &id);
    void draftChanged();
    void attachFilesRequested();
    void attachmentRemovalRequested(const QString &id);
    void newWorkbookRequested();
    void applyWorkbookEditsRequested();

protected:
    void changeEvent(QEvent *event) override;

private:
    void updateComposer();
    void updateSavedAccounts();
    void updateSendNotice();
    void updateProviderAccount();
    void updateProviderIcons();

    QToolButton *closeButton = nullptr;
    QToolButton *providerSelector = nullptr;
    QMenu *providerMenu = nullptr;
    QToolButton *chatsButton = nullptr;
    QMenu *chatsMenu = nullptr;
    QToolButton *profileButton;
    QFrame *accountCard;
    QLabel *planLabel;
    QLabel *accountLabel;
    QPushButton *signIn;
    QToolButton *savedAccounts;
    QMenu *accountsMenu;
    QToolButton *cancelSignIn;
    QLabel *providerConnection;
    QPushButton *providerConnect;
    QToolButton *providerDisconnect;
    QPushButton *contentMode;
    QPushButton *questionMode;
    QLabel *contextName;
    QLabel *contextText;
    QLabel *sendNotice;
    QCheckBox *pdfAttachment;
    QCheckBox *workbookAttachment;
    QCheckBox *webRetrieval;
    QLabel *promptLabel;
    QPlainTextEdit *prompt;
    QWidget *attachments;
    QVBoxLayout *attachmentRows;
    QToolButton *attachButton = nullptr;
    QPushButton *generate;
    QPushButton *cancel;
    QLabel *status;
    QLabel *resultTitle;
    QToolButton *historyToggle;
    QStackedWidget *resultViews;
    QTextBrowser *historyView;
    QTextBrowser *outputView;
    QPushButton *insert;
    QPushButton *replace;
    QPushButton *newDocument;
    QPushButton *newWorkbook;
    QPushButton *applyWorkbook;
    QString output;
    QString selectedProvider = QStringLiteral("chatgpt");
    QString providerConnectionLabel;
    bool providerReady = false;
    bool providerPending = false;
    bool allowWebRetrieval = true;
    bool allowFileAttachments = true;
    bool signedIn = false;
    bool signingIn = false;
    bool generating = false;
    bool canInsert = false;
    bool canReplace = false;
    bool hasSelectedText = false;
    bool hasAttachments = false;
    bool hasPriorTurns = false;
    bool pdfAvailable = false;
    bool workbookContextAvailable = false;
    bool outputComplete = false;
    bool canApplyWorkbook = false;
    bool canCreateWorkbook = false;
};
