#include "assistanthistory.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace {
constexpr qint64 maximumChatBytes = 64 * 1024 * 1024;

bool validId(const QString &id)
{
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
}

bool AssistantHistoryChat::hasContent() const
{
    return !draft.trimmed().isEmpty() || !output.trimmed().isEmpty() || !turns.isEmpty();
}

QString AssistantHistoryChat::title() const
{
    const auto first = turns.isEmpty() ? draft : turns.first().first;
    const auto text = (first.trimmed().isEmpty() ? output : first).simplified();
    return text.size() > 68 ? text.left(67) + QChar(0x2026) : text;
}

AssistantHistory::AssistantHistory(const QString &profile, const QString &workspace, const QString &provider)
{
    const auto key = workspace.toUtf8() + '\0' + provider.toUtf8();
    scope = QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex());
    directory = QDir(profile).filePath("assistant-history-v1/" + scope);
}

QString AssistantHistory::selectionKey() const
{
    return "assistant/currentChat/" + scope;
}

QList<QPair<QString, QString>> AssistantHistory::entries() const
{
    QList<QPair<QString, QString>> result;
    const auto files = QDir(directory).entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto &file : files) {
        const auto chat = load(file.completeBaseName());
        if (chat && chat->hasContent())
            result.emplaceBack(chat->id, chat->title());
    }
    return result;
}

std::optional<AssistantHistoryChat> AssistantHistory::load(const QString &id) const
{
    if (!validId(id))
        return std::nullopt;
    QFile file(QDir(directory).filePath(id + ".json"));
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > maximumChatBytes)
        return std::nullopt;
    const auto document = QJsonDocument::fromJson(file.read(maximumChatBytes + 1));
    const auto root = document.object();
    if (root.value("version").toInt() != 1 || !root.value("turns").isArray())
        return std::nullopt;
    AssistantHistoryChat chat;
    chat.id = id;
    chat.draft = root.value("draft").toString();
    chat.output = root.value("output").toString();
    chat.contentMode = root.value("contentMode").toBool(true);
    chat.outputComplete = root.value("outputComplete").toBool() && !chat.output.isEmpty();
    chat.usedContext = root.value("usedContext").toBool();
    const auto turns = root.value("turns").toArray();
    for (const auto &item : turns) {
        const auto turn = item.toObject();
        if (!turn.value("prompt").isString() || !turn.value("output").isString())
            return std::nullopt;
        chat.turns.emplaceBack(turn.value("prompt").toString(), turn.value("output").toString());
    }
    return chat;
}

bool AssistantHistory::save(const AssistantHistoryChat &chat) const
{
    if (!validId(chat.id) || !QDir().mkpath(directory))
        return false;
    QJsonArray turns;
    for (const auto &[prompt, output] : chat.turns)
        turns.append(QJsonObject{{"prompt", prompt}, {"output", output}});
    const auto bytes = QJsonDocument(QJsonObject{{"version", 1}, {"draft", chat.draft}, {"output", chat.output},
        {"contentMode", chat.contentMode}, {"outputComplete", chat.outputComplete}, {"usedContext", chat.usedContext},
        {"turns", turns}}).toJson(QJsonDocument::Compact);
    if (bytes.size() > maximumChatBytes)
        return false;
    QSaveFile file(QDir(directory).filePath(chat.id + ".json"));
    if (QFileInfo(file.fileName()).isSymLink() || !file.open(QIODevice::WriteOnly))
        return false;
#ifdef Q_OS_UNIX
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return false;
#endif
    return file.write(bytes) == bytes.size() && file.commit();
}
