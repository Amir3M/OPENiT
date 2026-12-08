#include "officepackage.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QtEndian>
#include <zlib.h>

namespace {
constexpr qsizetype maxPartSize = 24 * 1024 * 1024;
constexpr qsizetype maxWorkbookParts = 80 * 1024 * 1024;

struct Member {
    quint32 offset;
    quint32 compressed;
    quint32 unpacked;
    quint32 crc;
    quint16 method;
    quint16 flags;
};

class Archive {
public:
    explicit Archive(const QString &path) : file(path) {}

    bool open()
    {
        if (!file.open(QIODevice::ReadOnly) || file.size() < 22 || file.size() > 512 * 1024 * 1024
            || !file.seek(qMax<qint64>(0, file.size() - 65557)))
            return false;
        const qint64 tailOffset = file.pos();
        const QByteArray tail = file.readAll();
        qsizetype end = tail.size() - 22;
        for (; end >= 0; --end) {
            if (read32(tail, end) == 0x06054b50 && end + 22 + read16(tail, end + 20) == tail.size())
                break;
        }
        if (end < 0 || read32(tail, end + 4) != 0
            || read16(tail, end + 8) != read16(tail, end + 10))
            return false;
        const auto count = read16(tail, end + 10);
        const auto size = read32(tail, end + 12);
        directoryOffset = read32(tail, end + 16);
        if (count > 16000 || size > 8 * 1024 * 1024
            || qint64(directoryOffset) + size > tailOffset + end || !file.seek(directoryOffset))
            return false;
        const QByteArray directory = file.read(size);
        if (directory.size() != size)
            return false;
        qsizetype entry = 0;
        for (int i = 0; i < count; ++i) {
            if (entry + 46 > directory.size() || read32(directory, entry) != 0x02014b50)
                return false;
            const auto nameSize = read16(directory, entry + 28);
            const qsizetype next = entry + 46 + nameSize + read16(directory, entry + 30)
                + read16(directory, entry + 32);
            if (next > directory.size() || !nameSize || read16(directory, entry + 34) != 0)
                return false;
            const QString name = QString::fromUtf8(directory.constData() + entry + 46, nameSize);
            if (entries.contains(name))
                return false;
            entries.insert(name, Member{read32(directory, entry + 42), read32(directory, entry + 20),
                read32(directory, entry + 24), read32(directory, entry + 16),
                read16(directory, entry + 10), read16(directory, entry + 8)});
            entry = next;
        }
        return true;
    }

    bool contains(const QString &name) const { return entries.contains(name); }

    QByteArray part(const QString &name)
    {
        const auto it = entries.constFind(name);
        if (it == entries.cend())
            return {};
        const auto &member = it.value();
        if (member.unpacked > maxPartSize || member.compressed > maxPartSize
            || totalUnpacked + member.unpacked > maxWorkbookParts || (member.flags & 1)
            || qint64(member.offset) + 30 > directoryOffset || !file.seek(member.offset))
            return {};
        const QByteArray header = file.read(30);
        if (header.size() != 30 || read32(header, 0) != 0x04034b50 || read16(header, 8) != member.method)
            return {};
        const qint64 dataStart = file.pos() + read16(header, 26) + read16(header, 28);
        if (dataStart + member.compressed > directoryOffset || !file.seek(dataStart))
            return {};
        QByteArray packed = file.read(member.compressed);
        if (packed.size() != member.compressed)
            return {};
        QByteArray unpacked;
        if (member.method == 0) {
            unpacked = std::move(packed);
        } else if (member.method == 8) {
            unpacked.resize(qMax<quint32>(1, member.unpacked));
            z_stream stream {};
            stream.next_in = reinterpret_cast<Bytef *>(packed.data());
            stream.avail_in = member.compressed;
            stream.next_out = reinterpret_cast<Bytef *>(unpacked.data());
            stream.avail_out = static_cast<uInt>(unpacked.size());
            if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
                return {};
            const int result = inflate(&stream, Z_FINISH);
            inflateEnd(&stream);
            if (result != Z_STREAM_END || stream.total_out != member.unpacked
                || stream.total_in != member.compressed)
                return {};
            unpacked.resize(member.unpacked);
        }
        if (unpacked.size() != member.unpacked
            || crc32(0, reinterpret_cast<const Bytef *>(unpacked.constData()), member.unpacked) != member.crc)
            return {};
        totalUnpacked += member.unpacked;
        return unpacked;
    }

private:
    static quint16 read16(const QByteArray &data, qsizetype offset)
    {
        return qFromLittleEndian<quint16>(data.constData() + offset);
    }
    static quint32 read32(const QByteArray &data, qsizetype offset)
    {
        return qFromLittleEndian<quint32>(data.constData() + offset);
    }
    QFile file;
    QHash<QString, Member> entries;
    qint64 directoryOffset = 0;
    qsizetype totalUnpacked = 0;
};

bool root(QXmlStreamReader &xml, const QString &name)
{
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD())
            return false;
        if (xml.isStartElement())
            return xml.name() == name;
    }
    return false;
}

bool readWord(const QByteArray &data, QString *text)
{
    QXmlStreamReader xml(data);
    if (!root(xml, QStringLiteral("document")))
        return false;
    const QString wordNs = xml.namespaceUri().toString();
    int paragraphs = 0;
    int depth = 1;
    int paragraphDepth = 0;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            ++depth;
            if (xml.namespaceUri() != wordNs)
                continue;
            if (xml.name() == u"p") {
                if (paragraphs++)
                    *text += u'\n';
                paragraphDepth = depth;
            } else if (paragraphDepth && xml.name() == u"t") {
                *text += xml.readElementText();
                --depth;
            } else if (paragraphDepth && xml.name() == u"tab") {
                *text += u'\t';
            } else if (paragraphDepth && (xml.name() == u"br" || xml.name() == u"cr")) {
                *text += u'\n';
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (depth == paragraphDepth)
                paragraphDepth = 0;
            --depth;
        }
    }
    return !xml.hasError();
}

QString readStringItem(QXmlStreamReader &xml)
{
    QString text;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"t") {
            text += xml.readElementText();
        } else if (xml.name() == u"r") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"t")
                    text += xml.readElementText();
                else
                    xml.skipCurrentElement();
            }
        } else {
            xml.skipCurrentElement();
        }
    }
    return text;
}

bool readStrings(const QByteArray &data, QStringList *strings)
{
    QXmlStreamReader xml(data);
    if (!root(xml, QStringLiteral("sst")))
        return false;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"si") {
            if (strings->size() >= officeMaxCells)
                return false;
            strings->append(readStringItem(xml));
        } else {
            xml.skipCurrentElement();
        }
    }
    return !xml.hasError();
}

QString attribute(const QXmlStreamReader &xml, const char *name)
{
    return xml.attributes().value(QLatin1StringView(name)).toString();
}

QString relationshipId(const QXmlStreamReader &xml)
{
    for (const auto &attribute : xml.attributes())
        if (attribute.name() == u"id" && attribute.namespaceUri().endsWith(u"/relationships"))
            return attribute.value().toString();
    return {};
}

QHash<QString, QString> worksheets(const QByteArray &data)
{
    QHash<QString, QString> targets;
    QXmlStreamReader xml(data);
    if (!root(xml, QStringLiteral("Relationships")))
        return targets;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"Relationship" && attribute(xml, "Type").endsWith(QStringLiteral("/worksheet"))
            && attribute(xml, "TargetMode") != QStringLiteral("External")) {
            const QString part = attribute(xml, "Target");
            const QString normalized = QDir::cleanPath(part.startsWith(u'/') ? part.mid(1) : QStringLiteral("xl/") + part);
            if (normalized.startsWith(QStringLiteral("xl/worksheets/")))
                targets.insert(attribute(xml, "Id"), normalized);
        }
        xml.skipCurrentElement();
    }
    return xml.hasError() ? QHash<QString, QString>() : targets;
}

QList<QPair<QString, QString>> workbookSheets(const QByteArray &data)
{
    QList<QPair<QString, QString>> sheets;
    QXmlStreamReader xml(data);
    if (!root(xml, QStringLiteral("workbook")))
        return sheets;
    while (xml.readNextStartElement()) {
        if (xml.name() != u"sheets") {
            xml.skipCurrentElement();
            continue;
        }
        while (xml.readNextStartElement()) {
            const QString name = attribute(xml, "name");
            const QString id = relationshipId(xml);
            if (xml.name() == u"sheet" && !id.isEmpty() && !name.isEmpty())
                sheets.append({id, name});
            xml.skipCurrentElement();
        }
    }
    return xml.hasError() ? QList<QPair<QString, QString>>() : sheets;
}

QPair<int, int> parseCellAddress(const QString &value)
{
    static const QRegularExpression address(QStringLiteral("^([A-Z]{1,3})([1-9][0-9]{0,6})$"));
    const auto match = address.match(value);
    if (!match.hasMatch())
        return {-1, -1};
    int column = 0;
    for (const QChar letter : match.capturedView(1))
        column = column * 26 + letter.unicode() - u'A' + 1;
    return {match.capturedView(2).toInt() - 1, column - 1};
}

bool readSheet(const QByteArray &data, const QStringList &strings, int *remaining, OfficeSheet *sheet)
{
    QXmlStreamReader xml(data);
    if (!root(xml, QStringLiteral("worksheet")))
        return false;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement)
            continue;
        if (xml.name() == u"dimension") {
            const auto [row, column] = parseCellAddress(attribute(xml, "ref").section(u':', -1));
            if (row >= 0 && row < officeMaxRows && column >= 0 && column < officeMaxColumns) {
                sheet->rows = qMax(sheet->rows, row + 1);
                sheet->columns = qMax(sheet->columns, column + 1);
            }
        }
        if (xml.name() != u"c")
            continue;
        const auto [row, column] = parseCellAddress(attribute(xml, "r"));
        if (row < 0 || column < 0) {
            xml.skipCurrentElement();
            continue;
        }
        if (row >= officeMaxRows || column >= officeMaxColumns)
            return false;
        const QString type = attribute(xml, "t");
        OfficeCell cell;
        while (xml.readNextStartElement()) {
            if (xml.name() == u"v") {
                cell.text = xml.readElementText();
            } else if (xml.name() == u"f") {
                cell.calculated = true;
                const auto kind = attribute(xml, "t");
                cell.complexFormula = !kind.isEmpty() && kind != QStringLiteral("normal");
                cell.formula = xml.readElementText();
            } else if (xml.name() == u"is") {
                cell.text = readStringItem(xml);
            } else {
                xml.skipCurrentElement();
            }
        }
        if (type.isEmpty() || type == QStringLiteral("n"))
            cell.type = OfficeCellType::Number;
        if (type == QStringLiteral("s")) {
            bool valid = false;
            const int index = cell.text.toInt(&valid);
            if (!valid || index < 0 || index >= strings.size())
                return false;
            cell.text = strings.at(index);
        } else if (type == QStringLiteral("b")) {
            cell.type = OfficeCellType::Boolean;
            cell.text = cell.text == QStringLiteral("1") ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
        } else if (type == QStringLiteral("e")) {
            cell.type = OfficeCellType::Error;
        }
        if (cell.text.isEmpty() && cell.calculated && !cell.formula.isEmpty())
            cell.text = u'=' + cell.formula;
        if (cell.text.isEmpty() && !cell.calculated)
            continue;
        if (--*remaining < 0)
            return false;
        sheet->cells.insert(officeCellKey(row, column), std::move(cell));
        sheet->rows = qMax(sheet->rows, row + 1);
        sheet->columns = qMax(sheet->columns, column + 1);
    }
    return !xml.hasError();
}
}

bool readOfficeText(const QString &filePath, bool spreadsheet, OfficeTextContent *content,
                    QString *error)
{
    QString issue;
    OfficeTextContent result;
    Archive archive(filePath);
    if (!archive.open()) {
        issue = QObject::tr("Openit could not read this Office package.");
    } else if (!spreadsheet) {
        if (!readWord(archive.part(QStringLiteral("word/document.xml")), &result.text))
            issue = QObject::tr("The Word text could not be opened.");
    } else {
        QStringList strings;
        const QString shared = QStringLiteral("xl/sharedStrings.xml");
        if (archive.contains(shared) && !readStrings(archive.part(shared), &strings))
            issue = QObject::tr("The workbook shared text could not be opened.");
        const auto sheets = workbookSheets(archive.part(QStringLiteral("xl/workbook.xml")));
        const auto targets = worksheets(archive.part(QStringLiteral("xl/_rels/workbook.xml.rels")));
        int remaining = officeMaxCells;
        for (const auto &[id, name] : sheets) {
            if (!issue.isEmpty())
                break;
            const QString target = targets.value(id);
            if (target.isEmpty())
                continue;
            OfficeSheet sheet;
            sheet.name = name;
            if (!readSheet(archive.part(target), strings, &remaining, &sheet)) {
                issue = QObject::tr("The worksheet “%1” could not be opened or is too large.").arg(name);
                break;
            }
            result.sheets.append(std::move(sheet));
        }
        if (issue.isEmpty() && result.sheets.isEmpty())
            issue = QObject::tr("No supported worksheets were found.");
    }
    if (error)
        *error = issue;
    if (!issue.isEmpty())
        return false;
    *content = std::move(result);
    return true;
}
