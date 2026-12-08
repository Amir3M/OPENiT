#include "previewediting.h"
#include "markdowncommands.h"

#include <QInputMethodEvent>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QtTest>

namespace {
void readSource(PreviewEditing &editing, QTextBrowser &preview, const QPlainTextEdit &source)
{
    editing.beginRebuild();
    preview.document()->setMarkdown(source.toPlainText(), {QTextDocument::MarkdownDialectGitHub,
                                                          QTextDocument::MarkdownNoHTML});
    editing.endRebuild();
}

void selectText(QTextBrowser &preview, const QString &text)
{
    auto selection = preview.document()->find(text);
    QVERIFY(selection.hasSelection());
    preview.setTextCursor(selection);
}
}

class PreviewEditingTest : public QObject {
    Q_OBJECT

private slots:
    void editsCodeSpanLiterally()
    {
        QPlainTextEdit source;
        QTextBrowser preview;
        const QChar tick(0x60);
        const QString prefix = QStringLiteral("دستور ");
        const QString original = prefix + tick + QStringLiteral("a*b") + tick + QStringLiteral(" را ببینید.");
        source.setPlainText(original);
        PreviewEditing editing(&preview, &source);
        editing.requestRebuild = [&] { readSource(editing, preview, source); };
        editing.requestRebuild();
        editing.setEnabled(true);
        selectText(preview, "a*b");
        preview.insertPlainText("x" + QString(tick) + "y");
        QCOMPARE(source.toPlainText(), prefix + QString(2,tick) + "x" + tick + "y" + QString(2,tick) + QStringLiteral(" را ببینید."));
        editing.requestRebuild();
        selectText(preview, "x" + QString(tick) + "y");
        preview.textCursor().removeSelectedText();
        QCOMPARE(source.toPlainText(), prefix + QStringLiteral(" را ببینید."));
    }
    void editsInlineTextAndUsesSourceUndo();
    void refusesAmbiguousMarkdownMapping();
    void opensSlashToolsFromPreview();
};

void PreviewEditingTest::editsInlineTextAndUsesSourceUndo()
{
    QPlainTextEdit source;
    QTextBrowser preview;
    const QString original = QStringLiteral("# Heading\n\nA **bold** word and [link](https://example.test/a_(b))."
                                            "\n\nLast paragraph");
    source.setPlainText(original);
    PreviewEditing editing(&preview, &source);
    QString rejected;
    editing.rejected = [&](const QString &message) { rejected = message; };
    editing.requestRebuild = [&] { readSource(editing, preview, source); };
    editing.requestRebuild();
    preview.show();
    editing.setEnabled(true);
    QVERIFY(!preview.isReadOnly());

    selectText(preview, "bold");
    preview.insertPlainText("important");
    QString expected = original;
    expected.replace("**bold**", "**important**");
    QVERIFY2(source.toPlainText() == expected, qPrintable(preview.toPlainText() + "\n" + rejected));
    QVERIFY(preview.toPlainText().contains("important"));

    selectText(preview, "link");
    QSignalSpy inputChanges(preview.document(), &QTextDocument::contentsChange);
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("پیوند فارسی"));
    QCoreApplication::sendEvent(&preview, &commit);
    const auto previous = expected;
    expected.replace("[link]", QStringLiteral("[پیوند فارسی]"));
    if (source.toPlainText() != expected)
        qInfo() << "IME document changes:" << inputChanges;
    QVERIFY2(source.toPlainText() == expected, qPrintable(preview.toPlainText() + "\n" + rejected));
    const int caretPosition = preview.textCursor().position();
    editing.requestRebuild();
    QCOMPARE(preview.textCursor().position(), caretPosition);

    QTest::keyClick(&preview, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(source.toPlainText(), previous);
    QTest::keyClick(&preview, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(source.toPlainText(), expected);

    preview.moveCursor(QTextCursor::End);
    preview.insertPlainText(" ");
    preview.insertPlainText("continues");
    QCOMPARE(source.toPlainText(), expected + " continues");
    editing.setEnabled(false);
    QVERIFY(preview.isReadOnly());
}

void PreviewEditingTest::refusesAmbiguousMarkdownMapping()
{
    QPlainTextEdit source;
    QTextBrowser preview;
    const QString original = QStringLiteral("Repeated phrase\n\nRepeated phrase");
    source.setPlainText(original);
    PreviewEditing editing(&preview, &source);
    editing.requestRebuild = [&] { readSource(editing, preview, source); };
    bool rejected = false;
    editing.rejected = [&](const QString &) { rejected = true; };
    editing.requestRebuild();
    editing.setEnabled(true);
    selectText(preview, "Repeated");
    preview.insertPlainText("Changed");
    QVERIFY(rejected);
    QCOMPARE(source.toPlainText(), original);
    QTRY_VERIFY(!preview.toPlainText().contains("Changed"));
}

void PreviewEditingTest::opensSlashToolsFromPreview()
{
    QPlainTextEdit source;
    QTextBrowser preview;
    MarkdownCommands commands(&source);
    PreviewEditing editing(&preview, &source);
    editing.requestRebuild = [&] { readSource(editing, preview, source); };
    editing.slashRequested = [&](const QPoint &position) { commands.popupAfterSlash(position); };
    preview.show();
    editing.setEnabled(true);
    QTest::keyClick(&preview, Qt::Key_Slash);
    QCOMPARE(source.toPlainText(), "/");
    QTRY_VERIFY(source.findChild<QMenu *>("markdownCommandMenu"));
    auto *menu = source.findChild<QMenu *>("markdownCommandMenu");
    QTRY_VERIFY(menu->isVisible());
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QCOMPARE(source.toPlainText(), "- [ ] ");
    QTest::keyClick(&preview, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(source.toPlainText(), "/");
}

QTEST_MAIN(PreviewEditingTest)
#include "previewediting_test.moc"
