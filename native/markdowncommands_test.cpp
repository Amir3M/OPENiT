#include "markdowncommands.h"

#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTextDocument>
#include <QTextTable>
#include <QTimer>
#include <QtTest>

namespace {
QSize tableSize(const QString &markdown)
{
    QTextDocument document;
    document.setMarkdown(markdown);
    for (QTextFrame *frame : document.rootFrame()->childFrames()) {
        if (const auto *table = qobject_cast<QTextTable *>(frame))
            return QSize(table->columns(), table->rows());
    }
    return {};
}
}

class MarkdownCommandsTest : public QObject {
    Q_OBJECT

private slots:
    void insertsInlineCodeWithLiteralBackticks()
    {
        QPlainTextEdit source;
        const QString content = QStringLiteral("x") + QChar(0x60) + "y";
        source.setPlainText(content);
        source.selectAll();
        MarkdownCommands commands(&source);
        commands.insert(MarkdownCommands::Tool::InlineCode);
        const QString delimiter(2, QChar(0x60));
        QCOMPARE(source.toPlainText(), delimiter + content + delimiter);
        source.undo();
        QCOMPARE(source.toPlainText(), content);
    }
    void insertsAndExpandsTable();
    void preservesPipesAndRejectsRaggedRows();
    void undoesBlockDeletionAndUsesSlashMenu();
    void acceptsCustomDimensionsAndLinkLabel();
};

void MarkdownCommandsTest::insertsAndExpandsTable()
{
    QPlainTextEdit source;
    MarkdownCommands commands(&source);
    source.setPlainText("# Intro");
    source.moveCursor(QTextCursor::End);
    commands.insert(MarkdownCommands::Tool::Table);
    QCOMPARE(tableSize(source.toPlainText()), QSize(2, 2));
    QCOMPARE(source.toPlainText().left(7), "# Intro");
    const auto originalTable = source.toPlainText();
    commands.addTableRow();
    QCOMPARE(tableSize(source.toPlainText()), QSize(2, 3));
    commands.addTableColumn();
    QCOMPARE(tableSize(source.toPlainText()), QSize(3, 3));
    source.undo();
    QCOMPARE(tableSize(source.toPlainText()), QSize(2, 3));
    source.undo();
    QCOMPARE(source.toPlainText(), originalTable);
}

void MarkdownCommandsTest::preservesPipesAndRejectsRaggedRows()
{
    QPlainTextEdit source;
    MarkdownCommands commands(&source);
    const QString valid = QStringLiteral("| A | B |\n| :---: | --- |\n| a\\|b | text |");
    source.setPlainText(valid);
    source.moveCursor(QTextCursor::End);
    commands.addTableColumn();
    QCOMPARE(tableSize(source.toPlainText()), QSize(3, 2));
    QVERIFY(source.toPlainText().contains(QStringLiteral("a\\|b")));
    QVERIFY(source.toPlainText().contains(":---:"));
    source.undo();
    QCOMPARE(source.toPlainText(), valid);

    const QString ragged = QStringLiteral("| A | B |\n| --- | --- |\n| x | y | z |");
    bool rejected = false;
    commands.rejected = [&](const QString &) { rejected = true; };
    source.setPlainText(ragged);
    commands.addTableColumn();
    QVERIFY(rejected);
    QCOMPARE(source.toPlainText(), ragged);
}

void MarkdownCommandsTest::undoesBlockDeletionAndUsesSlashMenu()
{
    QPlainTextEdit source;
    MarkdownCommands commands(&source);
    const QString fence(3, QChar(0x60));
    const QString original = QStringLiteral("Intro\n\n") + fence + QStringLiteral("\nprint('example')\n")
        + fence + QStringLiteral("\n\nTail");
    source.setPlainText(original);
    source.setTextCursor(source.document()->find("example"));
    commands.deleteBlock();
    QVERIFY(!source.toPlainText().contains("example"));
    QVERIFY(source.toPlainText().startsWith("Intro"));
    QVERIFY(source.toPlainText().endsWith("Tail"));
    source.undo();
    QCOMPARE(source.toPlainText(), original);

    source.clear();
    source.show();
    QTest::keyClick(&source, Qt::Key_Slash);
    QTRY_VERIFY(source.findChild<QMenu *>("markdownCommandMenu"));
    auto *menu = source.findChild<QMenu *>("markdownCommandMenu");
    QTRY_VERIFY(menu->isVisible());
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QCOMPARE(source.toPlainText(), "- [ ] ");
    source.undo();
    QCOMPARE(source.toPlainText(), "/");
}

void MarkdownCommandsTest::acceptsCustomDimensionsAndLinkLabel()
{
    QPlainTextEdit source;
    MarkdownCommands commands(&source);
    QTimer::singleShot(0, &source, [] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        const auto controls = dialog->findChildren<QSpinBox *>();
        controls.at(0)->setValue(3);
        controls.at(1)->setValue(4);
        dialog->accept();
    });
    commands.insert(MarkdownCommands::Tool::CustomTable);
    QCOMPARE(tableSize(source.toPlainText()), QSize(4, 3));

    source.clear();
    QTimer::singleShot(0, &source, [] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        const auto controls = dialog->findChildren<QLineEdit *>();
        controls.at(0)->setText("Documentation");
        controls.at(1)->setText("https://example.test/guide");
        dialog->accept();
    });
    commands.insert(MarkdownCommands::Tool::Link);
    QTextDocument rendered;
    rendered.setMarkdown(source.toPlainText());
    QCOMPARE(rendered.toPlainText(), "Documentation");
    auto anchor = rendered.find("Documentation");
    QCOMPARE(anchor.charFormat().anchorHref(), "https://example.test/guide");
}

QTEST_MAIN(MarkdownCommandsTest)
#include "markdowncommands_test.moc"
