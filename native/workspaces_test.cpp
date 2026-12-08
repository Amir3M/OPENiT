#include "workspaces.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>
#include <QtTest>

namespace {
QWidget *workspacePanel(WorkspaceSelector &selector)
{
    QMetaObject::invokeMethod(selector.menu(), "aboutToShow", Qt::DirectConnection);
    auto *action = qobject_cast<QWidgetAction *>(selector.menu()->actions().value(0));
    return action ? action->defaultWidget() : nullptr;
}

QPushButton *command(WorkspaceSelector &selector, const char *name)
{
    auto *panel = workspacePanel(selector);
    return panel ? panel->findChild<QPushButton *>(QString::fromLatin1(name)) : nullptr;
}

bool activateChoice(QComboBox *choice, int index)
{
    if (!choice || !choice->isEnabled() || index < 0 || index >= choice->count())
        return false;
    choice->setCurrentIndex(index);
    return QMetaObject::invokeMethod(choice, "activated", Qt::DirectConnection, Q_ARG(int, index));
}

bool submitName(WorkspaceSelector &selector, QPushButton *button, const QString &name, const QString &icon = {})
{
    if (!button)
        return false;
    bool enabled = false;
    bool foundIcon = icon.isEmpty();
    QTimer::singleShot(0, &selector, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        Q_ASSERT(dialog);
        auto *input = dialog->findChild<QLineEdit *>("workspaceName");
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        for (auto *choice : dialog->findChildren<QToolButton *>("workspaceIconChoice")) {
            if (choice->property("iconValue").toString() != icon)
                continue;
            if (auto *category = dialog->findChild<QComboBox *>("workspaceIconCategory");
                category && !icon.isEmpty())
                category->setCurrentIndex(choice->property("iconCategory").toInt());
            choice->click();
            foundIcon = choice->isChecked();
            break;
        }
        input->setText(name);
        enabled = buttons->button(QDialogButtonBox::Ok)->isEnabled();
        if (enabled)
            dialog->accept();
        else
            dialog->reject();
    });
    button->click();
    return enabled && foundIcon;
}

bool answerWorkspaceRemoval(WorkspaceSelector &selector, bool accept)
{
    auto *button = command(selector, "deleteWorkspace");
    if (!button || !button->isEnabled())
        return false;
    bool answered = false;
    QTimer::singleShot(0, &selector, [&] {
        auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        Q_ASSERT(dialog);
        auto *confirm = dialog->findChild<QPushButton *>("confirmDeleteWorkspace");
        if (accept && confirm) {
            answered = true;
            confirm->click();
        } else {
            answered = !accept;
            dialog->button(QMessageBox::Cancel)->click();
        }
    });
    button->click();
    return answered;
}

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readBytes(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray snapshot(const QJsonArray &documents)
{
    const QJsonObject state{{"version", 1}, {"documents", documents}, {"active", 0}, {"extra", "kept"}};
    return QJsonDocument(state).toJson(QJsonDocument::Compact);
}
}

class WorkspacesTest : public QObject {
    Q_OBJECT

private slots:
    void createsAndRestoresContexts();
    void deletesCustomWorkspaceWithoutLosingRecoverySnapshots();
    void preservesInvalidCatalog();
    void movesTabToAnotherSession();
    void copiesDraftBeforeSourceRemoval();
    void protectsUnreadableOrConflictingDestination();
    void retriesAnUnnamedDraftWithoutCollapsingDistinctTabs();
};

void WorkspacesTest::createsAndRestoresContexts()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString file = directory.filePath("openit.ini");
    QSettings settings(file, QSettings::IniFormat);
    WorkspaceSelector selector(settings);
    const QString defaultFile = QStringLiteral("recovery-v1.json");
    QCOMPARE(selector.activeRecoveryFile(), defaultFile);

    QString previous;
    QString proposed;
    bool allow = false;
    int switchedCount = 0;
    selector.prepareSwitch = [&](const QString &destination) {
        previous = selector.activeRecoveryFile();
        proposed = destination;
        return allow;
    };
    selector.switched = [&] { ++switchedCount; };

    const QString workspaceName = QStringLiteral("یادداشت‌های پژوهشی");
    QVERIFY(submitName(selector, command(selector, "newWorkspace"), workspaceName, QStringLiteral("📚")));
    QCOMPARE(selector.activeRecoveryFile(), defaultFile);
    QCOMPARE(previous, defaultFile);
    QVERIFY(proposed.startsWith("workspaces/"));
    QVERIFY(!settings.contains("workspaceCatalog"));
    QCOMPARE(switchedCount, 0);

    allow = true;
    QVERIFY(submitName(selector, command(selector, "newWorkspace"), workspaceName, QStringLiteral("📚")));
    const QString workspaceFile = selector.activeRecoveryFile();
    QVERIFY(workspaceFile.startsWith("workspaces/"));
    QCOMPARE(workspaceFile, proposed);
    QVERIFY(selector.toolTip().contains(QStringLiteral("📚")));
    QCOMPARE(switchedCount, 1);
    const QString fullTooltip = selector.toolTip();
    const QString accessibleTitle = selector.accessibleName();
    selector.setTitleWidth(100);
    QVERIFY(selector.text().contains(QChar(0x2026)));
    QCOMPARE(selector.toolTip(), fullTooltip);
    QCOMPARE(selector.accessibleName(), accessibleTitle);
    selector.setTitleWidth(250);
    QVERIFY(!submitName(selector, command(selector, "newWorkspace"), " " + workspaceName + " "));
    QCOMPARE(switchedCount, 1);
    QVERIFY(submitName(selector, command(selector, "editWorkspace"), workspaceName, QStringLiteral("🚀")));
    QVERIFY(selector.toolTip().contains(QStringLiteral("🚀")));
    QCOMPARE(switchedCount, 1);

    QVERIFY(submitName(selector, command(selector, "newSession"), "Notes"));
    QCOMPARE(previous, workspaceFile);
    const QString notesFile = selector.activeRecoveryFile();
    QVERIFY(notesFile != workspaceFile);
    QCOMPARE(switchedCount, 2);
    QVERIFY(!submitName(selector, command(selector, "newSession"), " NOTES "));
    QVERIFY(submitName(selector, command(selector, "renameSession"), "Research notes"));
    QCOMPARE(selector.activeRecoveryFile(), notesFile);
    QCOMPARE(switchedCount, 2);

    QSettings reopenedSettings(file, QSettings::IniFormat);
    WorkspaceSelector reopened(reopenedSettings);
    QCOMPARE(reopened.activeRecoveryFile(), notesFile);
    QVERIFY(reopened.toolTip().contains("Research notes"));
    QVERIFY(reopened.toolTip().contains(QStringLiteral("🚀")));
    auto *workspaces = workspacePanel(reopened)->findChild<QComboBox *>("workspaceSelect");
    QVERIFY(activateChoice(workspaces, 0));
    QCOMPARE(reopened.activeRecoveryFile(), defaultFile);
}

void WorkspacesTest::deletesCustomWorkspaceWithoutLosingRecoverySnapshots()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString file = directory.filePath("openit.ini");
    QSettings settings(file, QSettings::IniFormat);
    WorkspaceSelector selector(settings);
    const QString defaultRecovery = selector.activeRecoveryFile();
    auto *removeDefault = command(selector, "deleteWorkspace");
    QVERIFY(removeDefault && !removeDefault->isEnabled());

    QVERIFY(submitName(selector, command(selector, "newWorkspace"), "Research"));
    const QString generalFile = directory.filePath(selector.activeRecoveryFile());
    QVERIFY(submitName(selector, command(selector, "newSession"), "Notes"));
    const QString activeRecovery = selector.activeRecoveryFile();
    const QString notesFile = directory.filePath(activeRecovery);
    QVERIFY(QDir().mkpath(QFileInfo(notesFile).absolutePath()));
    const QByteArray draft = snapshot({ QJsonObject{{"path", ""}, {"modified", true}, {"source", "Unsaved notes"}} });
    QVERIFY(writeBytes(generalFile, snapshot({})));
    QVERIFY(writeBytes(notesFile, draft));
    const QByteArray catalog = settings.value("workspaceCatalog").toByteArray();

    QVERIFY(answerWorkspaceRemoval(selector, false));
    QCOMPARE(selector.activeRecoveryFile(), activeRecovery);
    QCOMPARE(settings.value("workspaceCatalog").toByteArray(), catalog);

    bool allow = false;
    int switches = 0;
    QString preparedDestination;
    selector.prepareSwitch = [&](const QString &destination) {
        preparedDestination = destination;
        return allow;
    };
    selector.switched = [&] { ++switches; };
    QVERIFY(answerWorkspaceRemoval(selector, true));
    QCOMPARE(selector.activeRecoveryFile(), activeRecovery);
    QCOMPARE(settings.value("workspaceCatalog").toByteArray(), catalog);
    QCOMPARE(preparedDestination, defaultRecovery);
    QCOMPARE(switches, 0);

    allow = true;
    QVERIFY(answerWorkspaceRemoval(selector, true));
    QCOMPARE(selector.activeRecoveryFile(), defaultRecovery);
    QCOMPARE(switches, 1);
    QCOMPARE(readBytes(generalFile), snapshot({}));
    QCOMPARE(readBytes(notesFile), draft);
    QSettings restoredSettings(file, QSettings::IniFormat);
    WorkspaceSelector restored(restoredSettings);
    QCOMPARE(restored.activeRecoveryFile(), defaultRecovery);
    auto *workspaces = workspacePanel(restored)->findChild<QComboBox *>("workspaceSelect");
    QVERIFY(workspaces && workspaces->count() == 1);
    QVERIFY(!restored.selectRecoveryFile(activeRecovery));
}

void WorkspacesTest::preservesInvalidCatalog()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath("openit.ini"), QSettings::IniFormat);
    const QByteArray invalid = R"({"version":1,"workspaces":[{"id":"../../wrong"}]})";
    settings.setValue("workspaceCatalog", invalid);
    WorkspaceSelector selector(settings);
    QCOMPARE(selector.activeRecoveryFile(), "recovery-v1.json");
    QVERIFY(!command(selector, "newWorkspace"));
    QCOMPARE(settings.value("workspaceCatalog").toByteArray(), invalid);
}

void WorkspacesTest::movesTabToAnotherSession()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath("openit.ini"), QSettings::IniFormat);
    WorkspaceSelector selector(settings);
    const QString general = selector.activeRecoveryFile();
    QVERIFY(submitName(selector, command(selector, "newSession"), "Notes"));
    const QString notes = selector.activeRecoveryFile();
    QVERIFY(general != notes);

    QString destination;
    selector.moveActiveTab = [&](const QString &file) {
        destination = file;
        return true;
    };
    auto *disabledMove = workspacePanel(selector)->findChild<QComboBox *>("moveTabSession");
    QVERIFY(disabledMove && !disabledMove->isEnabled());
    selector.setTabMoveEnabled(true);
    auto *move = workspacePanel(selector)->findChild<QComboBox *>("moveTabSession");
    QVERIFY(move && move->isEnabled());
    QCOMPARE(move->count(), 1);
    QCOMPARE(move->itemData(0).toString(), general);
    QVERIFY(activateChoice(move, 0));
    QCOMPARE(destination, general);
    QCOMPARE(selector.activeRecoveryFile(), notes);
    const auto sessions = selector.currentWorkspaceSessions();
    QCOMPARE(sessions.size(), 2);
    QCOMPARE(sessions.at(0).name, "General");
    QCOMPARE(sessions.at(0).recoveryFile, general);
    QCOMPARE(sessions.at(1).recoveryFile, notes);
    QVERIFY(!selector.selectRecoveryFile("../invalid.json"));
    int navigatorOpens = 0;
    selector.browseAllTabs = [&] { ++navigatorOpens; };
    auto *sessionChoice = workspacePanel(selector)->findChild<QComboBox *>("sessionSelect");
    QVERIFY(sessionChoice && sessionChoice->count() == 3);
    QVERIFY(activateChoice(sessionChoice, 0));
    QCOMPARE(navigatorOpens, 1);
    QCOMPARE(selector.activeRecoveryFile(), notes);
    selector.prepareSwitch = [](const QString &) { return false; };
    QVERIFY(!selector.selectRecoveryFile(general));
    QCOMPARE(selector.activeRecoveryFile(), notes);
    selector.prepareSwitch = {};
    QVERIFY(selector.selectRecoveryFile(general));
    QCOMPARE(selector.activeRecoveryFile(), general);
}

void WorkspacesTest::copiesDraftBeforeSourceRemoval()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString sourcePath = directory.filePath("origin.json");
    const QString destination = directory.filePath("destination.json");
    const QJsonObject first{{"path", "first.md"}, {"modified", false}};
    const QJsonObject clean{{"path", "readme.md"}, {"modified", false}};
    const QJsonObject dirty{{"path", "readme.md"}, {"modified", true}, {"source", QStringLiteral("نیم‌فاصله")},
                            {"revision", "abcd"}, {"alias", "Draft"}};
    const QByteArray origin = snapshot({dirty});
    QVERIFY(writeBytes(sourcePath, origin));
    QVERIFY(writeBytes(destination, snapshot({first, clean})));
    QString error;
    QVERIFY2(transferTabToRecovery(destination, dirty, &error), qPrintable(error));
    QCOMPARE(readBytes(sourcePath), origin);
    const QByteArray updated = readBytes(destination);
    const auto state = QJsonDocument::fromJson(updated).object();
    QCOMPARE(state.value("active").toInt(), 1);
    QCOMPARE(state.value("extra").toString(), "kept");
    const QJsonArray expected{first, dirty};
    QCOMPARE(state.value("documents").toArray(), expected);
    QVERIFY2(transferTabToRecovery(destination, dirty, &error), qPrintable(error));
    QCOMPARE(readBytes(destination), updated);
}

void WorkspacesTest::protectsUnreadableOrConflictingDestination()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("destination.json");
    const QJsonObject oldDraft{{"path", "readme.md"}, {"modified", true}, {"source", "Earlier draft"}};
    const QJsonObject newDraft{{"path", "readme.md"}, {"modified", true}, {"source", "New draft"}};
    QString error;
    for (const QByteArray &before : {QByteArray("{"), snapshot({QJsonValue()}), snapshot({oldDraft})}) {
        QVERIFY(writeBytes(path, before));
        QVERIFY(!transferTabToRecovery(path, newDraft, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(readBytes(path), before);
    }

    const QByteArray before = snapshot({});
    QVERIFY(writeBytes(path, before));
    QLockFile lock(path + ".transfer-lock");
    QVERIFY(lock.tryLock(0));
    QVERIFY(!transferTabToRecovery(path, newDraft, &error));
    QCOMPARE(readBytes(path), before);
}

void WorkspacesTest::retriesAnUnnamedDraftWithoutCollapsingDistinctTabs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString destination = directory.filePath("sessions/destination.json");
    const QJsonObject first{{"path", ""}, {"modified", true}, {"source", "Same text"}, {"transferId", "first"}};
    QJsonObject second = first;
    second["transferId"] = "second";
    QVERIFY(transferTabToRecovery(destination, first));
    QVERIFY(transferTabToRecovery(destination, second));
    QVERIFY(transferTabToRecovery(destination, first));
    const auto state = QJsonDocument::fromJson(readBytes(destination)).object();
    QCOMPARE(state.value("active").toInt(), 0);
    const QJsonArray expected{first, second};
    QCOMPARE(state.value("documents").toArray(), expected);
}

QTEST_MAIN(WorkspacesTest)
#include "workspaces_test.moc"
