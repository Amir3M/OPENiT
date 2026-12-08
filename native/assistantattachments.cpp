#include "assistantattachments.h"

#include "officepackage.h"
#include "officewriter.h"
#include "pdfviewer.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPdfDocument>
#include <QStringConverter>

#include <algorithm>

namespace {
const QHash<QString, QString> documentTypes{
    {"pdf", "application/pdf"}, {"doc", "application/msword"},
    {"docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document"},
    {"odt", "application/vnd.oasis.opendocument.text"}, {"rtf", "application/rtf"},
    {"xls", "application/vnd.ms-excel"},
    {"xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"},
    {"csv", "text/csv"}, {"tsv", "text/tab-separated-values"},
    {"ppt", "application/vnd.ms-powerpoint"},
    {"pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation"},
    {"odp", "application/vnd.oasis.opendocument.presentation"},
    {"ods", "application/vnd.oasis.opendocument.spreadsheet"},
};
const QHash<QString, QString> imageTypes{
    {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
    {"webp", "image/webp"}, {"gif", "image/gif"}, {"bmp", "image/bmp"},
};

QString dataUrl(const QString &mime, const QByteArray &bytes)
{
    return "data:" + mime + ";base64," + QString::fromLatin1(bytes.toBase64());
}

QString boundedText(QString text, qsizetype limit, bool *truncated)
{
    if (text.size() > limit) {
        if (limit && text.at(limit - 1).isHighSurrogate())
            --limit;
        text.truncate(limit);
        *truncated = true;
    }
    return text;
}

QString attachmentText(const QFileInfo &file, const QByteArray &bytes, const QString &extension,
                       qsizetype limit, bool *truncated)
{
    if (extension == "pdf") {
        QBuffer data;
        data.setData(bytes);
        data.open(QIODevice::ReadOnly);
        QPdfDocument document;
        document.load(&data);
        return pdfArticleText(&document, limit, truncated);
    }
    const bool workbook = extension == "xlsx" || extension == "xlsm";
    if (workbook || extension == "docx" || extension == "docm") {
        OfficeTextContent package;
        if (!readOfficeText(file.absoluteFilePath(), workbook, &package, nullptr))
            return {};
        if (!workbook)
            return boundedText(package.text.trimmed(), limit, truncated);

        QString text;
        for (const auto &sheet : package.sheets) {
            text += "\n[Sheet: " + sheet.name + "]\n";
            if (text.size() > limit)
                break;
            auto keys = sheet.cells.keys();
            std::sort(keys.begin(), keys.end());
            for (const auto key : keys) {
                const auto &cell = sheet.cells.constFind(key).value();
                text += officeColumnName(int(quint32(key))) + QString::number((key >> 32) + 1) + u'\t' + cell.text;
                if (!cell.formula.isEmpty())
                    text += "\t=" + cell.formula;
                text += u'\n';
                if (text.size() > limit)
                    return boundedText(text, limit, truncated);
            }
        }
        return boundedText(text.trimmed(), limit, truncated);
    }
    // These are binary containers, even when particular files look like ASCII.
    if (documentTypes.contains(extension) && extension != "csv" && extension != "tsv" && extension != "rtf")
        return {};
    QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8));
    const QString text = decoder.decode(bytes);
    if (decoder.hasError() || text.contains(QChar::Null))
        return {};
    return boundedText(text.trimmed(), limit, truncated);
}

QPair<QString, QString> inlineData(const QString &url)
{
    const auto marker = url.indexOf(";base64,");
    return marker > 5 && url.startsWith("data:")
        ? qMakePair(url.mid(5, marker - 5), url.mid(marker + 8)) : QPair<QString, QString>();
}

QJsonObject textBlock(const QString &provider, const QString &text)
{
    return provider == "gemini" ? QJsonObject{{"text", text}} : QJsonObject{{"type", "text"}, {"text", text}};
}
}

AssistantAttachmentSupport assistantAttachmentSupport(const QString &provider, const QString &model)
{
    if (provider == "chatgpt" || provider == "gemini" || provider == "claude")
        return {true, true};
    if (provider == "ollama" || provider == "copilot")
        return {true, false}; // The runtime validates vision support for the selected model.
    if (provider == "deepseek")
        return {model == "deepseek-flash" || model == "deepseek-v4-flash-vision-exp", false};
    if (provider == "qwen") {
        const bool pdf = model == "qwen3.8-flash" || model.startsWith("qwen3.8-max")
            || model.startsWith("qwen4-max") || model == "qwen4-35b-a3b";
        return {pdf || model.startsWith("qwen-vl") || model.startsWith("qwen3-vl")
            || model.startsWith("qwen3.5-") || model.startsWith("qwen3.6-") || model.startsWith("qwen3.7-")
            || model == "qwen3.8-27b" || model == "qwen3.8-omni-flash", pdf};
    }
    return {};
}

AssistantAttachmentContent loadAssistantAttachment(const QString &path, const QString &provider,
                                                   AssistantAttachmentSupport support,
                                                   qint64 remainingBytes, qsizetype remainingText)
{
    const QFileInfo info(path);
    const auto name = info.fileName();
    const auto extension = info.suffix().toLower();
    const bool chatGpt = provider == "chatgpt";
    const bool image = imageTypes.contains(extension) && (!chatGpt || extension != "bmp");
    const bool filePart = (extension == "pdf" && support.pdf)
        || (chatGpt && documentTypes.contains(extension) && extension != "odp" && extension != "ods");
    const auto failure = [](const QString &message) { return AssistantAttachmentContent{{}, 0, {}, message}; };
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return failure(QObject::tr("Could not read %1.").arg(name));
    if (image && !support.images)
        return failure(QObject::tr("%1 requires a model with image support.").arg(name));
    const auto limit = (chatGpt || image || filePart) ? remainingBytes : assistantMaxFileBytes;
    const auto exceedsSize = QObject::tr("%1 exceeds the remaining attachment size limit.").arg(name);
    if (limit <= 0 || file.size() > limit)
        return failure(exceedsSize);
    auto bytes = file.read(limit + 1);
    if (bytes.size() > limit || !file.atEnd())
        return failure(exceedsSize);
    if (bytes.isEmpty() || file.error() != QFileDevice::NoError)
        return failure(QObject::tr("Could not read %1.").arg(name));

    if (image) {
        QString mime = imageTypes.value(extension);
        if (!chatGpt) {
            QBuffer buffer;
            buffer.setData(bytes);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer);
            const auto actualType = QString::fromLatin1(reader.format());
            mime = imageTypes.value(actualType);
            if (mime.isEmpty())
                return failure(QObject::tr("Openit could not read the image in %1.").arg(name));
            if (mime == "image/bmp" || (mime == "image/gif" && (provider == "gemini" || provider == "qwen"))) {
                const auto converted = reader.read();
                QByteArray png;
                QBuffer output(&png);
                if (converted.isNull() || !output.open(QIODevice::WriteOnly) || !converted.save(&output, "PNG"))
                    return failure(QObject::tr("Openit could not read the image in %1.").arg(name));
                bytes = std::move(png);
                mime = "image/png";
            }
            if (bytes.size() > remainingBytes)
                return failure(exceedsSize);
        }
        return {{{"type", "input_image"}, {"image_url", dataUrl(mime, bytes)}, {"detail", "auto"}},
                bytes.size(), QObject::tr("Image"), {}};
    }
    if (filePart) {
        return {{{"type", "input_file"}, {"filename", name}, {"file_data", dataUrl(documentTypes.value(extension), bytes)}},
                bytes.size(), extension == "pdf" ? QObject::tr("PDF") : QObject::tr("File"), {}};
    }

    const QString prefix = "Attached file: " + name + u'\n';
    if (chatGpt) {
        QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8));
        const QString text = decoder.decode(bytes);
        if (decoder.hasError() || text.contains(QChar::Null) || text.trimmed().isEmpty())
            return failure(QObject::tr("This attachment format is unsupported: %1").arg(name));
        return {{{"type", "input_text"}, {"text", prefix + text}}, bytes.size(), QObject::tr("Text"), {}};
    }

    bool truncated = false;
    const QString excerpt = QStringLiteral("\n[Attachment excerpt]");
    const auto maxText = qMin<qsizetype>(remainingText - prefix.size() - excerpt.size(), 60'000);
    if (maxText <= 0)
        return failure(QObject::tr("The chat reached its extracted-text attachment limit."));
    const auto text = attachmentText(info, bytes, extension, maxText, &truncated);
    if (text.trimmed().isEmpty())
        return failure(QObject::tr("Openit could not extract text from %1.").arg(name));
    QString content = prefix + text;
    if (truncated)
        content += excerpt;
    const auto payloadSize = content.toUtf8().size();
    if (payloadSize > remainingBytes)
        return failure(exceedsSize);
    return {{{"type", "input_text"}, {"text", content}}, payloadSize,
            truncated ? QObject::tr("Text excerpt") : QObject::tr("Text"), {}};
}

QString assistantAttachmentText(const QJsonArray &attachments)
{
    QStringList content;
    for (const auto &entry : attachments) {
        const auto part = entry.toObject();
        if (part.value("type").toString() == "input_text")
            content.append(part.value("text").toString());
    }
    return content.join(QStringLiteral("\n\n"));
}

QJsonArray assistantCopilotImages(const QJsonArray &attachments)
{
    QJsonArray images;
    for (const auto &entry : attachments) {
        const auto part = entry.toObject();
        if (part.value("type").toString() != "input_image")
            continue;
        const auto [mime, data] = inlineData(part.value("image_url").toString());
        if (mime != "image/png" && mime != "image/jpeg" && mime != "image/webp" && mime != "image/gif")
            continue;
        if (!QByteArray::fromBase64Encoding(data.toLatin1(), QByteArray::AbortOnBase64DecodingErrors) || data.isEmpty())
            continue;
        images.append(QJsonObject{{"type", "blob"}, {"data", data}, {"mimeType", mime}});
    }
    return images;
}

QJsonArray assistantProviderMessages(const QString &provider, const QJsonArray &messages)
{
    QJsonArray result;
    for (const auto &message : messages) {
        const auto item = message.toObject();
        const auto role = item.value("role").toString();
        auto text = item.value("content").toString();
        const auto attachments = item.value("attachments").toArray();
        if (provider == "ollama") {
            const auto extracted = assistantAttachmentText(attachments);
            if (!extracted.isEmpty())
                text += "\n\n" + extracted;
            QJsonArray images;
            for (const auto &entry : attachments) {
                const auto part = entry.toObject();
                if (part.value("type").toString() == "input_image")
                    images.append(inlineData(part.value("image_url").toString()).second);
            }
            QJsonObject turn{{"role", role}, {"content", text}};
            if (!images.isEmpty())
                turn.insert("images", images);
            result.append(turn);
            continue;
        }

        QJsonArray parts{textBlock(provider, text)};
        for (const auto &entry : attachments) {
            const auto part = entry.toObject();
            const auto type = part.value("type").toString();
            if (type == "input_text") {
                parts.append(textBlock(provider, part.value("text").toString()));
                continue;
            }
            const bool image = type == "input_image";
            const auto url = part.value(image ? "image_url" : "file_data").toString();
            if (provider == "gemini" || provider == "claude") {
                const auto [mime, data] = inlineData(url);
                if (provider == "gemini")
                    parts.append(QJsonObject{{"inlineData", QJsonObject{{"mimeType", mime}, {"data", data}}}});
                else
                    parts.append(QJsonObject{{"type", image ? "image" : "document"},
                        {"source", QJsonObject{{"type", "base64"}, {"media_type", mime}, {"data", data}}}});
            } else if (image) {
                parts.append(QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", url}}}});
            } else if (provider == "qwen") {
                parts.append(QJsonObject{{"type", "file"}, {"file", QJsonObject{{"file_data", url},
                    {"filename", part.value("filename")}}}});
            }
        }
        if (provider == "gemini")
            result.append(QJsonObject{{"role", role == "assistant" ? "model" : "user"}, {"parts", parts}});
        else
            result.append(QJsonObject{{"role", role}, {"content", attachments.isEmpty() ? QJsonValue(text)
                                                                                       : QJsonValue(parts)}});
    }
    return result;
}
