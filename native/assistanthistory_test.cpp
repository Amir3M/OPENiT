#include "assistanthistory.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

class AssistantHistoryTest : public QObject {
    Q_OBJECT

private slots:
    void restoresCompletedOutputAndUnfinishedDrafts()
    {
        QTemporaryDir profile;
        QVERIFY(profile.isValid());
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString otherId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const AssistantHistory original(profile.path(), "workspace", "ollama");
        AssistantHistoryChat completed;
        completed.id = id;
        completed.output = QStringLiteral("## پاسخ کامل");
        completed.outputComplete = true;
        completed.usedContext = true;
        completed.turns = {{QStringLiteral("این بخش را توضیح بده"), completed.output}};
        QVERIFY(original.save(completed));

        AssistantHistoryChat unfinished;
        unfinished.id = otherId;
        unfinished.draft = QStringLiteral("یک سؤال تازه");
        unfinished.contentMode = false;
        unfinished.output = QStringLiteral("بخشی از پاسخ");
        QVERIFY(original.save(unfinished));

        const AssistantHistory reopened(profile.path(), "workspace", "ollama");
        QCOMPARE(reopened.entries().size(), 2);
        const auto read = reopened.load(id);
        QVERIFY(read);
        QCOMPARE(read->turns, completed.turns);
        QCOMPARE(read->output, completed.output);
        QVERIFY(read->outputComplete);
        QVERIFY(read->usedContext);
        const auto partial = reopened.load(otherId);
        QVERIFY(partial);
        QCOMPARE(partial->draft, unfinished.draft);
        QCOMPARE(partial->output, unfinished.output);
        QVERIFY(!partial->contentMode);
        QVERIFY(!partial->outputComplete);

        const auto filePath = QDir(profile.path()).filePath("assistant-history-v1/"
            + reopened.selectionKey().section(u'/', -1) + u'/' + id + ".json");
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto persisted = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(persisted.keys(), QStringList({"contentMode", "draft", "output", "outputComplete",
                                                "turns", "usedContext", "version"}));
        QCOMPARE(persisted.value("turns").toArray().first().toObject().keys(), QStringList({"output", "prompt"}));
    }

    void isolatesProvidersWorkspacesAndProfiles()
    {
        QTemporaryDir profile;
        QTemporaryDir otherProfile;
        QVERIFY(profile.isValid() && otherProfile.isValid());
        const AssistantHistory local(profile.path(), "workspace-1", "ollama");
        const AssistantHistory remote(profile.path(), "workspace-1", "gemini");
        const AssistantHistory otherWorkspace(profile.path(), "workspace-2", "ollama");
        const AssistantHistory isolated(otherProfile.path(), "workspace-1", "ollama");
        AssistantHistoryChat chat;
        chat.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        chat.draft = "Local draft";
        QVERIFY(local.save(chat));
        QVERIFY(!remote.load(chat.id) && !otherWorkspace.load(chat.id) && !isolated.load(chat.id));
        QVERIFY(remote.entries().isEmpty() && otherWorkspace.entries().isEmpty() && isolated.entries().isEmpty());
        QVERIFY(local.selectionKey() != remote.selectionKey());
        QVERIFY(local.selectionKey() != otherWorkspace.selectionKey());

        chat.draft.clear();
        QVERIFY(local.save(chat));
        QVERIFY(local.entries().isEmpty());
        QVERIFY(!local.load("../some-other-file"));
    }
};

QTEST_APPLESS_MAIN(AssistantHistoryTest)
#include "assistanthistory_test.moc"
