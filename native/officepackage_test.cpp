#include "officepackage.h"
#include "officeviewer.h"
#include "officewriter.h"

#include <QAction>
#include <QApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <zlib.h>

class OfficePackageTest final : public QObject
{
    Q_OBJECT
private slots:
    void wordText();
    void worksheetText();
    void rejectsMalformed();
    void editableCopies();
    void assistantWorkbookProposals();
    void realFixtures();
};

#ifndef Q_MOC_RUN
namespace {
bool writeZip(const QString &path, const QList<QPair<QByteArray, QByteArray>> &members, bool invalidSize = false)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QByteArray directory;
    QDataStream out(&file);
    QDataStream dir(&directory, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    dir.setByteOrder(QDataStream::LittleEndian);
    for (const auto &[name, contents] : members) {
        const quint32 offset = static_cast<quint32>(file.pos());
        const quint32 crc = crc32(0, reinterpret_cast<const Bytef *>(contents.constData()),
                                  static_cast<uInt>(contents.size()));
        auto compressed = qCompress(contents);
        compressed = compressed.mid(6, compressed.size() - 10);
        const auto plainSize = static_cast<quint32>(contents.size()) - (invalidSize ? 1 : 0);
        out << quint32(0x04034b50) << quint16(20) << quint16(0) << quint16(8)
            << quint32(0) << crc << quint32(compressed.size()) << plainSize
            << quint16(name.size()) << quint16(0);
        out.writeRawData(name.constData(), name.size());
        out.writeRawData(compressed.constData(), compressed.size());
        dir << quint32(0x02014b50) << quint16(20) << quint16(20) << quint16(0) << quint16(8)
            << quint32(0) << crc << quint32(compressed.size()) << plainSize << quint16(name.size())
            << quint16(0) << quint16(0) << quint16(0) << quint16(0) << quint32(0) << offset;
        dir.writeRawData(name.constData(), name.size());
    }
    const quint32 start = static_cast<quint32>(file.pos());
    out.writeRawData(directory.constData(), directory.size());
    out << quint32(0x06054b50) << quint32(0) << quint16(members.size()) << quint16(members.size())
        << quint32(directory.size()) << start << quint16(0);
    return out.status() == QDataStream::Ok && dir.status() == QDataStream::Ok && file.flush();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

const QByteArray wordXml = QStringLiteral(R"xml(
<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">
  <w:body>
    <w:p><w:r><w:t>می‌نویسم </w:t></w:r><w:r><w:t>Openit</w:t><w:tab/><w:t>۱۲۳</w:t></w:r></w:p>
    <w:tbl><w:tr><w:tc><w:p><w:r><w:t>خانهٔ جدول</w:t></w:r></w:p></w:tc></w:tr></w:tbl>
  </w:body>
</w:document>)xml").toUtf8();

QList<QPair<QByteArray, QByteArray>> workbook()
{
    return {
        {"xl/workbook.xml", QStringLiteral(R"xml(
<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
          xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">
  <sheets><sheet name="محاسبه" sheetId="1" r:id="rId3"/>
  <sheet name="Second" sheetId="2" r:id="rId4"/></sheets>
</workbook>)xml").toUtf8()},
        {"xl/_rels/workbook.xml.rels", R"xml(
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
  <Relationship Id="rId3" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="/xl/worksheets/input.xml"/>
  <Relationship Id="rId4" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/other.xml"/>
</Relationships>)xml"},
        {"xl/sharedStrings.xml", R"xml(
<sst xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <si><r><t>Open</t></r><r><t>it</t></r></si>
</sst>)xml"},
        {"xl/worksheets/input.xml", R"xml(
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>
  <row r="2"><c r="A2" t="s"><v>0</v></c><c r="B2"><f>2+3</f><v>5</v></c></row>
</sheetData></worksheet>)xml"},
        {"xl/worksheets/other.xml", QStringLiteral(R"xml(
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>
  <row r="1"><c r="C1" t="inlineStr"><is><t>فاصله‌گذاری</t></is></c><c r="AA1" t="b"><v>1</v></c></row>
</sheetData></worksheet>)xml").toUtf8()}
    };
}
}

void OfficePackageTest::wordText()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("یادداشت.docx"));
    QVERIFY(writeZip(path, {{"word/document.xml", wordXml}}));
    const QByteArray original = readFile(path);
    QString error;
    OfficeViewer viewer(path, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    auto *editor = viewer.findChild<QPlainTextEdit *>("officeWordText");
    QVERIFY(editor);
    QCOMPARE(editor->toPlainText(), QStringLiteral("می‌نویسم Openit\t۱۲۳\nخانهٔ جدول"));
    editor->appendPlainText(QStringLiteral("سطر جدید"));
    QVERIFY(editor->document()->isModified());
    QCOMPARE(readFile(path), original);
}

void OfficePackageTest::worksheetText()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("محاسبه.xlsx"));
    QVERIFY(writeZip(path, workbook()));
    const QByteArray original = readFile(path);
    QString error;
    OfficeViewer viewer(path, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    auto *sheets = viewer.findChild<QTabWidget *>("officeSheets");
    QVERIFY(sheets);
    QCOMPARE(sheets->count(), 2);
    QCOMPARE(sheets->tabText(0), QStringLiteral("محاسبه"));
    auto *first = qobject_cast<QTableView *>(sheets->widget(0));
    auto *second = qobject_cast<QTableView *>(sheets->widget(1));
    QVERIFY(first && second);
    auto *model = first->model();
    QCOMPARE(model->index(1, 0).data().toString(), QStringLiteral("Openit"));
    const auto formula = model->index(1, 1);
    QCOMPARE(formula.data().toString(), QStringLiteral("5"));
    QCOMPARE(formula.data(Qt::ToolTipRole).toString(), QStringLiteral("=2+3"));
    QVERIFY(!model->setData(formula, QStringLiteral("No edit")));
    QVERIFY(model->setData(model->index(1, 0), QStringLiteral("ویرایش")));
    QCOMPARE(model->index(1, 0).data().toString(), QStringLiteral("ویرایش"));
    QCOMPARE(second->model()->index(0, 2).data().toString(), QStringLiteral("فاصله‌گذاری"));
    QCOMPARE(second->model()->index(0, 26).data().toString(), QStringLiteral("TRUE"));
    QCOMPARE(formula.data().toString(), QStringLiteral("=2+3"));
    auto *row = viewer.findChild<QAction *>("officeAddRow");
    auto *column = viewer.findChild<QAction *>("officeAddColumn");
    auto *newSheet = viewer.findChild<QAction *>("officeAddSheet");
    auto *entry = viewer.findChild<QLineEdit *>("officeCellInput");
    QVERIFY(row && column && newSheet && entry);
    first->setCurrentIndex(model->index(0, 0));
    row->trigger();
    QVERIFY(first->currentIndex().row() >= 2);
    column->trigger();
    QVERIFY(first->currentIndex().column() >= 2);
    entry->setText(QStringLiteral("=SUM(A1:A2)"));
    QTest::keyClick(entry, Qt::Key_Return);
    QCOMPARE(first->currentIndex().data(Qt::EditRole).toString(), QStringLiteral("=SUM(A1:A2)"));
    QTimer::singleShot(0, &viewer, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue(QStringLiteral("برگهٔ تازه"));
            dialog->accept();
        }
    });
    newSheet->trigger();
    QCOMPARE(sheets->count(), 3);
    QCOMPARE(sheets->tabText(2), QStringLiteral("برگهٔ تازه"));
    auto *save = viewer.findChild<QAction *>("officeSaveCopy");
    QVERIFY(save);
    const QString copy = directory.filePath(QStringLiteral("ویرایش.xlsx"));
    QTimer::singleShot(0, &viewer, [copy] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            dialog->selectFile(copy);
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        }
    });
    save->trigger();
    OfficeTextContent edited;
    QVERIFY2(readOfficeText(copy, true, &edited, &error), qPrintable(error));
    QCOMPARE(edited.sheets.size(), 3);
    const auto &updated = edited.sheets.first();
    const auto editedCell = officeCellKey(first->currentIndex().row(), first->currentIndex().column());
    QCOMPARE(updated.cells.value(editedCell).formula, QStringLiteral("SUM(A1:A2)"));
    QCOMPARE(edited.sheets.last().name, QStringLiteral("برگهٔ تازه"));
    QCOMPARE(readFile(path), original);
}

void OfficePackageTest::editableCopies()
{
    const QString outputs = qEnvironmentVariable("OPENIT_OFFICE_OUTPUTS");
    QTemporaryDir directory(outputs.isEmpty() ? QDir::temp().filePath(QStringLiteral("openit-office-XXXXXX"))
                                             : QDir(outputs).filePath(QStringLiteral("office-copies-XXXXXX")));
    QVERIFY(directory.isValid());
    if (!outputs.isEmpty()) {
        directory.setAutoRemove(false);
        qInfo("Office copies: %s", qPrintable(directory.path()));
    }
    QString error;
    const QString word = directory.filePath(QStringLiteral("یادداشت جدید.docx"));
    const QString text = QStringLiteral("می‌نویسم\tOpenit\nدوم");
    QVERIFY2(writeOfficeDocument(word, text, &error), qPrintable(error));
    OfficeTextContent read;
    QVERIFY2(readOfficeText(word, false, &read, &error), qPrintable(error));
    QCOMPARE(read.text, text);

    OfficeSheet sheet;
    sheet.name = QStringLiteral("محاسبه");
    sheet.rows = 31;
    sheet.columns = 14;
    sheet.cells.insert(officeCellKey(0, 0), {QStringLiteral("17.5"), {}, false, OfficeCellType::Number});
    sheet.cells.insert(officeCellKey(0, 1), {QStringLiteral("TRUE"), {}, false, OfficeCellType::Boolean});
    sheet.cells.insert(officeCellKey(1, 0), {{}, QStringLiteral("SUM(A1:A1)"), true});
    sheet.cells.insert(officeCellKey(1, 1), {QStringLiteral("001"), {}, false});
    OfficeSheet next;
    next.name = QStringLiteral("مرحله دوم");
    const QString book = directory.filePath(QStringLiteral("خروجی.xlsx"));
    QVERIFY2(writeOfficeWorkbook(book, {sheet, next}, &error), qPrintable(error));
    QVERIFY2(readOfficeText(book, true, &read, &error), qPrintable(error));
    QCOMPARE(read.sheets.size(), 2);
    const auto &saved = read.sheets.first();
    QCOMPARE(saved.rows, 31);
    QCOMPARE(saved.columns, 14);
    QCOMPARE(saved.cells.value(officeCellKey(0, 0)).type, OfficeCellType::Number);
    QCOMPARE(saved.cells.value(officeCellKey(0, 0)).text, QStringLiteral("17.5"));
    QCOMPARE(saved.cells.value(officeCellKey(0, 1)).type, OfficeCellType::Boolean);
    QCOMPARE(saved.cells.value(officeCellKey(1, 0)).formula, QStringLiteral("SUM(A1:A1)"));
    QCOMPARE(saved.cells.value(officeCellKey(1, 1)).text, QStringLiteral("001"));
    QCOMPARE(read.sheets.last().name, next.name);
    auto grouped = sheet.cells.value(officeCellKey(1, 0));
    grouped.complexFormula = true;
    sheet.cells.insert(officeCellKey(1, 0), grouped);
    const QByteArray original = readFile(book);
    QVERIFY(!writeOfficeWorkbook(book, {sheet}, &error));
    QCOMPARE(readFile(book), original);
}

void OfficePackageTest::rejectsMalformed()
{
    QTemporaryDir directory;
    const auto path = directory.filePath(QStringLiteral("bad.docx"));
    OfficeTextContent content;
    QString error;
    QVERIFY(writeZip(path, {{"word/document.xml", wordXml}}, true));
    QVERIFY(!readOfficeText(path, false, &content, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(writeZip(path, {{"word/document.xml",
        "<!DOCTYPE document [<!ENTITY x 'test'>]><document><p><t>&x;</t></p></document>"}}));
    QVERIFY(!readOfficeText(path, false, &content, &error));
}

void OfficePackageTest::assistantWorkbookProposals()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto filename = directory.filePath(QStringLiteral("assistant.xlsx"));
    QString error;
    const QString proposal = QStringLiteral(R"json(```json
{"operations":[
  {"op":"add_sheet","sheet":"فروش"},
  {"op":"set_cell","sheet":"فروش","cell":"A1","value":12.5},
  {"op":"set_cell","sheet":"فروش","cell":"B1","formula":"=IF($A$1>10,SUM(A1:A1),0)"},
  {"op":"set_cell","sheet":"فروش","cell":"C1","value":"001"},
  {"op":"set_cell","sheet":"فروش","cell":"D1","value":true},
  {"op":"append_rows","sheet":"فروش","count":2},
  {"op":"append_columns","sheet":"فروش","count":3},
  {"op":"add_sheet","sheet":"Keep"},
  {"op":"set_cell","sheet":"Keep","cell":"A1","value":"Original"}
]}
```)json");
    QVERIFY2(OfficeViewer::createWorkbookFromOperations(proposal, filename, &error), qPrintable(error));
    const QByteArray original = readFile(filename);
    QVERIFY(!OfficeViewer::createWorkbookFromOperations(proposal, filename, &error));
    QCOMPARE(readFile(filename), original);

    OfficeTextContent content;
    QVERIFY2(readOfficeText(filename, true, &content, &error), qPrintable(error));
    QCOMPARE(content.sheets.size(), 2);
    const auto &sheet = content.sheets.first();
    QCOMPARE(sheet.rows, 3);
    QCOMPARE(sheet.columns, 7);
    QCOMPARE(sheet.cells.value(officeCellKey(0, 0)).type, OfficeCellType::Number);
    QCOMPARE(sheet.cells.value(officeCellKey(0, 1)).formula, QStringLiteral("IF($A$1>10,SUM(A1:A1),0)"));
    QCOMPARE(sheet.cells.value(officeCellKey(0, 2)).text, QStringLiteral("001"));
    QCOMPARE(sheet.cells.value(officeCellKey(0, 3)).type, OfficeCellType::Boolean);

    OfficeViewer viewer(filename, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(viewer.hasEditableWorkbook());
    QCOMPARE(viewer.workbookRevision(), 0u);
    const auto before = viewer.workbookContext();
    const QString invalid = QStringLiteral(R"json({"operations":[
        {"op":"set_cell","sheet":"فروش","cell":"A1","value":"Uncommitted"},
        {"op":"set_cell","sheet":"فروش","cell":"B2","formula":"=WEBSERVICE(\"https://example.org\")"}
    ]})json");
    QVERIFY(!viewer.applyWorkbookOperations(invalid, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(viewer.workbookContext(), before);
    QCOMPARE(viewer.workbookRevision(), 0u);

    const QString edit = QStringLiteral(R"json({"operations":[
        {"op":"set_cell","sheet":"فروش","cell":"A1","value":null},
        {"op":"set_cell","sheet":"فروش","cell":"B3","value":"Updated"},
        {"op":"add_sheet","sheet":"Follow-up"}
    ]})json");
    QVERIFY2(viewer.applyWorkbookOperations(edit, &error), qPrintable(error));
    QCOMPARE(viewer.workbookRevision(), 1u);
    const auto after = viewer.workbookContext();
    QVERIFY(after.contains(QStringLiteral("Updated")));
    QVERIFY(after.contains(QStringLiteral("Follow-up")));
    QVERIFY(after.contains(QStringLiteral("Original")));
    QCOMPARE(readFile(filename), original);
}

void OfficePackageTest::realFixtures()
{
    const QString fixtures = qEnvironmentVariable("OPENIT_OFFICE_FIXTURES");
    if (fixtures.isEmpty())
        QSKIP("Independent Word and Excel fixtures were not supplied");
    const QDir directory(fixtures);
    OfficeTextContent word, sheet;
    QString error;
    QVERIFY2(readOfficeText(directory.filePath(QStringLiteral("نمونهٔ فارسی.docx")), false, &word, &error), qPrintable(error));
    QVERIFY(word.text.contains(QChar(0x200c)));
    QVERIFY2(readOfficeText(directory.filePath(QStringLiteral("محاسبه.xlsx")), true, &sheet, &error), qPrintable(error));
    QVERIFY(sheet.sheets.size() >= 2);
}

QTEST_MAIN(OfficePackageTest)
#endif
#include "officepackage_test.moc"
