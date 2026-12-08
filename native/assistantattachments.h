#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

struct AssistantAttachmentSupport {
    bool images = false;
    bool pdf = false;
};

struct AssistantAttachmentContent {
    QJsonObject part;
    qsizetype bytes = 0;
    QString label;
    QString error;
};

inline constexpr qint64 assistantMaxFileBytes = 49'999'999;
inline constexpr qint64 assistantInlineBudget = 12'000'000;
inline constexpr qsizetype assistantExtractedCharacters = 120'000;

AssistantAttachmentSupport assistantAttachmentSupport(const QString &provider, const QString &model);
AssistantAttachmentContent loadAssistantAttachment(const QString &path, const QString &provider,
                                                   AssistantAttachmentSupport support,
                                                   qint64 remainingBytes, qsizetype remainingText);
QString assistantAttachmentText(const QJsonArray &attachments);
QJsonArray assistantCopilotImages(const QJsonArray &attachments);
QJsonArray assistantProviderMessages(const QString &provider, const QJsonArray &messages);
