#include "mainwindow.h"
#include "appearance.h"
#include "chatgptsidebar.h"
#include "documentrail.h"
#include "documenttoolbar.h"
#include "elidinglabel.h"
#include "horizontaltabs.h"
#include "markdowncommands.h"
#include "markdowneditor.h"
#include "markdownpane.h"
#include "officeviewer.h"
#include "pdfviewer.h"
#include "readingmarks.h"
#include "readingguide.h"
#include "standalonehtml.h"
#include "titlebar.h"
#include "toolbaricons.h"
#include "workspaces.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStyleHints>
#include <QSvgRenderer>
#include <QPainter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextBoundaryFinder>
#include <QTimer>
#include <QToolButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QUuid>
#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <windowsx.h>
#endif

namespace {
class OpenitLogo final : public QWidget {
public:
    explicit OpenitLogo(const QSize &size, QWidget *parent)
        : QWidget(parent), logo(QStringLiteral(":/openit/logo.svg"))
    {
        setAccessibleName(QStringLiteral("Openit"));
        setFixedSize(size);
    }

    void setDark(bool dark)
    {
        logo.load(dark ? QStringLiteral(":/openit/logo-dark.svg") : QStringLiteral(":/openit/logo.svg"));
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        logo.render(&painter, QRectF(rect()));
    }

private:
    QSvgRenderer logo;
};

void updateRecentFileIcon(QLabel *icon, const QColor &accent)
{
    icon->setPixmap(toolbarIcon("file", accent).pixmap(QSize(18, 18), icon->devicePixelRatioF()));
}

class RecentFileCard final : public QPushButton {
public:
    using QPushButton::QPushButton;
    QSize sizeHint() const override { return layout()->sizeHint(); }
    QSize minimumSizeHint() const override { return layout()->minimumSize(); }
};

QString profilePath(const QString &requested)
{
    return requested.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                               : QDir(requested).absolutePath();
}

bool samePath(const QString &one, const QString &other)
{
#ifdef Q_OS_WIN
    return one.compare(other, Qt::CaseInsensitive) == 0;
#else
    return one == other;
#endif
}

QString canonicalPath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString markdownFilter()
{
    return QObject::tr("Markdown documents (*.md *.markdown *.mdown *.mdwn *.mkd *.txt README)");
}

QString sourcePatterns()
{
    return QStringLiteral("*.txt *.log *.csv *.tsv *.rtf *.json *.jsonl *.jsonc *.xml *.xsl *.yaml *.yml "
        "*.toml *.ini *.cfg *.conf *.properties *.env .env* .gitignore .gitattributes .gitconfig "
        ".editorconfig .clang-format *.svg *.html *.htm *.xhtml *.xht *.shtml *.css *.scss *.sass *.less *.js *.mjs *.cjs *.jsx "
        "*.ts *.tsx *.vue *.svelte *.py *.pyw *.pyi *.rb *.php *.phtml *.pl *.pm *.go *.rs *.java *.kt *.kts "
        "*.scala *.groovy *.cs *.vb *.fs *.fsx *.swift *.m *.mm *.c *.h *.cc *.cpp *.cxx *.hh *.hpp *.hxx "
        "*.sh *.bash *.zsh *.fish *.bat *.cmd *.ps1 *.psm1 *.lua *.dart *.r *.jl *.sql *.ex *.exs *.erl "
        "*.hs *.clj *.cljs *.lisp *.scm *.zig *.nim *.v *.sv *.vhd *.asm *.s *.sol *.proto *.graphql *.gql "
        "*.cmake CMakeLists.txt Makefile GNUmakefile *.mk Dockerfile Dockerfile.* Containerfile Gemfile "
        "Rakefile Jenkinsfile Vagrantfile LICENSE*");
}

QString documentFilter()
{
    return QObject::tr("Openit documents (%1)").arg(
        QStringLiteral("*.md *.markdown *.mdown *.mdwn *.mkd README *.pdf ") +
        officeDocumentPatterns() + u' ' + sourcePatterns());
}

QString textFileType(const QFileInfo &file)
{
    if (file.filePath().isEmpty())
        return {};
    const QString name = file.fileName().toLower();
    if (name == "readme" || name == "changelog" || name == "contributing")
        return QStringLiteral("md");
    if (name == "cmakelists.txt")
        return QStringLiteral("cmake");
    if (name == "makefile" || name == "gnumakefile")
        return QStringLiteral("makefile");
    if (name == "dockerfile" || name.startsWith("dockerfile.") || name == "containerfile")
        return QStringLiteral("dockerfile");
    if (name == "gemfile" || name == "rakefile" || name == "vagrantfile")
        return QStringLiteral("ruby");
    if (name == "jenkinsfile")
        return QStringLiteral("groovy");
    if (name == ".editorconfig" || name == ".gitconfig")
        return QStringLiteral("ini");
    if (name == ".clang-format")
        return QStringLiteral("yaml");
    if (name == ".env" || name.startsWith(".env."))
        return QStringLiteral("conf");
    const QString suffix = file.suffix().toLower();
    return suffix.isEmpty() ? QStringLiteral("txt") : suffix;
}

QString draftTitle(const QTextDocument *document)
{
    static const QRegularExpression nonWhitespace(QStringLiteral("\\S"),
        QRegularExpression::UseUnicodePropertiesOption);
    auto cursor = document->find(nonWhitespace);
    if (cursor.isNull())
        return {};
    cursor.setPosition(cursor.selectionStart());
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 20);
    return cursor.selectedText().simplified();
}

QJsonObject snapshotDocument(QWidget *page)
{
    const auto *pane = dynamic_cast<const MarkdownPane *>(page);
    const QString alias = page->property("tabAlias").toString();
    if (!pane) {
        const QString path = page->property("documentPath").toString();
        if (path.isEmpty())
            return {};
        QJsonObject row{{"path", path}, {"modified", false}, {"alias", alias}};
        if (const auto *office = dynamic_cast<const OfficeViewer *>(page)) {
            const auto draft = office->recoveryDraft();
            if (!draft.isEmpty()) {
                row["modified"] = true;
                row["officeDraft"] = draft;
            }
        }
        return row;
    }
    const bool modified = pane->editor->document()->isModified();
    const QString path = pane->file.path();
    const QString name = path.isEmpty() ? draftTitle(pane->editor->document()) : QFileInfo(path).fileName();
    QJsonObject row { { "path", path }, { "modified", modified }, { "alias", alias },
                      { "format", pane->previewFormat() }, { "name", name } };
    if (modified || path.isEmpty())
        row["source"] = pane->source();
    if (modified)
        row["revision"] = QString::fromLatin1(pane->file.revision().toHex());
    const QString recovered = pane->property("recoveredName").toString();
    if (!recovered.isEmpty())
        row["recoveredName"] = recovered;
    const QString transferId = page->property("transferId").toString();
    if (!transferId.isEmpty())
        row["transferId"] = transferId;
    return row;
}
}

MainWindow::MainWindow(QString profileDirectory)
    : settings(QDir(profilePath(profileDirectory)).filePath("preferences.ini"), QSettings::IniFormat),
      profile(profilePath(profileDirectory))
{
    registerOpenitFonts();
    setObjectName("openitWindow");
#ifdef Q_OS_WIN
    // Keep Windows' sizing frame and maximize/restore state with the custom Openit title bar.
    setWindowFlags(Qt::Window | Qt::CustomizeWindowHint | Qt::WindowMinMaxButtonsHint
                   | Qt::WindowSystemMenuHint);
#else
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowFlag(Qt::WindowMinMaxButtonsHint);
    setWindowFlag(Qt::WindowSystemMenuHint);
#endif
    resize(1200, 780);
    setMinimumSize(640, 450);
    setAcceptDrops(true);
    setWindowIcon(QIcon(":/openit/icon.svg"));
    viewMode = qBound(1, settings.value("view/mode", 2).toInt(), 3);
    textSize = qBound(10, settings.value("view/textSize", 16).toInt(), 32);
    verticalTabs = settings.value("view/verticalTabs", true).toBool();
    const QString savedDirection = settings.value("view/direction", "Auto").toString();
    if (savedDirection == "RTL")
        documentDirection = Qt::RightToLeft;
    else if (savedDirection == "LTR")
        documentDirection = Qt::LeftToRight;
    buildActions();
    buildContent();
    draftTimer = new QTimer(this);
    draftTimer->setSingleShot(true);
    draftTimer->setInterval(350);
    connect(draftTimer, &QTimer::timeout, this, [this] { writeRecovery(); });
    setAppearance(settings.value("appearance/theme", "system").toString());
#ifdef Q_OS_WIN
    // Qt adds a native caption when requesting minimize and maximize controls.
    // Remove that caption while leaving the native resize frame in place.
    const HWND handle = reinterpret_cast<HWND>(winId());
    const auto style = GetWindowLongPtr(handle, GWL_STYLE);
    SetWindowLongPtr(handle, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION));
    SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
#endif
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (appearance == "system")
            setAppearance(appearance);
    });
    const auto geometry = settings.value("window/geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    refreshState();
}

void MainWindow::buildActions()
{
    auto action = [this](QMenu *menu, const QString &label, QKeySequence key, auto fn) {
        auto *item = new QAction(label, this);
        item->setShortcut(key);
        menu->addAction(item);
        addAction(item);
        connect(item, &QAction::triggered, this, fn);
        return item;
    };
    auto *file = menuBar()->addMenu(tr("&File"));
    newAction = action(file, tr("&New"), QKeySequence::New, [this] { newDocument(); });
    openAction = action(file, tr("&Open…"), QKeySequence::Open, [this] { openDialog(); });
    saveAction = action(file, tr("&Save"), QKeySequence::Save, [this] { saveDocument(activeMarkdown()); });
    saveAsAction = action(file, tr("Save &as…"), QKeySequence::SaveAs, [this] {
        saveDocument(activeMarkdown(), true);
    });
    reloadAction = action(file, tr("&Reload from disk"), QKeySequence("Ctrl+R"), [this] { reloadDocument(); });
    exportAction = action(file, tr("Export standalone HTML…"), {}, [this] { exportHtml(); });
    action(file, tr("All workspace tabs…"), {}, [this] { browseAllTabs(); });
    file->addSeparator();
    closeAction = action(file, tr("&Close tab"), QKeySequence::Close, [this] { closeDocument(tabs->currentIndex()); });
    action(file, tr("Rename tab…"), QKeySequence("F2"), [this] { renameTab(tabs->currentIndex()); });
    action(file, tr("Close &all tabs"), QKeySequence("Ctrl+Shift+W"), [this] { closeAllDocuments(); });
    file->addSeparator();
    action(file, tr("E&xit"), QKeySequence::Quit, [this] { close(); });

    auto *edit = menuBar()->addMenu(tr("&Edit"));
    undoAction = action(edit, tr("&Undo"), QKeySequence::Undo, [this] {
        if (auto *pane = activeMarkdown())
            pane->editor->undo();
    });
    redoAction = action(edit, tr("&Redo"), QKeySequence::Redo, [this] {
        if (auto *pane = activeMarkdown())
            pane->editor->redo();
    });
    redoAction->setShortcuts({ QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z") });
    edit->addSeparator();
    findAction = action(edit, tr("&Find in document…"), QKeySequence("Ctrl+Shift+F"), [this] { showFind(); });
    action(edit, tr("Filter contents…"), QKeySequence::Find, [this] {
        if (auto *pane = activeMarkdown(); pane && pane->formatLabel() == "Markdown" && !readingFocus) {
            outlineAction->setChecked(true);
            settings.setValue("view/outline", true);
            changeView(viewMode);
            pane->focusOutlineFilter();
        } else {
            showFind();
        }
    });
    action(edit, tr("Find &next"), QKeySequence::FindNext, [this] { find(false); });
    action(edit, tr("Find &previous"), QKeySequence::FindPrevious, [this] { find(true); });
    auto *insert = edit->addMenu(tr("Markdown tools"));
    markdownTools.append(action(insert, tr("Insert Markdown…"), QKeySequence("Ctrl+Alt+I"), [this] {
        if (auto *pane = activeMarkdown(); pane && pane->commands)
            pane->commands->popup();
    }));
    markdownTools.append(action(insert, tr("Add table row"), {}, [this] {
        if (auto *pane = activeMarkdown(); pane && pane->commands)
            pane->commands->addTableRow();
    }));
    markdownTools.append(action(insert, tr("Add table column"), {}, [this] {
        if (auto *pane = activeMarkdown(); pane && pane->commands)
            pane->commands->addTableColumn();
    }));
    markdownTools.append(action(insert, tr("Delete current block"), {}, [this] {
        if (auto *pane = activeMarkdown(); pane && pane->commands)
            pane->commands->deleteBlock();
    }));

    auto *view = menuBar()->addMenu(tr("&View"));
    chatGptAction = action(view, tr("AI sidebar"), QKeySequence("Ctrl+Shift+J"), [this] {
        if (chatGptAction->isChecked() && readingFocus)
            setReadingFocus(false);
        updateAssistantLayout();
        updateAssistantContext();
    });
    chatGptAction->setObjectName("chatGptAction");
    chatGptAction->setCheckable(true);
    comparisonAction = action(view, tr("Two documents"), {}, [this] { chooseComparison(); });
    backAction = action(view, tr("Back"), QKeySequence("Alt+Left"), [this] { stepHistory(-1); });
    forwardAction = action(view, tr("Forward"), QKeySequence("Alt+Right"), [this] { stepHistory(1); });
    tabLayoutAction = action(view, tr("Vertical document tabs"), {}, [this](bool vertically) {
        verticalTabs = vertically;
        settings.setValue("view/verticalTabs", vertically);
        synchronizeTabs();
    });
    tabLayoutAction->setCheckable(true);
    tabLayoutAction->setChecked(verticalTabs);
    auto *tabWidth = action(view, tr("Horizontal tab width…"), {}, [this] {
        bool accepted = false;
        const int current = qBound(104, settings.value("view/horizontalTabWidth", 222).toInt(), 400);
        const int width = QInputDialog::getInt(this, tr("Horizontal tab width"), tr("Maximum width in pixels"),
                                               current, 104, 400, 10, &accepted);
        if (accepted) {
            settings.setValue("view/horizontalTabWidth", width);
            titleTabs->setTabWidthLimit(width);
        }
    });
    tabWidth->setObjectName("horizontalTabWidthAction");
    auto *modes = new QActionGroup(this);
    const QStringList modeLabels = { tr("Source"), tr("Split"), tr("Preview") };
    const QStringList modeIds = { "documentSourceMode", "documentSplitMode", "documentPreviewMode" };
    for (int i = 0; i < modeLabels.size(); ++i) {
        auto *item = action(view, modeLabels[i], QKeySequence(QString("Ctrl+%1").arg(i + 1)), [this, i] {
            changeView(i + 1);
        });
        modes->addAction(item);
        item->setObjectName(modeIds.at(i));
        modeActions[i] = item;
        item->setCheckable(true);
        item->setChecked(viewMode == i + 1);
    }
    view->addSeparator();
    focusAction = action(view, tr("Reading focus"), QKeySequence(Qt::Key_F8), [this](bool enabled) {
        setReadingFocus(enabled);
    });
    focusAction->setCheckable(true);
    outlineAction = action(view, tr("Outline"), QKeySequence("Ctrl+Shift+O"), [this](bool shown) {
        settings.setValue("view/outline", shown);
        changeView(viewMode);
    });
    outlineAction->setCheckable(true);
    outlineAction->setChecked(settings.value("view/outline", false).toBool());
    wrapAction = action(view, tr("Wrap source lines"), {}, [this](bool enabled) {
        settings.setValue("view/wrap", enabled);
        for (int i = 0; i < tabs->count(); ++i)
            if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
                pane->setWrap(enabled);
    });
    wrapAction->setCheckable(true);
    wrapAction->setChecked(settings.value("view/wrap", true).toBool());
    syncAction = action(view, tr("Synchronize scrolling"), {}, [this](bool enabled) {
        settings.setValue("view/sync", enabled);
        for (int i = 0; i < tabs->count(); ++i)
            if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
                pane->setSyncScroll(enabled);
    });
    syncAction->setCheckable(true);
    syncAction->setChecked(settings.value("view/sync", false).toBool());
    tasksAction = action(view, tr("Edit in preview"), QKeySequence("Ctrl+E"), [this](bool enabled) {
        settings.setValue("view/tasks", enabled);
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i))) {
                pane->setTasksEnabled(enabled);
                pane->readingGuide->setActive(!enabled);
            }
        }
    });
    tasksAction->setCheckable(true);
    tasksAction->setObjectName("editPreview");
    tasksAction->setChecked(settings.value("view/tasks", false).toBool());
    previewFormatAction = action(view, tr("Preview format…"), QKeySequence("Ctrl+Shift+L"),
        [this] { choosePreviewFormat(); });
    lineGuideAction = action(view, tr("Next-line guide"), {}, [this](bool enabled) {
        settings.setValue("reading/lineGuide", enabled);
        for (int i = 0; i < tabs->count(); ++i)
            if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
                pane->readingGuide->setGuideEnabled(enabled);
    });
    lineGuideAction->setCheckable(true);
    lineGuideAction->setChecked(settings.value("reading/lineGuide", false).toBool());
    bookmarksAction = action(view, tr("Line bookmarks"), QKeySequence("Ctrl+Shift+B"), [this] {
        if (auto *pane = activeMarkdown())
            pane->readingGuide->showBookmarksMenu();
    });
    auto *directionMenu = view->addMenu(tr("Text direction"));
    auto *directions = new QActionGroup(this);
    const QList<Qt::LayoutDirection> choices = { Qt::LayoutDirectionAuto, Qt::LeftToRight, Qt::RightToLeft };
    const QStringList directionLabels = { tr("Auto"), tr("LTR"), tr("RTL") };
    const QStringList directionValues = { "Auto", "LTR", "RTL" };
    QList<QAction *> directionActions;
    for (int i = 0; i < choices.size(); ++i) {
        const auto choice = choices.at(i);
        const auto value = directionValues.at(i);
        auto *item = action(directionMenu, directionLabels.at(i), {}, [this, choice, value] {
            documentDirection = choice;
            settings.setValue("view/direction", value);
            for (int index = 0; index < tabs->count(); ++index)
                if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(index)))
                    pane->setDirection(choice);
        });
        directions->addAction(item);
        directionActions.append(item);
        item->setCheckable(true);
        item->setChecked(choice == documentDirection);
    }
    auto *themeMenu = view->addMenu(tr("Appearance"));
    auto *themes = new QActionGroup(this);
    const QStringList values = { "system", "light", "dark" };
    const QStringList labels = { tr("System"), tr("Light"), tr("Dark") };
    QList<QAction *> themeActions;
    for (int i = 0; i < values.size(); ++i) {
        const auto value = values.at(i);
        auto *item = action(themeMenu, labels.at(i), {}, [this, value] { setAppearance(value); });
        item->setObjectName("appearance-" + value);
        item->setCheckable(true);
        themes->addAction(item);
        themeActions.append(item);
    }
    themeMenu->addSeparator();
    auto *appearanceAction = action(themeMenu, tr("Customize appearance…"), {}, [this] { openAppearance(); });
    auto *help = menuBar()->addMenu(tr("&Help"));
    action(help, tr("&About Openit"), {}, [this] { showAbout(); });
    action(help, tr("Native releases"), {}, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/Amir3M/OPENiT/releases?q=Native")));
    });
    auto *locale = help->addMenu(tr("Interface language"));
    auto *languages = new QActionGroup(this);
    const QString selectedLanguage = settings.value("interface/language", "en").toString();
    for (const auto &choice : { qMakePair(QStringLiteral("en"), tr("English")),
                                qMakePair(QStringLiteral("fa"), tr("Persian")) }) {
        auto *item = action(locale, choice.second, {}, [this, code = choice.first] {
            settings.setValue("interface/language", code);
            settings.sync();
            statusBar()->showMessage(tr("The interface language changes the next time Openit opens."), 5500);
        });
        languages->addAction(item);
        item->setCheckable(true);
        item->setChecked(choice.first == selectedLanguage);
    }
    auto *decrease = action(view, tr("Decrease text size"), QKeySequence("Ctrl+-"), [this] { changeTextSize(-1); });
    auto *increase = action(view, tr("Increase text size"), QKeySequence("Ctrl++"), [this] { changeTextSize(1); });

    tools = new DocumentToolbar(this);
    tools->setAccessibleName(tr("Document tools"));
    const auto addTool = [this](QAction *command, const QString &symbol, bool label = false) {
        command->setProperty("toolbarIcon", symbol);
        command->setToolTip(command->text().remove(u'&'));
        return tools->addCommand(command, label);
    };
    addTool(outlineAction, "toc");
    tools->addSeparator();
    addTool(openAction, "open")->setObjectName("openButton");
    addTool(saveAction, "save");
    addTool(newAction, "saveAs");
    addTool(reloadAction, "reload");
    addTool(undoAction, "undo");
    tools->addSeparator();
    addTool(modeActions[0], "code", true);
    addTool(modeActions[1], "columns", true);
    addTool(modeActions[2], "eye", true);
    tools->addSeparator();
    addTool(tasksAction, "taskOn", true);
    addTool(wrapAction, "wrap");
    addTool(previewFormatAction, "fileCode");
    tools->addSeparator();
    addTool(directionActions[0], "globe", true);
    addTool(directionActions[1], "ltr", true);
    addTool(directionActions[2], "rtl", true);
    tools->addSeparator();
    addTool(decrease, "minus");
    textSizeLabel = new QLabel(QString::number(textSize), tools);
    textSizeLabel->setAlignment(Qt::AlignCenter);
    textSizeLabel->setMinimumWidth(19);
    tools->addAccessory(textSizeLabel);
    addTool(increase, "plus");
    tools->addSeparator();
    addTool(appearanceAction, "appearance");
    addTool(themeActions[1], "sun");
    addTool(themeActions[2], "moon");
    addTool(syncAction, "sync");
    addTool(lineGuideAction, "lineGuide");
    addTool(bookmarksAction, "bookmark");
    addTool(focusAction, "eye");
    addTool(findAction, "search");
    addTool(comparisonAction, "documents");
    tools->addSeparator();
    addTool(backAction, "back");
    addTool(forwardAction, "forward");
    tabLayoutAction->setProperty("toolbarIcon", "tabsVertical");

    workspaceSelector = new WorkspaceSelector(settings, this);
    workspaceSelector->moveActiveTab = [this](const QString &target) { return moveActiveTab(target); };
    workspaceSelector->browseAllTabs = [this] { browseAllTabs(); };
    workspaceSelector->prepareSwitch = [this](const QString &) {
        return saveAssistantHistory() && writeRecovery();
    };
    workspaceSelector->switched = [this] {
        syncAssistantHistoryScope();
        draftTimer->stop();
        restoring = true;
        while (tabs->count()) {
            auto *tab = tabs->widget(0);
            tabs->removeTab(0);
            delete tab;
        }
        restoring = false;
        recoveryWritable = true;
        delete comparison;
        comparison = nullptr;
        restoreSession();
        refreshState();
    };
}

void MainWindow::buildContent()
{
    auto *shell = new QWidget(this);
    auto *stack = new QVBoxLayout(shell);
    stack->setContentsMargins(0, 0, 0, 0);
    stack->setSpacing(0);
    titleBar = new OpenitTitleBar(shell);
    auto *appMenu = new QMenu(titleBar);
    for (auto *menuAction : menuBar()->actions())
        if (menuAction->menu())
            appMenu->addMenu(menuAction->menu());
    menuBar()->hide();
    titleBar->setApplicationMenu(appMenu);
    titleBar->setTabLayoutAction(tabLayoutAction);
    auto *workspaceControls = new QWidget(titleBar);
    auto *workspaceControlsRow = new QHBoxLayout(workspaceControls);
    workspaceControlsRow->setContentsMargins(0, 0, 0, 0);
    workspaceControlsRow->setSpacing(5);
    auto *assistantButton = new QToolButton(workspaceControls);
    assistantButton->setObjectName("chatGptButton");
    assistantButton->setAccessibleName(tr("AI sidebar"));
    assistantButton->setFocusPolicy(Qt::StrongFocus);
    assistantButton->setIconSize(QSize(19, 19));
    assistantButton->setFixedSize(33, 32);
    chatGptAction->setProperty("toolbarIcon", QStringLiteral("sparkles"));
    assistantButton->setDefaultAction(chatGptAction);
    workspaceControlsRow->addWidget(assistantButton, 0, Qt::AlignVCenter);
    workspaceControlsRow->addWidget(workspaceSelector, 0, Qt::AlignVCenter);
    workspaceControls->setFocusProxy(assistantButton);
    titleBar->setWorkspaceWidget(workspaceControls);
    auto *horizontalDocuments = new QWidget(titleBar);
    horizontalDocuments->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *tabRow = new QHBoxLayout(horizontalDocuments);
    tabRow->setContentsMargins(2, 0, 0, 0);
    tabRow->setSpacing(4);
    titleTabs = new HorizontalTabs(horizontalDocuments);
    titleTabs->setTabWidthLimit(settings.value("view/horizontalTabWidth", 222).toInt());
    tabRow->addWidget(titleTabs, 1, Qt::AlignVCenter);
    const auto tabButton = [&](const QString &name, const QString &symbol) {
        auto *button = new QToolButton(horizontalDocuments);
        button->setObjectName("horizontalTabAuxiliary");
        button->setAccessibleName(name);
        button->setToolTip(name);
        button->setIconSize(QSize(16, 16));
        button->setFixedSize(28, 29);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setProperty("themeIcon", symbol);
        tabRow->addWidget(button, 0, Qt::AlignVCenter);
        return button;
    };
    connect(tabButton(tr("New tab"), "plus"), &QToolButton::clicked, newAction, &QAction::trigger);
    connect(tabButton(tr("All workspace tabs…"), "more"), &QToolButton::clicked, this, &MainWindow::browseAllTabs);
    titleBar->setDocumentTabs(horizontalDocuments);
    stack->addWidget(titleBar);
    auto *body = new QWidget(shell);
    auto *column = new QVBoxLayout(body);
    column->setContentsMargins(10, 0, 10, 0);
    column->setSpacing(5);
    tools->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    column->addWidget(tools);
    stack->addWidget(body, 1);
    leaveFocus = new QPushButton(tr("Leave focus"), body);
    leaveFocus->setAccessibleDescription(tr("Press Escape to show the toolbar and tabs"));
    leaveFocus->hide();
    connect(leaveFocus, &QPushButton::clicked, this, [this] { setReadingFocus(false); });
    column->addWidget(leaveFocus, 0, Qt::AlignRight);
    findBar = new QFrame(body);
    findBar->setObjectName("findBar");
    auto *findRow = new QHBoxLayout(findBar);
    findRow->setContentsMargins(10, 4, 10, 4);
    findInput = new QLineEdit(findBar);
    findInput->setObjectName("findInput");
    findInput->setAccessibleName(tr("Find text"));
    findInput->setPlaceholderText(tr("Find in document"));
    findInput->setClearButtonEnabled(true);
    findRow->addWidget(findInput, 1);
    findCount = new QLabel(findBar);
    findCount->setObjectName("findCount");
    findRow->addWidget(findCount);
    auto *previous = new QPushButton(tr("Previous"), findBar);
    auto *next = new QPushButton(tr("Next"), findBar);
    auto *hide = new QPushButton(tr("Close"), findBar);
    findRow->addWidget(previous);
    findRow->addWidget(next);
    findRow->addWidget(hide);
    connect(previous, &QPushButton::clicked, this, [this] { find(true); });
    connect(next, &QPushButton::clicked, this, [this] { find(false); });
    const auto hideFind = [this] {
        findBar->hide();
        escapeShortcut->setEnabled(readingFocus);
        if (auto *pane = activeMarkdown()) {
            pane->clearFind();
            (viewMode == 3 ? static_cast<QWidget *>(pane->preview) : pane->editor)->setFocus();
        }
    };
    connect(hide, &QPushButton::clicked, this, hideFind);
    escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escapeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    escapeShortcut->setEnabled(false);
    connect(escapeShortcut, &QShortcut::activated, this, [this, hideFind] {
        if (findBar->isVisible())
            hideFind();
        else if (readingFocus)
            setReadingFocus(false);
    });
    connect(findInput, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(findInput, &QLineEdit::textChanged, this, [this] { find(false); });
    findBar->hide();
    column->addWidget(findBar);

    assistantColumns = new QSplitter(Qt::Horizontal, body);
    assistantColumns->setObjectName("assistantColumns");
    assistantColumns->setChildrenCollapsible(false);
    assistantColumns->setHandleWidth(8);
    auto *island = new QFrame(assistantColumns);
    documentIsland = island;
    island->setObjectName("workspaceIsland");
    auto *islandRow = new QHBoxLayout(island);
    islandRow->setContentsMargins(2, 2, 2, 2);
    islandRow->setSpacing(1);
    documentColumns = new QSplitter(Qt::Horizontal, island);
    documentColumns->setObjectName("documentColumns");
    documentColumns->setChildrenCollapsible(false);
    documentColumns->setHandleWidth(7);
    islandRow->addWidget(documentColumns);
    workspaceViews = new QSplitter(Qt::Horizontal, documentColumns);
    workspaceViews->setChildrenCollapsible(false);
    workspaceViews->setHandleWidth(3);
    pages = new QStackedWidget(workspaceViews);
    workspaceViews->addWidget(pages);
    auto *empty = new QScrollArea(pages);
    empty->setObjectName("welcomePage");
    empty->setFrameShape(QFrame::NoFrame);
    empty->setWidgetResizable(true);
    empty->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *canvas = new QWidget;
    canvas->setObjectName("welcomeCanvas");
    auto *canvasLayout = new QVBoxLayout(canvas);
    canvasLayout->setContentsMargins(16, 22, 16, 22);
    canvasLayout->setSizeConstraint(QLayout::SetMinimumSize);
    canvasLayout->addStretch();
    auto *center = new QHBoxLayout;
    canvasLayout->addLayout(center);
    canvasLayout->addStretch();
    auto *panel = new QWidget(canvas);
    panel->setMaximumWidth(470);
    center->addStretch();
    center->addWidget(panel, 12);
    center->addStretch();
    auto *welcome = new QVBoxLayout(panel);
    welcome->setContentsMargins(0, 0, 0, 0);
    welcome->setSpacing(0);
    auto *logo = new OpenitLogo(QSize(192, 68), panel);
    logo->setObjectName("welcomeLogo");
    welcome->addWidget(logo, 0, Qt::AlignHCenter);
    welcome->addSpacing(16);
    auto *title = new QLabel(tr("No document open"), panel);
    title->setObjectName("emptyTitle");
    title->setAlignment(Qt::AlignCenter);
    title->setWordWrap(true);
    welcome->addWidget(title);
    welcome->addSpacing(6);
    auto *hint = new QLabel(tr("Open a document or drop a file here."), panel);
    hint->setObjectName("emptyHint");
    hint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    welcome->addWidget(hint);
    welcome->addSpacing(18);
    auto *browse = new QPushButton(tr("Open file…"), panel);
    browse->setObjectName("homeOpen");
    connect(browse, &QPushButton::clicked, this, &MainWindow::openDialog);
    auto *sample = new QPushButton(tr("Load sample document"), panel);
    sample->setObjectName("homeSample");
    connect(sample, &QPushButton::clicked, this, &MainWindow::openSample);
    auto *welcomeActions = new QHBoxLayout();
    welcomeActions->setSpacing(8);
    welcomeActions->addStretch();
    welcomeActions->addWidget(browse);
    welcomeActions->addWidget(sample);
    welcomeActions->addStretch();
    welcome->addLayout(welcomeActions);
    recentFiles = new QWidget(panel);
    auto *recentsLayout = new QVBoxLayout(recentFiles);
    recentsLayout->setContentsMargins(0, 26, 0, 0);
    recentsLayout->setSpacing(9);
    auto *recentHeading = new QLabel(tr("Recent files"), recentFiles);
    recentHeading->setObjectName("recentHeading");
    recentsLayout->addWidget(recentHeading);
    recentCards = new QVBoxLayout;
    recentCards->setSpacing(7);
    recentsLayout->addLayout(recentCards);
    welcome->addWidget(recentFiles);
    refreshRecent();
    empty->setWidget(canvas);
    pages->addWidget(empty);

    tabs = new QTabWidget(pages);
    tabs->setObjectName("documentTabs");
    tabs->setTabsClosable(true);
    tabs->setMovable(true);
    tabs->setElideMode(Qt::ElideRight);
    tabs->setUsesScrollButtons(true);
    tabs->tabBar()->hide();
    documentRail = new DocumentRail(tabs, newAction, documentColumns);
    documentRail->closeTab = [this](int index) { closeDocument(index); };
    documentRail->renameTab = [this](int index) { renameTab(index); };
    documentColumns->insertWidget(0, documentRail);
    documentColumns->addWidget(workspaceViews);
    documentColumns->setStretchFactor(0, 0);
    documentColumns->setStretchFactor(1, 1);
    documentColumns->handle(1)->setToolTip(tr("Drag to resize document tabs"));
    documentColumns->handle(1)->setAccessibleName(tr("Resize document tabs"));
    connect(documentColumns, &QSplitter::splitterMoved, this, [this] {
        if (documentRail->isVisible())
            settings.setValue("view/documentRailWidth", documentRail->width());
    });
    QTimer::singleShot(0, this, &MainWindow::restoreDocumentRailWidth);
    connect(tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeDocument(index); });
    connect(tabs, &QTabWidget::currentChanged, this, [this] {
        refreshState();
        synchronizeTabs();
        queueRecovery();
    });
    connect(titleTabs, &QTabBar::currentChanged, tabs, &QTabWidget::setCurrentIndex);
    connect(titleTabs, &QTabBar::tabCloseRequested, this, [this](int index) { closeDocument(index); });
    connect(titleTabs, &QTabBar::tabBarDoubleClicked, this, [this](int index) { renameTab(index); });
    connect(titleTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        const QSignalBlocker changing(tabs);
        tabs->tabBar()->moveTab(from, to);
        synchronizeTabs();
        refreshState();
        queueRecovery();
    });
    pages->addWidget(tabs);
    assistantColumns->addWidget(island);
    buildAssistant(assistantColumns);
    assistantColumns->addWidget(chatGptSidebar);
    assistantColumns->setStretchFactor(0, 1);
    assistantColumns->setStretchFactor(1, 0);
    auto *assistantGrip = assistantColumns->handle(1);
    assistantGrip->setToolTip(tr("Drag to resize the AI sidebar"));
    assistantGrip->setAccessibleName(tr("Resize the AI sidebar"));
    connect(assistantColumns, &QSplitter::splitterMoved, this, [this] {
        if (documentIsland->isVisible() && chatGptSidebar->isVisible())
            settings.setValue("assistant/sidebarWidth", chatGptSidebar->width());
    });
    column->addWidget(assistantColumns, 1);
    setCentralWidget(shell);

    auto *bar = statusBar();
    bar->setObjectName("openitStatus");
    bar->setSizeGripEnabled(false);
    auto *statusInset = new QWidget(bar);
    auto *statusFrameLayout = new QHBoxLayout(statusInset);
    // QStatusBar supplies 2px at the leading edge and 3px/2px vertically.
    statusFrameLayout->setContentsMargins(8, 1, 10, 7);
    auto *statusIsland = new QFrame(statusInset);
    statusIsland->setObjectName("statusIsland");
    statusIsland->setFixedHeight(28);
    statusFrameLayout->addWidget(statusIsland);
    auto *statusRow = new QHBoxLayout(statusIsland);
    statusRow->setContentsMargins(12, 0, 12, 0);
    statusRow->setSpacing(12);

    statusFile = new ElidingLabel(statusIsland);
    statusFile->setObjectName("statusFile");
    statusFile->setTextFormat(Qt::PlainText);
    statusFile->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    statusFile->setMinimumWidth(36);
    statusFile->setMaximumWidth(260);
    statusRow->addWidget(statusFile);

    const auto separator = [](QWidget *parent) {
        auto *line = new QFrame(parent);
        line->setObjectName("statusSeparator");
        line->setFixedSize(1, 12);
        return line;
    };
    const auto group = [statusIsland, statusRow](const char *name) {
        auto *widget = new QWidget(statusIsland);
        widget->setObjectName(QString::fromLatin1(name));
        auto *layout = new QHBoxLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);
        statusRow->addWidget(widget);
        return layout;
    };
    const QFont mono = openitFixedFont();
    auto *details = group("statusTextDetails");
    details->addWidget(separator(details->parentWidget()), 0, Qt::AlignVCenter);
    positionLabel = new QLabel(details->parentWidget());
    positionLabel->setObjectName("cursorPosition");
    positionLabel->setFont(mono);
    details->addWidget(positionLabel);
    auto *counts = group("statusWordDetails");
    counts->addWidget(separator(counts->parentWidget()), 0, Qt::AlignVCenter);
    statusCount = new QLabel(counts->parentWidget());
    statusCount->setObjectName("statusCount");
    statusCount->setFont(mono);
    counts->addWidget(statusCount);

    auto *tasks = group("statusTaskDetails");
    tasks->addWidget(separator(tasks->parentWidget()), 0, Qt::AlignVCenter);
    statusTaskCount = new QLabel(tasks->parentWidget());
    statusTaskCount->setObjectName("statusTaskCount");
    statusTaskCount->setFont(mono);
    tasks->addWidget(statusTaskCount);
    tasks->parentWidget()->hide();
    statusRow->addStretch(1);

    formatLabel = new QLabel(statusIsland);
    formatLabel->setObjectName("documentFormat");
    formatLabel->setFont(mono);
    statusRow->addWidget(formatLabel);
    statusRow->addWidget(separator(statusIsland), 0, Qt::AlignVCenter);
    auto *language = new QWidget(statusIsland);
    auto *languageRow = new QHBoxLayout(language);
    languageRow->setContentsMargins(0, 0, 0, 0);
    languageRow->setSpacing(5);
    statusGlobe = new QLabel(language);
    statusGlobe->setFixedSize(12, 12);
    languageRow->addWidget(statusGlobe);
    statusLanguage = new QLabel(QStringLiteral("en"), language);
    statusLanguage->setObjectName("statusLanguage");
    languageRow->addWidget(statusLanguage);
    statusRow->addWidget(language);
    auto *timing = group("statusRenderDetails");
    timing->addWidget(separator(timing->parentWidget()), 0, Qt::AlignVCenter);
    statusTiming = new QLabel(timing->parentWidget());
    statusTiming->setObjectName("statusRenderTime");
    statusTiming->setFont(mono);
    timing->addWidget(statusTiming);
    timing->parentWidget()->hide();
    bar->addPermanentWidget(statusInset, 1);
    connect(bar, &QStatusBar::messageChanged, statusFile, [this](const QString &message) {
        const QString label = message.isEmpty() ? statusFile->property("documentLabel").toString() : message;
        statusFile->setText(label);
        statusFile->setToolTip(label);
        updateStatusLayout();
    });
    synchronizeTabs();
}

MarkdownPane *MainWindow::activeMarkdown() const
{
    return dynamic_cast<MarkdownPane *>(tabs->currentWidget());
}

QString MainWindow::displayName(const MarkdownPane *pane) const
{
    const QString alias = pane->property("tabAlias").toString();
    if (!alias.isEmpty())
        return alias;
    const QString recovered = pane->property("recoveredName").toString();
    if (!recovered.isEmpty())
        return recovered;
    if (!pane->file.path().isEmpty())
        return QFileInfo(pane->file.path()).fileName();
    const auto title = draftTitle(pane->editor->document());
    return title.isEmpty() ? tr("New document") : title;
}

void MainWindow::openDialog()
{
    QFileDialog dialog(this, tr("Open documents"));
    dialog.setOptions(QFileDialog::DontUseNativeDialog | QFileDialog::HideNameFilterDetails);
    dialog.setFileMode(QFileDialog::ExistingFiles);
    dialog.setNameFilters({ documentFilter(), markdownFilter(), tr("Text and source files (%1)").arg(sourcePatterns()),
                           tr("PDF (*.pdf)"), tr("Office documents (%1)").arg(officeDocumentPatterns()), tr("All files (*)") });
    if (dialog.exec() == QDialog::Accepted)
        for (const auto &path : dialog.selectedFiles())
            openDocument(path);
}

bool MainWindow::openDocument(const QString &selected)
{
    QString path = canonicalPath(selected);
    if (QFileInfo(path).isDir()) {
        const QDir folder(path);
        const auto readmes = folder.entryList({ "README.md", "README.markdown", "README" }, QDir::Files,
                                              QDir::Name | QDir::IgnoreCase);
        if (readmes.isEmpty()) {
            deferMessage(tr("This folder has no README document."));
            return false;
        }
        path = folder.absoluteFilePath(readmes.first());
    }
    for (int i = 0; i < tabs->count(); ++i) {
        const auto *document = tabs->widget(i);
        const auto *pane = dynamic_cast<const MarkdownPane *>(document);
        if (samePath(pane ? pane->file.path() : document->property("documentPath").toString(), path)) {
            tabs->setCurrentIndex(i);
            recordRecent(path);
            return true;
        }
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "pdf" || isOfficeDocumentSuffix(suffix)) {
        if (!openFileViewer(path))
            return false;
        recordRecent(path);
        return true;
    }
    auto *pane = new MarkdownPane(tabs);
    QString error;
    if (!pane->file.load(path, &error)) {
        delete pane;
        deferMessage(error);
        return false;
    }
    pane->setFileType(textFileType(QFileInfo(path)));
    insertPane(pane, pane->file.source(), false);
    recordRecent(path);
    return true;
}

bool MainWindow::openFileViewer(const QString &path, const QString &alias, const QJsonObject &draft)
{
    QString error;
    QWidget *document = QFileInfo(path).suffix().compare("pdf", Qt::CaseInsensitive) == 0
        ? static_cast<QWidget *>(new PdfViewer(path, &error, tabs))
        : static_cast<QWidget *>(new OfficeViewer(path, &error, tabs, draft));
    if (!error.isEmpty()) {
        delete document;
        deferMessage(error);
        return false;
    }
    document->setProperty("documentPath", path);
    document->setProperty("tabAlias", alias);
    const int index = tabs->addTab(document, alias.isEmpty() ? QFileInfo(path).fileName() : alias);
    tabs->setTabToolTip(index, QDir::toNativeSeparators(path));
    tabs->setCurrentIndex(index);
    refreshState();
    queueRecovery();
    return true;
}

void MainWindow::newDocument()
{
    auto *pane = new MarkdownPane(tabs);
    insertPane(pane, {}, false);
    pane->editor->setFocus();
}

void MainWindow::insertPane(MarkdownPane *pane, const QString &source, bool modified)
{
    pane->renderFinished = [this, pane] {
        if (pane == activeMarkdown())
            updateRenderStatus();
    };
    pane->setDirection(documentDirection);
    applyPaneAppearance(pane);
    pane->setWrap(wrapAction->isChecked());
    pane->setTasksEnabled(tasksAction->isChecked());
    pane->setSyncScroll(syncAction->isChecked());
    pane->setView(readingFocus ? 3 : viewMode, !readingFocus && outlineAction->isChecked());
    pane->setOutlineWidth(settings.value("view/contentsWidth", 210).toInt());
    pane->outlineResized = [this, pane](int width) {
        settings.setValue("view/contentsWidth", width);
        for (int index = 0; index < tabs->count(); ++index) {
            auto *other = dynamic_cast<MarkdownPane *>(tabs->widget(index));
            if (other && other != pane)
                other->setOutlineWidth(width);
        }
    };
    pane->setSource(source, modified);
    pane->previewRejected = [this](const QString &message) { deferMessage(message); };
    if (!pane->file.path().isEmpty()) {
        pane->setProperty("historyPaths", QStringList{ pane->file.path() });
        pane->setProperty("historyIndex", 0);
    }
    pane->readingMarks = new ReadingMarks(pane->preview, settings);
    pane->readingMarks->setPath(pane->file.path());
    pane->readingGuide = new ReadingGuide(pane->preview, settings);
    pane->readingGuide->setPath(pane->file.path());
    pane->readingGuide->setGuideEnabled(lineGuideAction->isChecked());
    pane->readingGuide->setActive(!tasksAction->isChecked());
    pane->changed = [this, pane] {
        updateTab(pane);
        refreshState();
        queueRecovery();
    };
    pane->openLink = [this, pane](const QUrl &link) {
        if (link.isLocalFile()) {
            const QFileInfo target(link.toLocalFile());
            const QString suffix = target.suffix().toLower();
            if (suffix == "pdf" || isOfficeDocumentSuffix(suffix) || target.isDir()) {
                openDocument(target.absoluteFilePath());
            } else if (target.isFile()) {
                loadLinkedDocument(pane, target.absoluteFilePath(), link.fragment());
            } else {
                deferMessage(tr("This local link does not point to a supported document."));
            }
        } else if (QStringList({ "https", "http", "mailto" }).contains(link.scheme())) {
            QDesktopServices::openUrl(link);
        }
    };
    connect(pane->editor, &QPlainTextEdit::cursorPositionChanged, this, &MainWindow::refreshState);
    watchAssistantSelection(pane);
    connect(static_cast<MarkdownEditor *>(pane->editor), &MarkdownEditor::clipboardImagesSkipped, this,
            [this](int count) {
        deferMessage(tr("Clipboard image data was unavailable for %n image(s).", nullptr, count));
    });
    connect(pane->editor->document(), &QTextDocument::modificationChanged, this, [this, pane] {
        updateTab(pane);
        queueRecovery();
    });
    connect(pane->editor, &QPlainTextEdit::undoAvailable, this, [this](bool) { refreshState(); });
    connect(pane->editor, &QPlainTextEdit::redoAvailable, this, [this](bool) { refreshState(); });
    tabs->setCurrentIndex(tabs->addTab(pane, displayName(pane)));
    pane->setSplitPosition(settings.value("view/split", 500).toInt());
    updateTab(pane);
    refreshState();
    queueRecovery();
}

bool MainWindow::saveDocument(MarkdownPane *pane, bool saveAs)
{
    if (!pane)
        return false;
    QString path = pane->file.path();
    if (path.isEmpty() || saveAs) {
        const QString suggestion = path.isEmpty() ? QStringLiteral("Untitled.md") : path;
        QFileDialog dialog(this, tr("Save document"));
        dialog.setOptions(QFileDialog::DontUseNativeDialog | QFileDialog::HideNameFilterDetails);
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setFileMode(QFileDialog::AnyFile);
        const QString suffix = QFileInfo(suggestion).suffix();
        dialog.setNameFilters({ markdownFilter(), tr("Text and source files (%1)").arg(sourcePatterns()), tr("All files (*)") });
        dialog.setDefaultSuffix(suffix.isEmpty() ? QStringLiteral("md") : suffix);
        dialog.selectFile(suggestion);
        if (dialog.exec() != QDialog::Accepted)
            return false;
        path = canonicalPath(dialog.selectedFiles().first());
        const QString targetSuffix = QFileInfo(path).suffix().toLower();
        if (targetSuffix == "pdf" || isOfficeDocumentSuffix(targetSuffix)) {
            deferMessage(tr("Choose a text file extension for this document."));
            return false;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            const auto *other = dynamic_cast<MarkdownPane *>(tabs->widget(i));
            if (other && other != pane && samePath(other->file.path(), path)) {
                deferMessage(tr("That file is already open in another tab."));
                return false;
            }
        }
    }
    QString error;
    if (!pane->file.save(path, pane->source(), &error)) {
        QMessageBox box(QMessageBox::Warning, tr("Could not save document"), error,
                        QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        auto *copy = box.addButton(tr("Save a copy…"), QMessageBox::ActionRole);
        box.exec();
        if (box.clickedButton() == copy) {
            if (!saveAs)
                return saveDocument(pane, true);
            deferMessage(tr("Choose a different file when saving a copy."));
        }
        return false;
    }
    pane->setProperty("recoveredName", {});
    auto history = pane->property("historyPaths").toStringList();
    const int historyIndex = pane->property("historyIndex").toInt();
    if (history.isEmpty())
        history.append(path);
    else if (historyIndex >= 0 && historyIndex < history.size())
        history[historyIndex] = path;
    pane->setProperty("historyPaths", history);
    pane->setFileType(textFileType(QFileInfo(path)));
    pane->readingMarks->setPath(pane->file.path());
    pane->readingGuide->setPath(pane->file.path());
    pane->editor->document()->setModified(false);
    pane->rebuild();
    updateTab(pane);
    refreshState();
    writeRecovery();
    statusBar()->showMessage(tr("Saved %1").arg(QDir::toNativeSeparators(path)), 3500);
    return true;
}

void MainWindow::reloadDocument()
{
    auto *pane = activeMarkdown();
    if (!pane || pane->file.path().isEmpty() || !confirmClose(pane))
        return;
    QString error;
    if (!pane->file.load(pane->file.path(), &error)) {
        deferMessage(error);
        return;
    }
    pane->setSource(pane->file.source(), false);
    refreshState();
}

bool MainWindow::confirmClose(QWidget *page)
{
    if (auto *office = dynamic_cast<OfficeViewer *>(page))
        return office->confirmClose();
    auto *pane = dynamic_cast<MarkdownPane *>(page);
    if (!pane || !pane->editor->document()->isModified())
        return true;
    const auto picked = QMessageBox::warning(this, tr("Unsaved changes"),
        tr("Save changes to %1?").arg(displayName(pane)), QMessageBox::Save | QMessageBox::Discard
        | QMessageBox::Cancel, QMessageBox::Save);
    return picked == QMessageBox::Discard || (picked == QMessageBox::Save && saveDocument(pane));
}

bool MainWindow::closeDocument(int index)
{
    auto *widget = tabs->widget(index);
    auto *pane = dynamic_cast<MarkdownPane *>(widget);
    if (!widget || !confirmClose(widget))
        return false;
    if (pane && viewMode == 2)
        settings.setValue("view/split", pane->splitPosition());
    tabs->removeTab(index);
    delete widget;
    synchronizeTabs();
    refreshState();
    writeRecovery();
    return true;
}

bool MainWindow::closeAllDocuments()
{
    while (tabs->count() > 0) {
        if (!closeDocument(tabs->count() - 1))
            return false;
    }
    return true;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!saveAssistantHistory() && QMessageBox::warning(this, tr("Chat history"),
            tr("Your latest chat could not be saved. Close Openit anyway?"),
            QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Close) {
        event->ignore();
        return;
    }
    if (!writeRecovery() && QMessageBox::warning(this, tr("Workspace recovery"),
            tr("OPENiT could not save the current tabs and drafts. Close anyway?"),
            QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Close) {
        event->ignore();
        return;
    }
    if (auto *pane = activeMarkdown(); pane && viewMode == 2)
        settings.setValue("view/split", pane->splitPosition());
    settings.setValue("window/geometry", saveGeometry());
    settings.sync();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    const auto urls = event->mimeData()->urls();
    if (std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) { return url.isLocalFile(); }))
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    for (const auto &url : event->mimeData()->urls())
        if (url.isLocalFile())
            openDocument(url.toLocalFile());
    event->acceptProposedAction();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (workspaceSelector)
        workspaceSelector->setTitleWidth(width() < 850 ? 146 : 250);
    if (statusFile)
        updateStatusLayout();
    updateAssistantLayout();
    restoreDocumentRailWidth();
}

void MainWindow::updateAssistantLayout()
{
    if (!assistantColumns || !chatGptSidebar)
        return;

    const bool shown = chatGptAction->isChecked() && !readingFocus;
    const int available = assistantColumns->width() - assistantColumns->handleWidth();
    const int minimumSidebar = chatGptSidebar->minimumWidth();
    const int documentRoom = qMax(380, documentIsland->minimumSizeHint().width());
    const int maximumSidebar = qMin(700, available - documentRoom);
    const bool split = width() >= 900 && maximumSidebar >= minimumSidebar;
    documentIsland->setVisible(!shown || split);
    chatGptSidebar->setMaximumWidth(split ? maximumSidebar : QWIDGETSIZE_MAX);
    chatGptSidebar->setVisible(shown);
    if (shown && split) {
        const int preferred = settings.value("assistant/sidebarWidth", 390).toInt();
        const int target = qBound(minimumSidebar, preferred, maximumSidebar);
        if (target != chatGptSidebar->width())
            assistantColumns->setSizes({ available - target, target });
    }
}

#ifdef Q_OS_WIN
bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    const auto *event = static_cast<const MSG *>(message);
    if (eventType == "windows_generic_MSG" && event && result && event->message == WM_NCHITTEST
        && !IsZoomed(event->hwnd) && !isFullScreen()) {
        RECT client {};
        POINT origin {};
        GetClientRect(event->hwnd, &client);
        ClientToScreen(event->hwnd, &origin);
        // Make the visible edge grabbable as well as Windows' invisible sizing border.
        const int grip = MulDiv(5, GetDpiForWindow(event->hwnd), USER_DEFAULT_SCREEN_DPI);
        const int x = GET_X_LPARAM(event->lParam) - origin.x;
        const int y = GET_Y_LPARAM(event->lParam) - origin.y;
        if (x >= 0 && x < client.right && y >= 0 && y < client.bottom) {
            const bool left = x < grip;
            const bool right = x >= client.right - grip;
            if (y < grip)
                *result = left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            else if (y >= client.bottom - grip)
                *result = left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            else if (left)
                *result = HTLEFT;
            else if (right)
                *result = HTRIGHT;
            else
                return QMainWindow::nativeEvent(eventType, message, result);
            return true;
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

void MainWindow::updateTab(MarkdownPane *pane)
{
    const int index = tabs->indexOf(pane);
    if (index < 0)
        return;
    const QString mark = pane->editor->document()->isModified() ? QStringLiteral(" •") : QString();
    tabs->setTabText(index, displayName(pane) + mark);
    tabs->setTabToolTip(index, pane->file.path());
    if (index < titleTabs->count())
        titleTabs->setDocument(index, tabs->tabText(index), tabs->tabToolTip(index));
    documentRail->updateTab(index);
}

void MainWindow::synchronizeTabs()
{
    const QSignalBlocker quiet(titleTabs);
    while (titleTabs->count() > tabs->count())
        titleTabs->removeTab(titleTabs->count() - 1);
    while (titleTabs->count() < tabs->count())
        titleTabs->addTab(tabs->tabText(titleTabs->count()));
    for (int i = 0; i < tabs->count(); ++i) {
        titleTabs->setDocument(i, tabs->tabText(i), tabs->tabToolTip(i));
    }
    titleTabs->setActiveDocument(tabs->currentIndex());
    titleTabs->setVisible(tabs->count() > 0);
    titleTabs->parentWidget()->setVisible(!verticalTabs && !readingFocus);
    titleBar->setVerticalTabs(verticalTabs);
    const bool railVisible = verticalTabs && !readingFocus;
    const bool needsWidth = railVisible && documentRail->isHidden();
    documentRail->setVisible(railVisible);
    if (needsWidth)
        restoreDocumentRailWidth();
    documentRail->synchronize();
}

void MainWindow::restoreDocumentRailWidth()
{
    if (!documentColumns || !documentRail || documentRail->isHidden())
        return;
    const int available = documentColumns->width() - documentColumns->handleWidth();
    if (available <= 0)
        return;
    const int rest = qMax(workspaceViews->minimumWidth(), workspaceViews->minimumSizeHint().width());
    const int maximum = qMax(documentRail->minimumWidth(), qMin(documentRail->maximumWidth(), available - rest));
    const int target = qBound(documentRail->minimumWidth(), settings.value("view/documentRailWidth", 161).toInt(), maximum);
    if (target != documentRail->width())
        documentColumns->setSizes({ target, qMax(1, available - target) });
}

void MainWindow::renameTab(int index)
{
    auto *page = tabs->widget(index);
    if (!page)
        return;
    bool accepted = false;
    const QString label = QInputDialog::getText(this, tr("Rename tab"), tr("Tab name"),
        QLineEdit::Normal, page->property("tabAlias").toString(), &accepted).trimmed();
    if (!accepted)
        return;
    page->setProperty("tabAlias", label);
    if (auto *pane = dynamic_cast<MarkdownPane *>(page)) {
        updateTab(pane);
    } else {
        tabs->setTabText(index, label.isEmpty()
            ? QFileInfo(page->property("documentPath").toString()).fileName() : label);
    }
    synchronizeTabs();
    refreshState();
    queueRecovery();
}

void MainWindow::refreshState()
{
    auto *pane = activeMarkdown();
    updateAssistantContext();
    pages->setCurrentWidget(tabs->count() ? static_cast<QWidget *>(tabs) : pages->widget(0));
    saveAction->setEnabled(pane);
    saveAsAction->setEnabled(pane);
    findAction->setEnabled(tabs->count() > 0);
    closeAction->setEnabled(tabs->count() > 0);
    outlineAction->setEnabled(pane);
    focusAction->setEnabled(pane);
    previewFormatAction->setEnabled(pane);
    exportAction->setEnabled(pane);
    comparisonAction->setEnabled(pane || comparison);
    const int historyIndex = pane ? pane->property("historyIndex").toInt() : -1;
    backAction->setEnabled(historyIndex > 0);
    forwardAction->setEnabled(pane && historyIndex + 1 < pane->property("historyPaths").toStringList().size());
    for (auto *tool : markdownTools)
        tool->setEnabled(pane && pane->commands);
    bookmarksAction->setEnabled(pane);
    lineGuideAction->setEnabled(pane);
    workspaceSelector->setTabMoveEnabled(pane ? !pane->file.path().isEmpty() || pane->editor->document()->isModified()
                                               : tabs->currentWidget() != nullptr);
    reloadAction->setEnabled(pane && !pane->file.path().isEmpty());
    undoAction->setEnabled(pane && pane->editor->document()->isUndoAvailable());
    redoAction->setEnabled(pane && pane->editor->document()->isRedoAvailable());
    for (auto *mode : modeActions)
        mode->setEnabled(pane);

    const bool persian = layoutDirection() == Qt::RightToLeft;
    const QString positionFormat = persian ? tr("Line %1, column %2") : QStringLiteral("Ln %1, Col %2");
    const QString countFormat = persian ? QStringLiteral("%1 واژه · %2 نویسه")
                                        : tr("%1 words · %2 characters");
    const auto updateFileLabel = [&](const QString &name, bool dirty) {
        statusFile->setProperty("documentLabel", name);
        if (statusFile->property("dirty").toBool() != dirty) {
            statusFile->setProperty("dirty", dirty);
            statusFile->style()->unpolish(statusFile);
            statusFile->style()->polish(statusFile);
        }
        if (statusBar()->currentMessage().isEmpty()) {
            statusFile->setText(name);
            statusFile->setToolTip(name);
        }
    };
    if (!pane) {
        if (readingFocus)
            setReadingFocus(false);
        findBar->hide();
        escapeShortcut->setEnabled(false);
        const auto *other = tabs->currentWidget();
        updateFileLabel(other ? tabs->tabText(tabs->currentIndex()) : tr("Ready"), false);
        positionLabel->parentWidget()->setVisible(!other);
        positionLabel->setText(positionFormat.arg(1).arg(1));
        statusCount->setText(countFormat.arg(0).arg(0));
        statusTaskCount->clear();
        statusLanguage->setText(QStringLiteral("en"));
        formatLabel->setText(other ? QFileInfo(other->property("documentPath").toString()).suffix().toUpper()
                                   : QString());
        formatLabel->setVisible(other);
        updateRenderStatus();
        setWindowTitle(other ? tabs->tabText(tabs->currentIndex()) + " — OPENiT" : QStringLiteral("OPENiT"));
        return;
    }
    updateFileLabel(displayName(pane), pane->editor->document()->isModified());
    positionLabel->parentWidget()->show();
    const auto cursor = pane->editor->textCursor();
    positionLabel->setText(positionFormat.arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1));
    const int revision = pane->editor->document()->revision();
    const auto previousRevision = pane->property("footerRevision");
    if (!previousRevision.isValid() || previousRevision.toInt() != revision) {
        const QString text = pane->source();
        static const QRegularExpression words(QStringLiteral(R"(\S+)"), QRegularExpression::UseUnicodePropertiesOption);
        auto matches = words.globalMatch(text);
        int wordCount = 0;
        while (matches.hasNext()) {
            matches.next();
            ++wordCount;
        }
        const QString languageName = documentLanguage(text);
        const auto tasks = pane->formatLabel() == "Markdown" ? markdownTasks(text) : QList<MarkdownTask>();
        const int checked = static_cast<int>(std::count_if(tasks.begin(), tasks.end(),
            [](const MarkdownTask &task) { return task.checked; }));
        pane->setProperty("footerRevision", revision);
        pane->setProperty("footerWords", wordCount);
        pane->setProperty("footerCharacters", text.size());
        pane->setProperty("footerLanguage", languageName);
        pane->setProperty("footerTasks", tasks.size());
        pane->setProperty("footerChecked", checked);
    }
    statusCount->setText(countFormat.arg(pane->property("footerWords").toInt())
                                    .arg(pane->property("footerCharacters").toLongLong()));
    statusLanguage->setText(pane->property("footerLanguage").toString());
    const int totalTasks = pane->property("footerTasks").toInt();
    statusTaskCount->setText(totalTasks ? tr("%1/%2 tasks").arg(pane->property("footerChecked").toInt()).arg(totalTasks)
                                       : QString());
    formatLabel->setText(pane->file.encodingName() + " · " + pane->file.lineEndingName());
    formatLabel->show();
    updateRenderStatus();
    setWindowTitle(displayName(pane) + (pane->editor->document()->isModified() ? " •" : "") + " — OPENiT");
}

void MainWindow::updateRenderStatus()
{
    const auto *pane = activeMarkdown();
    const qint64 elapsed = pane ? pane->renderMilliseconds() : 0;
    statusTiming->setText(elapsed > 0 ? tr("Rendered in %1 ms").arg(elapsed) : QString());
    updateStatusLayout();
}

void MainWindow::updateStatusLayout()
{
    const auto *row = statusFile->parentWidget()->layout();
    const int gap = row->spacing();
    const auto margins = row->contentsMargins();
    // The status bar's outer inset is 10 pixels on each side.
    int available = width() - 20 - margins.left() - margins.right() - gap;
    available -= qMin(statusFile->sizeHint().width(), 128);

    auto *counts = statusCount->parentWidget();
    auto *tasks = statusTaskCount->parentWidget();
    auto *timing = statusTiming->parentWidget();
    for (int i = 1; i < row->count(); ++i) {
        const auto *item = row->itemAt(i);
        const auto *widget = item->widget();
        if (widget && !widget->isHidden() && widget != counts && widget != tasks && widget != timing)
            available -= gap + item->sizeHint().width();
    }

    const auto fit = [&](QWidget *group, bool hasContent) {
        const int required = gap + group->sizeHint().width();
        const bool show = hasContent && required <= available;
        group->setVisible(show);
        if (show)
            available -= required;
    };
    fit(counts, !positionLabel->parentWidget()->isHidden());
    fit(tasks, !statusTaskCount->text().isEmpty());
    fit(timing, !statusTiming->text().isEmpty());
}

void MainWindow::changeView(int mode)
{
    viewMode = mode;
    modeActions[mode - 1]->setChecked(true);
    settings.setValue("view/mode", mode);
    for (int i = 0; i < tabs->count(); ++i) {
        if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
            pane->setView(readingFocus ? 3 : mode, !readingFocus && outlineAction->isChecked());
    }
}

void MainWindow::setReadingFocus(bool enabled)
{
    readingFocus = enabled && activeMarkdown();
    focusAction->setChecked(readingFocus);
    titleBar->setReadingFocus(readingFocus);
    tools->setVisible(!readingFocus);
    statusBar()->setVisible(!readingFocus);
    leaveFocus->setVisible(readingFocus);
    if (comparison)
        comparison->setVisible(!readingFocus);
    if (readingFocus)
        findBar->hide();
    escapeShortcut->setEnabled(readingFocus || findBar->isVisible());
    changeView(viewMode);
    synchronizeTabs();
    updateAssistantLayout();
    if (readingFocus)
        activeMarkdown()->preview->setFocus(Qt::OtherFocusReason);
}

void MainWindow::changeTextSize(int delta)
{
    textSize = qBound(10, textSize + delta, 32);
    settings.setValue("view/textSize", textSize);
    textSizeLabel->setText(QString::number(textSize));
    for (int i = 0; i < tabs->count(); ++i)
        if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
            pane->setTextSize(textSize);
}

void MainWindow::openSample()
{
    QFile sample(":/openit/demo.md");
    if (!sample.open(QIODevice::ReadOnly))
        return;
    auto *pane = new MarkdownPane(tabs);
    pane->setProperty("tabAlias", tr("Sample document"));
    insertPane(pane, QString::fromUtf8(sample.readAll()), false);
}

void MainWindow::choosePreviewFormat()
{
    auto *pane = activeMarkdown();
    if (!pane)
        return;
    const QStringList labels { tr("Automatic"), tr("Markdown"), tr("HTML preview"), tr("Source code"),
                               tr("JSON tree"), tr("INI sections") };
    const QStringList values { "", "markdown", "html", "source", "json", "ini" };
    bool accepted = false;
    const QString label = QInputDialog::getItem(this, tr("Preview format"), tr("Format"), labels,
        qMax(0, values.indexOf(pane->previewFormat())), false, &accepted);
    if (accepted)
        pane->setPreviewFormat(values.at(labels.indexOf(label)));
    queueRecovery();
}

void MainWindow::openAppearance()
{
    if (!chooseAppearance(settings, this))
        return;
    textSize = qBound(10, settings.value("view/textSize", 16).toInt(), 32);
    textSizeLabel->setText(QString::number(textSize));
    setAppearance(settings.value("appearance/theme", "system").toString());
}

void MainWindow::exportHtml()
{
    auto *pane = activeMarkdown();
    if (!pane)
        return;
    const QString name = QFileInfo(displayName(pane)).completeBaseName();
    QFileDialog dialog(this, tr("Export standalone HTML"));
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(tr("HTML document (*.html)"));
    dialog.setDefaultSuffix("html");
    dialog.selectFile(name + "-preview.html");
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString target = canonicalPath(dialog.selectedFiles().first());
    if (!pane->file.path().isEmpty() && samePath(target, pane->file.path())) {
        deferMessage(tr("Choose a separate file for the exported preview."));
        return;
    }
    pane->rebuild();
    QTextDocument raw;
    const QTextDocument *rendered = pane->preview->document();
    if (rendered->isEmpty() && !pane->source().isEmpty()) {
        raw.setPlainText(pane->source());
        rendered = &raw;
    }
    const auto html = standaloneHtml(*rendered, displayName(pane)).toUtf8();
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(html) != html.size() || !file.commit()) {
        deferMessage(tr("Could not export the document."));
        return;
    }
    statusBar()->showMessage(tr("Exported %1").arg(QDir::toNativeSeparators(target)), 3500);
}

void MainWindow::chooseComparison()
{
    if (comparison) {
        delete comparison;
        comparison = nullptr;
        return;
    }
    if (!activeMarkdown())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Compare with a document"), {},
        markdownFilter(), nullptr, QFileDialog::DontUseNativeDialog);
    if (path.isEmpty())
        return;
    MarkdownDocument document;
    QString error;
    if (!document.load(path, &error)) {
        deferMessage(error);
        return;
    }
    comparison = new MarkdownPane(workspaceViews);
    comparison->file = std::move(document);
    applyPaneAppearance(comparison);
    comparison->setTasksEnabled(false);
    comparison->setView(3, false);
    comparison->setSource(comparison->file.source(), false);
    comparison->preview->setToolTip(QDir::toNativeSeparators(path));
    workspaceViews->addWidget(comparison);
    workspaceViews->setSizes({ 1, 1 });
}

void MainWindow::loadLinkedDocument(MarkdownPane *pane, const QString &path, const QString &fragment)
{
    const QString canonical = canonicalPath(path);
    if (samePath(pane->file.path(), canonical)) {
        if (!fragment.isEmpty())
            pane->goToFragment(fragment);
        return;
    }
    if (pane->file.path().isEmpty()) {
        if (openDocument(canonical) && activeMarkdown() && !fragment.isEmpty())
            activeMarkdown()->goToFragment(fragment);
        return;
    }
    if (!replaceLinkedDocument(pane, canonical))
        return;
    auto history = pane->property("historyPaths").toStringList();
    const int cursor = pane->property("historyIndex").toInt();
    if (cursor >= 0 && cursor < history.size())
        history.resize(cursor + 1);
    history.append(canonical);
    pane->setProperty("historyPaths", history);
    pane->setProperty("historyIndex", history.size() - 1);
    if (!fragment.isEmpty())
        pane->goToFragment(fragment);
    refreshState();
}

bool MainWindow::replaceLinkedDocument(MarkdownPane *pane, const QString &path)
{
    MarkdownDocument replacement;
    QString error;
    if (!replacement.load(path, &error)) {
        deferMessage(error);
        return false;
    }
    if (!confirmClose(pane))
        return false;
    pane->file = std::move(replacement);
    pane->setProperty("tabAlias", {});
    pane->setProperty("recoveredName", {});
    pane->setFileType(textFileType(QFileInfo(path)));
    pane->setPreviewFormat({});
    pane->setSource(pane->file.source(), false);
    pane->readingMarks->setPath(pane->file.path());
    pane->readingGuide->setPath(pane->file.path());
    updateTab(pane);
    synchronizeTabs();
    recordRecent(path);
    queueRecovery();
    return true;
}

void MainWindow::stepHistory(int offset)
{
    auto *pane = activeMarkdown();
    if (!pane)
        return;
    const auto paths = pane->property("historyPaths").toStringList();
    const int target = pane->property("historyIndex").toInt() + offset;
    if (target >= 0 && target < paths.size() && replaceLinkedDocument(pane, paths.at(target))) {
        pane->setProperty("historyIndex", target);
        refreshState();
    }
}

bool MainWindow::moveActiveTab(const QString &destination)
{
    auto *page = tabs->currentWidget();
    if (!page)
        return false;
    auto entry = snapshotDocument(page);
    if (entry.isEmpty())
        return false;
    if (entry.value("path").toString().isEmpty() && entry.value("transferId").toString().isEmpty()) {
        page->setProperty("transferId", QUuid::createUuid().toString(QUuid::WithoutBraces));
        entry = snapshotDocument(page);
    }
    if (!writeRecovery())
        return false;
    QString error;
    if (!transferTabToRecovery(QDir(profile).filePath(destination), entry, &error)) {
        deferMessage(error);
        return false;
    }
    tabs->removeTab(tabs->indexOf(page));
    delete page;
    synchronizeTabs();
    refreshState();
    writeRecovery();
    return true;
}

void MainWindow::browseAllTabs()
{
    if (tabs->count() && !writeRecovery())
        return;
    struct TabLocation { QString session; QString path; QString transferId; qsizetype index; };
    QList<TabLocation> locations;
    QStringList names;
    for (const auto &session : workspaceSelector->currentWorkspaceSessions()) {
        QFile input(QDir(profile).filePath(session.recoveryFile));
        if (!input.open(QIODevice::ReadOnly))
            continue;
        const auto snapshot = QJsonDocument::fromJson(input.readAll()).object();
        if (snapshot.value("version").toInt() != 1)
            continue;
        const auto entries = snapshot.value("documents").toArray();
        for (qsizetype i = 0; i < entries.size(); ++i) {
            const auto entry = entries.at(i).toObject();
            const QString path = entry.value("path").toString();
            QString label = entry.value("alias").toString();
            if (label.isEmpty())
                label = path.isEmpty() ? entry.value("recoveredName").toString(entry.value("name").toString())
                                       : QFileInfo(path).fileName();
            if (label.isEmpty() && path.isEmpty()) {
                const QString source = entry.value("source").toString().trimmed();
                QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, source);
                qsizetype end = 0;
                for (int count = 0; count < 20; ++count) {
                    const auto next = boundaries.toNextBoundary();
                    if (next < 0)
                        break;
                    end = next;
                }
                label = source.first(end).simplified();
            }
            if (label.isEmpty())
                label = tr("New document");
            QString name = tr("%1 — %2").arg(session.name, label);
            if (names.contains(name))
                name += QStringLiteral(" (%1)").arg(i + 1);
            names.append(name);
            locations.append({ session.recoveryFile, path, entry.value("transferId").toString(), i });
        }
    }
    if (names.isEmpty()) {
        deferMessage(tr("There are no documents in this workspace."));
        return;
    }
    bool accepted = false;
    const QString name = QInputDialog::getItem(this, tr("All workspace tabs"), tr("Document"),
        names, 0, false, &accepted);
    if (!accepted)
        return;
    const auto location = locations.at(names.indexOf(name));
    if (!workspaceSelector->selectRecoveryFile(location.session))
        return;
    for (int i = 0; i < tabs->count(); ++i) {
        const auto entry = snapshotDocument(tabs->widget(i));
        if ((!location.path.isEmpty() && samePath(entry.value("path").toString(), location.path))
            || (!location.transferId.isEmpty() && entry.value("transferId").toString() == location.transferId)) {
            tabs->setCurrentIndex(i);
            return;
        }
    }
    if (location.path.isEmpty() && location.index < tabs->count())
        tabs->setCurrentIndex(static_cast<int>(location.index));
}

void MainWindow::recordRecent(const QString &path)
{
    if (restoring)
        return;
    auto entries = settings.value("files/recent").toStringList();
    entries.removeAll(path);
    entries.prepend(path);
    if (entries.size() > 10)
        entries.resize(10);
    settings.setValue("files/recent", entries);
    refreshRecent();
}

void MainWindow::refreshRecent()
{
    while (auto *item = recentCards->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    const auto entries = settings.value("files/recent").toStringList();
    for (const auto &path : entries) {
        const QFileInfo file(path);
        if (!file.isFile())
            continue;
        const QString nativePath = QDir::toNativeSeparators(path);
        auto *card = new RecentFileCard(recentFiles);
        card->setObjectName("recentFileCard");
        card->setCursor(Qt::PointingHandCursor);
        card->setAccessibleName(file.fileName());
        card->setAccessibleDescription(nativePath);
        card->setToolTip(nativePath);
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(11, 8, 12, 8);
        row->setSpacing(10);
        auto *icon = new QLabel(card);
        icon->setObjectName("recentFileIcon");
        icon->setAttribute(Qt::WA_TransparentForMouseEvents);
        icon->setFixedSize(34, 34);
        icon->setAlignment(Qt::AlignCenter);
        updateRecentFileIcon(icon, theme.accent);
        row->addWidget(icon);
        auto *details = new QVBoxLayout;
        details->setSpacing(2);
        for (const auto &text : { file.fileName(), nativePath }) {
            auto *line = new ElidingLabel(text, card);
            line->setObjectName(details->count() == 0 ? "recentFileName" : "recentFilePath");
            line->setTextFormat(Qt::PlainText);
            line->setAttribute(Qt::WA_TransparentForMouseEvents);
            line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            line->elideMode = Qt::ElideMiddle;
            details->addWidget(line);
        }
        row->addLayout(details, 1);
        recentCards->addWidget(card);
        auto *activate = new QShortcut(card);
        activate->setKeys({ QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter) });
        activate->setContext(Qt::WidgetShortcut);
        connect(activate, &QShortcut::activated, card, &QPushButton::click);
        connect(card, &QPushButton::clicked, this, [this, path] { openDocument(path); });
    }
    recentFiles->setVisible(recentCards->count() > 0);
}

void MainWindow::setAppearance(const QString &preference)
{
    appearance = QStringList({ "system", "light", "dark" }).contains(preference)
        ? preference : QStringLiteral("system");
    settings.setValue("appearance/theme", appearance);
    if (auto *item = findChild<QAction *>("appearance-" + appearance))
        item->setChecked(true);
    const AppTheme previousTheme = theme;
    theme = savedOpenitTheme(appearance, settings);
    const QString family = settings.value("appearance/interfaceFont").toString();
    const QFont interfaceFont = openitReadingFont(family);
    if (QApplication::font() != interfaceFont)
        QApplication::setFont(interfaceFont);
    applyOpenitTheme(theme, this);
    if (theme.text != previousTheme.text) {
        for (auto *button : titleBar->findChildren<QToolButton *>("horizontalTabAuxiliary"))
            button->setIcon(toolbarIcon(button->property("themeIcon").toString(), theme.text));
        for (auto *item : findChildren<QAction *>()) {
            const QString symbol = item->property("toolbarIcon").toString();
            if (!symbol.isEmpty())
                item->setIcon(toolbarIcon(symbol, theme.text));
        }
    }
    const bool compact = settings.value("appearance/density").toString() == "compact";
    if (tools->property("compact").toBool() != compact)
        tools->setCompact(compact);
    if (theme.dark != previousTheme.dark) {
        if (auto *logo = dynamic_cast<OpenitLogo *>(findChild<QWidget *>("welcomeLogo")))
            logo->setDark(theme.dark);
    }
    if (theme.accent != previousTheme.accent) {
        for (auto *icon : recentFiles->findChildren<QLabel *>("recentFileIcon"))
            updateRecentFileIcon(icon, theme.accent);
        if (statusGlobe)
            statusGlobe->setPixmap(toolbarIcon("globe", theme.accent).pixmap(12));
    }
    for (int i = 0; i < tabs->count(); ++i)
        if (auto *pane = dynamic_cast<MarkdownPane *>(tabs->widget(i)))
            applyPaneAppearance(pane);
    if (comparison)
        applyPaneAppearance(comparison);
    updateStatusLayout();
}

void MainWindow::applyPaneAppearance(MarkdownPane *pane)
{
    pane->setAppearance(theme, textSize, settings.value("appearance/sourceFont").toString(),
        settings.value("appearance/tabWidth", 0).toInt(), settings.value("appearance/readingFont").toString(),
        settings.value("appearance/persianFont").toString(), settings.value("reading/width", 0).toInt(),
        settings.value("reading/lineSpacing", 100).toInt());
}

void MainWindow::showFind()
{
    if (auto *pdf = dynamic_cast<PdfViewer *>(tabs->currentWidget())) {
        pdf->focusSearch();
        return;
    }
    if (auto *office = dynamic_cast<OfficeViewer *>(tabs->currentWidget())) {
        office->focusSearch();
        return;
    }
    if (!activeMarkdown())
        return;
    findBar->show();
    escapeShortcut->setEnabled(true);
    findInput->setFocus();
    findInput->selectAll();
}

void MainWindow::find(bool backwards)
{
    if (auto *pane = activeMarkdown()) {
        const bool found = pane->find(findInput->text(), backwards);
        findCount->setText(found ? QString() : tr("No results"));
    }
}

void MainWindow::showAbout()
{
    QDialog about(this);
    about.setWindowTitle(tr("About Openit"));
    auto *layout = new QVBoxLayout(&about);
    auto *logo = new OpenitLogo(QSize(260, 92), &about);
    logo->setDark(theme.dark);
    layout->addWidget(logo, 0, Qt::AlignHCenter);
    auto *caption = new QLabel(tr("OPENiT Native %1").arg(qApp->applicationVersion()), &about);
    caption->setAlignment(Qt::AlignCenter);
    layout->addWidget(caption);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &about);
    connect(buttons, &QDialogButtonBox::rejected, &about, &QDialog::reject);
    layout->addWidget(buttons);
    about.exec();
}

QString MainWindow::recoveryPath() const
{
    return QDir(profile).filePath(workspaceSelector->activeRecoveryFile());
}

void MainWindow::queueRecovery()
{
    if (!restoring && recoveryWritable && draftTimer)
        draftTimer->start();
}

bool MainWindow::writeRecovery()
{
    if (restoring || !recoveryWritable)
        return false;
    draftTimer->stop();
    QJsonArray documents;
    int active = -1;
    for (int i = 0; i < tabs->count(); ++i) {
        const auto entry = snapshotDocument(tabs->widget(i));
        if (!entry.isEmpty()) {
            if (i == tabs->currentIndex())
                active = static_cast<int>(documents.size());
            documents.append(entry);
        }
    }
    const QJsonObject state { { "version", 1 }, { "documents", documents },
                              { "active", active } };
    const QString snapshot = recoveryPath();
    if (!QDir().mkpath(QFileInfo(snapshot).absolutePath())) {
        deferMessage(tr("The recovery folder is unavailable."));
        return false;
    }
    QSaveFile file(snapshot);
    const QByteArray bytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        deferMessage(tr("Could not update draft recovery."));
        return false;
    }
    return true;
}

void MainWindow::restoreSession()
{
    QFile file(recoveryPath());
    if (!file.exists())
        return;
    QJsonParseError error;
    const auto state = file.open(QIODevice::ReadOnly)
        ? QJsonDocument::fromJson(file.readAll(), &error).object() : QJsonObject();
    if (state.value("version").toInt() != 1 || !state.value("documents").isArray()) {
        recoveryWritable = false;
        deferMessage(tr("The recovery file could not be read. An earlier copy is still on disk."));
        return;
    }
    restoring = true;
    int recovered = 0;
    int activeTab = -1;
    const int activeDocument = state.value("active").toInt(-1);
    const auto documents = state.value("documents").toArray();
    for (qsizetype index = 0; index < documents.size(); ++index) {
        const auto rememberActiveTab = qScopeGuard([&, previousCount = tabs->count()] {
            if (index == activeDocument && tabs->count() > previousCount)
                activeTab = tabs->currentIndex();
        });
        const auto draft = documents.at(index).toObject();
        const auto path = draft.value("path").toString();
        const bool modified = draft.value("modified").toBool();
        const QString alias = draft.value("alias").toString();
        const QString format = draft.value("format").toString();
        const auto officeDraft = draft.value("officeDraft").toObject();
        if (draft.contains("officeDraft")) {
            if (!officeDraft.isEmpty() && isOfficeDocumentSuffix(QFileInfo(path).suffix().toLower())
                && openFileViewer(path, alias, officeDraft)) {
                ++recovered;
            } else {
                recoveryWritable = false;
                deferMessage(tr("The Office draft could not be recovered."));
            }
            continue;
        }
        if (!modified && !path.isEmpty()) {
            if (openDocument(path)) {
                if (!alias.isEmpty()) {
                    tabs->currentWidget()->setProperty("tabAlias", alias);
                    tabs->setTabText(tabs->currentIndex(), alias);
                }
                if (auto *pane = activeMarkdown(); pane && !format.isEmpty())
                    pane->setPreviewFormat(format);
            }
            continue;
        }
        auto *pane = new MarkdownPane(tabs);
        pane->setProperty("tabAlias", alias);
        pane->setProperty("transferId", draft.value("transferId").toString());
        pane->setProperty("recoveredName", draft.value("recoveredName").toString());
        QString loadError;
        const QByteArray revision = QByteArray::fromHex(draft.value("revision").toString().toLatin1());
        if (!path.isEmpty() && (!pane->file.load(path, &loadError) || pane->file.revision() != revision)) {
            pane->file = MarkdownDocument();
            pane->setProperty("recoveredName", tr("Recovered %1").arg(draft.value("name").toString()));
        }
        if (!path.isEmpty())
            pane->setFileType(textFileType(QFileInfo(path)));
        pane->setPreviewFormat(format);
        insertPane(pane, draft.value("source").toString(), modified);
        if (modified)
            ++recovered;
    }
    if (tabs->count())
        tabs->setCurrentIndex(activeTab >= 0 ? activeTab : qBound(0, activeDocument, tabs->count() - 1));
    restoring = false;
    synchronizeTabs();
    if (recovered)
        statusBar()->showMessage(tr("Recovered %n unsaved draft(s)", nullptr, recovered), 7000);
}

void MainWindow::deferMessage(const QString &message)
{
    statusBar()->showMessage(message, 8500);
}
