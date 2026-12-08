#include "markdowneditor.h"

#include <QImage>
#include <QMimeData>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QUrl>
#include <QtTest>

namespace {

const QByteArray png = QByteArray::fromBase64(
    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAIAAAB7QOjdAAAAD0lEQVR4nGNgSHP5/24mAAiHAzGfzqkuAAAAAElFTkSuQmCC");
const QString url = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());

class AccessibleEditor final : public MarkdownEditor
{
public:
    using MarkdownEditor::canInsertFromMimeData;
    using MarkdownEditor::insertFromMimeData;
};

QList<QPair<QString, QString>> renderedLinks(const QString &markdown)
{
    QTextDocument preview;
    preview.setMarkdown(markdown, {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    QList<QPair<QString, QString>> links;
    for (auto block = preview.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const auto format = fragment.charFormat();
            if (format.isAnchor() && !format.anchorHref().isEmpty())
                links.emplaceBack(fragment.text(), format.anchorHref());
        }
    }
    return links;
}

class MarkdownClipboardTest final : public QObject
{
    Q_OBJECT
private slots:
    void preservesPlainMarkdown();
    void keepsRichImageInOrderAndUndoable();
    void fillsTemporaryImageWithClipboardBytes();
    void keepsLinksAndDropsUnavailableImages();
    void restoresLinksMissingFromPlainClipboard();
    void preservesAlreadyLinkedMarkdown();
    void handlesHtmlOnlyLinksAndBlockedTargets();
    void decodesHtmlHrefEntitiesOnce();
    void preservesPlainOnlyImagePosition();
    void pastesNativeImagePixels();
    void allowsPlainClipboardInOtherFileTypes();
    void embedsStaticSvgDiagrams();
};

void MarkdownClipboardTest::preservesPlainMarkdown()
{
    const QString text = QStringLiteral("## Source\n\n**متن با نیم‌فاصله**\n\n![image](local.png \"description\")\n");
    QMimeData mime;
    mime.setText(text);
    mime.setHtml(QStringLiteral("<p>Alternate rich content</p>"));
    QCOMPARE(markdownFromClipboard(mime).text, text);
}

void MarkdownClipboardTest::keepsRichImageInOrderAndUndoable()
{
    const QString before = QStringLiteral("توضیح پیش از شکل");
    const QString after = QStringLiteral("توضیح بعد از شکل");
    QMimeData mime;
    mime.setText(before + QStringLiteral("\n\n") + after);
    mime.setHtml(QStringLiteral("<p>%1</p><p><img src='%2' alt='نمودار' onerror='bad()'></p>"
        "<p><strong>%3</strong></p><script>doNotIncludeMe()</script>").arg(before, url, after));

    AccessibleEditor editor;
    editor.setPlainText(QStringLiteral("Replace selected text"));
    editor.selectAll();
    QVERIFY(editor.canInsertFromMimeData(&mime));
    editor.insertFromMimeData(&mime);
    const QString inserted = editor.toPlainText();
    QCOMPARE(markdownFromClipboard(mime).skippedImages, 0);
    QVERIFY(inserted.indexOf(before) >= 0);
    QVERIFY(inserted.indexOf(before) < inserted.indexOf(url));
    QVERIFY(inserted.indexOf(url) < inserted.indexOf(after));
    QVERIFY(inserted.contains(QStringLiteral("![نمودار](") + url + u')'));
    QVERIFY(inserted.contains(QStringLiteral("**") + after + QStringLiteral("**")));
    QVERIFY(!inserted.contains(QStringLiteral("doNotIncludeMe")));
    QVERIFY(!inserted.contains(QStringLiteral("bad()")));

    QTextDocument preview;
    preview.setMarkdown(inserted, {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    int images = 0;
    for (auto block = preview.begin(); block.isValid(); block = block.next()) {
        for (auto fragment = block.begin(); !fragment.atEnd(); ++fragment) {
            const auto format = fragment.fragment().charFormat();
            if (format.isImageFormat()) {
                QCOMPARE(format.toImageFormat().name(), url);
                QCOMPARE(format.stringProperty(QTextFormat::ImageAltText), QStringLiteral("نمودار"));
                ++images;
            }
        }
    }
    QCOMPARE(images, 1);
    const QVariant resource = preview.resource(QTextDocument::ImageResource, QUrl(url));
    const QImage pastedImage = resource.canConvert<QImage>()
        ? qvariant_cast<QImage>(resource) : QImage::fromData(resource.toByteArray());
    QCOMPARE(pastedImage.size(), QSize(2, 1));
    editor.undo();
    QCOMPARE(editor.toPlainText(), QStringLiteral("Replace selected text"));
    editor.redo();
    QCOMPARE(editor.toPlainText(), inserted);
}

void MarkdownClipboardTest::fillsTemporaryImageWithClipboardBytes()
{
    const QString unavailable = QStringLiteral("sandbox:/mnt/data/diagram.png");
    const QString literal = QStringLiteral("`![example](sandbox:/literal.png)`\n\n"
                                          "```markdown\n![example](sandbox:/literal.png)\n```\n\n");
    const QString plain = literal + QStringLiteral("**before**\n\n![نمودار](%1)\n\nAfter").arg(unavailable);
    QMimeData mime;
    mime.setText(plain);
    mime.setData(QStringLiteral("image/png"), png);
    QString expected = plain;
    expected.replace(unavailable, url);
    QCOMPARE(markdownFromClipboard(mime).text, expected);
    QCOMPARE(markdownFromClipboard(mime).skippedImages, 0);

    mime.removeFormat(QStringLiteral("image/png"));
    AccessibleEditor editor;
    QSignalSpy skipped(&editor, &MarkdownEditor::clipboardImagesSkipped);
    editor.insertFromMimeData(&mime);
    QVERIFY(editor.toPlainText().startsWith(literal));
    QVERIFY(editor.toPlainText().endsWith(QStringLiteral("**before**\n\nنمودار\n\nAfter")));
    QCOMPARE(skipped.count(), 1);
    QCOMPARE(skipped.first().first().toInt(), 1);
}

void MarkdownClipboardTest::keepsLinksAndDropsUnavailableImages()
{
    QMimeData mime;
    mime.setText(QStringLiteral("Before\n\nAfter"));
    mime.setHtml(QStringLiteral("<p>Before</p><img src='https://example.test/diagram.png' alt='Online'>"
        "<p><img src='file:///C:/Users/private.png' alt='Missing'></p>"
        "<a href='javascript:invalid()'>After</a>"));
    const auto converted = markdownFromClipboard(mime);
    QCOMPARE(converted.skippedImages, 1);
    QVERIFY(converted.text.contains(QStringLiteral("![Online](https://example.test/diagram.png)")));
    QVERIFY(converted.text.contains(QStringLiteral("Missing")));
    QVERIFY(!converted.text.contains(QStringLiteral("private.png")));
    QVERIFY(!converted.text.contains(QStringLiteral("javascript:")));
    QVERIFY(converted.text.contains(QStringLiteral("After")));
}

void MarkdownClipboardTest::restoresLinksMissingFromPlainClipboard()
{
    QMimeData mime;
    mime.setText(QStringLiteral("Review بخش [۲] و منبع"));
    const QString target = QStringLiteral("https://example.test/paper(2026/section?x=1&format=pdf");
    mime.setHtml(QStringLiteral("<p><strong>Review</strong> <a href='%1'>بخش [۲]</a> و "
                                 "<a href='//example.test/source'>منبع</a></p>")
                     .arg(target.toHtmlEscaped()));
    AccessibleEditor editor;
    editor.setPlainText(QStringLiteral("Replace selection"));
    editor.selectAll();
    editor.insertFromMimeData(&mime);
    const QString inserted = editor.toPlainText();
    QVERIFY(inserted.contains(QStringLiteral("**Review**")));
    QCOMPARE(renderedLinks(inserted), (QList<QPair<QString, QString>>{
        {QStringLiteral("بخش [۲]"), target}, {QStringLiteral("منبع"), QStringLiteral("https://example.test/source")}}));
    editor.undo();
    QCOMPARE(editor.toPlainText(), QStringLiteral("Replace selection"));
}

void MarkdownClipboardTest::preservesAlreadyLinkedMarkdown()
{
    QMimeData mime;
    const QString markdown = QStringLiteral("## Heading\n\n[Original title](https://example.test/article)\n");
    mime.setText(markdown);
    mime.setHtml(QStringLiteral("<h2>Heading</h2><p><a href='https://example.test/article'>Original title</a></p>"));
    QCOMPARE(markdownFromClipboard(mime).text, markdown);
}

void MarkdownClipboardTest::handlesHtmlOnlyLinksAndBlockedTargets()
{
    QMimeData mime;
    mime.setHtml(QStringLiteral("<p><a href='https://example.test/a file'>PDF</a> "
                                 "<a href='mailto:person@example.test'>Email</a> <a href='#section'>Section</a> "
                                 "<a href='javascript:blocked()'>Invalid</a> "
                                 "<a href='file:///private.txt'>Local path</a></p>"));
    const QString markdown = markdownFromClipboard(mime).text;
    QCOMPARE(renderedLinks(markdown), (QList<QPair<QString, QString>>{
        {QStringLiteral("PDF"), QStringLiteral("https://example.test/a%20file")},
        {QStringLiteral("Email"), QStringLiteral("mailto:person@example.test")},
        {QStringLiteral("Section"), QStringLiteral("#section")}}));
    QVERIFY(markdown.contains(QStringLiteral("Invalid")));
    QVERIFY(markdown.contains(QStringLiteral("Local path")));
    QVERIFY(!markdown.contains(QStringLiteral("javascript:")));
    QVERIFY(!markdown.contains(QStringLiteral("file:///")));
}

void MarkdownClipboardTest::decodesHtmlHrefEntitiesOnce()
{
    QMimeData mime;
    mime.setHtml(QStringLiteral("<p><a title=\"href='ignored'\" href='https://example.test/?x=1&amp;y=2'>Single</a> "
        "<a href=\"https://example.test/?x=1&#38;y=2\">Double</a> "
        "<a href='https://example.test/?x=1&amp;amp;&amp;y=%26amp%3B'>Literal</a></p>"));
    const QString markdown = markdownFromClipboard(mime).text;
    QCOMPARE(renderedLinks(markdown), (QList<QPair<QString, QString>>{
        {QStringLiteral("Single"), QStringLiteral("https://example.test/?x=1&y=2")},
        {QStringLiteral("Double"), QStringLiteral("https://example.test/?x=1&y=2")},
        {QStringLiteral("Literal"), QStringLiteral("https://example.test/?x=1&amp;&y=%26amp%3B")}}));
}

void MarkdownClipboardTest::preservesPlainOnlyImagePosition()
{
    QMimeData mime;
    mime.setText(QStringLiteral("Before\n\n![Figure](local.png)\n\nRead the paper."));
    mime.setHtml(QStringLiteral("<p>Before</p><p>Read the <a href='https://example.test/paper'>paper</a>.</p>"));
    QCOMPARE(markdownFromClipboard(mime).text,
             QStringLiteral("Before\n\n![Figure](local.png)\n\nRead the [paper](https://example.test/paper)."));
}

void MarkdownClipboardTest::pastesNativeImagePixels()
{
    QImage original(3, 5, QImage::Format_ARGB32);
    original.fill(QColor(21, 86, 45, 80));
    QMimeData mime;
    mime.setText(QStringLiteral("Text alongside image"));
    mime.setImageData(original);
    AccessibleEditor editor;
    QVERIFY(editor.canInsertFromMimeData(&mime));
    editor.insertFromMimeData(&mime);
    const QString text = editor.toPlainText();
    const QString start = QStringLiteral("data:image/png;base64,");
    QVERIFY(text.startsWith(QStringLiteral("Text alongside image\n\n![")));
    const qsizetype position = text.indexOf(start);
    QVERIFY(position >= 0);
    QCOMPARE(text.count(start), 1);
    const QImage embedded = QImage::fromData(QByteArray::fromBase64(
        text.mid(position + start.size()).chopped(1).toLatin1()));
    QCOMPARE(embedded.size(), original.size());
    QCOMPARE(embedded.pixelColor(0, 0), original.pixelColor(0, 0));
    editor.undo();
    QVERIFY(editor.toPlainText().isEmpty());
}

void MarkdownClipboardTest::allowsPlainClipboardInOtherFileTypes()
{
    QMimeData mime;
    mime.setText(QStringLiteral("print('example')"));
    mime.setHtml(QStringLiteral("<p>print('example')</p><img src='%1'>").arg(url));
    AccessibleEditor editor;
    editor.setRichMarkdownPasteEnabled(false);
    QVERIFY(editor.canInsertFromMimeData(&mime));
    editor.insertFromMimeData(&mime);
    QCOMPARE(editor.toPlainText(), mime.text());

    QMimeData image;
    image.setData(QStringLiteral("image/png"), png);
    QVERIFY(!editor.canInsertFromMimeData(&image));
    editor.insertFromMimeData(&image);
    QCOMPARE(editor.toPlainText(), mime.text());
    editor.setRichMarkdownPasteEnabled(true);
    QVERIFY(editor.canInsertFromMimeData(&image));
}

void MarkdownClipboardTest::embedsStaticSvgDiagrams()
{
    const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' width='5' height='3'>"
        "<title>نمودار</title><rect width='5' height='3' fill='#20834a'/></svg>");
    QMimeData mime;
    mime.setText(QStringLiteral("Before\n\nAfter"));
    mime.setHtml(QStringLiteral("<p>Before</p>%1<p>After</p>").arg(svg));
    const auto converted = markdownFromClipboard(mime);
    const QString embedded = QStringLiteral("data:image/svg+xml;base64,") +
        QString::fromLatin1(svg.toUtf8().toBase64());
    QCOMPARE(converted.skippedImages, 0);
    QVERIFY(converted.text.contains(QStringLiteral("![نمودار](") + embedded + u')'));
    QCOMPARE(QImage::fromData(svg.toUtf8()).size(), QSize(5, 3));

    QString linked = svg;
    linked.replace(QStringLiteral("<rect width='5' height='3' fill='#20834a'/>"),
                   QStringLiteral("<image href='file:///outside/private.png'/>"));
    mime.setHtml(QStringLiteral("<p>Before</p>%1<p>After</p>").arg(linked));
    const auto unavailable = markdownFromClipboard(mime);
    QCOMPARE(unavailable.skippedImages, 1);
    QVERIFY(unavailable.text.contains(QStringLiteral("نمودار")));
    QVERIFY(!unavailable.text.contains(QStringLiteral("file:///")));
}

} // namespace

QTEST_MAIN(MarkdownClipboardTest)
#include "markdowneditor_test.moc"
