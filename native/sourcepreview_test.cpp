#include "sourcepreview.h"

#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextLayout>
#include <QTreeWidget>
#include <QtTest>
#include <algorithm>

namespace {

QTreeWidgetItem *row(QTreeWidget *tree, const QString &name)
{
    const auto matches = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive, 0);
    return matches.isEmpty() ? nullptr : matches.constFirst();
}

class SourcePreviewTest final : public QObject {
    Q_OBJECT
private slots:
    void nestedJsonEditingPreservesOtherTokens();
    void iniEditingPreservesSpacingAndComments();
    void rejectsStaleAndInvalidConfigurationEdits();
    void editsAndHighlightsTheSharedCodeDocument();
    void foldsCodeWithoutEditing();
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
    void evaluatesVendoredGrammarsWithoutADom();
#endif
};

void SourcePreviewTest::nestedJsonEditingPreservesOtherTokens()
{
    QPlainTextEdit source;
    const QString text = QStringLiteral("{\n  \"nodes\": [{\"odd key\" : \"فارسی با نیم‌فاصله\", \"flag\": true}],"
        "\n  \"number\": 1.230e+06, \"duplicate\": 5, \"duplicate\": 7\n}\n");
    source.setPlainText(text);
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("cfg"));
    QCOMPARE(preview.effectiveFormat(), QStringLiteral("json"));
    auto *tree = preview.findChild<QTreeWidget *>();
    QVERIFY(tree);
    QCOMPARE(tree->findItems(QStringLiteral("duplicate"), Qt::MatchExactly | Qt::MatchRecursive).size(), 2);
    QVERIFY(preview.find(QStringLiteral("odd key")));
    auto *item = tree->currentItem();
    QVERIFY(item);
    QCOMPARE(item->toolTip(0), QStringLiteral("$.nodes[0][\"odd key\"]"));
    item->setText(1, QStringLiteral("Disabled"));
    QCOMPARE(source.toPlainText(), text);

    preview.setEditingEnabled(true);
    item->setText(1, QStringLiteral("Openit \"آزمایش\""));
    QString expected = text;
    expected.replace(QStringLiteral("\"فارسی با نیم‌فاصله\""), QStringLiteral("\"Openit \\\"آزمایش\\\"\""));
    QCOMPARE(source.toPlainText(), expected);
    source.undo();
    QCOMPARE(source.toPlainText(), text);
    source.redo();
    QCOMPARE(source.toPlainText(), expected);
}

void SourcePreviewTest::iniEditingPreservesSpacingAndComments()
{
    QPlainTextEdit source;
    const QString text = QStringLiteral("global = default\n\n[Server] ; section comment\n"
        "  port  =  9000   ; keep this comment\n"
        "  theme : \"green # literal\" # keep this too\n[Other]\n  port = 80\n");
    source.setPlainText(text);
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("conf"));
    QCOMPARE(preview.effectiveFormat(), QStringLiteral("ini"));
    auto *tree = preview.findChild<QTreeWidget *>();
    QVERIFY(tree);
    QVERIFY(row(tree, QStringLiteral("Server")));
    QVERIFY(preview.find(QStringLiteral("Server.port")));
    auto *port = tree->currentItem();
    QVERIFY(port);
    QCOMPARE(port->text(1), QStringLiteral("9000"));
    preview.setEditingEnabled(true);
    port->setText(1, QStringLiteral("9443"));
    QString expected = text;
    expected.replace(QStringLiteral("9000"), QStringLiteral("9443"));
    QCOMPARE(source.toPlainText(), expected);
    source.undo();
    QCOMPARE(source.toPlainText(), text);
}

void SourcePreviewTest::rejectsStaleAndInvalidConfigurationEdits()
{
    QPlainTextEdit source;
    source.setPlainText(QStringLiteral("{\"a\": 12}"));
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("json"));
    preview.setEditingEnabled(true);
    auto *item = row(preview.findChild<QTreeWidget *>(), QStringLiteral("a"));
    QVERIFY(item);
    item->setText(1, QStringLiteral("not json"));
    QCOMPARE(source.toPlainText(), QStringLiteral("{\"a\": 12}"));
    QCOMPARE(item->text(1), QStringLiteral("12"));
    source.moveCursor(QTextCursor::Start);
    source.insertPlainText(QStringLiteral("  "));
    item->setText(1, QStringLiteral("50"));
    QCOMPARE(source.toPlainText(), QStringLiteral("  {\"a\": 12}"));
}

void SourcePreviewTest::editsAndHighlightsTheSharedCodeDocument()
{
    QPlainTextEdit source;
    source.setPlainText(QStringLiteral("def example():\n    return 'متن'\n"));
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("py"));
    auto *code = preview.findChild<QPlainTextEdit *>();
    QVERIFY(code);
    QCOMPARE(code->document(), source.document());
    QVERIFY(code->isReadOnly());
    QVERIFY(!source.document()->begin().layout()->formats().isEmpty());
    QVERIFY(preview.find(QStringLiteral("return")));
    QCOMPARE(code->textCursor().selectedText(), QStringLiteral("return"));

    preview.setEditingEnabled(true);
    QVERIFY(!code->isReadOnly());
    code->moveCursor(QTextCursor::End);
    code->insertPlainText(QStringLiteral("# Added\n"));
    QVERIFY(source.toPlainText().endsWith(QStringLiteral("# Added\n")));
    source.undo();
    QCOMPARE(source.toPlainText(), QStringLiteral("def example():\n    return 'متن'\n"));
}

void SourcePreviewTest::foldsCodeWithoutEditing()
{
    QPlainTextEdit source;
    const QString text = QStringLiteral("def function():\n  value = 2\n  return value\n\nfunction()\n");
    source.setPlainText(text);
    source.document()->setModified(false);
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("py"));
    preview.resize(560, 420);
    preview.setAttribute(Qt::WA_DontShowOnScreen);
    preview.show();
    QWidget *gutter = nullptr;
    for (auto *child : preview.findChildren<QWidget *>()) {
        if (child->accessibleName() == QStringLiteral("Source line numbers and folds")) {
            gutter = child;
            break;
        }
    }
    QVERIFY(gutter);
    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(6, 8));
    QVERIFY(!source.document()->findBlockByNumber(1).isVisible());
    QVERIFY(!source.document()->findBlockByNumber(2).isVisible());
    QVERIFY(source.document()->findBlockByNumber(4).isVisible());
    QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(6, 8));
    QVERIFY(source.document()->findBlockByNumber(1).isVisible());
    QCOMPARE(source.toPlainText(), text);
    QVERIFY(!source.document()->isModified());
}

#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
void SourcePreviewTest::evaluatesVendoredGrammarsWithoutADom()
{
    QPlainTextEdit source;
    source.setPlainText(QStringLiteral("item = DIGIT"));
    SourcePreview preview(&source);
    preview.setFileType(QStringLiteral("abnf"));
    QVERIFY(preview.usesBundledSyntax());
    const auto colored = source.document()->begin().layout()->formats();
    QVERIFY(std::any_of(colored.cbegin(), colored.cend(), [](const auto &span) {
        return span.start == 0 && span.length == 4 && span.format.foreground().color().isValid();
    }));

    const auto grammars = SourcePreview::availableSyntaxLanguages();
    QCOMPARE(grammars.size(), 186);
    source.setPlainText(QStringLiteral("alpha = 42\n"));
    QStringList failed;
    for (const auto &grammar : grammars) {
        preview.setFormatOverride(grammar);
        if (preview.usesBundledSyntax() != (grammar != QStringLiteral("plaintext")))
            failed.append(grammar);
    }
    QVERIFY2(failed.isEmpty(), qPrintable(failed.join(QStringLiteral(", "))));

    source.setPlainText(QStringLiteral("def سلام():\n    return 'فارسی با نیم‌فاصله'\n"));
    preview.setFormatOverride(QStringLiteral("py"));
    QVERIFY(preview.usesBundledSyntax());
    const auto python = source.document()->begin().layout()->formats();
    QVERIFY(std::any_of(python.cbegin(), python.cend(), [](const auto &span) {
        return span.start == 4 && span.length == 4 && span.format.foreground().color().isValid();
    }));
}
#endif

} // namespace

QTEST_MAIN(SourcePreviewTest)
#include "sourcepreview_test.moc"
