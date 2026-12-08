#include "markdowneditor.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QHash>
#include <QImageReader>
#include <QMimeData>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QUrl>
#include <QUuid>
#include <QXmlStreamReader>
#include <algorithm>

namespace {

constexpr qsizetype maxEmbeddedCharacters = 3 * 1024 * 1024;
constexpr qsizetype maxParsedCharacters = 8 * 1024 * 1024;
constexpr qsizetype maxImageBytes = maxEmbeddedCharacters * 3 / 4;
constexpr qsizetype maxImages = 24;

const QStringList imageTypes{
    QStringLiteral("image/png"), QStringLiteral("image/jpeg"), QStringLiteral("image/gif"),
    QStringLiteral("image/webp"), QStringLiteral("image/bmp"), QStringLiteral("image/avif"),
    QStringLiteral("image/x-icon"), QStringLiteral("image/vnd.microsoft.icon"),
    QStringLiteral("image/svg+xml")};
const QString windowsPng = QStringLiteral("application/x-qt-windows-mime;value=\"PNG\"");
const QString svgType = QStringLiteral("image/svg+xml");

struct ImageReference
{
    qsizetype start;
    qsizetype length;
    QString url;
    QString alt;
};

struct LinkReference
{
    int start;
    int length;
    QString url;
    QString label;
    QString markup;
};

class InertDocument final : public QTextDocument
{
protected:
    QVariant loadResource(int, const QUrl &) override { return QByteArray(); }
};

bool imageSizeAllowed(QSize size)
{
    return size.isValid() && size.width() <= 12000 && size.height() <= 12000 &&
        qint64(size.width()) * size.height() <= 32 * 1024 * 1024;
}

bool staticSvg(const QByteArray &bytes)
{
    static const QStringList blockedTags{
        QStringLiteral("script"), QStringLiteral("style"), QStringLiteral("foreignobject"),
        QStringLiteral("image"), QStringLiteral("use"), QStringLiteral("a"), QStringLiteral("feimage"),
        QStringLiteral("set"), QStringLiteral("mpath"), QStringLiteral("handler")};
    static const QRegularExpression localReference(QStringLiteral(R"(url\s*\(\s*#[\w.:-]+\s*\))"),
                                                     QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression externalReference(QStringLiteral(R"(\burl\s*\(|@import)"),
                                                        QRegularExpression::CaseInsensitiveOption);
    QXmlStreamReader xml(bytes);
    bool root = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isProcessingInstruction() || xml.isEntityReference())
            return false;
        if (!xml.isStartElement())
            continue;
        const QString name = xml.name().toString().toLower();
        if (!root && name != QStringLiteral("svg"))
            return false;
        if ((!xml.namespaceUri().isEmpty() && xml.namespaceUri() != u"http://www.w3.org/2000/svg") ||
            blockedTags.contains(name) || name.startsWith(QStringLiteral("animate")))
            return false;
        root = true;
        for (const auto &attribute : xml.attributes()) {
            const auto key = attribute.name().toString().toLower();
            if (key == QStringLiteral("href") || key == QStringLiteral("src") || key == QStringLiteral("srcset") ||
                key == QStringLiteral("base") ||
                key.startsWith(QStringLiteral("on")))
                return false;
            QString value = attribute.value().toString();
            if (value.contains(u'\\') || value.contains(QStringLiteral("/*")) ||
                value.remove(localReference).contains(externalReference))
                return false;
        }
    }
    return root && !xml.hasError();
}

QString imageDataUrl(const QString &type, const QByteArray &bytes)
{
    if (bytes.isEmpty() || bytes.size() > maxImageBytes)
        return {};
    if (type == svgType && !staticSvg(bytes))
        return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    const QByteArray format = reader.format().toLower();
    const bool typeMatches = (type == svgType && format == "svg") ||
        ((type == QStringLiteral("image/x-icon") || type == QStringLiteral("image/vnd.microsoft.icon")) && format == "ico") ||
        type == QStringLiteral("image/") + QString::fromLatin1(format);
    if (!typeMatches || !reader.canRead() || !imageSizeAllowed(reader.size()))
        return {};
    const QString url = QStringLiteral("data:") + type + QStringLiteral(";base64,") +
        QString::fromLatin1(bytes.toBase64());
    return url.size() <= maxEmbeddedCharacters ? url : QString();
}

QString clipboardImage(const QMimeData &source)
{
    for (const QString &type : imageTypes) {
        if (source.hasFormat(type)) {
            const auto url = imageDataUrl(type, source.data(type));
            if (!url.isEmpty())
                return url;
        }
    }
    if (source.hasFormat(windowsPng)) {
        const auto url = imageDataUrl(QStringLiteral("image/png"), source.data(windowsPng));
        if (!url.isEmpty())
            return url;
    }
    if (!source.hasImage())
        return {};

    const QVariant pixels = source.imageData();
    QImage image = qvariant_cast<QImage>(pixels);
    if (image.isNull() && pixels.canConvert<QPixmap>())
        image = qvariant_cast<QPixmap>(pixels).toImage();
    if (!imageSizeAllowed(image.size()))
        return {};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return {};
    return imageDataUrl(QStringLiteral("image/png"), bytes);
}

bool hasClipboardImage(const QMimeData &source)
{
    if (source.hasImage() || source.hasFormat(windowsPng))
        return true;
    for (const QString &type : imageTypes) {
        if (source.hasFormat(type))
            return true;
    }
    return false;
}

QString webTarget(QString target, bool image)
{
    target = target.trimmed();
    if (target.startsWith(QStringLiteral("//")))
        target.prepend(QStringLiteral("https:"));
    if (!image)
        target.replace(u' ', QStringLiteral("%20"));
    const QUrl url(target, QUrl::StrictMode);
    if (!image && target.startsWith(u'#'))
        return url.isValid() ? QString::fromLatin1(url.toEncoded()) : QString();
    const auto scheme = url.scheme();
    if (!url.isValid() || url.authority().contains(u'@'))
        return {};
    if (((scheme == QStringLiteral("https") || scheme == QStringLiteral("http")) && !url.host().isEmpty()) ||
        (!image && scheme == QStringLiteral("mailto") && !url.path().isEmpty()))
        return QString::fromLatin1(url.toEncoded());
    return {};
}

bool temporaryTarget(const QString &target)
{
    const auto scheme = QUrl(target).scheme();
    return scheme == QStringLiteral("blob") || scheme == QStringLiteral("file") ||
        scheme == QStringLiteral("sandbox") || scheme == QStringLiteral("cid") ||
        scheme == QStringLiteral("attachment") || scheme == QStringLiteral("filesystem") ||
        scheme == QStringLiteral("vscode-webview-resource") || scheme == QStringLiteral("javascript");
}

QString embeddedTarget(const QString &target)
{
    static const QRegularExpression data(QStringLiteral(R"(^data:(image/[a-z0-9.+-]+)(?:;charset=utf-8)?(;base64)?$)"),
                                         QRegularExpression::CaseInsensitiveOption);
    const auto separator = target.indexOf(u',');
    if (separator < 0 || target.size() > maxEmbeddedCharacters)
        return {};
    const auto match = data.matchView(QStringView(target).first(separator));
    if (!match.hasMatch())
        return {};
    const auto type = match.captured(1).toLower();
    if (!imageTypes.contains(type))
        return {};
    if (match.capturedLength(2) == 0) {
        return type == svgType ? imageDataUrl(type, QByteArray::fromPercentEncoding(target.mid(separator + 1).toUtf8()))
                               : QString();
    }
    static const QRegularExpression spaces(QStringLiteral(R"(\s+)"));
    const auto encoded = target.mid(separator + 1).remove(spaces).toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
    return decoded ? imageDataUrl(type, decoded.decoded) : QString();
}

QString svgAsImage(QString html)
{
    static const QRegularExpression element(QStringLiteral(R"rx(<svg\b[^>]*>.*?</svg\s*>)rx"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    QList<QRegularExpressionMatch> matches;
    const auto original = html;
    auto iterator = element.globalMatch(original);
    while (iterator.hasNext())
        matches.append(iterator.next());
    for (auto item = matches.crbegin(); item != matches.crend(); ++item) {
        const QByteArray svg = item->captured().toUtf8();
        QXmlStreamReader xml(svg);
        QString label;
        while (!xml.atEnd() && label.isEmpty()) {
            xml.readNext();
            if (xml.isDTD())
                break;
            if (xml.isStartElement() && xml.name() == u"svg")
                label = xml.attributes().value(u"aria-label").toString();
            else if (xml.isStartElement() && xml.name() == u"title")
                label = xml.readElementText(QXmlStreamReader::SkipChildElements);
        }
        const QString alternative = label.isEmpty()
            ? QCoreApplication::translate("MarkdownEditor", "Diagram") : label;
        QString source = imageDataUrl(svgType, svg);
        if (source.isEmpty())
            source = QStringLiteral("openit-unavailable-image:");
        html.replace(item->capturedStart(), item->capturedLength(),
                     QStringLiteral("<img src=\"%1\" alt=\"%2\">").arg(source, alternative.toHtmlEscaped()));
    }
    return html;
}

QString normalizeAnchorHrefQuotes(QString html)
{
    // Qt decodes HTML entities in double-quoted attributes, but not single-quoted ones.
    static const QRegularExpression tag(QStringLiteral(
        R"re(<!--[\s\S]*?(?:-->|$)|<([a-z][^\s"'<>/=]*)(?=\s|/?>)(?:[^"'<>]++|"[^"]*"|'[^']*')*+>)re"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression attribute(QStringLiteral(
        R"re(\s+([^\s"'<>/=]+)(?:\s*=\s*(?:"[^"]*"|'([^']*)'|[^\s"'=<>`]+))?)re"));
    const QStringView input(html);
    QString normalized;
    qsizetype copied = 0;
    auto tags = tag.globalMatchView(input);
    while (tags.hasNext()) {
        const auto element = tags.next();
        if (element.capturedView(1).compare(u"a", Qt::CaseInsensitive) != 0)
            continue;
        auto attributes = attribute.globalMatchView(element.capturedView());
        while (attributes.hasNext()) {
            const auto attr = attributes.next();
            if (attr.capturedStart(2) < 0 || attr.capturedView(1).compare(u"href", Qt::CaseInsensitive) != 0
                || !attr.capturedView(2).contains(u'&'))
                continue;
            const qsizetype start = element.capturedStart() + attr.capturedStart(2) - 1;
            normalized += input.mid(copied, start - copied);
            normalized += u'"' + attr.captured(2).replace(u'"', QStringLiteral("&quot;")) + u'"';
            copied = start + attr.capturedLength(2) + 2;
        }
    }
    if (!copied)
        return html;
    normalized += input.sliced(copied);
    return normalized;
}

QString escapedInline(QStringView text)
{
    QString escaped;
    for (const QChar ch : text) {
        if (QStringLiteral(R"(\[]`*_<>!|&~)").contains(ch))
            escaped += u'\\';
        escaped += ch;
    }
    return escaped;
}

QString markdownDestination(const QString &url)
{
    return (url.contains(u'(') || url.contains(u')')) ? u'<' + url + u'>' : url;
}

QString linkMarkdown(const QString &label, QString url)
{
    static const QRegularExpression entityAmpersand(QStringLiteral(
        R"(&(?=(?:#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z][a-zA-Z0-9]{0,31});))"));
    url.replace(entityAmpersand, QStringLiteral("\\&"));
    return QStringLiteral("[%1](%2)").arg(label, markdownDestination(url));
}

QString imageMarkdown(const QString &url, const QString &alt)
{
    if (url.isEmpty())
        return alt;
    return QStringLiteral("![%1](%2)").arg(alt, markdownDestination(url));
}

QList<ImageReference> markdownImages(const QString &plain)
{
    QList<ImageReference> images;
    if (plain.size() > maxParsedCharacters || !plain.contains(QStringLiteral("![")))
        return images;
    static const QRegularExpression token(QStringLiteral(
        R"rx(`+|(?<!\\)!\[((?:\\.|[^\]\\])*)\]\(\s*(<[^>\n]+>|(?:\\.|[^)\s\\])+)(?:[ \t]+["'][^"'\n]*["'])?\s*\))rx"));
    static const QRegularExpression fence(QStringLiteral(R"(^( {0,3})(`{3,}|~{3,})(.*)$)"));
    QString openFence;
    qsizetype codeTicks = 0;
    qsizetype offset = 0;
    while (offset < plain.size()) {
        const auto newline = plain.indexOf(u'\n', offset);
        const auto length = (newline < 0 ? plain.size() : newline) - offset;
        const auto line = QStringView(plain).mid(offset, length);
        const auto marker = fence.matchView(line);
        if (marker.hasMatch() && openFence.isEmpty()) {
            openFence = marker.captured(2);
            codeTicks = 0;
        } else if (marker.hasMatch() && marker.capturedView(2).front() == openFence.front() &&
                   marker.capturedLength(2) >= openFence.size() && marker.capturedView(3).trimmed().isEmpty()) {
            openFence.clear();
        } else if (line.trimmed().isEmpty()) {
            codeTicks = 0;
        } else if (openFence.isEmpty() && !line.startsWith(u"    ") && !line.startsWith(u'\t')) {
            auto spans = token.globalMatchView(line);
            while (spans.hasNext()) {
                const auto span = spans.next();
                if (span.capturedView().startsWith(u'`')) {
                    if (codeTicks == 0)
                        codeTicks = span.capturedLength();
                    else if (codeTicks == span.capturedLength())
                        codeTicks = 0;
                } else if (codeTicks == 0) {
                    QString url = span.captured(2);
                    if (url.startsWith(u'<'))
                        url = url.mid(1, url.size() - 2);
                    images.append({offset + span.capturedStart(), span.capturedLength(), url, span.captured(1)});
                }
            }
        }
        offset += length + 1;
    }
    return images;
}

QList<ImageReference> richImages(QTextDocument &document)
{
    struct LinkSpan { int start; int end; QTextCharFormat format; };
    QList<ImageReference> images;
    QList<LinkSpan> unsafeLinks;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto item = block.begin(); !item.atEnd(); ++item) {
            const QTextFragment fragment = item.fragment();
            const auto format = fragment.charFormat();
            if (format.isImageFormat()) {
                const auto image = format.toImageFormat();
                for (int position = 0; position < fragment.length(); ++position) {
                    images.append({fragment.position() + position, 1, image.name().trimmed(),
                        escapedInline(image.stringProperty(QTextFormat::ImageAltText).simplified())});
                }
            }
            if (format.hasProperty(QTextFormat::AnchorHref) && webTarget(format.anchorHref(), false).isEmpty()) {
                auto cleaned = format;
                cleaned.setAnchor(false);
                cleaned.clearProperty(QTextFormat::AnchorHref);
                cleaned.clearProperty(QTextFormat::AnchorName);
                cleaned.clearProperty(QTextFormat::TextToolTip);
                unsafeLinks.append({fragment.position(), fragment.position() + fragment.length(), cleaned});
            }
        }
    }
    QTextCursor cursor(&document);
    for (const auto &link : unsafeLinks) {
        cursor.setPosition(link.start);
        cursor.setPosition(link.end, QTextCursor::KeepAnchor);
        cursor.setCharFormat(link.format);
    }
    return images;
}

QString styledLinkLabel(QString text, const QTextCharFormat &format)
{
    text.replace(QChar::LineSeparator, u' ');
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return text;
    const qsizetype start = text.indexOf(trimmed);
    QString markup = escapedInline(trimmed);
    if (format.fontWeight() >= QFont::DemiBold)
        markup = QStringLiteral("**") + markup + QStringLiteral("**");
    if (format.fontItalic())
        markup = u'*' + markup + u'*';
    if (format.fontStrikeOut())
        markup = QStringLiteral("~~") + markup + QStringLiteral("~~");
    return text.replace(start, trimmed.size(), markup);
}

QList<LinkReference> richLinks(const QTextDocument &document, bool formatLabel = false)
{
    QList<LinkReference> links;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto piece = it.fragment();
            const auto format = piece.charFormat();
            if (!format.hasProperty(QTextFormat::AnchorHref))
                continue;
            const QString target = webTarget(format.anchorHref(), false);
            if (target.isEmpty())
                continue;
            if (links.isEmpty() || links.last().start + links.last().length != piece.position()
                || links.last().url != target) {
                links.append(LinkReference{piece.position(), 0, target, {}, {}});
            }
            auto &link = links.last();
            link.length += piece.length();
            link.label += piece.text();
            if (formatLabel)
                link.markup += styledLinkLabel(piece.text(), format);
        }
    }
    return links;
}

QList<LinkReference> missingPlainLinks(const QString &text, const QList<LinkReference> &links)
{
    if (links.isEmpty())
        return {};
    if (text.isEmpty() || text.size() > maxParsedCharacters)
        return links;
    InertDocument document;
    document.setMarkdown(text, {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    QHash<QPair<QString, QString>, int> available;
    for (const auto &link : richLinks(document))
        ++available[{link.url, link.label.simplified()}];
    QList<LinkReference> missing;
    for (const auto &link : links) {
        if (--available[{link.url, link.label.simplified()}] < 0)
            missing.append(link);
    }
    return missing;
}

QString mergeLinksIntoPlain(QString text, const QList<LinkReference> &missing, const QList<ImageReference> &images)
{
    if (missing.size() > 256)
        return {};
    struct Replacement { qsizetype start; qsizetype length; QString link; };
    QList<Replacement> edits;
    for (const auto &link : missing) {
        const QString label = link.label.trimmed();
        if (label.isEmpty())
            return {};
        const qsizetype start = text.indexOf(label);
        if (start < 0 || text.indexOf(label, start + 1) >= 0)
            return {};
        const qsizetype end = start + label.size();
        for (const auto &image : images) {
            if (image.start < end && start < image.start + image.length)
                return {};
        }
        edits.append({start, label.size(), linkMarkdown(escapedInline(label), link.url)});
    }
    std::sort(edits.begin(), edits.end(), [](const auto &first, const auto &second) { return first.start > second.start; });
    qsizetype boundary = text.size();
    for (const auto &edit : edits) {
        if (edit.start + edit.length > boundary)
            return {};
        text.replace(edit.start, edit.length, edit.link);
        boundary = edit.start;
    }
    return missingPlainLinks(text, missing).isEmpty() ? text : QString();
}

QString replacePlaceholders(const QString &text, const QRegularExpression &pattern,
                            const QHash<QString, QString> &replacements)
{
    auto matches = pattern.globalMatchView(text);
    if (!matches.hasNext())
        return text;
    QString output;
    qsizetype position = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        output += QStringView(text).mid(position, match.capturedStart() - position);
        const auto replacement = replacements.constFind(match.captured());
        output += replacement == replacements.constEnd() ? match.captured() : replacement.value();
        position = match.capturedEnd();
    }
    output += QStringView(text).sliced(position);
    return output;
}

qsizetype clipboardImagePosition(const QList<ImageReference> &images, bool rich)
{
    if (images.size() == 1)
        return 0;
    qsizetype missing = -1;
    for (qsizetype i = 0; i < images.size(); ++i) {
        const QString url = images[i].url;
        if (temporaryTarget(url) || (rich && !url.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive) &&
                                     webTarget(url, true).isEmpty())) {
            if (missing >= 0)
                return -1;
            missing = i;
        }
    }
    return missing;
}

QString reserveEmbedded(QString url, qsizetype &embedded)
{
    if (!url.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive))
        return url;
    if (url.size() > maxEmbeddedCharacters - embedded)
        return {};
    embedded += url.size();
    return url;
}

void appendImage(MarkdownPaste &result, const QString &url, qsizetype &embedded)
{
    if (url.isEmpty())
        return;
    const QString source = reserveEmbedded(url, embedded);
    if (source.isEmpty()) {
        ++result.skippedImages;
        return;
    }
    if (!result.text.isEmpty())
        result.text += QStringLiteral("\n\n");
    result.text += imageMarkdown(source, QCoreApplication::translate("MarkdownEditor", "Clipboard image"));
}

} // namespace

MarkdownPaste markdownFromClipboard(const QMimeData &source)
{
    MarkdownPaste result;
    result.text = source.text().replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    const QString html = source.html();
    const QString clipboard = clipboardImage(source);

    InertDocument rich;
    QList<ImageReference> htmlImages;
    if (!html.isEmpty() && html.size() <= maxParsedCharacters) {
        static const QRegularExpression ignored(QStringLiteral(
            R"(<(script|style|iframe|object|template|head|noscript)\b[^>]*>.*?(?:</\1\s*>|$))"),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        QString inertHtml = html;
        rich.setHtml(normalizeAnchorHrefQuotes(svgAsImage(inertHtml.remove(ignored))));
        htmlImages = richImages(rich);
    }

    auto plainImages = markdownImages(result.text);
    auto missingLinks = missingPlainLinks(result.text, richLinks(rich));
    if (!missingLinks.isEmpty() && htmlImages.isEmpty() && !plainImages.isEmpty()) {
        const QString merged = mergeLinksIntoPlain(result.text, missingLinks, plainImages);
        if (!merged.isEmpty()) {
            result.text = merged;
            plainImages = markdownImages(merged);
            missingLinks.clear();
        }
    }
    const bool usePlain = missingLinks.isEmpty() && (htmlImages.isEmpty() || htmlImages.size() == plainImages.size());
    const auto &images = htmlImages.isEmpty() ? plainImages : htmlImages;
    const bool preservePlainImages = plainImages.size() == images.size();
    if (images.isEmpty() && clipboard.isEmpty() && hasClipboardImage(source))
        ++result.skippedImages;
    const auto clipboardPosition = clipboardImagePosition(images, !htmlImages.isEmpty());
    qsizetype embedded = 0;
    QStringList resolved;
    for (qsizetype i = 0; i < images.size(); ++i) {
        const QString url = images[i].url;
        const bool hasBytes = i == clipboardPosition && !clipboard.isEmpty();
        const bool hasRichData = !htmlImages.isEmpty() && url.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive);
        if (preservePlainImages && !hasBytes && !hasRichData && !temporaryTarget(plainImages[i].url)) {
            resolved.append(result.text.mid(plainImages[i].start, plainImages[i].length));
            continue;
        }
        const QString alt = preservePlainImages && !plainImages[i].alt.isEmpty()
            ? plainImages[i].alt : images[i].alt;
        if (i >= maxImages) {
            resolved.append(alt);
            ++result.skippedImages;
            continue;
        }
        QString target = i == clipboardPosition ? reserveEmbedded(clipboard, embedded) : QString();
        if (target.isEmpty())
            target = reserveEmbedded(embeddedTarget(url), embedded);
        if (target.isEmpty())
            target = webTarget(url, true);
        if (preservePlainImages && target.isEmpty() && !temporaryTarget(plainImages[i].url) &&
            !plainImages[i].url.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive)) {
            resolved.append(result.text.mid(plainImages[i].start, plainImages[i].length));
            continue;
        }
        if (target.isEmpty())
            ++result.skippedImages;
        resolved.append(imageMarkdown(target, alt));
    }

    if (usePlain) {
        for (qsizetype i = plainImages.size(); i > 0; --i) {
            const auto &entry = plainImages[i - 1];
            result.text.replace(entry.start, entry.length, resolved[i - 1]);
        }
        if (result.text.isEmpty() && !html.isEmpty() && htmlImages.isEmpty())
            result.text = rich.toMarkdown().trimmed();
    } else {
        const QString id = QUuid::createUuid().toString(QUuid::Id128);
        const QString prefix = QStringLiteral("OpenitClipboard") + id;
        QHash<QString, QString> replacements;
        QTextCursor cursor(&rich);
        for (qsizetype i = htmlImages.size(); i > 0; --i) {
            const auto &entry = htmlImages[i - 1];
            cursor.setPosition(int(entry.start));
            cursor.setPosition(int(entry.start + entry.length), QTextCursor::KeepAnchor);
            QTextCharFormat placeholder;
            const auto format = cursor.charFormat();
            if (format.hasProperty(QTextFormat::AnchorHref)) {
                placeholder.setAnchor(true);
                placeholder.setAnchorHref(format.anchorHref());
            }
            const QString token = prefix + u'I' + QString::number(i - 1) + u'Z';
            replacements.insert(token, resolved[i - 1]);
            cursor.insertText(token, placeholder);
        }
        const auto links = richLinks(rich, true);
        for (qsizetype i = links.size(); i > 0; --i) {
            const auto &link = links[i - 1];
            cursor.setPosition(link.start);
            cursor.setPosition(link.start + link.length, QTextCursor::KeepAnchor);
            const QString token = prefix + u'L' + QString::number(i - 1) + u'Z';
            replacements.insert(token, linkMarkdown(link.markup, link.url));
            cursor.insertText(token, QTextCharFormat{});
        }
        const QRegularExpression tokenPattern(prefix + QStringLiteral("[IL][0-9]+Z"));
        QString converted = replacePlaceholders(rich.toMarkdown().trimmed(), tokenPattern, replacements);
        if (!htmlImages.isEmpty() && !links.isEmpty())
            converted = replacePlaceholders(converted, tokenPattern, replacements); // Linked images are nested tokens.
        if (!converted.isEmpty()) {
            result.text = converted;
            if (htmlImages.isEmpty()) {
                for (const auto &image : resolved) {
                    if (!image.isEmpty())
                        result.text += QStringLiteral("\n\n") + image;
                }
            }
        }
    }

    if (clipboardPosition < 0)
        appendImage(result, clipboard, embedded);
    return result;
}

class MarkdownEditor::LineNumbers final : public QWidget {
public:
    explicit LineNumbers(MarkdownEditor *owner) : QWidget(owner), editor(owner)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName("markdownLineNumbers");
    }

protected:
    void paintEvent(QPaintEvent *event) override { editor->drawLineNumbers(event); }

private:
    MarkdownEditor *editor;
};

MarkdownEditor::MarkdownEditor(QWidget *parent) : QPlainTextEdit(parent)
{
    numbers = new LineNumbers(this);
    updateNumberWidth();
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateNumberWidth(); });
    connect(this, &QPlainTextEdit::cursorPositionChanged, numbers, QOverload<>::of(&QWidget::update));
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int offset) {
        if (offset)
            numbers->scroll(0, offset);
        else
            numbers->update(0, rect.y(), numbers->width(), rect.height());
    });
}

void MarkdownEditor::updateNumberWidth()
{
    const int digits = qMax(2, static_cast<int>(QString::number(blockCount()).size()));
    const int width = 15 + fontMetrics().horizontalAdvance(u'9') * digits;
    setViewportMargins(width, 0, 0, 0);
    const QRect inside = contentsRect();
    numbers->setGeometry(inside.left(), inside.top(), width, inside.height());
}

void MarkdownEditor::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    updateNumberWidth();
}

void MarkdownEditor::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        if (numbers)
            updateNumberWidth();
        updateTabStops();
    }
}

void MarkdownEditor::setSourceTabWidth(int spaces)
{
    tabWidth = spaces;
    updateTabStops();
}

void MarkdownEditor::updateTabStops()
{
    const QFontMetricsF metrics(font(), this);
    setTabStopDistance(tabWidth > 0 ? tabWidth * metrics.horizontalAdvance(u' ') : 32);
}

void MarkdownEditor::drawLineNumbers(QPaintEvent *event)
{
    QPainter painter(numbers);
    const auto colors = palette();
    painter.fillRect(event->rect(), colors.brush(QPalette::AlternateBase));
    painter.setPen(colors.color(QPalette::Mid));
    painter.drawLine(numbers->width() - 1, event->rect().top(), numbers->width() - 1, event->rect().bottom());
    const int current = textCursor().blockNumber();
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const auto bounds = blockBoundingGeometry(block).translated(contentOffset());
        if (bounds.top() > event->rect().bottom())
            break;
        if (!block.isVisible() || bounds.bottom() < event->rect().top())
            continue;
        painter.setPen(colors.color(block.blockNumber() == current ? QPalette::Link : QPalette::PlaceholderText));
        painter.drawText(QRect(0, qRound(bounds.top()), numbers->width() - 8, fontMetrics().height()),
            Qt::AlignRight | Qt::AlignVCenter, QString::number(block.blockNumber() + 1));
    }
}

void MarkdownEditor::setRichMarkdownPasteEnabled(bool enabled)
{
    richMarkdownPasteEnabled_ = enabled;
}

bool MarkdownEditor::canInsertFromMimeData(const QMimeData *source) const
{
    return source && ((richMarkdownPasteEnabled_ && (source->hasHtml() || hasClipboardImage(*source))) ||
        QPlainTextEdit::canInsertFromMimeData(source));
}

void MarkdownEditor::insertFromMimeData(const QMimeData *source)
{
    if (!source)
        return;
    if (!richMarkdownPasteEnabled_) {
        QPlainTextEdit::insertFromMimeData(source);
        return;
    }
    const auto paste = markdownFromClipboard(*source);
    if (!paste.text.isEmpty()) {
        auto cursor = textCursor();
        cursor.beginEditBlock();
        cursor.insertText(paste.text);
        cursor.endEditBlock();
        setTextCursor(cursor);
    }
    if (paste.skippedImages)
        emit clipboardImagesSkipped(paste.skippedImages);
}
