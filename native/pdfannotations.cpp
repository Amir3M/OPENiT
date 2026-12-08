#include "pdfannotations.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPdfDocument>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextDocument>
#include <algorithm>
#include <limits>

namespace {

QString message(const char *text)
{
    return QCoreApplication::translate("PdfViewer", text);
}

bool fail(QString *error, const char *text)
{
    if (error)
        *error = message(text);
    return false;
}

bool runQpdf(const QString &executable, const QStringList &arguments)
{
    QProcess process;
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(executable, arguments);
    if (!process.waitForStarted(4000))
        return false;
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(2000);
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

QJsonValue resolveObject(QJsonValue reference, const QJsonObject &objects)
{
    for (int depth = 0; reference.isString() && depth < 16; ++depth) {
        const QString key = QStringLiteral("obj:") + reference.toString();
        if (!objects.contains(key))
            break;
        reference = objects.value(key).toObject().value(QStringLiteral("value"));
    }
    return reference;
}

QJsonValue pageAttribute(QJsonObject page, const QString &name, const QJsonObject &objects)
{
    for (int depth = 0; !page.isEmpty() && depth < 32; ++depth) {
        if (page.contains(name))
            return resolveObject(page.value(name), objects);
        page = resolveObject(page.value(QStringLiteral("/Parent")), objects).toObject();
    }
    return {};
}

QRectF pdfBounds(const QJsonValue &value)
{
    const QJsonArray box = value.toArray();
    if (box.size() != 4)
        return {};
    return QRectF(QPointF(box[0].toDouble(), box[1].toDouble()),
                  QPointF(box[2].toDouble(), box[3].toDouble())).normalized();
}

QJsonArray pdfRect(const QRectF &rect)
{
    return {rect.left(), rect.top(), rect.right(), rect.bottom()};
}

QString referenceTo(int objectNumber)
{
    return QStringLiteral("%1 0 R").arg(objectNumber);
}

QByteArray number(qreal value)
{
    return QByteArray::number(value, 'f', 4);
}

QJsonObject form(const QSizeF &size, const QJsonObject &resources, const QByteArray &commands)
{
    const QJsonObject dictionary{{QStringLiteral("/Type"), QStringLiteral("/XObject")},
        {QStringLiteral("/Subtype"), QStringLiteral("/Form")},
        {QStringLiteral("/BBox"), QJsonArray{0, 0, size.width(), size.height()}},
        {QStringLiteral("/Resources"), resources}};
    return {{QStringLiteral("stream"), QJsonObject{{QStringLiteral("dict"), dictionary},
        {QStringLiteral("data"), QString::fromLatin1(commands.toBase64())}}}};
}

QJsonObject highlightAppearance(const QRectF &box, const QList<QRectF> &regions, const QColor &color)
{
    const QJsonObject blend{{QStringLiteral("/Type"), QStringLiteral("/ExtGState")},
        {QStringLiteral("/BM"), QStringLiteral("/Multiply")}, {QStringLiteral("/ca"), 0.6}};
    const QJsonObject resources{
        {QStringLiteral("/ExtGState"), QJsonObject{{QStringLiteral("/Blend"), blend}}}};
    QByteArray commands = "q /Blend gs " + number(color.redF()) + ' ' + number(color.greenF()) +
                          ' ' + number(color.blueF()) + " rg\n";
    for (const QRectF &region : regions) {
        commands += number(region.x() - box.x()) + ' ' + number(region.y() - box.y()) + ' ' +
                    number(region.width()) + ' ' + number(region.height()) + " re\n";
    }
    commands += "f Q\n";
    return form(box.size(), resources, commands);
}

QJsonObject textImage(const QSizeF &size, const QString &text)
{
    QTextDocument document;
    QFont font = document.defaultFont();
    font.setFamilies({QStringLiteral("Tahoma"), QStringLiteral("Segoe UI"),
                      QStringLiteral("Noto Sans Arabic"), QStringLiteral("DejaVu Sans")});
    font.setPixelSize(12);
    document.setDefaultFont(font);
    document.setDocumentMargin(5);
    document.setTextWidth(size.width());
    document.setPlainText(text);
    QTextCursor cursor(&document);
    cursor.select(QTextCursor::Document);
    QTextCharFormat format;
    format.setForeground(QColor(QStringLiteral("#103D33")));
    cursor.mergeCharFormat(format);
    if (document.size().height() > size.height())
        return {};

    const qreal scale = std::min(qreal(2), qreal(1600) / std::max(size.width(), size.height()));
    QImage image((size * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_RGB888);
    if (image.isNull())
        return {};
    image.fill(Qt::white);
    {
        QPainter painter(&image);
        painter.scale(scale, scale);
        painter.setPen(QColor(QStringLiteral("#20834A")));
        painter.drawRect(QRectF(QPointF(0.5, 0.5), size - QSizeF(1, 1)));
        document.drawContents(&painter);
    }
    QByteArray pixels;
    const qsizetype rowSize = image.width() * 3;
    pixels.reserve(rowSize * image.height());
    for (int row = 0; row < image.height(); ++row)
        pixels.append(reinterpret_cast<const char *>(image.constScanLine(row)), rowSize);
    const QJsonObject dictionary{{QStringLiteral("/Type"), QStringLiteral("/XObject")},
        {QStringLiteral("/Subtype"), QStringLiteral("/Image")},
        {QStringLiteral("/Width"), image.width()}, {QStringLiteral("/Height"), image.height()},
        {QStringLiteral("/ColorSpace"), QStringLiteral("/DeviceRGB")},
        {QStringLiteral("/BitsPerComponent"), 8}, {QStringLiteral("/Filter"), QStringLiteral("/FlateDecode")}};
    return {{QStringLiteral("stream"), QJsonObject{{QStringLiteral("dict"), dictionary},
        {QStringLiteral("data"), QString::fromLatin1(qCompress(pixels).mid(4).toBase64())}}}};
}

bool samePath(const QString &a, const QString &b)
{
    const QFileInfo first(a);
    const QFileInfo second(b);
#ifdef Q_OS_WIN
    constexpr auto comparison = Qt::CaseInsensitive;
#else
    constexpr auto comparison = Qt::CaseSensitive;
#endif
    return first.absoluteFilePath().compare(second.absoluteFilePath(), comparison) == 0 ||
           (!second.canonicalFilePath().isEmpty() &&
            first.canonicalFilePath().compare(second.canonicalFilePath(), comparison) == 0);
}

} // namespace

QString pdfAnnotationExecutable()
{
    const QString configured = qEnvironmentVariable("OPENIT_QPDF");
    if (!configured.isEmpty()) {
        const QFileInfo program(configured);
        return program.isAbsolute() && program.isFile() && program.isExecutable()
            ? program.absoluteFilePath() : QString();
    }
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("qpdf.exe");
#else
    const QString name = QStringLiteral("qpdf");
#endif
    const QFileInfo bundled(QDir(QCoreApplication::applicationDirPath()).filePath(name));
    return bundled.isFile() && bundled.isExecutable() ? bundled.absoluteFilePath()
                                                    : QStandardPaths::findExecutable(name);
}

bool writePdfAnnotation(const QString &executable, const QString &source, const QString &destination,
                        const PdfAnnotation &annotation, QString *error)
{
    if (samePath(source, destination))
        return fail(error, "Choose a separate file for the annotated PDF copy.");
    QTemporaryDir work;
    const QString original = work.filePath(QStringLiteral("source.pdf"));
    if (!work.isValid() || !QFile::copy(source, original))
        return fail(error, "A temporary copy of the PDF could not be created.");

    const QString structurePath = work.filePath(QStringLiteral("structure.json"));
    if (!runQpdf(executable, {QStringLiteral("--json=2"), QStringLiteral("--json-key=pages"),
                             QStringLiteral("--json-key=encrypt"), QStringLiteral("--json-key=qpdf"),
                             QStringLiteral("--json-stream-data=none"), original, structurePath}))
        return fail(error, "qpdf could not inspect the PDF. Protected or damaged PDFs require a different file.");
    QFile structureFile(structurePath);
    if (!structureFile.open(QIODevice::ReadOnly) || structureFile.size() > 64 * 1024 * 1024)
        return fail(error, "This PDF has too much structure data to edit safely.");
    const QByteArray structureBytes = structureFile.readAll();
    const QJsonObject structure = QJsonDocument::fromJson(structureBytes).object();
    if (structure.value(QStringLiteral("encrypt")).toObject().value(QStringLiteral("encrypted")).toBool() ||
        structureBytes.contains("\"/ByteRange\"") || structureBytes.contains("\"/DocMDP\""))
        return fail(error, "Save a copy of an unsigned, unencrypted PDF before adding annotations.");

    const QJsonArray pages = structure.value(QStringLiteral("pages")).toArray();
    const QJsonArray qpdf = structure.value(QStringLiteral("qpdf")).toArray();
    if (annotation.page < 0 || annotation.page >= pages.size() || qpdf.size() != 2)
        return fail(error, "The selected PDF page could not be identified.");
    const QString pageReference = pages[annotation.page].toObject().value(QStringLiteral("object")).toString();
    const QString pageKey = QStringLiteral("obj:") + pageReference;
    const QJsonObject objects = qpdf[1].toObject();
    QJsonObject page = objects.value(pageKey).toObject().value(QStringLiteral("value")).toObject();
    const QRectF media = pdfBounds(pageAttribute(page, QStringLiteral("/MediaBox"), objects));
    const QRectF crop = pdfBounds(pageAttribute(page, QStringLiteral("/CropBox"), objects));
    const QRectF shape = crop.isEmpty() ? media : media.intersected(crop);
    const int rotation = pageAttribute(page, QStringLiteral("/Rotate"), objects).toInt();
    if (page.isEmpty() || shape.isEmpty() || rotation % 360 != 0 ||
        qAbs(shape.width() - annotation.pageSize.width()) > 1 ||
        qAbs(shape.height() - annotation.pageSize.height()) > 1)
        return fail(error, "This page uses a rotation or scale that the annotation writer cannot map yet.");

    QList<QRectF> regions;
    QRectF box;
    for (const QRectF &region : annotation.regions) {
        const QRectF pdfRegion = QRectF(shape.left() + region.left(), shape.bottom() - region.bottom(),
                                       region.width(), region.height()).intersected(shape);
        if (!pdfRegion.isEmpty()) {
            regions.append(pdfRegion);
            box = box.united(pdfRegion);
        }
    }
    if (regions.isEmpty())
        return fail(error, "Select an area within the PDF page.");

    const int maximumObject = qpdf[0].toObject().value(QStringLiteral("maxobjectid")).toInt(-1);
    if (maximumObject < 1 || maximumObject > std::numeric_limits<int>::max() - 3)
        return fail(error, "The PDF object index cannot be extended safely.");
    const QString item = referenceTo(maximumObject + 1);
    const QString appearance = referenceTo(maximumObject + 2);
    QJsonObject annotationObject{{QStringLiteral("/Type"), QStringLiteral("/Annot")},
        {QStringLiteral("/P"), pageReference}, {QStringLiteral("/Rect"), pdfRect(box)},
        {QStringLiteral("/F"), 4}, {QStringLiteral("/Contents"), QStringLiteral("u:") + annotation.text},
        {QStringLiteral("/AP"), QJsonObject{{QStringLiteral("/N"), appearance}}}};
    QJsonObject edits;
    if (annotation.kind == PdfAnnotation::Kind::Highlight) {
        QJsonArray quadPoints;
        for (const QRectF &region : regions) {
            for (const auto coordinate : {region.left(), region.bottom(), region.right(), region.bottom(),
                                          region.left(), region.top(), region.right(), region.top()})
                quadPoints.append(coordinate);
        }
        annotationObject.insert(QStringLiteral("/Subtype"), QStringLiteral("/Highlight"));
        annotationObject.insert(QStringLiteral("/QuadPoints"), quadPoints);
        annotationObject.insert(QStringLiteral("/C"), QJsonArray{annotation.color.redF(),
            annotation.color.greenF(), annotation.color.blueF()});
        edits.insert(QStringLiteral("obj:") + appearance, highlightAppearance(box, regions, annotation.color));
    } else {
        const QJsonObject image = textImage(box.size(), annotation.text);
        if (image.isEmpty())
            return fail(error, "Draw a larger text box so the full note can fit.");
        const QString imageReference = referenceTo(maximumObject + 3);
        annotationObject.insert(QStringLiteral("/Subtype"), QStringLiteral("/FreeText"));
        annotationObject.insert(QStringLiteral("/DA"), QStringLiteral("u:/Helv 12 Tf 0 g"));
        const QJsonObject resources{
            {QStringLiteral("/XObject"), QJsonObject{{QStringLiteral("/Note"), imageReference}}}};
        const QByteArray commands = "q " + number(box.width()) + " 0 0 " + number(box.height()) +
                                    " 0 0 cm /Note Do Q\n";
        edits.insert(QStringLiteral("obj:") + imageReference, image);
        edits.insert(QStringLiteral("obj:") + appearance, form(box.size(), resources, commands));
    }

    const QJsonValue previous = page.value(QStringLiteral("/Annots"));
    const QJsonValue resolved = resolveObject(previous, objects);
    if (!previous.isUndefined() && !previous.isNull() && !resolved.isArray())
        return fail(error, "The existing PDF annotations cannot be read safely.");
    QJsonArray annotations = resolved.toArray();
    annotations.append(item);
    page.insert(QStringLiteral("/Annots"), annotations);
    edits.insert(pageKey, QJsonObject{{QStringLiteral("value"), page}});
    edits.insert(QStringLiteral("obj:") + item, QJsonObject{{QStringLiteral("value"), annotationObject}});
    const QJsonDocument patch(QJsonObject{{QStringLiteral("qpdf"), QJsonArray{qpdf[0], edits}}});
    QFile patchFile(work.filePath(QStringLiteral("annotations.json")));
    const QByteArray updateBytes = patch.toJson(QJsonDocument::Compact);
    if (!patchFile.open(QIODevice::WriteOnly) || patchFile.write(updateBytes) != updateBytes.size() ||
        !patchFile.flush())
        return fail(error, "The temporary annotation changes could not be written.");
    patchFile.close();

    const QString result = work.filePath(QStringLiteral("annotated.pdf"));
    if (!runQpdf(executable, {original, result, QStringLiteral("--update-from-json=") + patchFile.fileName()}) ||
        !runQpdf(executable, {QStringLiteral("--check"), result}))
        return fail(error, "The annotation could not be saved to a valid PDF copy.");

    QPdfDocument verified(nullptr);
    if (verified.load(result) != QPdfDocument::Error::None || verified.pageCount() != pages.size())
        return fail(error, "The annotated copy could not be reopened for verification.");
    verified.close();
    QFile written(result);
    QSaveFile output(destination);
    output.setDirectWriteFallback(false);
    if (!written.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        return fail(error, "The selected file could not be opened for writing.");
    while (!written.atEnd()) {
        const QByteArray chunk = written.read(1024 * 1024);
        if (chunk.isEmpty() || output.write(chunk) != chunk.size())
            return fail(error, "The annotated PDF copy could not be written.");
    }
    if (!output.commit())
        return fail(error, "The annotated PDF copy could not be saved.");
    return true;
}
