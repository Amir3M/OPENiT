#include "document.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace Qt::StringLiterals;

namespace {

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

class MarkdownDocumentTest : public QObject {
    Q_OBJECT

private slots:
    void identifiesSharedScriptProse()
    {
        QCOMPARE(documentLanguage(u"در هر مرحله داده را ثبت نمود."), "fa");
        QCOMPARE(documentLanguage(u"اين متن فارسي است و جدول را دارد"), "fa");
        QCOMPARE(documentLanguage(u"یک نمونهٔ فارسی"), "fa");
        QCOMPARE(documentLanguage(u"هذا النص مكتوب باللغة العربية"), "ar");
        QCOMPARE(documentLanguage(u"سلام"), "fa / ar");
        QCOMPARE(documentLanguage(u"An English title"), "en");
        QCOMPARE(documentLanguage(QString(45000, u'A') + QStringLiteral("\nدر هر مرحله داده را ثبت نمود.")), "fa");
    }
    void encodingRoundTrip_data();
    void encodingRoundTrip();
    void newLineInMixedFile();
    void unrepresentableSaveDoesNotChangeFile();
    void externalChangeDoesNotGetReplaced();
    void invalidInput();
    void sourceTaskOffsets();
};

void MarkdownDocumentTest::encodingRoundTrip_data()
{
    QTest::addColumn<QByteArray>("initial");
    QTest::addColumn<QByteArray>("changed");
    QTest::addColumn<QString>("normalized");
    QTest::addColumn<QString>("encoding");

    const QString persian = u"سلام‌دنیا"_s;
    const QByteArray utf8 = persian.toUtf8();
    QTest::newRow("utf8-bom-mixed") << QByteArray("\xef\xbb\xbf- [ ] ") + utf8 + "\r\n\rtext\n"
        << QByteArray("\xef\xbb\xbf- [x] ") + utf8 + "\r\n\rtext\n"
        << u"- [ ] سلام‌دنیا\n\ntext\n"_s << u"UTF-8 BOM"_s;
    QTest::newRow("utf16-le-bom") << QByteArray::fromHex("fffe2d0020005b0020005d00200033064406270645060d000a00")
        << QByteArray::fromHex("fffe2d0020005b0078005d00200033064406270645060d000a00")
        << u"- [ ] سلام\n"_s << u"UTF-16 LE"_s;
    QTest::newRow("utf16-be-no-bom") << QByteArray::fromHex("002d0020005b0020005d00200633064406270645000d")
        << QByteArray::fromHex("002d0020005b0078005d00200633064406270645000d")
        << u"- [ ] سلام\n"_s << u"UTF-16 BE"_s;
    QTest::newRow("utf32-le-bom") << QByteArray::fromHex("fffe00002d000000200000005b000000200000005d0000002000000042f601000a000000")
        << QByteArray::fromHex("fffe00002d000000200000005b000000780000005d0000002000000042f601000a000000")
        << u"- [ ] 🙂\n"_s << u"UTF-32 LE"_s;
    QTest::newRow("windows1256") << QByteArray::fromHex("2d205b205d20d3e1c7e30d0a")
        << QByteArray::fromHex("2d205b785d20d3e1c7e30d0a")
        << u"- [ ] سلام\n"_s << u"Windows-1256"_s;
    QTest::newRow("windows1252") << QByteArray("- [ ] caf\xe9\r\n") << QByteArray("- [x] caf\xe9\r\n")
        << u"- [ ] café\n"_s << u"Windows-1252"_s;
}

void MarkdownDocumentTest::encodingRoundTrip()
{
    QFETCH(QByteArray, initial);
    QFETCH(QByteArray, changed);
    QFETCH(QString, normalized);
    QFETCH(QString, encoding);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(u"آزمایش.md"_s);
    QVERIFY(writeBytes(path, initial));

    MarkdownDocument document;
    QString error;
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QCOMPARE(document.source(), normalized);
    QCOMPARE(document.encodingName(), encoding);

    const auto tasks = markdownTasks(document.source());
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().offset, 3);
    auto edit = document.source();
    edit[tasks.first().offset] = u'x';
    QVERIFY2(document.save(path, edit, &error), qPrintable(error));
    QCOMPARE(readBytes(path), changed);

    MarkdownDocument reopened;
    QVERIFY2(reopened.load(path, &error), qPrintable(error));
    QCOMPARE(reopened.source(), edit);
    QCOMPARE(reopened.encodingName(), encoding);
}

void MarkdownDocumentTest::newLineInMixedFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(u"mixed.md"_s);
    QVERIFY(writeBytes(path, "a\r\nb\rc\nd\n"));
    MarkdownDocument document;
    QString error;
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QVERIFY2(document.save(path, u"a\nb\ninserted\nc\nd\n"_s, &error), qPrintable(error));
    QCOMPARE(readBytes(path), QByteArray("a\r\nb\rinserted\nc\nd\n"));

    QVERIFY(writeBytes(path, "a\r\nto delete\rkept\r\nmid\rto edit\rfinal\n"));
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QVERIFY2(document.save(path, u"a\nkept\nmid\nchanged\nfinal\n"_s, &error), qPrintable(error));
    QCOMPARE(readBytes(path), QByteArray("a\r\nkept\r\nmid\rchanged\rfinal\n"));
}

void MarkdownDocumentTest::unrepresentableSaveDoesNotChangeFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(u"legacy.md"_s);
    const QByteArray initial("caf\xe9\r\n");
    QVERIFY(writeBytes(path, initial));
    MarkdownDocument document;
    QString error;
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QVERIFY(!document.save(path, document.source() + u"سلام"_s, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(readBytes(path), initial);
}

void MarkdownDocumentTest::externalChangeDoesNotGetReplaced()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(u"original.md"_s);
    const auto copy = directory.filePath(u"copy.md"_s);
    QVERIFY(writeBytes(path, "original\r\n"));
    MarkdownDocument document;
    QString error;
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QVERIFY(writeBytes(path, "external edit\r\n"));
    QVERIFY(!document.save(path, u"edited\n"_s, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(readBytes(path), QByteArray("external edit\r\n"));
    QVERIFY2(document.save(copy, u"edited\n"_s, &error), qPrintable(error));
    QCOMPARE(readBytes(copy), QByteArray("edited\r\n"));
}

void MarkdownDocumentTest::invalidInput()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(u"invalid.md"_s);
    MarkdownDocument document;
    QString error;
    QVERIFY(writeBytes(path, QByteArray::fromHex("efbbbf6162c2")));
    QVERIFY(!document.load(path, &error));
    QVERIFY(writeBytes(path, QByteArray::fromHex("fffe006173")));
    QVERIFY(!document.load(path, &error));
    QVERIFY(writeBytes(path, QByteArray::fromHex("000100020003")));
    QVERIFY(!document.load(path, &error));
}

void MarkdownDocumentTest::sourceTaskOffsets()
{
    const QString source = u"# برنامه\n"
        u"- [ ] یکسان\n"
        u"  - [x] یکسان\n"
        u"    - [X] deeper\n"
        u"> 2. [ ] quoted\n"
        u">    ```markdown\n"
        u">    - [ ] quoted code\n"
        u">    ```\n"
        u"\n~~~markdown\n- [ ] fenced code\n~~~\n"
        u"\n    - [ ] indented code\n\n"
        u"- [ ] actual\n"
        u"- [ ]suffix\n"
        u"-      [ ] list code\n"
        u"- ```markdown\n"
        u"  - [ ] fenced list code\n"
        u"  ```\n"
        u"- [x] last"_s;
    const auto tasks = markdownTasks(source);
    QCOMPARE(tasks.size(), 6);
    const QStringList expectedLabels{u"یکسان"_s, u"یکسان"_s, u"deeper"_s, u"quoted"_s, u"actual"_s, u"last"_s};
    const QList<bool> expectedChecked{false, true, true, false, false, true};
    for (qsizetype index = 0; index < tasks.size(); ++index) {
        const auto &task = tasks[index];
        QCOMPARE(task.label, expectedLabels[index]);
        QCOMPARE(task.checked, expectedChecked[index]);
        const auto marker = source.sliced(task.offset - 1, 3);
        QVERIFY(marker == u"[ ]" || marker == u"[x]" || marker == u"[X]");
    }
    QCOMPARE(tasks[1].line, 2);
    QCOMPARE(tasks[1].offset, source.indexOf(u"[x]") + 1);
}

QTEST_GUILESS_MAIN(MarkdownDocumentTest)

#include "document_test.moc"
