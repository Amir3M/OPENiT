#include "officewriter.h"

#include <QDataStream>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>
#include <utility>
#include <zlib.h>

namespace {
constexpr qsizetype maxPartBytes = 24 * 1024 * 1024;
constexpr qint64 maxArchiveBytes = 80 * 1024 * 1024;
constexpr int maxSheets = 1024;
const QString packageRelationships = QStringLiteral("http://schemas.openxmlformats.org/package/2006/relationships");
const QString documentRelationships = QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
const QString spreadsheetNamespace = QStringLiteral("http://schemas.openxmlformats.org/spreadsheetml/2006/main");
const QString wordNamespace = QStringLiteral("http://schemas.openxmlformats.org/wordprocessingml/2006/main");

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

class PackageWriter {
public:
    explicit PackageWriter(const QString &path) : file(path), stream(&file)
    {
        stream.setByteOrder(QDataStream::LittleEndian);
    }

    bool open() { return file.open(QIODevice::WriteOnly); }

    bool add(const QByteArray &name, const QByteArray &bytes)
    {
        if (bytes.isEmpty() || bytes.size() > maxPartBytes || file.pos() + bytes.size() > maxArchiveBytes)
            return false;
        const auto size = quint32(bytes.size());
        const auto crc = quint32(crc32(0, reinterpret_cast<const Bytef *>(bytes.constData()), uInt(size)));
        const auto offset = quint32(file.pos());
        // The small, UTF-8 OOXML parts use ZIP's stored method.
        stream << quint32(0x04034b50) << quint16(20) << quint16(0x0800) << quint16(0)
               << quint16(0) << quint16(0x21) << crc << size << size << quint16(name.size()) << quint16(0);
        if (!write(name) || !write(bytes))
            return false;
        directory.append({name, size, crc, offset});
        return true;
    }

    bool commit()
    {
        const auto offset = quint32(file.pos());
        for (const Entry &part : std::as_const(directory)) {
            stream << quint32(0x02014b50) << quint16(20) << quint16(20) << quint16(0x0800)
                   << quint16(0) << quint16(0) << quint16(0x21) << part.crc << part.size << part.size
                   << quint16(part.name.size()) << quint16(0) << quint16(0) << quint16(0)
                   << quint16(0) << quint32(0) << part.offset;
            if (!write(part.name))
                return false;
        }
        const auto size = quint32(file.pos()) - offset;
        const auto entries = quint16(directory.size());
        stream << quint32(0x06054b50) << quint16(0) << quint16(0) << entries << entries << size
               << offset << quint16(0);
        return stream.status() == QDataStream::Ok && file.commit();
    }

private:
    struct Entry {
        QByteArray name;
        quint32 size;
        quint32 crc;
        quint32 offset;
    };

    bool write(const QByteArray &bytes)
    {
        return stream.status() == QDataStream::Ok && file.write(bytes) == bytes.size();
    }

    QSaveFile file;
    QDataStream stream;
    QList<Entry> directory;
};

using Part = QPair<QString, QString>;

QByteArray contentTypes(const QList<Part> &parts)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("Types"));
    xml.writeDefaultNamespace(QStringLiteral("http://schemas.openxmlformats.org/package/2006/content-types"));
    for (const auto &[extension, type] : {Part{"rels", "application/vnd.openxmlformats-package.relationships+xml"},
                                          Part{"xml", "application/xml"}}) {
        xml.writeEmptyElement(QStringLiteral("Default"));
        xml.writeAttribute(QStringLiteral("Extension"), extension);
        xml.writeAttribute(QStringLiteral("ContentType"), type);
    }
    for (const auto &[path, type] : parts) {
        xml.writeEmptyElement(QStringLiteral("Override"));
        xml.writeAttribute(QStringLiteral("PartName"), u'/' + path);
        xml.writeAttribute(QStringLiteral("ContentType"), type);
    }
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray() : bytes;
}

QByteArray relationships(const QList<Part> &parts)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("Relationships"));
    xml.writeDefaultNamespace(packageRelationships);
    for (int i = 0; i < parts.size(); ++i) {
        const auto &[target, type] = parts.at(i);
        xml.writeEmptyElement(QStringLiteral("Relationship"));
        xml.writeAttribute(QStringLiteral("Id"), QStringLiteral("rId%1").arg(i + 1));
        xml.writeAttribute(QStringLiteral("Type"), documentRelationships + u'/' + type);
        xml.writeAttribute(QStringLiteral("Target"), target);
    }
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray() : bytes;
}

void writePreservedText(QXmlStreamWriter &xml, const QString &tag, const QString &text)
{
    xml.writeStartElement(tag);
    xml.writeAttribute(QStringLiteral("xml:space"), QStringLiteral("preserve"));
    xml.writeCharacters(text);
    xml.writeEndElement();
}

QByteArray sheetData(const OfficeSheet &sheet)
{
    auto keys = sheet.cells.keys();
    std::sort(keys.begin(), keys.end());
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("worksheet"));
    xml.writeDefaultNamespace(spreadsheetNamespace);
    if (sheet.rows > 0 && sheet.columns > 0) {
        xml.writeEmptyElement(QStringLiteral("dimension"));
        xml.writeAttribute(QStringLiteral("ref"),
            QStringLiteral("A1:%1%2").arg(officeColumnName(sheet.columns - 1)).arg(sheet.rows));
    }
    xml.writeStartElement(QStringLiteral("sheetData"));
    int currentRow = -1;
    for (const auto key : std::as_const(keys)) {
        const auto row = int(key >> 32);
        const auto column = int(quint32(key));
        if (row != currentRow) {
            if (currentRow >= 0)
                xml.writeEndElement();
            xml.writeStartElement(QStringLiteral("row"));
            xml.writeAttribute(QStringLiteral("r"), QString::number(row + 1));
            currentRow = row;
        }
        const auto &cell = sheet.cells.value(key);
        xml.writeStartElement(QStringLiteral("c"));
        xml.writeAttribute(QStringLiteral("r"), officeColumnName(column) + QString::number(row + 1));
        if (cell.calculated) {
            // Excel recalculates the new workbook. Imported caches may be stale after editing.
            xml.writeTextElement(QStringLiteral("f"), cell.formula);
        } else if (cell.type == OfficeCellType::Boolean) {
            xml.writeAttribute(QStringLiteral("t"), QStringLiteral("b"));
            xml.writeTextElement(QStringLiteral("v"), cell.text == "TRUE" ? QStringLiteral("1") : QStringLiteral("0"));
        } else if (cell.type == OfficeCellType::Error) {
            xml.writeAttribute(QStringLiteral("t"), QStringLiteral("e"));
            xml.writeTextElement(QStringLiteral("v"), cell.text);
        } else {
            bool number = false;
            const auto value = cell.text.toDouble(&number);
            if (cell.type == OfficeCellType::Number && number && std::isfinite(value)) {
                xml.writeTextElement(QStringLiteral("v"), cell.text);
            } else {
                xml.writeAttribute(QStringLiteral("t"), QStringLiteral("inlineStr"));
                xml.writeStartElement(QStringLiteral("is"));
                writePreservedText(xml, QStringLiteral("t"), cell.text);
                xml.writeEndElement();
            }
        }
        xml.writeEndElement();
        if (bytes.size() > maxPartBytes || xml.hasError())
            return {};
    }
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray() : bytes;
}

QByteArray workbookData(const QList<OfficeSheet> &sheets)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("workbook"));
    xml.writeDefaultNamespace(spreadsheetNamespace);
    xml.writeNamespace(documentRelationships, QStringLiteral("r"));
    xml.writeStartElement(QStringLiteral("sheets"));
    for (int i = 0; i < sheets.size(); ++i) {
        const auto number = QString::number(i + 1);
        xml.writeEmptyElement(QStringLiteral("sheet"));
        xml.writeAttribute(QStringLiteral("name"), sheets.at(i).name);
        xml.writeAttribute(QStringLiteral("sheetId"), number);
        xml.writeAttribute(documentRelationships, QStringLiteral("id"), QStringLiteral("rId") + number);
    }
    xml.writeEndElement();
    xml.writeEmptyElement(QStringLiteral("calcPr"));
    xml.writeAttribute(QStringLiteral("calcId"), QStringLiteral("0"));
    xml.writeAttribute(QStringLiteral("fullCalcOnLoad"), QStringLiteral("1"));
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray() : bytes;
}

QByteArray wordData(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("w:document"));
    xml.writeNamespace(wordNamespace, QStringLiteral("w"));
    xml.writeStartElement(QStringLiteral("w:body"));
    const auto lines = QStringView(text).split(u'\n');
    for (const auto line : lines) {
        xml.writeStartElement(QStringLiteral("w:p"));
        if (line.toString().isRightToLeft()) {
            xml.writeStartElement(QStringLiteral("w:pPr"));
            xml.writeEmptyElement(QStringLiteral("w:bidi"));
            xml.writeEndElement();
        }
        xml.writeStartElement(QStringLiteral("w:r"));
        const auto segments = line.split(u'\t');
        for (qsizetype i = 0; i < segments.size(); ++i) {
            if (i)
                xml.writeEmptyElement(QStringLiteral("w:tab"));
            writePreservedText(xml, QStringLiteral("w:t"), segments.at(i).toString());
        }
        xml.writeEndElement();
        xml.writeEndElement();
        if (bytes.size() > maxPartBytes || xml.hasError())
            return {};
    }
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray() : bytes;
}
}

bool validOfficeSheetName(const QString &name)
{
    static const QRegularExpression invalid(QStringLiteral(R"([\[\]:*?/\\\x00-\x1f])"));
    return !name.trimmed().isEmpty() && name.size() <= 31 && !name.startsWith(u'\'')
        && !name.endsWith(u'\'') && name.compare(QStringLiteral("History"), Qt::CaseInsensitive) != 0
        && !invalid.match(name).hasMatch();
}

QString officeColumnName(int column)
{
    QString name;
    for (int value = column + 1; value > 0; value = (value - 1) / 26)
        name.prepend(QChar(u'A' + (value - 1) % 26));
    return name;
}

bool writeOfficeWorkbook(const QString &destination, const QList<OfficeSheet> &sheets, QString *error)
{
    if (error)
        error->clear();
    if (sheets.isEmpty() || sheets.size() > maxSheets)
        return fail(error, QObject::tr("The workbook has an unsupported number of worksheets."));
    QSet<QString> seen;
    qsizetype cells = 0;
    for (const auto &sheet : sheets) {
        const QString name = sheet.name.toCaseFolded();
        if (!validOfficeSheetName(sheet.name) || seen.contains(name))
            return fail(error, QObject::tr("The workbook has an invalid or duplicate worksheet name."));
        seen.insert(name);
        cells += sheet.cells.size();
        if (cells > officeMaxCells || sheet.rows > officeMaxRows || sheet.columns > officeMaxColumns)
            return fail(error, QObject::tr("The workbook is too large to save as an editable copy."));
        for (auto cell = sheet.cells.cbegin(); cell != sheet.cells.cend(); ++cell) {
            if (cell.key() >> 32 >= quint64(officeMaxRows) || quint32(cell.key()) >= officeMaxColumns)
                return fail(error, QObject::tr("The workbook contains an invalid cell address."));
            if (cell->calculated && (cell->formula.isEmpty() || cell->complexFormula))
                return fail(error, QObject::tr("This workbook uses grouped formulas that cannot be copied safely. Export the sheet as text or use Excel to edit the original."));
        }
    }

    QList<Part> types{{"xl/workbook.xml", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"}};
    QList<Part> sheetLinks;
    for (int i = 0; i < sheets.size(); ++i) {
        const auto name = QStringLiteral("worksheets/sheet%1.xml").arg(i + 1);
        sheetLinks.append({name, QStringLiteral("worksheet")});
        types.append({QStringLiteral("xl/") + name,
            QStringLiteral("application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml")});
    }
    const auto errorMessage = QObject::tr("The workbook copy could not be saved.");
    PackageWriter zip(destination);
    if (!zip.open() || !zip.add("[Content_Types].xml", contentTypes(types))
        || !zip.add("_rels/.rels", relationships({{"xl/workbook.xml", "officeDocument"}}))
        || !zip.add("xl/workbook.xml", workbookData(sheets))
        || !zip.add("xl/_rels/workbook.xml.rels", relationships(sheetLinks)))
        return fail(error, errorMessage);
    for (int i = 0; i < sheets.size(); ++i)
        if (!zip.add(types.at(i + 1).first.toUtf8(), sheetData(sheets.at(i))))
            return fail(error, errorMessage);
    return zip.commit() || fail(error, errorMessage);
}

bool writeOfficeDocument(const QString &destination, const QString &text, QString *error)
{
    if (error)
        error->clear();
    PackageWriter zip(destination);
    const QByteArray bytes = wordData(text);
    if (!bytes.isEmpty() && zip.open()
        && zip.add("[Content_Types].xml", contentTypes({{"word/document.xml",
            "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"}}))
        && zip.add("_rels/.rels", relationships({{"word/document.xml", "officeDocument"}}))
        && zip.add("word/document.xml", bytes) && zip.commit())
        return true;
    return fail(error, QObject::tr("The Word text copy could not be saved."));
}
