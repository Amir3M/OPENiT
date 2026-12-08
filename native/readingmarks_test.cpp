#include "readingmarks.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QtTest>

namespace {
void selectText(QTextBrowser &preview, const QString &text)
{
    const QTextCursor selection = preview.document()->find(text);
    QVERIFY(selection.hasSelection());
    preview.setTextCursor(selection);
}
}

class ReadingMarksTest : public QObject {
    Q_OBJECT

private slots:
    void combinesClearsAndUndoes();
    void reloadsAndReanchorsPerFile();
};

void ReadingMarksTest::combinesClearsAndUndoes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath("openit.ini"), QSettings::IniFormat);
    QTextBrowser preview;
    const QString text = QStringLiteral("A Persian paragraph. این یک یادداشت‌ فارسی است.");
    preview.setPlainText(text);
    ReadingMarks marks(&preview, settings);
    marks.setPath(directory.filePath("notes.md"));

    const QString quote = QStringLiteral("یادداشت‌ فارسی");
    selectText(preview, quote);
    marks.applyToSelection(ReadingMarks::Style::Highlight);
    selectText(preview, quote);
    marks.applyToSelection(ReadingMarks::Style::Underline);
    selectText(preview, quote);
    marks.applyToSelection(ReadingMarks::Style::Strikethrough);
    QCOMPARE(preview.extraSelections().size(), 1);
    const auto visible = preview.extraSelections().first();
    QCOMPARE(visible.cursor.selectedText(), quote);
    QVERIFY(visible.format.background().color().isValid());
    QVERIFY(visible.format.fontUnderline());
    QVERIFY(visible.format.fontStrikeOut());

    selectText(preview, QStringLiteral("فارسی"));
    marks.applyToSelection(ReadingMarks::Style::Clear);
    QCOMPARE(preview.extraSelections().size(), 1);
    QCOMPARE(preview.extraSelections().first().cursor.selectedText(), QStringLiteral("یادداشت‌ "));
    marks.undo();
    QCOMPARE(preview.extraSelections().first().cursor.selectedText(), quote);
    QCOMPARE(preview.toPlainText(), text);
}

void ReadingMarksTest::reloadsAndReanchorsPerFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString preferences = directory.filePath("openit.ini");
    const QString path = directory.filePath("source.md");
    const QString text = QStringLiteral("The opening words before a selected phrase stay in the document.");
    const QString quote = QStringLiteral("selected phrase");
    {
        QSettings settings(preferences, QSettings::IniFormat);
        QTextBrowser preview;
        preview.setPlainText(text);
        ReadingMarks marks(&preview, settings);
        marks.setPath(path);
        selectText(preview, quote);
        marks.applyToSelection(ReadingMarks::Style::Highlight);
    }

    QSettings settings(preferences, QSettings::IniFormat);
    QTextBrowser preview;
    preview.setPlainText(text);
    ReadingMarks marks(&preview, settings);
    marks.setPath(path);
    QCOMPARE(preview.extraSelections().size(), 1);
    preview.setPlainText(QStringLiteral("New introduction. ") + text);
    QTRY_VERIFY(!preview.extraSelections().isEmpty()
                && preview.extraSelections().first().cursor.selectedText() == quote);
    preview.setPlainText(text + u' ' + text);
    QTRY_VERIFY(preview.extraSelections().isEmpty());

    QTextBrowser other;
    other.setPlainText(text);
    ReadingMarks otherMarks(&other, settings);
    otherMarks.setPath(directory.filePath("different.md"));
    QVERIFY(other.extraSelections().isEmpty());
}

QTEST_MAIN(ReadingMarksTest)
#include "readingmarks_test.moc"
