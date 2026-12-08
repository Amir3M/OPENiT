#include "workspaces.h"
#include "theme.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStackedWidget>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <utility>

namespace {
const QString catalogKey = QStringLiteral("workspaceCatalog");
const QString defaultId = QStringLiteral("default");
constexpr int nameLimit = 72;

struct WorkspaceIcon {
    const char *glyph;
    const char *name;
};

struct WorkspaceIconGroup {
    const char *name;
    QList<WorkspaceIcon> icons;
};

const QList<WorkspaceIconGroup> &workspaceIconGroups()
{
    static const QList<WorkspaceIconGroup> groups {
        {"Work and organization", {
            {"📁", "Folder"}, {"📂", "Open folder"}, {"📌", "Pin"}, {"🔖", "Bookmark"},
            {"📊", "Chart"}, {"💼", "Briefcase"}, {"📋", "Clipboard"}, {"📅", "Calendar"},
            {"📎", "Paperclip"}, {"📑", "Page markers"}, {"🗂️", "File dividers"}, {"📦", "Box"},
            {"🧭", "Compass"}, {"🏁", "Finish flag"}, {"🔑", "Key"}, {"📍", "Map pin"},
        }},
        {"Study and writing", {
            {"📚", "Books"}, {"📖", "Open book"}, {"✍️", "Writing hand"}, {"📝", "Memo"},
            {"✏️", "Pencil"}, {"🗒️", "Notepad"}, {"🧪", "Test tube"}, {"🔬", "Microscope"},
            {"🔭", "Telescope"}, {"🎓", "Graduation cap"}, {"📰", "Newspaper"}, {"📐", "Ruler"},
            {"🔍", "Magnifying glass"}, {"💡", "Light bulb"}, {"🎯", "Target"}, {"🧠", "Brain"},
        }},
        {"Technology", {
            {"💻", "Laptop"}, {"🖥️", "Desktop computer"}, {"⌨️", "Keyboard"}, {"🖱️", "Mouse"},
            {"🛠️", "Tools"}, {"⚙️", "Gear"}, {"🔧", "Wrench"}, {"🔌", "Plug"},
            {"🔋", "Battery"}, {"🤖", "Robot"}, {"🚀", "Rocket"}, {"🛰️", "Satellite"},
            {"🧩", "Puzzle piece"}, {"🌐", "Web"}, {"🔒", "Lock"}, {"📱", "Mobile phone"},
        }},
        {"Art and media", {
            {"🎨", "Paint palette"}, {"🖌️", "Paintbrush"}, {"📷", "Camera"}, {"🎬", "Film slate"},
            {"🎧", "Headphones"}, {"🎵", "Music"}, {"🎸", "Guitar"}, {"🎙️", "Microphone"},
            {"📺", "Television"}, {"🎞️", "Film"}, {"🎮", "Game controller"}, {"🎲", "Dice"},
            {"🎭", "Theatre masks"}, {"💎", "Gem"}, {"⭐", "Star"}, {"✨", "Sparkles"},
        }},
        {"Personal and nature", {
            {"🌿", "Herb"}, {"🌱", "Seedling"}, {"🍀", "Clover"}, {"🌻", "Sunflower"},
            {"🌲", "Evergreen"}, {"🏔️", "Mountain"}, {"🌊", "Wave"}, {"☀️", "Sun"},
            {"🌙", "Moon"}, {"🌍", "Globe"}, {"🏠", "Home"}, {"☕", "Coffee"},
            {"❤️", "Heart"}, {"🎁", "Gift"}, {"🐈", "Cat"}, {"🐾", "Paw prints"},
        }},
    };
    return groups;
}

bool validWorkspaceIcon(const QString &value)
{
    if (value.isEmpty())
        return true;
    for (const auto &group : workspaceIconGroups()) {
        for (const auto &icon : group.icons) {
            if (value == QString::fromUtf8(icon.glyph))
                return true;
        }
    }
    return false;
}

class WorkspaceIconPicker final : public QWidget {
public:
    WorkspaceIconPicker(const QString &selected, QWidget *parent)
        : QWidget(parent)
    {
        setObjectName("workspaceIconPicker");
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        auto *category = createOpenitChoice(this);
        category->setObjectName("workspaceIconCategory");
        category->setAccessibleName(QObject::tr("Icon category"));
        layout->addWidget(category);
        auto *pages = new QStackedWidget(this);
        layout->addWidget(pages);
        auto *choices = new QButtonGroup(this);
        constexpr int columns = 8;
        int selectedCategory = 0;
        for (const auto &group : workspaceIconGroups()) {
            const int pageIndex = category->count();
            category->addItem(QObject::tr(group.name));
            auto *page = new QWidget(pages);
            auto *grid = new QGridLayout(page);
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setSpacing(4);
            for (int i = 0; i < group.icons.size(); ++i) {
                const auto &icon = group.icons.at(i);
                const QString value = QString::fromUtf8(icon.glyph);
                auto *button = new QToolButton(page);
                button->setObjectName("workspaceIconChoice");
                button->setText(value);
                button->setAccessibleName(QObject::tr(icon.name));
                button->setToolTip(button->accessibleName());
                button->setFocusPolicy(Qt::StrongFocus);
                button->setCheckable(true);
                button->setFixedSize(34, 34);
                button->setProperty("iconValue", value);
                button->setProperty("iconCategory", pageIndex);
                choices->addButton(button);
                grid->addWidget(button, i / columns, i % columns);
                if (value == selected) {
                    selectedCategory = pageIndex;
                    button->setChecked(true);
                }
            }
            pages->addWidget(page);
        }
        category->setCurrentIndex(selectedCategory);
        pages->setCurrentIndex(selectedCategory);
        connect(category, &QComboBox::currentIndexChanged, pages, &QStackedWidget::setCurrentIndex);

        auto *remove = new QToolButton(this);
        remove->setObjectName("workspaceIconChoice");
        remove->setText(QObject::tr("No icon"));
        remove->setFocusPolicy(Qt::StrongFocus);
        remove->setCheckable(true);
        remove->setProperty("iconValue", QString());
        choices->addButton(remove);
        if (!choices->checkedButton())
            remove->setChecked(true);
        layout->addWidget(remove, 0, Qt::AlignLeading);
        m_choices = choices;
        setStyleSheet(QStringLiteral(R"(
            QToolButton#workspaceIconChoice { padding: 3px; border-radius: 7px; }
            QToolButton#workspaceIconChoice:checked {
                color: palette(link); background: palette(highlight); border: 1px solid palette(link);
            }
        )"));
    }

    QString currentIcon() const
    {
        return m_choices->checkedButton()->property("iconValue").toString();
    }

private:
    QButtonGroup *m_choices;
};

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool validId(const QString &id)
{
    const QUuid uuid = QUuid::fromString(id);
    return id == defaultId || (!uuid.isNull() && id == uuid.toString(QUuid::WithoutBraces));
}

QString cleanName(const QString &name)
{
    return name.simplified().normalized(QString::NormalizationForm_C);
}

bool validName(const QString &name)
{
    return !name.isEmpty() && name.size() <= nameLimit && !name.contains(QChar::Null)
        && name == cleanName(name);
}

QString menuLabel(QString text)
{
    return text.replace(u'&', QStringLiteral("&&"));
}

QString withIcon(const QString &name, const QString &icon)
{
    return icon.isEmpty() ? name : icon + u' ' + name;
}

template<typename Records>
bool hasDuplicateName(const Records &records, const QString &name, qsizetype ignore)
{
    for (qsizetype i = 0; i < records.size(); ++i) {
        if (i != ignore && records[i].name.compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool editName(QWidget *parent, const QString &title, QString *name, QString *icon,
              const std::function<bool(const QString &)> &duplicate)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(310);
    auto *layout = new QFormLayout(&dialog);
    auto *input = new QLineEdit(*name, &dialog);
    input->setObjectName("workspaceName");
    input->setMaxLength(nameLimit);
    input->setAccessibleName(QObject::tr("Name"));
    layout->addRow(QObject::tr("Name"), input);
    WorkspaceIconPicker *icons = nullptr;
    if (icon) {
        icons = new WorkspaceIconPicker(*icon, &dialog);
        icons->setAccessibleName(QObject::tr("Workspace icon"));
        auto *label = new QLabel(QObject::tr("Icon"), &dialog);
        layout->addRow(label);
        layout->addRow(icons);
    }
    auto *message = new QLabel(&dialog);
    message->setWordWrap(true);
    layout->addRow(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);

    const auto validate = [&] {
        const QString candidate = cleanName(input->text());
        const bool existing = !candidate.isEmpty() && duplicate(candidate);
        message->setText(existing ? QObject::tr("This name is already in use.") : QString());
        message->setVisible(existing);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(validName(candidate) && !existing);
    };
    QObject::connect(input, &QLineEdit::textChanged, &dialog, validate);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    validate();
    input->setFocus();
    input->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return false;

    const QString candidate = cleanName(input->text());
    if (!validName(candidate) || duplicate(candidate))
        return false;
    *name = candidate;
    if (icon)
        *icon = icons->currentIcon();
    return true;
}

bool validDraft(const QJsonObject &draft)
{
    const auto path = draft.value("path");
    const auto modified = draft.value("modified");
    return path.isString() && !path.toString().contains(QChar::Null) && modified.isBool()
        && (!modified.toBool() || draft.value("source").isString());
}

bool sameDraft(const QJsonObject &left, const QJsonObject &right)
{
    const QString leftPath = left.value("path").toString();
    const QString rightPath = right.value("path").toString();
    if (leftPath.isEmpty() || rightPath.isEmpty()) {
        const QString transferId = left.value("transferId").toString();
        return leftPath.isEmpty() && rightPath.isEmpty() && !transferId.isEmpty()
            && right.value("transferId").toString() == transferId;
    }
#ifdef Q_OS_WIN
    constexpr auto caseSensitivity = Qt::CaseInsensitive;
#else
    constexpr auto caseSensitivity = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(QDir::fromNativeSeparators(leftPath))
        .compare(QDir::cleanPath(QDir::fromNativeSeparators(rightPath)), caseSensitivity) == 0;
}
}

bool transferTabToRecovery(const QString &destinationRecoveryFile, const QJsonObject &document,
                           QString *error)
{
    if (error)
        error->clear();
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    const bool modified = document.value("modified").toBool();
    if (!validDraft(document) || (!modified && document.value("path").toString().isEmpty()))
        return fail(QObject::tr("The active tab has no document to move."));

    const QFileInfo target(destinationRecoveryFile);
    if (target.fileName().isEmpty() || !QDir().mkpath(target.absolutePath()))
        return fail(QObject::tr("The destination session folder is unavailable."));

    const QString snapshot = target.absoluteFilePath();
    QLockFile lock(snapshot + ".transfer-lock");
    if (!lock.tryLock(0))
        return fail(QObject::tr("The destination session is busy or unavailable."));
    if (target.isSymLink() || (target.exists() && !target.isFile()))
        return fail(QObject::tr("The destination session file could not be read."));

    QJsonObject state{{"version", 1}, {"documents", QJsonArray()}, {"active", -1}};
    if (target.exists()) {
        QFile input(snapshot);
        if (!input.open(QIODevice::ReadOnly))
            return fail(QObject::tr("The destination session file could not be read."));
        QJsonParseError parseError;
        state = QJsonDocument::fromJson(input.readAll(), &parseError).object();
        if (input.error() != QFileDevice::NoError || parseError.error != QJsonParseError::NoError
            || state.value("version").toInt() != 1 || !state.value("documents").isArray())
            return fail(QObject::tr("The destination session file could not be read."));
    }

    auto documents = state.value("documents").toArray();
    qsizetype match = -1;
    for (qsizetype i = 0; i < documents.size(); ++i) {
        const auto draft = documents.at(i).toObject();
        if (!validDraft(draft))
            return fail(QObject::tr("The destination session file contains an unreadable draft."));
        if (!sameDraft(draft, document))
            continue;
        if (match >= 0)
            return fail(QObject::tr("The destination session contains multiple copies of this tab."));
        match = i;
    }

    if (match >= 0) {
        const auto draft = documents.at(match).toObject();
        if (draft.value("modified").toBool() && draft != document)
            return fail(QObject::tr("The destination session has a different unsaved copy of this tab."));
        if (modified)
            documents.replace(match, document);
    } else {
        match = documents.size();
        documents.append(document);
    }

    if (state.value("active").toInt(-1) == match && state.value("documents").toArray() == documents)
        return true;
    state["documents"] = documents;
    state["active"] = match;
    const QByteArray bytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
    QSaveFile output(snapshot);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return fail(QObject::tr("Openit could not save the destination session."));
    return true;
}

WorkspaceSelector::WorkspaceSelector(QSettings &settings, QWidget *parent)
    : QToolButton(parent), m_settings(settings)
{
    setObjectName("workspaceSelector");
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setFocusPolicy(Qt::StrongFocus);
    setPopupMode(QToolButton::InstantPopup);
    setMaximumWidth(250);
    setMenu(new QMenu(this));
    menu()->setObjectName("workspaceMenu");
    connect(menu(), &QMenu::aboutToShow, this, &WorkspaceSelector::rebuildMenu);
    connect(menu(), &QMenu::aboutToShow, this, [this] { update(); });
    connect(menu(), &QMenu::aboutToHide, this, [this] { update(); });

    m_catalog.workspaces.append({defaultId, tr("Default workspace"), {}, {{defaultId, tr("General")}}});
    if (m_settings.contains(catalogKey))
        m_catalogReadable = loadCatalog(m_settings.value(catalogKey).toByteArray());
    updateLabel();
    rebuildMenu();
}

void WorkspaceSelector::paintEvent(QPaintEvent *)
{
    QStylePainter painter(this);
    QStyleOptionToolButton option;
    initStyleOption(&option);
    option.features.setFlag(QStyleOptionToolButton::HasMenu, false);

    QStyleOptionToolButton frame(option);
    frame.text.clear();
    painter.drawComplexControl(QStyle::CC_ToolButton, frame);

    option.rect = QStyle::visualRect(option.direction, rect(), rect().adjusted(0, 0, -14, 0));
    painter.drawControl(QStyle::CE_ToolButtonLabel, option);

    const qreal arrowX = option.direction == Qt::RightToLeft ? 12 : width() - 12;
    drawOpenitChevron(painter, QPointF(arrowX, height() / 2.0), option.palette.color(QPalette::ButtonText),
                      menu()->isVisible());
}

QString WorkspaceSelector::activeRecoveryFile() const
{
    return recoveryFile(m_catalog);
}

QString WorkspaceSelector::activeWorkspaceId() const
{
    return m_catalog.workspaces.at(m_catalog.activeWorkspace).id;
}

QList<WorkspaceSelector::SessionLocation> WorkspaceSelector::currentWorkspaceSessions() const
{
    QList<SessionLocation> locations;
    if (!m_catalogReadable)
        return locations;
    const auto &workspace = m_catalog.workspaces.at(m_catalog.activeWorkspace);
    locations.reserve(workspace.sessions.size());
    for (const auto &session : workspace.sessions)
        locations.append({session.name, recoveryFile(workspace, session)});
    return locations;
}

bool WorkspaceSelector::selectRecoveryFile(const QString &relativeFile)
{
    if (!m_catalogReadable)
        return false;
    const auto &workspace = m_catalog.workspaces.at(m_catalog.activeWorkspace);
    for (qsizetype i = 0; i < workspace.sessions.size(); ++i) {
        if (relativeFile != recoveryFile(workspace, workspace.sessions.at(i)))
            continue;
        if (i == workspace.activeSession)
            return true;
        Catalog next = m_catalog;
        next.workspaces[next.activeWorkspace].activeSession = i;
        return activate(std::move(next));
    }
    return false;
}

void WorkspaceSelector::setTabMoveEnabled(bool enabled)
{
    m_tabMoveEnabled = enabled;
    if (auto *choice = menu()->findChild<QComboBox *>("moveTabSession"))
        choice->setEnabled(m_tabMoveEnabled && moveActiveTab && choice->count() > 0);
}

void WorkspaceSelector::setTitleWidth(int maximum)
{
    if (maximum == maximumWidth())
        return;
    setMaximumWidth(maximum);
    updateLabel();
}

QString WorkspaceSelector::recoveryFile(const Catalog &catalog)
{
    const auto &workspace = catalog.workspaces.at(catalog.activeWorkspace);
    return recoveryFile(workspace, workspace.sessions.at(workspace.activeSession));
}

QString WorkspaceSelector::recoveryFile(const Workspace &workspace, const Session &session)
{
    if (workspace.id == defaultId && session.id == defaultId)
        return QStringLiteral("recovery-v1.json");
    return QStringLiteral("workspaces/%1/%2.json").arg(workspace.id, session.id);
}

bool WorkspaceSelector::loadCatalog(const QByteArray &bytes)
{
    const QJsonObject storedCatalog = QJsonDocument::fromJson(bytes).object();
    if (storedCatalog.value("version").toInt() != 1)
        return false;

    Catalog catalog;
    QSet<QString> workspaceIds;
    const auto records = storedCatalog.value("workspaces").toArray();
    const QString activeWorkspace = storedCatalog.value("activeWorkspace").toString();
    for (const QJsonValue &record : records) {
        const auto dataWorkspace = record.toObject();
        Workspace workspace {dataWorkspace.value("id").toString(), dataWorkspace.value("name").toString(),
                             dataWorkspace.value("icon").toString(), {}};
        if (!validId(workspace.id) || !validName(workspace.name) || workspaceIds.contains(workspace.id)
            || !validWorkspaceIcon(workspace.icon))
            return false;
        workspaceIds.insert(workspace.id);

        const QString activeSession = dataWorkspace.value("activeSession").toString();
        QSet<QString> sessionIds;
        const auto sessions = dataWorkspace.value("sessions").toArray();
        for (const QJsonValue &sessionRecord : sessions) {
            const auto dataSession = sessionRecord.toObject();
            Session session {dataSession.value("id").toString(), dataSession.value("name").toString()};
            if (!validId(session.id) || !validName(session.name) || sessionIds.contains(session.id))
                return false;
            sessionIds.insert(session.id);
            if (session.id == activeSession)
                workspace.activeSession = workspace.sessions.size();
            workspace.sessions.append(std::move(session));
        }
        if (workspace.sessions.isEmpty())
            return false;
        if (workspace.id == activeWorkspace)
            catalog.activeWorkspace = catalog.workspaces.size();
        catalog.workspaces.append(std::move(workspace));
    }
    if (catalog.workspaces.isEmpty() || !workspaceIds.contains(defaultId))
        return false;

    m_catalog = std::move(catalog);
    return true;
}

bool WorkspaceSelector::saveCatalog(const Catalog &catalog)
{
    if (!m_catalogReadable)
        return false;
    QJsonArray workspaces;
    for (const Workspace &workspace : catalog.workspaces) {
        QJsonArray sessions;
        for (const Session &session : workspace.sessions)
            sessions.append(QJsonObject{{"id", session.id}, {"name", session.name}});
        workspaces.append(QJsonObject{{"id", workspace.id}, {"name", workspace.name}, {"icon", workspace.icon},
                                     {"activeSession", workspace.sessions.at(workspace.activeSession).id},
                                     {"sessions", sessions}});
    }
    const QJsonObject storedCatalog {{"version", 1},
        {"activeWorkspace", catalog.workspaces.at(catalog.activeWorkspace).id}, {"workspaces", workspaces}};
    const QVariant previous = m_settings.value(catalogKey);
    m_settings.setValue(catalogKey, QJsonDocument(storedCatalog).toJson(QJsonDocument::Compact));
    m_settings.sync();
    if (m_settings.status() == QSettings::NoError)
        return true;

    if (previous.isValid())
        m_settings.setValue(catalogKey, previous);
    else
        m_settings.remove(catalogKey);
    QMessageBox::warning(this, tr("Workspaces"), tr("Openit could not save workspace settings."));
    return false;
}

bool WorkspaceSelector::activate(Catalog catalog)
{
    const QString destination = recoveryFile(catalog);
    const bool changingSession = destination != activeRecoveryFile();
    if (changingSession && prepareSwitch && !prepareSwitch(destination))
        return false;
    if (!saveCatalog(catalog))
        return false;
    m_catalog = std::move(catalog);
    updateLabel();
    if (changingSession && switched)
        switched();
    return true;
}

void WorkspaceSelector::updateLabel()
{
    const Workspace &workspace = m_catalog.workspaces.at(m_catalog.activeWorkspace);
    const Session &session = workspace.sessions.at(workspace.activeSession);
    const QString current = QStringLiteral("%1 / %2").arg(withIcon(workspace.name, workspace.icon), session.name);
    setText(menuLabel(fontMetrics().elidedText(current, Qt::ElideMiddle, qMax(0, maximumWidth() - 38))));
    setToolTip(current);
    setAccessibleName(tr("Workspace and session, %1").arg(current));
}

void WorkspaceSelector::rebuildMenu()
{
    QMenu *selection = menu();
    selection->clear();

    auto *card = new QWidget;
    card->setObjectName("workspacePanel");
    card->setAttribute(Qt::WA_StyledBackground);
    card->setMinimumWidth(316);
    auto *layout = new QGridLayout(card);
    layout->setContentsMargins(12, 9, 12, 12);
    layout->setVerticalSpacing(7);
    layout->setColumnStretch(0, 1);
    layout->setColumnStretch(1, 1);

    auto *header = new QLabel(tr("Workspaces and sessions"), card);
    header->setObjectName("workspacePanelTitle");
    QFont headingFont = header->font();
    headingFont.setBold(true);
    header->setFont(headingFont);
    layout->addWidget(header, 0, 0);
    auto *close = new QPushButton(QStringLiteral("×"), card);
    close->setObjectName("closeWorkspacePanel");
    close->setAccessibleName(tr("Close workspaces and sessions"));
    close->setToolTip(tr("Close"));
    close->setFixedSize(26, 26);
    layout->addWidget(close, 0, 1, Qt::AlignRight);
    connect(close, &QPushButton::clicked, selection, &QMenu::close);

    auto *panel = new QWidgetAction(selection);
    panel->setDefaultWidget(card);
    selection->addAction(panel);
    if (!m_catalogReadable) {
        auto *message = new QLabel(tr("Workspace settings could not be read."), card);
        message->setWordWrap(true);
        layout->addWidget(message, 1, 0, 1, 2);
        return;
    }

    const auto addChoice = [card, layout](const QString &text, const char *name, int row) {
        auto *label = new QLabel(text, card);
        label->setObjectName("workspacePanelLabel");
        auto *choice = createOpenitChoice(card);
        choice->setObjectName(name);
        choice->setAccessibleName(text);
        label->setBuddy(choice);
        layout->addWidget(label, row, 0, 1, 2);
        layout->addWidget(choice, row + 1, 0, 1, 2);
        return choice;
    };
    const auto makeButton = [this, card, selection](const QString &text, const char *name, auto command) {
        auto *button = new QPushButton(text, card);
        button->setObjectName(name);
        connect(button, &QPushButton::clicked, this, [selection, command] {
            selection->close();
            command();
        });
        return button;
    };

    auto *workspaces = addChoice(tr("Workspace"), "workspaceSelect", 1);
    for (const auto &workspace : m_catalog.workspaces)
        workspaces->addItem(withIcon(workspace.name, workspace.icon));
    workspaces->setCurrentIndex(static_cast<int>(m_catalog.activeWorkspace));
    connect(workspaces, &QComboBox::activated, this, [this, selection](int index) {
        if (index < 0 || index >= m_catalog.workspaces.size() || index == m_catalog.activeWorkspace)
            return;
        selection->close();
        Catalog next = m_catalog;
        next.activeWorkspace = index;
        activate(std::move(next));
    });
    layout->addWidget(makeButton(tr("New workspace"), "newWorkspace", [this] { editWorkspace(true); }), 3, 0);
    layout->addWidget(makeButton(tr("Edit workspace"), "editWorkspace", [this] { editWorkspace(false); }), 3, 1);

    const auto &workspace = m_catalog.workspaces.at(m_catalog.activeWorkspace);
    auto *remove = makeButton(tr("Delete workspace…"), "deleteWorkspace", [this] { deleteWorkspace(); });
    remove->setEnabled(workspace.id != defaultId);
    if (!remove->isEnabled())
        remove->setToolTip(tr("The default workspace is required."));
    layout->addWidget(remove, 4, 0, 1, 2, Qt::AlignLeading);

    auto *line = new QFrame(card);
    line->setObjectName("workspaceSectionDivider");
    line->setFrameShape(QFrame::HLine);
    layout->addWidget(line, 5, 0, 1, 2);

    auto *sessions = addChoice(tr("Tab session"), "sessionSelect", 6);
    if (browseAllTabs)
        sessions->addItem(tr("All tabs…"));
    for (const auto &session : workspace.sessions)
        sessions->addItem(session.name, recoveryFile(workspace, session));
    sessions->setCurrentIndex(sessions->findData(activeRecoveryFile()));
    connect(sessions, &QComboBox::activated, this, [this, selection, sessions](int index) {
        if (index < 0)
            return;
        const QString session = sessions->itemData(index).toString();
        if (session == activeRecoveryFile())
            return;
        selection->close();
        if (session.isEmpty()) {
            if (browseAllTabs)
                browseAllTabs();
        } else {
            selectRecoveryFile(session);
        }
    });
    layout->addWidget(makeButton(tr("New session"), "newSession", [this] { editSession(true); }), 8, 0);
    layout->addWidget(makeButton(tr("Rename session"), "renameSession", [this] { editSession(false); }), 8, 1);

    auto *move = addChoice(tr("Move active tab to"), "moveTabSession", 9);
    for (qsizetype index = 0; index < workspace.sessions.size(); ++index) {
        if (index != workspace.activeSession) {
            const auto &session = workspace.sessions.at(index);
            move->addItem(session.name, recoveryFile(workspace, session));
        }
    }
    move->setPlaceholderText(tr("Choose a session"));
    move->setCurrentIndex(-1);
    move->setEnabled(m_tabMoveEnabled && moveActiveTab && move->count() > 0);
    connect(move, &QComboBox::activated, this, [this, selection, move](int index) {
        const QString destination = move->itemData(index).toString();
        if (m_tabMoveEnabled && moveActiveTab && !destination.isEmpty() && destination != activeRecoveryFile()) {
            selection->close();
            moveActiveTab(destination);
        }
    });
}

void WorkspaceSelector::editWorkspace(bool create)
{
    Catalog next = m_catalog;
    const qsizetype active = next.activeWorkspace;
    const Workspace &workspace = next.workspaces.at(active);
    QString name = create ? QString() : workspace.name;
    QString icon = create ? QString() : workspace.icon;
    if (!editName(this, create ? tr("New workspace") : tr("Edit workspace"), &name, &icon,
                  [&](const QString &candidate) { return hasDuplicateName(next.workspaces, candidate, create ? -1 : active); }))
        return;
    if (create) {
        next.activeWorkspace = next.workspaces.size();
        next.workspaces.append({newId(), name, icon, {{newId(), tr("General")}}});
    } else {
        next.workspaces[active].name = name;
        next.workspaces[active].icon = icon;
    }
    activate(std::move(next));
}

void WorkspaceSelector::deleteWorkspace()
{
    const auto &workspace = m_catalog.workspaces.at(m_catalog.activeWorkspace);
    const QString id = workspace.id;
    if (id == defaultId)
        return;

    QMessageBox confirm(QMessageBox::Warning, tr("Delete workspace"),
                        tr("Delete “%1”?").arg(workspace.name), QMessageBox::Cancel, this);
    confirm.setTextFormat(Qt::PlainText);
    confirm.setInformativeText(tr("The workspace and its sessions will be removed from Openit. "
                                  "Document files and local recovery snapshots will be kept."));
    confirm.setDefaultButton(QMessageBox::Cancel);
    confirm.setEscapeButton(QMessageBox::Cancel);
    auto *remove = confirm.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    remove->setObjectName("confirmDeleteWorkspace");
    confirm.exec();
    if (confirm.clickedButton() != remove || m_catalog.workspaces.at(m_catalog.activeWorkspace).id != id)
        return;

    Catalog next = m_catalog;
    next.workspaces.removeAt(next.activeWorkspace);
    const auto fallback = std::find_if(next.workspaces.cbegin(), next.workspaces.cend(),
                                      [](const Workspace &entry) { return entry.id == defaultId; });
    if (fallback == next.workspaces.cend())
        return;
    next.activeWorkspace = fallback - next.workspaces.cbegin();
    activate(std::move(next));
}

void WorkspaceSelector::editSession(bool create)
{
    Catalog next = m_catalog;
    Workspace &workspace = next.workspaces[next.activeWorkspace];
    const qsizetype active = workspace.activeSession;
    QString name = create ? QString() : workspace.sessions.at(active).name;
    if (!editName(this, create ? tr("New session") : tr("Rename session"), &name, nullptr,
                  [&](const QString &candidate) { return hasDuplicateName(workspace.sessions, candidate, create ? -1 : active); }))
        return;
    if (create) {
        workspace.activeSession = workspace.sessions.size();
        workspace.sessions.append({newId(), name});
    } else {
        workspace.sessions[active].name = name;
    }
    activate(std::move(next));
}
