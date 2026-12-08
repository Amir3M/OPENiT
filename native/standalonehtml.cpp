#include "standalonehtml.h"

#include <QBuffer>
#include <QImage>
#include <QRegularExpression>
#include <QTextDocument>
#include <QUrl>

QString standaloneHtml(const QTextDocument &document, const QString &title)
{
    QString html = document.toHtml();
    static const QRegularExpression source(QStringLiteral(R"html(<img\b[^>]*\bsrc="([^"]*)")html"));
    auto images = source.globalMatch(html);
    struct ImageReplacement { qsizetype start, length; QString data; };
    QList<ImageReplacement> replacements;
    while (images.hasNext()) {
        const auto image = images.next();
        const QString encoded = image.captured(1);
        if (encoded.startsWith("data:", Qt::CaseInsensitive))
            continue;
        QString path = encoded;
        path.replace("&quot;", "\"").replace("&amp;", "&");
        const QUrl url(path);
        const auto data = document.resource(QTextDocument::ImageResource, url).value<QImage>();
        if (data.isNull())
            continue;
        QByteArray bytes;
        QBuffer buffer(&bytes);
        if (buffer.open(QIODevice::WriteOnly) && data.save(&buffer, "PNG")) {
            replacements.append({ image.capturedStart(1), image.capturedLength(1),
                QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64()) });
        }
    }
    for (auto it = replacements.crbegin(); it != replacements.crend(); ++it)
        html.replace(it->start, it->length, it->data);
    html.replace("</head>", "<title>" + title.toHtmlEscaped() + "</title></head>");
    return html;
}
