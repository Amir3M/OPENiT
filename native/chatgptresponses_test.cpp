#include "chatgptresponses.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <cstring>

namespace {
struct Response {
    int status;
    QList<QByteArray> chunks;
};

class ScriptedReply final : public QNetworkReply {
public:
    ScriptedReply(QNetworkAccessManager::Operation method, const QNetworkRequest &request,
                  Response response, QObject *parent)
        : QNetworkReply(parent), chunks(std::move(response.chunks))
    {
        setOperation(method);
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, response.status);
        setRawHeader("x-request-id", "req_test");
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0, this, [this] { deliver(); });
    }

    void abort() override
    {
        if (!isFinished()) {
            setError(QNetworkReply::OperationCanceledError, QStringLiteral("Test request cancelled"));
            setFinished(true);
            emit finished();
        }
    }

    [[nodiscard]] qint64 bytesAvailable() const override
    {
        return data.size() + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char *buffer, qint64 maxSize) override
    {
        const auto size = qMin<qint64>(maxSize, data.size());
        if (size == 0)
            return isFinished() ? -1 : 0;
        std::memcpy(buffer, data.constData(), static_cast<size_t>(size));
        data.remove(0, size);
        return size;
    }

private:
    void deliver()
    {
        if (isFinished())
            return;
        if (chunks.isEmpty()) {
            setFinished(true);
            emit finished();
            return;
        }
        data += chunks.takeFirst();
        emit readyRead();
        QTimer::singleShot(0, this, [this] { deliver(); });
    }

    QList<QByteArray> chunks;
    QByteArray data;
};

class ScriptedNetwork final : public QNetworkAccessManager {
public:
    struct Call {
        Operation method;
        QNetworkRequest request;
        QByteArray body;
    };

    QList<Call> calls;
    QList<Response> script;

protected:
    QNetworkReply *createRequest(Operation method, const QNetworkRequest &request, QIODevice *outgoing) override
    {
        calls.append(Call{method, request, outgoing ? outgoing->readAll() : QByteArray()});
        Response response = script.isEmpty() ? Response{500, {}} : script.takeFirst();
        return new ScriptedReply(method, request, std::move(response), this);
    }
};

Response modelCatalog()
{
    return {200, {R"({"models":[{"slug":"gpt-6.2-sol","visibility":"hidden"},{"slug":"gpt-6.1-sol","visibility":"list"}]})"}};
}
}

class ChatGptResponsesTest final : public QObject {
    Q_OBJECT

private slots:
    void sendsTextUsingAccountModelAndCompletesSplitStream()
    {
        ScriptedNetwork network;
        network.script = {modelCatalog(), {200, {
            "event: response.output_text.delta\r\n"
            "data: {\"type\":\"response.output_text.delta\",\"delta\":\"# ",
            QStringLiteral("درسنامه\"}\r\n\r").toUtf8(),
            "\n: comment\rdata: {\"type\":\"response.output_text.delta\",\"delta\":\"!\"}\r\r"
            "data: {\"type\":\"response.completed\"}\n\n"
        }}};
        ChatGptResponses client(network);
        QSignalSpy finished(&client, &ChatGptResponses::finished);
        QSignalSpy output(&client, &ChatGptResponses::outputUpdated);
        QSignalSpy errors(&client, &ChatGptResponses::errorOccurred);

        client.generate("mock-access-token", "Write a lesson in Markdown.", QStringLiteral("خلاصهٔ درس"));
        QVERIFY(client.isBusy());
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
        QCOMPARE(output.last().first().toString(), QStringLiteral("# درسنامه!"));
        QVERIFY(errors.isEmpty());
        QVERIFY(!client.isBusy());

        QCOMPARE(network.calls.size(), 2);
        QCOMPARE(network.calls[0].request.url(), QUrl("https://api.openai.com/v1/models"));
        QCOMPARE(network.calls[0].method, QNetworkAccessManager::GetOperation);
        const auto &call = network.calls[1];
        QCOMPARE(call.request.url(), QUrl("https://api.openai.com/v1/responses"));
        QCOMPARE(call.method, QNetworkAccessManager::PostOperation);
        QCOMPARE(call.request.rawHeader("Authorization"), QByteArray("Bearer mock-access-token"));
        QCOMPARE(call.request.rawHeader("Accept"), QByteArray("text/event-stream"));
        const auto body = QJsonDocument::fromJson(call.body).object();
        QCOMPARE(body.value("model").toString(), QStringLiteral("gpt-6.1-sol"));
        QCOMPARE(body.value("instructions").toString(), QStringLiteral("Write a lesson in Markdown."));
        QCOMPARE(body.value("store"), QJsonValue(false));
        QCOMPARE(body.value("stream"), QJsonValue(true));
        QVERIFY(!body.contains("tools"));
        const auto input = body.value("input").toArray();
        QCOMPARE(input.size(), 1);
        QCOMPARE(input.first().toObject().value("role").toString(), QStringLiteral("user"));
        QCOMPARE(input.first().toObject().value("content").toString(), QStringLiteral("خلاصهٔ درس"));
    }

    void sendsFollowUpHistoryAndRendersOnlyValidWebSources()
    {
        ScriptedNetwork network;
        network.script = {modelCatalog(), {200, {
            R"event(data: {"type":"response.completed","response":{"output":[{"type":"message","role":"assistant","content":[{"type":"output_text","text":"A useful reading list.","annotations":[{"type":"url_citation","url":"https://example.org/lesson","title":"An [article]"},{"type":"url_citation","url":"https://example.org/lesson","title":"Duplicate"},{"type":"url_citation","url":"http://example.org/next","title":""},{"type":"url_citation","url":"javascript:alert(1)","title":"Unsafe"},{"type":"url_citation","url":"https://user:secret@example.org/hidden","title":"Credentials"},{"type":"file_citation","url":"https://example.org/file","title":"File"}]}]}]}})event"
            "\n\n"
        }}};
        ChatGptResponses client(network);
        QSignalSpy finished(&client, &ChatGptResponses::finished);
        QSignalSpy output(&client, &ChatGptResponses::outputUpdated);
        const QJsonArray history{
            QJsonObject{{"role", "user"}, {"content", "Explain the topic."}},
            QJsonObject{{"role", "assistant"}, {"content", "Here is a lesson."}},
            QJsonObject{{"role", "system"}, {"content", "Do not send this history entry."}}
        };

        client.generate("mock-access-token", "Write Markdown.", "Find articles about that.", history, true);
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().first().toBool());
        QCOMPARE(network.calls.size(), 2);
        const auto body = QJsonDocument::fromJson(network.calls.last().body).object();
        const QJsonArray expectedInput{
            history.at(0), history.at(1), QJsonObject{{"role", "user"}, {"content", "Find articles about that."}}
        };
        QCOMPARE(body.value("input").toArray(), expectedInput);
        const QJsonArray expectedTools{QJsonObject{{"type", "web_search"}}};
        QCOMPARE(body.value("tools").toArray(), expectedTools);
        QCOMPARE(output.last().first().toString(), QStringLiteral(
            "A useful reading list.\n\n## Sources\n\n"
            "- [An \\[article\\]](<https://example.org/lesson>)\n"
            "- [example.org](<http://example.org/next>)"));
    }

    void keepsSelectedAttachmentsInTheCorrectUserTurn()
    {
        ScriptedNetwork network;
        network.script = {modelCatalog(), {200, {
            "data: {\"type\":\"response.output_text.delta\",\"delta\":\"Attached files read.\"}\n\n"
            "data: {\"type\":\"response.completed\"}\n\n"
        }}};
        ChatGptResponses client(network);
        QSignalSpy finished(&client, &ChatGptResponses::finished);
        const QJsonObject file{ { "type", "input_file" }, { "filename", "report.pdf" },
                                { "file_data", "data:application/pdf;base64,AAAA" } };
        const QJsonObject image{ { "type", "input_image" }, { "image_url", "data:image/png;base64,BBBB" } };
        const QJsonObject remote{ { "type", "input_image" }, { "image_url", "https://example.org/image.png" } };
        const QJsonArray history{
            QJsonObject{{"role", "user"}, {"content", "Read the report."}, {"attachments", QJsonArray{file}}},
            QJsonObject{{"role", "assistant"}, {"content", "What should I compare?"}}
        };
        client.generate("mock-access-token", "Compare attachments.", "Compare it to this figure.",
                        history, false, QJsonArray{image, remote});
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().first().toBool());
        const auto input = QJsonDocument::fromJson(network.calls.last().body).object().value("input").toArray();
        QCOMPARE(input.size(), 3);
        const auto prior = input.at(0).toObject().value("content").toArray();
        QCOMPARE(prior.size(), 2);
        QCOMPARE(prior.at(1).toObject(), file);
        QCOMPARE(input.at(1).toObject().value("content").toString(), QStringLiteral("What should I compare?"));
        const auto current = input.at(2).toObject().value("content").toArray();
        QCOMPARE(current.size(), 2);
        QCOMPARE(current.at(1).toObject(), image);
    }

    void interruptedOrCancelledOutputIsNotComplete()
    {
        ScriptedNetwork network;
        const QByteArray delta = "data: {\"type\":\"response.output_text.delta\",\"delta\":\"partial\"}\n\n";
        network.script = {modelCatalog(), {200, {delta}}, modelCatalog(), {200, {delta,
            "data: {\"type\":\"response.completed\"}\n\n"}}};
        ChatGptResponses client(network);
        QSignalSpy finished(&client, &ChatGptResponses::finished);
        QSignalSpy errors(&client, &ChatGptResponses::errorOccurred);

        client.generate("mock-access-token", "Write Markdown.", "Prompt");
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QCOMPARE(errors.size(), 1);

        connect(&client, &ChatGptResponses::outputUpdated, &client, [&client](const QString &output) {
            if (!output.isEmpty())
                client.cancel();
        });
        client.generate("mock-access-token", "Write Markdown.", "Another prompt");
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.last().first().toBool(), false);
        QCOMPARE(errors.size(), 1);
        QVERIFY(!client.isBusy());
    }

    void limitAndAuthFailuresDoNotRetryRequests()
    {
        ScriptedNetwork network;
        network.script = {modelCatalog(), {200, {R"(data: {"type":"response.failed","response":{"error":{"code":"subscription_sharing_usage_limit_exceeded"}}})"
                                               "\n\n"}},
            {401, {R"({"error":{"code":"subscription_sharing_invalid_user"}})"}}};
        ChatGptResponses client(network);
        QSignalSpy finished(&client, &ChatGptResponses::finished);
        QSignalSpy errors(&client, &ChatGptResponses::errorOccurred);
        QSignalSpy expired(&client, &ChatGptResponses::authenticationExpired);

        client.generate("mock-access-token", "Write Markdown.", "Prompt");
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(errors.first().first().toString().contains("subscription_sharing_usage_limit_exceeded"));
        QCOMPARE(expired.size(), 0);
        QCOMPARE(network.calls.size(), 2);

        client.generate("mock-access-token", "Write Markdown.", "Retry explicitly");
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(finished.size(), 2);
        QCOMPARE(finished.last().first().toBool(), false);
        QVERIFY(errors.last().first().toString().contains("req_test"));
        QCOMPARE(network.calls.size(), 3);
    }
};

QTEST_GUILESS_MAIN(ChatGptResponsesTest)
#include "chatgptresponses_test.moc"
