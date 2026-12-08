#include "readingguide.h"

#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QToolButton>
#include <QtTest>

namespace {
QPoint wordPosition(QTextBrowser &preview, const QString &word)
{
    auto cursor = preview.document()->find(word);
    if (cursor.isNull())
        return QPoint(-1, -1);
    cursor.setPosition(cursor.selectionStart() + 1);
    return preview.cursorRect(cursor).center();
}
}

class ReadingGuideTest : public QObject {
    Q_OBJECT

private slots:
    void showsDirectionAndPersistsBookmark();
};

void ReadingGuideTest::showsDirectionAndPersistsBookmark()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("notes.md");
    const QString text = QStringLiteral("A first English line.\nAnother English line.\nاین یک سطر فارسی است.");
    QSettings settings(directory.filePath("openit.ini"), QSettings::IniFormat);
    {
        QTextBrowser preview;
        preview.resize(480, 300);
        preview.document()->setDocumentMargin(30);
        preview.setPlainText(text);
        ReadingGuide guide(&preview, settings);
        guide.setPath(path);
        preview.show();
        auto *button = preview.findChild<QToolButton *>("lineBookmark");
        auto *status = preview.findChild<QLabel *>("readingLineStatus");
        QVERIFY(button && status);
        QVERIFY(!button->isVisible());

        const QPoint english = wordPosition(preview, "English");
        QVERIFY(preview.viewport()->rect().contains(english));
        QTest::mouseClick(preview.viewport(), Qt::LeftButton, Qt::NoModifier, english);
        QTRY_VERIFY(button->isVisible());
        QVERIFY(button->geometry().center().x() < english.x());
        QCOMPARE(status->text(), "Line 1");
        guide.setGuideEnabled(true);
        QTRY_VERIFY(status->text().contains("Next 2"));

        const QPoint persian = wordPosition(preview, QStringLiteral("فارسی"));
        QVERIFY(preview.viewport()->rect().contains(persian));
        QTest::mouseClick(preview.viewport(), Qt::LeftButton, Qt::NoModifier, persian);
        QTRY_VERIFY(status->text().contains("Last line"));
        QVERIFY(button->geometry().center().x() > persian.x());
        QTest::mouseClick(button, Qt::LeftButton);
        QTRY_COMPARE(button->accessibleName(), "Remove line bookmark");
        guide.setActive(false);
        QTRY_VERIFY(!button->isVisible());
        QCOMPARE(preview.toPlainText(), text);
    }

    QTextBrowser reopened;
    reopened.resize(480, 300);
    reopened.document()->setDocumentMargin(30);
    reopened.setPlainText(text);
    ReadingGuide guide(&reopened, settings);
    guide.setPath(path);
    reopened.show();
    QTest::mouseClick(reopened.viewport(), Qt::LeftButton, Qt::NoModifier,
                      wordPosition(reopened, QStringLiteral("فارسی")));
    auto *button = reopened.findChild<QToolButton *>("lineBookmark");
    QVERIFY(button);
    QTRY_COMPARE(button->accessibleName(), "Remove line bookmark");
}

QTEST_MAIN(ReadingGuideTest)
#include "readingguide_test.moc"
