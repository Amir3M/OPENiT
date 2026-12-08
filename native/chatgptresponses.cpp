#include "chatgptresponses.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace {
constexpr qsizetype maxResponseBuffer = 16 * 1024 * 1024;

QNetworkRequest chatGptRequest(const QString &endpoint, const QByteArray &authorization)
{
    QNetworkRequest request(QUrl(QStringLiteral("https://api.openai.com/v1/") + endpoint));
    request.setRawHeader("Authorization", authorization);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(120000);
    return request;
}

int statusCode(const QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

QJsonArray attachmentContent(const QString &prompt, const QJsonArray &attachments)
{
    QJsonArray content{QJsonObject{{"type", "input_text"}, {"text", prompt}}};
    for (const auto &attachment : attachments) {
        const auto part = attachment.toObject();
        const QString type = part.value("type").toString();
        if ((type == "input_file" && part.value("file_data").toString().startsWith("data:"))
            || (type == "input_image" && part.value("image_url").toString().startsWith("data:image/"))
            || (type == "input_text" && !part.value("text").toString().isEmpty()))
            content.append(part);
    }
    return content;
}

QString publicIdentifier(const QString &value)
{
    static const QRegularExpression identifier(QStringLiteral("\\A[A-Za-z0-9_.\\[\\]-]{1,160}\\z"));
    return identifier.match(value).hasMatch() ? value : QString();
}

QString errorDetails(const QString &code, const QString &param, int status, const QString &requestId)
{
    QStringList details;
    if (status)
        details.append(QStringLiteral("HTTP %1").arg(status));
    for (const auto &value : {code, param, requestId}) {
        const auto safeValue = publicIdentifier(value);
        if (!safeValue.isEmpty())
            details.append(safeValue);
    }
    return details.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(details.join(QStringLiteral(", ")));
}

QString chooseModel(const QJsonObject &catalog)
{
    QString firstVisible;
    for (const auto &entry : catalog.value(QStringLiteral("models")).toArray()) {
        const auto model = entry.toObject();
        if (model.value(QStringLiteral("visibility")).toString() != QStringLiteral("list"))
            continue;
        const auto slug = model.value(QStringLiteral("slug")).toString();
        if (slug == QStringLiteral("gpt-6.2-sol"))
            return slug;
        if (firstVisible.isEmpty())
            firstVisible = slug;
    }
    return firstVisible;
}

QString linkLabel(QString label)
{
    label = label.simplified();
    QString escaped;
    for (const QChar character : label) {
        if (QStringView(u"\\[]<>*_`&~").contains(character))
            escaped += u'\\';
        escaped += character;
    }
    return escaped;
}

QString completedText(const QJsonObject &response, const QString &sourcesHeading)
{
    QString text;
    QSet<QString> seenUrls;
    QStringList sources;
    for (const auto &entry : response.value(QStringLiteral("output")).toArray()) {
        const auto message = entry.toObject();
        if (message.value(QStringLiteral("type")).toString() != QStringLiteral("message")
            || message.value(QStringLiteral("role")).toString() != QStringLiteral("assistant"))
            continue;
        for (const auto &part : message.value(QStringLiteral("content")).toArray()) {
            const auto content = part.toObject();
            if (content.value(QStringLiteral("type")).toString() != QStringLiteral("output_text"))
                continue;
            text += content.value(QStringLiteral("text")).toString();
            if (sourcesHeading.isEmpty())
                continue;
            for (const auto &annotationValue : content.value(QStringLiteral("annotations")).toArray()) {
                const auto annotation = annotationValue.toObject();
                if (annotation.value(QStringLiteral("type")).toString() != QStringLiteral("url_citation"))
                    continue;
                const QUrl url(annotation.value(QStringLiteral("url")).toString(), QUrl::StrictMode);
                if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
                    (url.scheme() != QStringLiteral("https") && url.scheme() != QStringLiteral("http")))
                    continue;
                const auto destination = QString::fromLatin1(url.toEncoded());
                if (seenUrls.contains(destination))
                    continue;
                seenUrls.insert(destination);
                const auto title = linkLabel(annotation.value(QStringLiteral("title")).toString());
                sources.append(QStringLiteral("- [%1](<%2>)").arg(title.isEmpty() ? linkLabel(url.host()) : title,
                                                                   destination));
            }
        }
    }
    if (!sources.isEmpty() && !text.trimmed().isEmpty())
        text += QStringLiteral("\n\n## %1\n\n").arg(sourcesHeading) + sources.join(u'\n');
    return text;
}
}

ChatGptResponses::ChatGptResponses(QObject *parent)
    : QObject(parent), network(new QNetworkAccessManager(this))
{
}

ChatGptResponses::ChatGptResponses(QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), network(&network)
{
}

bool ChatGptResponses::isBusy() const
{
    return !activeReply.isNull();
}

void ChatGptResponses::generate(const QByteArray &accessToken, const QString &instructions, const QString &input,
                                const QJsonArray &history, bool useWeb, const QJsonArray &attachments)
{
    if (isBusy())
        return;
    if (accessToken.isEmpty() || input.trimmed().isEmpty()) {
        finish(false, tr("ChatGPT requires a signed-in account and a prompt."));
        return;
    }

    output.clear();
    received.clear();
    eventData.clear();
    QJsonArray messages;
    for (const auto &entry : history) {
        const auto message = entry.toObject();
        const auto role = message.value(QStringLiteral("role")).toString();
        const auto content = message.value(QStringLiteral("content")).toString();
        if ((role != "user" && role != "assistant") || content.isEmpty())
            continue;
        const auto previousAttachments = message.value("attachments").toArray();
        const QJsonValue payload = role == "user" && !previousAttachments.isEmpty()
            ? QJsonValue(attachmentContent(content, previousAttachments)) : QJsonValue(content);
        messages.append(QJsonObject{{"role", role}, {"content", payload}});
    }
    const QJsonValue current = attachments.isEmpty() ? QJsonValue(input) : QJsonValue(attachmentContent(input, attachments));
    messages.append(QJsonObject{{"role", "user"}, {"content", current}});
    auto *reply = network->get(chatGptRequest(QStringLiteral("models"), "Bearer " + accessToken));
    activeReply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        received += reply->readAll();
        if (received.size() > maxResponseBuffer)
            finish(false, tr("The ChatGPT model list is too large."));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, instructions, messages, useWeb] {
        received += reply->readAll();
        if (reply->error() != QNetworkReply::NoError || statusCode(reply) != 200) {
            finishHttpError(reply, received);
            return;
        }
        if (received.size() > maxResponseBuffer) {
            finish(false, tr("The ChatGPT model list is too large."));
            return;
        }
        const QString model = chooseModel(QJsonDocument::fromJson(received).object());
        if (model.isEmpty()) {
            finish(false, tr("ChatGPT did not return a model for this account."));
            return;
        }
        const auto authorization = reply->request().rawHeader("Authorization");
        clearReply();
        received.clear();
        startResponse(authorization, model, instructions, messages, useWeb);
    });
    emit outputUpdated({});
}

void ChatGptResponses::startResponse(const QByteArray &authorization, const QString &model,
                                    const QString &instructions, const QJsonArray &input, bool useWeb)
{
    auto request = chatGptRequest(QStringLiteral("responses"), authorization);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "text/event-stream");
    QJsonObject payload{
        {"model", model}, {"instructions", instructions}, {"input", input},
        {"store", false}, {"stream", true}
    };
    webSearchEnabled = useWeb;
    if (useWeb)
        payload.insert(QStringLiteral("tools"), QJsonArray{QJsonObject{{"type", "web_search"}}});
    auto *reply = network->post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    activeReply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] { readResponse(reply); });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        readResponse(reply);
        if (activeReply != reply)
            return;
        if (reply->error() != QNetworkReply::NoError || statusCode(reply) != 200) {
            finishHttpError(reply, received);
            return;
        }
        finish(false, tr("ChatGPT disconnected before completing the response."));
    });
}

void ChatGptResponses::readResponse(QNetworkReply *reply)
{
    received += reply->readAll();
    if (received.size() > maxResponseBuffer) {
        finish(false, tr("The ChatGPT response is too large."));
        return;
    }
    if (statusCode(reply) != 200)
        return;

    qsizetype start = 0;
    for (qsizetype end = 0; end < received.size(); ++end) {
        const char ch = received.at(end);
        if (ch != '\n' && ch != '\r')
            continue;
        if (ch == '\r' && end + 1 == received.size() && !reply->isFinished())
            break;
        auto line = QByteArrayView(received).sliced(start, end - start);
        if (ch == '\r' && end + 1 < received.size() && received.at(end + 1) == '\n')
            ++end;
        start = end + 1;

        if (line.startsWith("data:")) {
            line = line.sliced(5);
            if (line.startsWith(' '))
                line = line.sliced(1);
            eventData.append(line);
            eventData.append('\n');
            if (eventData.size() > maxResponseBuffer) {
                finish(false, tr("The ChatGPT response is too large."));
                return;
            }
        } else if (line.isEmpty() && !eventData.isEmpty()) {
            const auto payload = eventData.trimmed();
            eventData.clear();
            if (payload.isEmpty() || payload == "[DONE]")
                continue;
            const auto event = QJsonDocument::fromJson(payload).object();
            if (event.isEmpty()) {
                finish(false, tr("ChatGPT sent an invalid response event."));
                return;
            }
            processEvent(event);
            if (activeReply != reply)
                return;
        }
    }
    received.remove(0, start);
}

void ChatGptResponses::processEvent(const QJsonObject &event)
{
    const auto type = event.value(QStringLiteral("type")).toString();
    const auto response = event.value(QStringLiteral("response")).toObject();
    if (type == QStringLiteral("response.output_text.delta")) {
        output += event.value(QStringLiteral("delta")).toString();
        if (output.size() > maxResponseBuffer) {
            finish(false, tr("The ChatGPT response is too large."));
            return;
        }
        emit outputUpdated(output);
    } else if (type == QStringLiteral("response.completed")) {
        const auto *reply = activeReply.data();
        const QString text = completedText(response, webSearchEnabled ? tr("Sources") : QString());
        if (!text.isEmpty() && text != output) {
            output = text;
            emit outputUpdated(output);
        }
        if (activeReply != reply)
            return;
        if (output.trimmed().isEmpty()) {
            finish(false, tr("ChatGPT did not return text for this request."));
            return;
        }
        finish(true);
    } else if (type == QStringLiteral("response.failed") || type == QStringLiteral("response.incomplete")
               || type == QStringLiteral("error")) {
        auto error = response.value(QStringLiteral("error")).toObject();
        if (error.isEmpty())
            error = event.value(QStringLiteral("error")).toObject();
        if (error.isEmpty())
            error = event;
        const auto code = error.value(QStringLiteral("code")).toString();
        const auto param = error.value(QStringLiteral("param")).toString();
        const auto reason = response.value(QStringLiteral("incomplete_details")).toObject()
                                .value(QStringLiteral("reason")).toString();
        const auto requestId = QString::fromLatin1(activeReply->rawHeader("x-request-id"));
        const auto details = errorDetails(code.isEmpty() ? reason : code, param, 0, requestId);
        const auto message = code == QStringLiteral("subscription_sharing_usage_limit_exceeded")
            ? tr("The ChatGPT usage limit has been reached. Check your usage in ChatGPT settings.")
            : tr("ChatGPT could not complete the response.");
        finish(false, message + details, code == QStringLiteral("subscription_sharing_invalid_user"));
    }
}

void ChatGptResponses::finishHttpError(QNetworkReply *reply, const QByteArray &body)
{
    const int status = statusCode(reply);
    const auto error = QJsonDocument::fromJson(body).object().value(QStringLiteral("error")).toObject();
    const auto code = error.value(QStringLiteral("code")).toString();
    const auto param = error.value(QStringLiteral("param")).toString();
    const auto requestId = QString::fromLatin1(reply->rawHeader("x-request-id"));
    QString message;
    switch (status) {
    case 401:
        message = tr("ChatGPT did not accept the current sign-in.");
        break;
    case 403:
        message = tr("ChatGPT plan usage is unavailable for this account, workspace, or region.");
        break;
    case 429:
        message = tr("The ChatGPT usage limit has been reached. Check your usage in ChatGPT settings.");
        break;
    case 503:
        message = tr("ChatGPT is temporarily unavailable. Try again later.");
        break;
    case 0:
        message = tr("Openit could not connect to ChatGPT. Check your connection and try again.");
        break;
    default:
        message = tr("ChatGPT could not complete the request.");
        break;
    }
    finish(false, message + errorDetails(code, param, status, requestId), status == 401);
}

void ChatGptResponses::clearReply()
{
    auto *reply = activeReply.data();
    activeReply.clear();
    if (!reply)
        return;
    reply->disconnect(this);
    if (!reply->isFinished())
        reply->abort();
    reply->deleteLater();
}

void ChatGptResponses::finish(bool completed, const QString &error, bool expired)
{
    clearReply();
    received.clear();
    eventData.clear();
    output.clear();
    if (!error.isEmpty())
        emit errorOccurred(error);
    emit finished(completed);
    if (expired)
        emit authenticationExpired();
}

void ChatGptResponses::cancel()
{
    if (isBusy())
        finish(false);
}
