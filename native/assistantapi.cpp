#include "assistantapi.h"
#include "assistantattachments.h"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <wincrypt.h>
#endif

namespace {
struct Provider {
    QString id;
    QString name;
    QString model;
    QUrl setup;
};

const Provider *provider(const QString &id)
{
    static const Provider providers[] {
        {"gemini", "Gemini", "gemini-3.5-flash-lite", QUrl("https://aistudio.google.com/apikey")},
        {"qwen", "Qwen", "qwen3.8-flash", QUrl("https://docs.modelstudio.console.alibabacloud.com/en/model-studio/get-api-key")},
        {"deepseek", "DeepSeek", "deepseek-flash", QUrl("https://platform.deepseek.com/api_keys")},
        {"claude", "Claude", "claude-haiku-5-5", QUrl("https://platform.claude.com/settings/keys")},
        {"ollama", "Ollama", "qwen3.5:4b", QUrl("https://ollama.com/library/qwen3.5")},
    };
    for (const auto &entry : providers)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

QString settingsPath(const QString &id)
{
    return "assistant/providers/" + id + '/';
}

bool validConfiguration(const QString &id, const QString &model, const QString &workspace, const QByteArray &key)
{
    static const QRegularExpression cloudModel(R"(\A[A-Za-z0-9][A-Za-z0-9_.-]{0,149}\z)");
    static const QRegularExpression localModel(R"(\A[A-Za-z0-9][A-Za-z0-9_./:-]{0,149}\z)");
    static const QRegularExpression workspaceId(R"(\A[A-Za-z0-9][A-Za-z0-9-]{0,62}\z)");
    static const QRegularExpression keyValue(R"(\A[!-~]{1,1024}\z)");
    if (id == "ollama")
        return localModel.match(model).hasMatch() && !model.endsWith(":cloud", Qt::CaseInsensitive)
            && !model.endsWith("-cloud", Qt::CaseInsensitive);
    return cloudModel.match(model).hasMatch() && keyValue.match(QString::fromLatin1(key)).hasMatch()
        && (id != "qwen" || workspaceId.match(workspace).hasMatch());
}

#ifdef Q_OS_WIN
QByteArray protectedKey(QByteArray input, bool encrypt)
{
    DATA_BLOB source{static_cast<DWORD>(input.size()), reinterpret_cast<BYTE *>(input.data())};
    DATA_BLOB result{};
    const auto success = encrypt
        ? CryptProtectData(&source, L"Openit assistant API key", nullptr, nullptr, nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN, &result)
        : CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result);
    if (encrypt)
        SecureZeroMemory(source.pbData, source.cbData);
    if (!success)
        return {};
    QByteArray bytes(reinterpret_cast<const char *>(result.pbData), result.cbData);
    SecureZeroMemory(result.pbData, result.cbData);
    LocalFree(result.pbData);
    return bytes;
}
#endif

QJsonObject message(const QString &role, const QString &content)
{
    return {{"role", role}, {"content", content}};
}

QString responseText(const QString &id, const QJsonObject &result)
{
    QJsonArray parts;
    if (id == "gemini") {
        for (const auto &candidate : result.value("candidates").toArray()) {
            parts = candidate.toObject().value("content").toObject().value("parts").toArray();
            if (!parts.isEmpty())
                break;
        }
    } else if (id == "claude") {
        parts = result.value("content").toArray();
    } else if (id == "ollama") {
        return result.value("message").toObject().value("content").toString();
    } else {
        const auto choices = result.value("choices").toArray();
        return choices.isEmpty() ? QString{} : choices.first().toObject().value("message").toObject().value("content").toString();
    }
    QString text;
    for (const auto &entry : parts) {
        const auto part = entry.toObject();
        if (!part.value("thought").toBool() && (id != "claude" || part.value("type").toString() == "text"))
            text += part.value("text").toString();
    }
    return text;
}
}

AssistantApi::AssistantApi(QSettings &settings, QObject *parent)
    : QObject(parent), settings(settings), network(new QNetworkAccessManager(this)),
      localNetwork(new QNetworkAccessManager(this))
{
    localNetwork->setProxy(QNetworkProxy::NoProxy);
}

AssistantApi::Configuration AssistantApi::configuration(const QString &id) const
{
    const auto prefix = settingsPath(id);
    QByteArray key = keys.value(id);
#ifdef Q_OS_WIN
    if (key.isEmpty()) {
        const auto encrypted = settings.value(prefix + "key").toByteArray();
        if (!encrypted.isEmpty())
            key = protectedKey(encrypted, false);
    }
#endif
    return {settings.value(prefix + "model").toString(), settings.value(prefix + "workspace").toString(), key};
}

bool AssistantApi::isConfigured(const QString &id) const
{
    if (!provider(id))
        return false;
    const auto config = configuration(id);
    return validConfiguration(id, config.model, config.workspace, config.key);
}

QString AssistantApi::connectionLabel(const QString &id) const
{
    return isConfigured(id) ? tr("Model: %1").arg(configuration(id).model) : QString();
}

AssistantAttachmentSupport AssistantApi::attachmentSupport(const QString &id) const
{
    const auto *entry = provider(id);
    const auto model = settings.value(settingsPath(id) + "model", entry ? entry->model : QString{}).toString();
    return assistantAttachmentSupport(id, model);
}

bool AssistantApi::configure(const QString &id, QWidget *parent)
{
    const auto *entry = provider(id);
    if (!entry)
        return false;

    const auto existing = configuration(id);
    QDialog dialog(parent);
    dialog.setObjectName("assistantProviderSettings");
    dialog.setWindowTitle(tr("Connect to %1").arg(entry->name));
    dialog.setMinimumWidth(380);
    auto *form = new QFormLayout(&dialog);
    auto *model = new QLineEdit(existing.model.isEmpty() ? entry->model : existing.model, &dialog);
    model->setObjectName("assistantProviderModel");
    model->setMaxLength(150);
    QLineEdit *key = nullptr;
    if (id != "ollama") {
        key = new QLineEdit(&dialog);
        key->setObjectName("assistantProviderKey");
        key->setEchoMode(QLineEdit::Password);
        key->setMaxLength(1024);
        if (!existing.key.isEmpty())
            key->setPlaceholderText(tr("Leave blank to keep the current key"));
        form->addRow(tr("API key"), key);
    }
    QLineEdit *workspace = nullptr;
    if (id == "qwen") {
        workspace = new QLineEdit(existing.workspace, &dialog);
        workspace->setObjectName("assistantProviderWorkspace");
        workspace->setMaxLength(63);
        form->addRow(tr("Singapore workspace ID"), workspace);
    }
    form->addRow(tr("Model"), model);
    const QString hintText = id == "ollama"
        ? tr("Start Ollama on this computer and install the model shown above.")
        : id == "qwen" ? tr("Enable Free Quota Only in Model Studio to stop requests when the trial ends.")
#ifdef Q_OS_WIN
        : tr("Your API key is encrypted for this Windows user.");
#else
        : tr("Your API key is kept until you close Openit.");
#endif
    auto *hint = new QLabel(hintText, &dialog);
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *setup = buttons->addButton(id == "ollama" ? tr("Get Ollama model") : tr("Get API key"), QDialogButtonBox::ActionRole);
    connect(setup, &QPushButton::clicked, &dialog, [entry] { QDesktopServices::openUrl(entry->setup); });
    form->addRow(buttons);
    auto *error = new QLabel(&dialog);
    error->setWordWrap(true);
    error->hide();
    form->insertRow(form->rowCount() - 1, error);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const QString name = model->text().trimmed();
        const QString workspaceName = workspace ? workspace->text().trimmed() : QString();
        const QByteArray enteredKey = key ? key->text().trimmed().toUtf8() : QByteArray();
        if (!validConfiguration(id, name, workspaceName, enteredKey.isEmpty() ? existing.key : enteredKey)) {
            error->setText(tr("Enter a valid model and the required connection details."));
            error->show();
            return;
        }
        if (!enteredKey.isEmpty()) {
#ifdef Q_OS_WIN
            const auto encrypted = protectedKey(enteredKey, true);
            if (encrypted.isEmpty()) {
                error->setText(tr("Windows could not protect this API key."));
                error->show();
                return;
            }
            settings.setValue(settingsPath(id) + "key", encrypted);
#endif
            keys.insert(id, enteredKey);
        }
        settings.setValue(settingsPath(id) + "model", name);
        if (workspace)
            settings.setValue(settingsPath(id) + "workspace", workspaceName);
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}

void AssistantApi::disconnectProvider(const QString &id)
{
    if (!provider(id))
        return;
    keys.remove(id);
    settings.remove("assistant/providers/" + id);
}

void AssistantApi::send(const QString &id, const QString &instructions, const QJsonArray &history, const QString &input,
                        const QJsonArray &attachments)
{
    if (reply || !isConfigured(id)) {
        emit failed(tr("Connect the selected provider before generating."));
        return;
    }
    const auto config = configuration(id);
    const bool local = id == "ollama";
    QUrl endpoint;
    QJsonObject body;
    bool hasFiles = false;
    bool hasImages = false;
    bool hasPdf = false;
    QJsonArray conversation = history;
    auto current = message("user", input);
    current.insert("attachments", attachments);
    conversation.append(current);
    const auto support = assistantAttachmentSupport(id, config.model);
    for (const auto &entry : conversation) {
        const auto parts = entry.toObject().value("attachments").toArray();
        hasFiles |= !parts.isEmpty();
        for (const auto &part : parts) {
            const auto type = part.toObject().value("type").toString();
            hasImages |= type == "input_image";
            hasPdf |= type == "input_file";
        }
    }
    if ((hasImages && !support.images) || (hasPdf && !support.pdf)) {
        emit failed(tr("The selected model cannot use these attachments. Remove them or select a compatible model."));
        return;
    }
    if (id == "gemini") {
        endpoint = QUrl("https://generativelanguage.googleapis.com/v1beta/models/" + config.model + ":generateContent");
        body = {{"systemInstruction", QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", instructions}}}}}},
                {"contents", assistantProviderMessages(id, conversation)}, {"generationConfig", QJsonObject{{"maxOutputTokens", 8192}}}};
    } else {
        body = {{"model", config.model}, {"stream", false}};
        if (id == "claude") {
            endpoint = QUrl("https://api.anthropic.com/v1/messages");
            body.insert("system", instructions);
            body.insert("max_tokens", 8192);
        } else {
            conversation.prepend(message("system", instructions));
            if (local) {
                endpoint = QUrl("http://127.0.0.1:11434/api/chat");
                body.insert("options", QJsonObject{{"num_predict", 8192}});
            } else {
                endpoint = id == "qwen"
                    ? QUrl("https://" + config.workspace + ".ap-southeast-1.maas.aliyuncs.com/compatible-mode/v1/chat/completions")
                    : QUrl("https://api.deepseek.com/chat/completions");
                body.insert("max_tokens", 8192);
                if (id == "deepseek")
                    body.insert("thinking", QJsonObject{{"type", "disabled"}});
            }
        }
        body.insert("messages", assistantProviderMessages(id, conversation));
    }
    QNetworkRequest request(endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(local || hasPdf ? 300000 : 120000);
    if (id == "gemini")
        request.setRawHeader("x-goog-api-key", config.key);
    else if (id == "claude") {
        request.setRawHeader("x-api-key", config.key);
        request.setRawHeader("anthropic-version", "2023-06-01");
    } else if (!local) {
        request.setRawHeader("Authorization", "Bearer " + config.key);
    }
    auto *pending = (local ? localNetwork : network)->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    reply = pending;
    connect(pending, &QNetworkReply::finished, this, [this, pending, id, hasFiles, hasImages] {
        reply = nullptr;
        const int status = pending->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto error = pending->error();
        const auto result = QJsonDocument::fromJson(pending->readAll()).object();
        pending->deleteLater();
        if (status == 401 || status == 403) {
            emit failed(tr("The provider rejected these credentials or this model."));
        } else if (status == 402 || status == 429) {
            emit failed(tr("The provider's quota or rate limit was reached."));
        } else if (status == 404 && id == "ollama") {
            emit failed(tr("Install the selected model in Ollama, then try again."));
        } else if (status == 413 && hasFiles) {
            emit failed(tr("The provider's attachment limit was reached. Send fewer or smaller files."));
        } else if ((status == 400 || status == 422) && hasFiles) {
            emit failed(id == "ollama" && hasImages
                ? tr("Ollama rejected the image input. Select an installed vision model or remove the images.")
                : tr("The provider rejected the attachments. Check the file formats and the selected model."));
        } else if (status >= 300) {
            emit failed(tr("The provider rejected the request (HTTP %1). Check the model and account settings.").arg(status));
        } else if (error != QNetworkReply::NoError) {
            emit failed(id == "ollama" ? tr("Could not reach Ollama at 127.0.0.1:11434.")
                                       : tr("Could not reach the AI provider. Check your connection and try again."));
        } else {
            const QString output = responseText(id, result).trimmed();
            if (output.isEmpty())
                emit failed(tr("The provider returned no text."));
            else
                emit responseReady(output);
        }
    });
}

void AssistantApi::cancel()
{
    if (!reply)
        return;
    auto *pending = reply;
    reply = nullptr;
    pending->disconnect(this);
    pending->abort();
    pending->deleteLater();
}
