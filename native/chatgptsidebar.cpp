#include "chatgptsidebar.h"
#include "toolbaricons.h"

#include <QAction>
#include <QActionGroup>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDesktopServices>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTextBoundaryFinder>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace {
enum class ProviderAuth { ChatGpt, Copilot, ApiKey, Local };

struct ProviderDetails {
    const char *id;
    const char *name;
    const char *icon;
    ProviderAuth auth;
    const char *badge = nullptr;
    const char *description = nullptr;
};

constexpr ProviderDetails providers[] {
    {"chatgpt", "ChatGPT", "providerChatGpt", ProviderAuth::ChatGpt},
    {"copilot", "GitHub Copilot", "providerCopilot", ProviderAuth::Copilot, "FREE",
     "GitHub Copilot Free has usage limits."},
    {"gemini", "Gemini", "providerGemini", ProviderAuth::ApiKey, "FREE",
     "Free tier for selected models in supported regions."},
    {"qwen", "Qwen", "providerQwen", ProviderAuth::ApiKey, "FREE TRIAL",
     "Temporary quota for eligible new Model Studio accounts."},
    {"deepseek", "DeepSeek", "providerDeepSeek", ProviderAuth::ApiKey},
    {"claude", "Claude", "providerClaude", ProviderAuth::ApiKey},
    {"ollama", "Ollama", "providerOllama", ProviderAuth::Local, "FREE",
     "No provider fee for local models."},
};

const ProviderDetails *providerDetails(const QString &id)
{
    for (const auto &entry : providers)
        if (id == QLatin1StringView(entry.id))
            return &entry;
    return nullptr;
}

class ChatGptOutput final : public QTextBrowser {
public:
    explicit ChatGptOutput(QWidget *parent) : QTextBrowser(parent)
    {
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setUndoRedoEnabled(false);
        document()->setDefaultStyleSheet(QStringLiteral("pre { white-space: pre-wrap; }"));
        setLineWrapMode(QTextEdit::WidgetWidth);
    }

protected:
    QVariant loadResource(int, const QUrl &) override { return QByteArray(); }
};

class AttachmentLabel final : public QLabel {
public:
    explicit AttachmentLabel(const QString &name, QWidget *parent) : QLabel(parent), filename(name)
    {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setAccessibleName(filename);
        setToolTip(QStringLiteral("<p>%1</p>").arg(filename.toHtmlEscaped()));
        updateLabel();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        updateLabel();
    }

    void changeEvent(QEvent *event) override
    {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange)
            updateLabel();
    }

private:
    void updateLabel()
    {
        setText(fontMetrics().elidedText(filename, Qt::ElideMiddle, contentsRect().width()));
    }

    const QString filename;
};

QLabel *plainLabel(const QString &text, const char *name, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setWordWrap(true);
    return label;
}

QVBoxLayout *cardLayout(QFrame *card)
{
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(5);
    return layout;
}

void setProviderRowState(QWidget *row, const char *property, bool enabled)
{
    if (row->property(property).toBool() == enabled)
        return;
    row->setProperty(property, enabled);
    row->style()->unpolish(row);
    row->style()->polish(row);
    row->update();
}

QString shorten(const QString &text, int limit)
{
    if (text.size() <= limit)
        return text;
    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, text);
    boundary.setPosition(limit - 1);
    return text.left(boundary.isAtBoundary() ? boundary.position() : boundary.toPreviousBoundary()) + u'…';
}

QString profileInitials(const QString &label)
{
    static const QRegularExpression separators(QStringLiteral("[^\\p{L}\\p{M}\\p{N}]+"));
    const auto parts = label.section(u'(', 0, 0).section(u'@', 0, 0).split(separators, Qt::SkipEmptyParts);
    QString initials;
    for (qsizetype index = 0; index < qMin<qsizetype>(parts.size(), 2); ++index) {
        const auto &part = parts.at(index);
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, part);
        const auto end = boundary.toNextBoundary();
        if (end > 0)
            initials += part.left(end).toUpper();
    }
    return initials.isEmpty() ? QStringLiteral("AI") : initials;
}
}

ChatGptSidebar::ChatGptSidebar(QWidget *parent) : QWidget(parent)
{
    setObjectName("chatGptSidebar");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(252);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(9);

    auto *titleRow = new QHBoxLayout;
    titleRow->setSpacing(4);
    providerSelector = new QToolButton(this);
    providerSelector->setObjectName("chatGptProviderSelect");
    providerSelector->setToolTip(tr("Choose an AI provider"));
    providerSelector->setFocusPolicy(Qt::StrongFocus);
    providerSelector->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    providerSelector->setMinimumWidth(80);
    providerSelector->setIconSize(QSize(16, 16));
    providerSelector->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    providerSelector->setPopupMode(QToolButton::InstantPopup);
    providerMenu = new QMenu(providerSelector);
    providerMenu->setObjectName("chatGptProviderMenu");
    providerMenu->setMinimumWidth(228);
    providerMenu->setToolTipsVisible(true);
    providerSelector->setMenu(providerMenu);
    auto *providerActions = new QActionGroup(this);
    providerActions->setExclusive(true);
    for (const auto &entry : providers) {
        const QString id = QString::fromLatin1(entry.id);
        const QString name = QString::fromLatin1(entry.name);
        const QString badge = entry.badge ? tr(entry.badge) : QString();
        auto *action = new QWidgetAction(providerMenu);
        action->setObjectName(QStringLiteral("chatGptProvider-") + id);
        action->setData(id);
        action->setText(badge.isEmpty() ? name : name + QStringLiteral(" · ") + badge);
        if (entry.description)
            action->setToolTip(tr(entry.description));
        action->setCheckable(true);

        auto *row = new QWidget(providerMenu);
        row->setObjectName("chatGptProviderChoice");
        row->setAttribute(Qt::WA_StyledBackground);
        row->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 4, 8, 4);
        rowLayout->setSpacing(7);
        auto *icon = new QLabel(row);
        icon->setObjectName("chatGptProviderIcon");
        icon->setFixedSize(17, 17);
        rowLayout->addWidget(icon);
        rowLayout->addWidget(plainLabel(name, "chatGptProviderName", row), 1);
        if (!badge.isEmpty()) {
            auto *badgeLabel = new QLabel(badge, row);
            badgeLabel->setObjectName("chatGptProviderBadge");
            badgeLabel->setProperty("trial", id == "qwen");
            rowLayout->addWidget(badgeLabel);
        }
        action->setDefaultWidget(row);
        providerActions->addAction(action);
        providerMenu->addAction(action);
        connect(action, &QAction::toggled, row, [row](bool checked) { setProviderRowState(row, "active", checked); });
        connect(providerMenu, &QMenu::hovered, row, [row, action](QAction *hovered) {
            setProviderRowState(row, "hovered", hovered == action);
        });
        connect(providerMenu, &QMenu::aboutToHide, row, [row] { setProviderRowState(row, "hovered", false); });
        connect(action, &QAction::triggered, this, [this, id] {
            if (selectedProvider == id || generating)
                return;
            setProviderId(id);
            emit providerChanged(id);
        });
    }
    titleRow->addWidget(providerSelector, 1);

    chatsButton = new QToolButton(this);
    chatsButton->setObjectName("chatGptChatsButton");
    chatsButton->setToolTip(tr("Saved chats"));
    chatsButton->setAccessibleName(chatsButton->toolTip());
    chatsButton->setPopupMode(QToolButton::InstantPopup);
    chatsButton->setIcon(toolbarIcon("documents", palette().color(QPalette::WindowText)));
    chatsButton->setEnabled(false);
    chatsMenu = new QMenu(chatsButton);
    chatsMenu->setObjectName("chatGptChatsMenu");
    chatsMenu->setMinimumWidth(220);
    chatsButton->setMenu(chatsMenu);
    titleRow->addWidget(chatsButton);

    auto *newChat = new QToolButton(this);
    newChat->setObjectName("chatGptNewChat");
    newChat->setText(tr("New chat"));
    titleRow->addWidget(newChat);
    connect(newChat, &QToolButton::clicked, this, &ChatGptSidebar::newChatRequested);

    profileButton = new QToolButton(this);
    profileButton->setObjectName("chatGptProfile");
    profileButton->setFixedSize(28, 28);
    profileButton->setAccessibleName(tr("ChatGPT profile"));
    profileButton->setToolTip(tr("ChatGPT profile"));
    profileButton->setFocusPolicy(Qt::StrongFocus);
    profileButton->setPopupMode(QToolButton::InstantPopup);
    auto *profileMenu = new QMenu(profileButton);
    profileMenu->setObjectName("chatGptProfileMenu");
    profileMenu->setMinimumWidth(208);
    auto *profileHeading = new QWidget(profileMenu);
    profileHeading->setObjectName("chatGptProfileHeader");
    profileHeading->setAttribute(Qt::WA_StyledBackground);
    auto *headingLayout = new QVBoxLayout(profileHeading);
    headingLayout->setContentsMargins(9, 6, 9, 6);
    headingLayout->setSpacing(4);
    headingLayout->addWidget(plainLabel(tr("Using ChatGPT plan"), "chatGptPlan", profileHeading));
    accountLabel = plainLabel({}, "chatGptProfileAccount", profileHeading);
    headingLayout->addWidget(accountLabel);
    auto *profileHeadingAction = new QWidgetAction(profileMenu);
    profileHeadingAction->setDefaultWidget(profileHeading);
    profileMenu->addAction(profileHeadingAction);
    profileMenu->addSeparator();
    auto *usage = profileMenu->addAction(tr("Manage usage"));
    usage->setObjectName("chatGptProfileUsage");
    connect(usage, &QAction::triggered, this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://chatgpt.com/settings/usage")));
    });
    auto *profileSignOut = profileMenu->addAction(tr("Sign out"));
    profileSignOut->setObjectName("chatGptProfileSignOut");
    connect(profileSignOut, &QAction::triggered, this, &ChatGptSidebar::signOutRequested);
    profileButton->setMenu(profileMenu);
    titleRow->addWidget(profileButton);

    closeButton = new QToolButton(this);
    closeButton->setObjectName("chatGptClose");
    closeButton->setIcon(toolbarIcon("close", palette().color(QPalette::WindowText)));
    closeButton->setToolTip(tr("Close ChatGPT sidebar"));
    closeButton->setAccessibleName(closeButton->toolTip());
    titleRow->addWidget(closeButton);
    column->addLayout(titleRow);
    connect(closeButton, &QToolButton::clicked, this, &ChatGptSidebar::closeRequested);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setObjectName("chatGptPanelSplitter");
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(3);
    column->addWidget(splitter, 1);

    auto *composerArea = new QWidget(splitter);
    auto *composerColumn = new QVBoxLayout(composerArea);
    composerColumn->setContentsMargins(0, 0, 0, 6);
    composerColumn->setSpacing(6);
    auto *composerScroll = new QScrollArea(composerArea);
    composerScroll->setObjectName("chatGptComposerScroll");
    composerScroll->setFrameShape(QFrame::NoFrame);
    composerScroll->setWidgetResizable(true);
    composerScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    composerScroll->setMinimumHeight(90);
    auto *composer = new QWidget;
    composer->setObjectName("chatGptComposer");
    composer->setAttribute(Qt::WA_StyledBackground);
    auto *form = new QVBoxLayout(composer);
    form->setContentsMargins(0, 0, 2, 4);
    form->setSpacing(8);
    composerScroll->setWidget(composer);
    composerColumn->addWidget(composerScroll, 1);
    splitter->addWidget(composerArea);

    accountCard = new QFrame(composer);
    accountCard->setObjectName("chatGptAccountCard");
    auto *accountLayout = cardLayout(accountCard);
    planLabel = plainLabel({}, "chatGptPlan", accountCard);
    accountLayout->addWidget(planLabel);
    signIn = new QPushButton(tr("Continue with ChatGPT"), accountCard);
    signIn->setObjectName("chatGptSignIn");
    accountLayout->addWidget(signIn);
    savedAccounts = new QToolButton(accountCard);
    savedAccounts->setObjectName("chatGptSavedAccounts");
    savedAccounts->setText(tr("Use a saved account"));
    savedAccounts->setPopupMode(QToolButton::InstantPopup);
    savedAccounts->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    accountsMenu = new QMenu(savedAccounts);
    accountsMenu->setToolTipsVisible(true);
    savedAccounts->setMenu(accountsMenu);
    accountLayout->addWidget(savedAccounts);
    cancelSignIn = new QToolButton(accountCard);
    cancelSignIn->setText(tr("Cancel sign-in"));
    cancelSignIn->setObjectName("chatGptSignOut");
    accountLayout->addWidget(cancelSignIn, 0, Qt::AlignTrailing);
    providerConnection = plainLabel({}, "chatGptProviderConnection", accountCard);
    accountLayout->addWidget(providerConnection);
    providerConnect = new QPushButton(accountCard);
    providerConnect->setObjectName("chatGptProviderConnect");
    accountLayout->addWidget(providerConnect);
    providerDisconnect = new QToolButton(accountCard);
    providerDisconnect->setObjectName("chatGptProviderDisconnect");
    accountLayout->addWidget(providerDisconnect, 0, Qt::AlignTrailing);
    form->addWidget(accountCard);
    connect(signIn, &QPushButton::clicked, this, &ChatGptSidebar::signInRequested);
    connect(cancelSignIn, &QToolButton::clicked, this, &ChatGptSidebar::signOutRequested);
    connect(providerConnect, &QPushButton::clicked, this, [this] {
        emit providerConnectRequested(selectedProvider);
    });
    connect(providerDisconnect, &QToolButton::clicked, this, [this] {
        emit providerDisconnectRequested(selectedProvider);
    });

    auto *modeRow = new QHBoxLayout;
    modeRow->setSpacing(5);
    contentMode = new QPushButton(tr("Generate content"), composer);
    contentMode->setObjectName("chatGptContentMode");
    questionMode = new QPushButton(tr("Ask a question"), composer);
    questionMode->setObjectName("chatGptQuestionMode");
    auto *modes = new QButtonGroup(this);
    for (auto *mode : { contentMode, questionMode }) {
        mode->setCheckable(true);
        mode->setProperty("chatGptMode", true);
        modes->addButton(mode);
        modeRow->addWidget(mode, 1);
    }
    contentMode->setChecked(true);
    form->addLayout(modeRow);
    connect(contentMode, &QPushButton::toggled, this, [this] {
        updateComposer();
        emit draftChanged();
    });

    auto *context = new QFrame(composer);
    context->setObjectName("chatGptContextCard");
    auto *contextLayout = cardLayout(context);
    contextName = plainLabel({}, "chatGptContextName", context);
    contextText = plainLabel({}, "chatGptContextText", context);
    sendNotice = plainLabel({}, "chatGptSendNotice", context);
    contextLayout->addWidget(contextName);
    contextLayout->addWidget(contextText);
    pdfAttachment = new QCheckBox(tr("Attach current PDF text"), context);
    pdfAttachment->setObjectName("chatGptAttachPdf");
    pdfAttachment->hide();
    workbookAttachment = new QCheckBox(tr("Include current sheet"), context);
    workbookAttachment->setObjectName("chatGptIncludeWorkbook");
    workbookAttachment->hide();
    webRetrieval = new QCheckBox(tr("Use web for article links"), context);
    webRetrieval->setObjectName("chatGptUseWeb");
    contextLayout->addWidget(pdfAttachment);
    contextLayout->addWidget(workbookAttachment);
    contextLayout->addWidget(webRetrieval);
    contextLayout->addWidget(sendNotice);
    form->addWidget(context);
    connect(pdfAttachment, &QCheckBox::toggled, this, [this] {
        updateSendNotice();
        updateComposer();
    });
    connect(workbookAttachment, &QCheckBox::toggled, this, [this] {
        updateSendNotice();
        updateComposer();
    });
    connect(webRetrieval, &QCheckBox::toggled, this, &ChatGptSidebar::updateSendNotice);

    promptLabel = plainLabel({}, "chatGptSectionTitle", composer);
    form->addWidget(promptLabel);
    prompt = new QPlainTextEdit(composer);
    prompt->setObjectName("chatGptPrompt");
    prompt->setMinimumHeight(58);
    prompt->setMaximumHeight(162);
    prompt->setTabChangesFocus(true);
    promptLabel->setBuddy(prompt);
    form->addWidget(prompt, 1);
    attachments = new QWidget(composer);
    attachments->setObjectName("chatGptAttachments");
    attachmentRows = new QVBoxLayout(attachments);
    attachmentRows->setSpacing(4);
    attachmentRows->setContentsMargins(0, 0, 0, 0);
    attachments->hide();
    form->addWidget(attachments);

    auto *sendRow = new QHBoxLayout;
    sendRow->setSpacing(5);
    attachButton = new QToolButton(composerArea);
    attachButton->setObjectName("chatGptAttachFiles");
    attachButton->setText(tr("Attach"));
    attachButton->setAccessibleName(tr("Attach files"));
    attachButton->setToolTip(tr("Attach files"));
    attachButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    attachButton->setIcon(toolbarIcon("plus", palette().color(QPalette::WindowText)));
    attachButton->setIconSize(QSize(14, 14));
    attachButton->setFocusPolicy(Qt::StrongFocus);
    sendRow->addWidget(attachButton);
    connect(attachButton, &QToolButton::clicked, this, &ChatGptSidebar::attachFilesRequested);
    generate = new QPushButton(composerArea);
    generate->setObjectName("chatGptGenerate");
    cancel = new QPushButton(tr("Stop generating"), composerArea);
    cancel->setObjectName("chatGptCancel");
    sendRow->addWidget(generate, 1);
    sendRow->addWidget(cancel, 1);
    composerColumn->addLayout(sendRow);
    connect(prompt, &QPlainTextEdit::textChanged, this, [this] {
        updateComposer();
        emit draftChanged();
    });
    connect(generate, &QPushButton::clicked, this, [this] {
        emit generationRequested(prompt->toPlainText().trimmed(), contentMode->isChecked());
    });
    connect(cancel, &QPushButton::clicked, this, &ChatGptSidebar::cancelRequested);
    new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), prompt, generate, &QPushButton::click,
                  Qt::WidgetShortcut);

    auto *result = new QWidget(splitter);
    auto *resultLayout = new QVBoxLayout(result);
    resultLayout->setContentsMargins(0, 6, 0, 0);
    resultLayout->setSpacing(6);
    status = plainLabel({}, "chatGptStatus", result);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    resultLayout->addWidget(status);
    auto *resultHeading = new QHBoxLayout;
    resultTitle = plainLabel(tr("Draft or answer"), "chatGptSectionTitle", result);
    resultHeading->addWidget(resultTitle, 1);
    historyToggle = new QToolButton(result);
    historyToggle->setObjectName("chatGptHistoryButton");
    historyToggle->setText(tr("Previous messages"));
    historyToggle->setCheckable(true);
    historyToggle->hide();
    resultHeading->addWidget(historyToggle);
    resultLayout->addLayout(resultHeading);
    resultViews = new QStackedWidget(result);
    resultLayout->addWidget(resultViews, 1);
    outputView = new ChatGptOutput(resultViews);
    outputView->setObjectName("chatGptOutput");
    outputView->setAccessibleName(tr("ChatGPT result"));
    outputView->setPlaceholderText(tr("Your draft or answer appears here."));
    outputView->setMinimumHeight(70);
    resultViews->addWidget(outputView);
    connect(outputView, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
        if (url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty()
            && (url.scheme() == "https" || url.scheme() == "http"))
            QDesktopServices::openUrl(url);
    });
    historyView = new ChatGptOutput(resultViews);
    historyView->setObjectName("chatGptHistory");
    historyView->setAccessibleName(tr("Previous messages"));
    resultViews->addWidget(historyView);
    connect(historyToggle, &QToolButton::toggled, this, [this](bool checked) {
        resultTitle->setText(checked ? tr("Previous messages") : tr("Draft or answer"));
        historyToggle->setText(checked ? tr("Back to result") : tr("Previous messages"));
        resultViews->setCurrentWidget(checked ? historyView : outputView);
        updateComposer();
    });

    auto *actions = new QGridLayout;
    actions->setSpacing(5);
    actions->setColumnStretch(0, 1);
    actions->setColumnStretch(1, 1);
    insert = new QPushButton(tr("Append to document"), result);
    insert->setObjectName("chatGptInsert");
    replace = new QPushButton(tr("Replace selection"), result);
    replace->setObjectName("chatGptReplaceSelection");
    newDocument = new QPushButton(tr("New Markdown file"), result);
    newDocument->setObjectName("chatGptNewMarkdown");
    actions->addWidget(insert, 0, 0);
    actions->addWidget(replace, 0, 1);
    actions->addWidget(newDocument, 1, 0, 1, 2);
    applyWorkbook = new QPushButton(tr("Apply sheet edits"), result);
    applyWorkbook->setObjectName("chatGptApplyWorkbook");
    newWorkbook = new QPushButton(tr("New Excel file"), result);
    newWorkbook->setObjectName("chatGptNewWorkbook");
    auto *workbookActions = new QHBoxLayout;
    workbookActions->setSpacing(5);
    workbookActions->addWidget(applyWorkbook, 1);
    workbookActions->addWidget(newWorkbook, 1);
    actions->addLayout(workbookActions, 2, 0, 1, 2);
    resultLayout->addLayout(actions);
    connect(insert, &QPushButton::clicked, this, &ChatGptSidebar::insertRequested);
    connect(replace, &QPushButton::clicked, this, &ChatGptSidebar::replaceSelectionRequested);
    connect(newDocument, &QPushButton::clicked, this, &ChatGptSidebar::newDocumentRequested);
    connect(applyWorkbook, &QPushButton::clicked, this, &ChatGptSidebar::applyWorkbookEditsRequested);
    connect(newWorkbook, &QPushButton::clicked, this, &ChatGptSidebar::newWorkbookRequested);
    splitter->addWidget(result);
    splitter->setSizes({ 405, 220 });
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);

    setContext({}, {}, false);
    setStatus({});
    setAccount({}, false, false);
    setProviderId(selectedProvider);
}

QSize ChatGptSidebar::sizeHint() const
{
    return QSize(344, QWidget::sizeHint().height());
}

void ChatGptSidebar::setAccount(const QString &label, bool active, bool pending)
{
    signedIn = active;
    signingIn = pending;
    planLabel->setText(signingIn ? tr("Complete sign-in in your browser…")
                                 : tr("Use your ChatGPT Plus or Pro plan"));
    profileButton->setText(profileInitials(label));
    accountLabel->setText(shorten(label, 52));
    accountLabel->setToolTip(QStringLiteral("<p>%1</p>").arg(label.toHtmlEscaped()));
    accountLabel->setVisible(!label.isEmpty());
    updateProviderAccount();
    updateComposer();
}

QString ChatGptSidebar::providerId() const
{
    return selectedProvider;
}

void ChatGptSidebar::setProviderId(const QString &id)
{
    const auto *provider = providerDetails(id);
    if (!provider)
        return;
    if (selectedProvider != id) {
        selectedProvider = id;
        providerConnectionLabel.clear();
        providerReady = false;
        providerPending = false;
        allowWebRetrieval = id == "chatgpt";
        allowFileAttachments = true;
    }
    const QString name = QString::fromLatin1(provider->name);
    providerSelector->setText(name);
    providerSelector->setAccessibleName(tr("Select AI provider, %1").arg(name));
    for (auto *action : providerMenu->actions())
        if (action->data().toString() == id)
            action->setChecked(true);
    const bool chatGpt = selectedProvider == "chatgpt";
    closeButton->setToolTip(chatGpt ? tr("Close ChatGPT sidebar") : tr("Close assistant sidebar"));
    closeButton->setAccessibleName(closeButton->toolTip());
    outputView->setAccessibleName(chatGpt ? tr("ChatGPT result") : tr("Assistant result"));
    updateProviderIcons();
    updateProviderAccount();
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::setProviderConnection(const QString &label, bool ready, bool pending)
{
    providerConnectionLabel = label;
    providerReady = ready;
    providerPending = pending;
    updateProviderAccount();
    updateComposer();
}

void ChatGptSidebar::setProviderCapabilities(bool web, bool files, const QString &attachmentHint)
{
    allowWebRetrieval = web;
    allowFileAttachments = files;
    attachButton->setToolTip(attachmentHint.isEmpty() ? tr("Attach files") : attachmentHint);
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::updateProviderAccount()
{
    const auto &provider = *providerDetails(selectedProvider);
    const bool chatGpt = provider.auth == ProviderAuth::ChatGpt;
    profileButton->setVisible(chatGpt && signedIn);
    accountCard->setVisible(!chatGpt || !signedIn || signingIn);
    planLabel->setVisible(chatGpt);
    signIn->setVisible(chatGpt && !signedIn && !signingIn);
    cancelSignIn->setVisible(chatGpt && signingIn);
    updateSavedAccounts();
    providerConnection->setVisible(!chatGpt);
    providerConnect->setVisible(!chatGpt && !providerPending);
    providerDisconnect->setVisible(!chatGpt && providerReady && !providerPending);
    if (chatGpt)
        return;

    QString defaultLabel = providerReady ? tr("API key configured") : tr("API key required");
    QString connectLabel = providerReady ? tr("Change API key…") : tr("Set API key…");
    QString disconnectLabel = tr("Remove API key");
    if (provider.auth == ProviderAuth::Copilot) {
        defaultLabel = tr("GitHub Copilot CLI");
        connectLabel = providerReady ? tr("GitHub Copilot settings…") : tr("Set up GitHub Copilot…");
        disconnectLabel = tr("Disconnect");
    } else if (provider.auth == ProviderAuth::Local) {
        defaultLabel = tr("Local Ollama model");
        connectLabel = providerReady ? tr("Ollama settings…") : tr("Connect to Ollama…");
        disconnectLabel = tr("Disconnect");
    }
    providerConnection->setText(!providerConnectionLabel.isEmpty() ? providerConnectionLabel
        : providerPending ? tr("Connecting…") : defaultLabel);
    providerConnect->setText(connectLabel);
    providerDisconnect->setText(disconnectLabel);
}

void ChatGptSidebar::updateProviderIcons()
{
    if (!providerSelector || !providerMenu)
        return;
    const QColor color = palette().color(QPalette::WindowText);
    const auto &provider = *providerDetails(selectedProvider);
    providerSelector->setIcon(toolbarIcon(QString::fromLatin1(provider.icon), color));
    for (auto *action : providerMenu->actions()) {
        auto *widgetAction = qobject_cast<QWidgetAction *>(action);
        const auto *entry = providerDetails(action->data().toString());
        if (widgetAction && entry) {
            const QIcon icon = toolbarIcon(QString::fromLatin1(entry->icon), color);
            action->setIcon(icon);
            if (auto *label = widgetAction->defaultWidget()->findChild<QLabel *>("chatGptProviderIcon"))
                label->setPixmap(icon.pixmap(17));
        }
    }
}

void ChatGptSidebar::setSavedAccounts(const QList<QPair<QString, QString>> &accounts)
{
    accountsMenu->clear();
    for (const auto &[id, label] : accounts) {
        auto *action = accountsMenu->addAction(shorten(label, 52).replace(u'&', QStringLiteral("&&")));
        action->setToolTip(QStringLiteral("<p>%1</p>").arg(label.toHtmlEscaped()));
        connect(action, &QAction::triggered, this, [this, id] { emit savedAccountRequested(id); });
    }
    updateSavedAccounts();
}

void ChatGptSidebar::setContext(const QString &selectedText, const QString &documentName, bool writable)
{
    canInsert = writable;
    hasSelectedText = !selectedText.trimmed().isEmpty();
    contextName->setText(hasSelectedText ? tr("Selected text") : tr("No text selected"));
    contextText->setText(shorten(hasSelectedText ? selectedText.simplified() : documentName, 95));
    contextText->setVisible(!contextText->text().isEmpty());
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::setCanReplaceSelection(bool allowed)
{
    canReplace = allowed;
    updateComposer();
}

void ChatGptSidebar::setWorkbookActions(bool canApply, bool canCreate)
{
    canApplyWorkbook = canApply;
    canCreateWorkbook = canCreate;
    updateComposer();
}

void ChatGptSidebar::setAttachments(const QList<QPair<QString, QString>> &files)
{
    while (auto *item = attachmentRows->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    const auto color = palette().color(QPalette::WindowText);
    for (const auto &[id, label] : files) {
        auto *chip = new QFrame(attachments);
        chip->setObjectName("chatGptAttachmentChip");
        auto *row = new QHBoxLayout(chip);
        row->setContentsMargins(8, 2, 2, 2);
        row->setSpacing(5);
        row->addWidget(new AttachmentLabel(label, chip), 1);
        auto *remove = new QToolButton(chip);
        remove->setObjectName("chatGptRemoveAttachment");
        remove->setFixedSize(24, 24);
        remove->setIcon(toolbarIcon("close", color));
        remove->setIconSize(QSize(12, 12));
        remove->setToolTip(tr("Remove attachment"));
        remove->setAccessibleName(tr("Remove attachment %1").arg(label));
        remove->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(remove);
        attachmentRows->addWidget(chip);
        connect(remove, &QToolButton::clicked, this, [this, id] { emit attachmentRemovalRequested(id); });
    }
    hasAttachments = !files.isEmpty();
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::setConversation(const QList<QPair<QString, QString>> &turns)
{
    hasPriorTurns = !turns.isEmpty();
    historyToggle->setVisible(hasPriorTurns);
    historyView->clear();
    if (!hasPriorTurns)
        historyToggle->setChecked(false);

    QTextCursor cursor(historyView->document());
    QTextCharFormat heading;
    heading.setFontWeight(QFont::DemiBold);
    for (const auto &[question, answer] : turns) {
        if (cursor.position() > 0)
            cursor.insertBlock();
        cursor.insertText(tr("You"), heading);
        cursor.insertBlock();
        cursor.insertText(question, QTextCharFormat());
        cursor.insertBlock();
        cursor.insertText(QString::fromLatin1(providerDetails(selectedProvider)->name), heading);
        cursor.insertBlock();
        cursor.insertText(answer, QTextCharFormat());
        cursor.insertBlock();
    }
    historyView->verticalScrollBar()->setValue(historyView->verticalScrollBar()->maximum());
    updateSendNotice();
}

void ChatGptSidebar::setSavedChats(const QList<QPair<QString, QString>> &chats, const QString &active)
{
    chatsMenu->clear();
    chatsButton->setEnabled(!chats.isEmpty());
    for (const auto &[id, title] : chats) {
        auto *entry = chatsMenu->addAction(QString(title).replace(u'&', "&&"));
        entry->setData(id);
        entry->setCheckable(true);
        entry->setChecked(id == active);
        connect(entry, &QAction::triggered, this, [this, id] {
            QMetaObject::invokeMethod(this, [this, id] { emit savedChatRequested(id); }, Qt::QueuedConnection);
        });
    }
}

void ChatGptSidebar::setPdfAvailable(bool available)
{
    pdfAvailable = available;
    if (!available)
        pdfAttachment->setChecked(false);
    pdfAttachment->setVisible(available);
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::clearPdfAttachment()
{
    pdfAttachment->setChecked(false);
}

bool ChatGptSidebar::includePdf() const
{
    return pdfAvailable && pdfAttachment->isChecked();
}

void ChatGptSidebar::setWorkbookContextAvailable(bool available)
{
    workbookContextAvailable = available;
    workbookAttachment->setVisible(available);
    if (!available)
        clearWorkbookAttachment();
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::clearWorkbookAttachment()
{
    workbookAttachment->setChecked(false);
}

bool ChatGptSidebar::includeWorkbook() const
{
    return workbookContextAvailable && workbookAttachment->isChecked();
}

bool ChatGptSidebar::useWeb() const
{
    return allowWebRetrieval && webRetrieval->isChecked();
}

void ChatGptSidebar::clearPrompt()
{
    prompt->clear();
}

void ChatGptSidebar::restoreDraft(const QString &draft, bool content)
{
    const QSignalBlocker blockPrompt(prompt);
    const QSignalBlocker blockContent(contentMode);
    const QSignalBlocker blockQuestion(questionMode);
    prompt->setPlainText(draft);
    (content ? contentMode : questionMode)->setChecked(true);
    webRetrieval->setChecked(false);
    historyToggle->setChecked(false);
    updateComposer();
}

QString ChatGptSidebar::draftPrompt() const { return prompt->toPlainText(); }
bool ChatGptSidebar::isContentMode() const { return contentMode->isChecked(); }

void ChatGptSidebar::setGenerating(bool active)
{
    generating = active;
    if (active)
        historyToggle->setChecked(false);
    updateComposer();
}

void ChatGptSidebar::setOutput(const QString &markdown, bool complete)
{
    if (markdown == output && complete == outputComplete)
        return;
    auto *scroll = outputView->verticalScrollBar();
    const int previousPosition = scroll->value();
    const bool following = previousPosition >= scroll->maximum() - 2;
    if (complete) {
        outputView->document()->setMarkdown(markdown, { QTextDocument::MarkdownDialectGitHub,
                                                       QTextDocument::MarkdownNoHTML });
        scroll->setValue(following ? 0 : previousPosition);
    } else if (!outputComplete && !output.isEmpty() && markdown.startsWith(output)) {
        QTextCursor cursor(outputView->document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(markdown.sliced(output.size()));
        scroll->setValue(following ? scroll->maximum() : previousPosition);
    } else {
        outputView->setPlainText(markdown);
    }
    output = markdown;
    outputComplete = complete;
    updateSendNotice();
    updateComposer();
}

void ChatGptSidebar::setStatus(const QString &message, bool error)
{
    if (status->property("error").toBool() != error) {
        status->setProperty("error", error);
        status->style()->unpolish(status);
        status->style()->polish(status);
    }
    status->setText(message);
    status->setVisible(!message.isEmpty());
}

QString ChatGptSidebar::outputMarkdown() const
{
    return output;
}

QString ChatGptSidebar::completedOutput() const
{
    return outputComplete ? output : QString();
}

void ChatGptSidebar::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && closeButton) {
        const auto color = palette().color(QPalette::WindowText);
        closeButton->setIcon(toolbarIcon("close", color));
        chatsButton->setIcon(toolbarIcon("documents", color));
        if (attachButton)
            attachButton->setIcon(toolbarIcon("plus", color));
        for (auto *remove : findChildren<QToolButton *>("chatGptRemoveAttachment"))
            remove->setIcon(toolbarIcon("close", color));
        updateProviderIcons();
    }
}

void ChatGptSidebar::updateComposer()
{
    const bool content = contentMode->isChecked();
    const bool chatGpt = selectedProvider == "chatgpt";
    const bool authenticated = chatGpt ? signedIn : providerReady;
    const bool pending = chatGpt ? signingIn : providerPending;
    promptLabel->setText(content ? tr("Instructions") : tr("Question"));
    prompt->setAccessibleName(promptLabel->text());
    prompt->setPlaceholderText(content ? tr("Describe what to write or revise…") : tr("What would you like to ask?"));
    prompt->setReadOnly(generating);
    contentMode->setEnabled(!generating);
    questionMode->setEnabled(!generating);
    pdfAttachment->setEnabled(!generating);
    workbookAttachment->setEnabled(!generating);
    webRetrieval->setVisible(allowWebRetrieval);
    webRetrieval->setEnabled(!generating);
    attachButton->setVisible(allowFileAttachments && !generating);
    attachments->setVisible(allowFileAttachments && hasAttachments);
    attachments->setEnabled(!generating);
    providerSelector->setEnabled(!generating && !pending);
    providerConnect->setEnabled(!generating);
    providerDisconnect->setEnabled(!generating);
    generate->setText(content ? tr("Generate")
        : chatGpt ? tr("Ask ChatGPT") : tr("Ask %1").arg(QString::fromLatin1(providerDetails(selectedProvider)->name)));
    const bool hasInput = !prompt->toPlainText().trimmed().isEmpty()
        || (content && (hasSelectedText || includePdf() || includeWorkbook() || (allowFileAttachments && hasAttachments)));
    generate->setEnabled(authenticated && !pending && !generating && hasInput);
    cancel->setVisible(generating);
    const bool ready = outputComplete && !generating && !output.trimmed().isEmpty() && !historyToggle->isChecked();
    insert->setEnabled(ready && canInsert);
    replace->setEnabled(ready && canReplace);
    newDocument->setEnabled(ready);
    const bool workbookReady = outputComplete && !generating && !historyToggle->isChecked();
    applyWorkbook->setVisible(workbookReady && canApplyWorkbook);
    newWorkbook->setVisible(workbookReady && canCreateWorkbook);
}

void ChatGptSidebar::updateSavedAccounts()
{
    savedAccounts->setVisible(selectedProvider == "chatgpt" && !signedIn && !signingIn && !accountsMenu->isEmpty());
}

void ChatGptSidebar::updateSendNotice()
{
    const bool chatGpt = selectedProvider == "chatgpt";
    const QString name = QString::fromLatin1(providerDetails(selectedProvider)->name);
    QString message = chatGpt
        ? (hasSelectedText ? tr("Send will share your prompt and the selected text with ChatGPT.")
                           : tr("Send will share your prompt with ChatGPT."))
        : (hasSelectedText ? tr("Send will share your prompt and the selected text with %1.").arg(name)
                           : tr("Send will share your prompt with %1.").arg(name));
    if (includePdf())
        message += u' ' + (chatGpt ? tr("The current PDF text will also be sent to ChatGPT.")
                                   : tr("The current PDF text will also be sent to %1.").arg(name));
    if (includeWorkbook())
        message += u' ' + (chatGpt ? tr("The current sheet cells will also be sent to ChatGPT.")
                                   : tr("The current sheet cells will also be sent to %1.").arg(name));
    if (allowFileAttachments && hasAttachments)
        message += u' ' + (chatGpt ? tr("Attached files will also be sent to ChatGPT.")
                                   : tr("Attached content will also be sent to %1.").arg(name));
    if (hasPriorTurns || outputComplete)
        message += u' ' + tr("Continuing shares earlier messages from this chat.");
    if (useWeb())
        message += u' ' + (chatGpt ? tr("ChatGPT may retrieve web pages for this request.")
                                   : tr("%1 may retrieve web pages for this request.").arg(name));
    sendNotice->setText(message);
}
