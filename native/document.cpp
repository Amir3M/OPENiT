#include "document.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStringConverter>

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <utility>

QString markdownCodeSpan(QStringView text, int minimumDelimiter)
{
    int width = minimumDelimiter, run = 0;
    for (QChar ch : text) {
        run = ch == QChar(0x60) ? run + 1 : 0;
        width = qMax(width, run + 1);
    }
    const QString delimiter(width, QChar(0x60));
    const bool pad = text.startsWith(QChar(0x60)) || text.endsWith(QChar(0x60))
        || (text.startsWith(u' ') && text.endsWith(u' ') && !text.trimmed().isEmpty());
    QString span = delimiter;
    if (pad)
        span += u' ';
    span.append(text);
    if (pad)
        span += u' ';
    return span + delimiter;
}

QString documentLanguage(QStringView text)
{
    // Persian and Arabic share a script. Copied Persian prose can also use Arabic forms of yeh and kaf.
    static const QRegularExpression words(QStringLiteral(R"([\p{Arabic}\p{M}\x{200c}]+)"));
    static const QRegularExpression persianLetters(QStringLiteral("[پچژگ]"));
    static const QRegularExpression persianForms(QStringLiteral("[کی۰-۹]"));
    static const QRegularExpression vowelMarks(QStringLiteral(R"(\p{M}+)"));
    static const QSet<QString> persianWords{ "در", "را", "از", "است", "هست", "این", "آن", "برای",
        "با", "به", "که", "روی", "های", "فارسی", "شد", "شود", "شده", "شوند", "بود", "دارد", "یک", "نیست", "کن", "کند", "هستند" };
    static const QSet<QString> arabicWords{ "في", "على", "إلى", "هذا", "هذه", "ذلك", "التي",
        "الذي", "عن", "هو", "هي", "مع", "تلك", "العربية", "النص", "نص", "مرحبا", "بكم", "كيف" };
    int fa = 0, ar = 0, tokens = 0;
    auto matches = words.globalMatchView(text);
    while (tokens < 256 && matches.hasNext()) {
        QString word = matches.next().captured();
        if (word.isEmpty() || std::none_of(word.cbegin(), word.cend(), [](QChar c) { return c.isLetter(); }))
            continue;
        ++tokens;
        if (persianLetters.match(word).hasMatch())
            fa += 3;
        if (persianForms.match(word).hasMatch() || word.contains(QChar(0x200c)))
            ++fa;
        if (word.contains(QChar(0x0629)) || word.startsWith(QStringLiteral("ال")))
            ++ar;
        word.remove(vowelMarks);
        if (arabicWords.contains(word))
            ar += 3;
        word.replace(QChar(0x064a), QChar(0x06cc)).replace(QChar(0x0643), QChar(0x06a9));
        if (persianWords.contains(word))
            fa += 3;
    }
    if (tokens && fa != ar)
        return fa > ar ? QStringLiteral("fa") : QStringLiteral("ar");
    if (tokens)
        return QStringLiteral("fa / ar");
    static const QList<QPair<QString, QRegularExpression>> scripts{
        {"he", QRegularExpression(QStringLiteral(R"(\p{Hebrew})"))},
        {"ja", QRegularExpression(QStringLiteral(R"([\x{3040}-\x{30ff}])"))},
        {"ko", QRegularExpression(QStringLiteral(R"([\x{ac00}-\x{d7af}])"))},
        {"zh", QRegularExpression(QStringLiteral(R"([\x{3400}-\x{9fff}])"))},
        {"ru", QRegularExpression(QStringLiteral(R"(\p{Cyrillic})"))},
        {"th", QRegularExpression(QStringLiteral(R"(\p{Thai})"))},
        {"el", QRegularExpression(QStringLiteral(R"(\p{Greek})"))},
    };
    const auto sample = text.first(qMin(qsizetype(40000), text.size()));
    for (const auto &[code, pattern] : scripts)
        if (pattern.matchView(sample).hasMatch())
            return code;
    return QStringLiteral("en");
}

namespace {

using Encoding = MarkdownEncoding;
using Ending = MarkdownLineEnding;

constexpr std::array<char16_t, 128> windows1256 = {
    0x20AC, 0x067E, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0679, 0x2039, 0x0152, 0x0686, 0x0698, 0x0688,
    0x06AF, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x06A9, 0x2122, 0x0691, 0x203A, 0x0153, 0x200C, 0x200D, 0x06BA,
    0x00A0, 0x060C, 0x00A2, 0x00A3, 0x00A4, 0x00A5, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x06BE, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x00AF,
    0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x00B9, 0x061B, 0x00BB, 0x00BC, 0x00BD, 0x00BE, 0x061F,
    0x06C1, 0x0621, 0x0622, 0x0623, 0x0624, 0x0625, 0x0626, 0x0627,
    0x0628, 0x0629, 0x062A, 0x062B, 0x062C, 0x062D, 0x062E, 0x062F,
    0x0630, 0x0631, 0x0632, 0x0633, 0x0634, 0x0635, 0x0636, 0x00D7,
    0x0637, 0x0638, 0x0639, 0x063A, 0x0640, 0x0641, 0x0642, 0x0643,
    0x00E0, 0x0644, 0x00E2, 0x0645, 0x0646, 0x0647, 0x0648, 0x00E7,
    0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x0649, 0x064A, 0x00EE, 0x00EF,
    0x064B, 0x064C, 0x064D, 0x064E, 0x00F4, 0x064F, 0x0650, 0x00F7,
    0x0651, 0x00F9, 0x0652, 0x00FB, 0x00FC, 0x200E, 0x200F, 0x06D2,
};

constexpr auto windows1252 = [] {
    std::array<char16_t, 128> mapping {};
    constexpr std::array<char16_t, 32> punctuation = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    };
    for (size_t index = 0; index < mapping.size(); ++index)
        mapping[index] = index < punctuation.size() ? punctuation[index] : char16_t(index + 0x80);
    return mapping;
}();

QString message(const char *text)
{
    return QCoreApplication::translate("MarkdownDocument", text);
}

bool fail(QString *error, const QString &detail)
{
    if (error)
        *error = detail;
    return false;
}

bool isLegacy(Encoding encoding)
{
    return encoding == Encoding::Windows1252 || encoding == Encoding::Windows1256;
}

QStringConverter::Encoding unicodeCodec(Encoding encoding)
{
    switch (encoding) {
    case Encoding::Utf16LE: return QStringConverter::Utf16LE;
    case Encoding::Utf16BE: return QStringConverter::Utf16BE;
    case Encoding::Utf32LE: return QStringConverter::Utf32LE;
    case Encoding::Utf32BE: return QStringConverter::Utf32BE;
    default: return QStringConverter::Utf8;
    }
}

bool decodeText(QByteArrayView bytes, Encoding encoding, QString *decoded)
{
    if (isLegacy(encoding)) {
        const auto &mapping = encoding == Encoding::Windows1256 ? windows1256 : windows1252;
        decoded->clear();
        decoded->reserve(bytes.size());
        for (const auto byte : bytes) {
            const auto code = static_cast<unsigned char>(byte);
            decoded->append(QChar(code < 0x80 ? char16_t(code) : mapping[code - 0x80]));
        }
        return true;
    }

    if ((encoding == Encoding::Utf16LE || encoding == Encoding::Utf16BE) && bytes.size() % 2)
        return false;
    if ((encoding == Encoding::Utf32LE || encoding == Encoding::Utf32BE) && bytes.size() % 4)
        return false;

    QStringDecoder decoder(unicodeCodec(encoding),
        QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInitialBom);
    *decoded = decoder(bytes);
    return !decoder.hasError() && decoded->isValidUtf16();
}

bool encodeText(const QString &source, Encoding encoding, QByteArray *bytes)
{
    if (!source.isValidUtf16())
        return false;
    if (!isLegacy(encoding)) {
        QStringEncoder encoder(unicodeCodec(encoding), QStringConverter::Flag::Stateless);
        bytes->append(encoder(source));
        return !encoder.hasError();
    }

    const auto &mapping = encoding == Encoding::Windows1256 ? windows1256 : windows1252;
    bytes->reserve(bytes->size() + source.size());
    for (const QChar character : source) {
        if (character.unicode() < 0x80) {
            bytes->append(char(character.unicode()));
            continue;
        }
        const auto mapped = std::find(mapping.cbegin(), mapping.cend(), character.unicode());
        if (mapped == mapping.cend())
            return false;
        bytes->append(char(0x80 + std::distance(mapping.cbegin(), mapped)));
    }
    return true;
}

struct Bom {
    QByteArrayView bytes;
    Encoding encoding;
};

Bom detectBom(QByteArrayView bytes)
{
    constexpr std::array<Bom, 5> boms = {{
        {QByteArrayView("\xFF\xFE\x00\x00", 4), Encoding::Utf32LE},
        {QByteArrayView("\x00\x00\xFE\xFF", 4), Encoding::Utf32BE},
        {QByteArrayView("\xEF\xBB\xBF", 3), Encoding::Utf8},
        {QByteArrayView("\xFF\xFE", 2), Encoding::Utf16LE},
        {QByteArrayView("\xFE\xFF", 2), Encoding::Utf16BE},
    }};
    for (const auto &bom : boms) {
        if (bytes.startsWith(bom.bytes))
            return bom;
    }
    return {{}, Encoding::Auto};
}

Encoding guessUtf16(QByteArrayView bytes)
{
    if (bytes.size() < 4 || bytes.size() % 2)
        return Encoding::Auto;

    const qsizetype pairs = qMin<qsizetype>(bytes.size(), 4096) / 2;
    qsizetype smallEven = 0;
    qsizetype smallOdd = 0;
    for (qsizetype index = 0; index < pairs * 2; index += 2) {
        smallEven += static_cast<unsigned char>(bytes[index]) < 8;
        smallOdd += static_cast<unsigned char>(bytes[index + 1]) < 8;
    }

    if (smallOdd * 10 >= pairs * 9 && smallEven * 2 < pairs)
        return Encoding::Utf16LE;
    if (smallEven * 10 >= pairs * 9 && smallOdd * 2 < pairs)
        return Encoding::Utf16BE;
    return Encoding::Auto;
}

bool isText(const QString &source)
{
    return std::none_of(source.cbegin(), source.cend(), [](QChar character) {
        const auto code = character.unicode();
        if (code < 0x20)
            return code != u'\t' && code != u'\n' && code != u'\r';
        return code >= 0x7f && code <= 0x9f;
    });
}

bool hasArabicWord(const QString &text)
{
    int adjacentLetters = 0;
    for (const QChar character : text) {
        if (character.script() == QChar::Script_Arabic && character.isLetter()) {
            if (++adjacentLetters == 2)
                return true;
        } else if (!character.isMark()) {
            adjacentLetters = 0;
        }
    }
    return false;
}

Encoding detectEncoding(QByteArrayView bytes, QString *decoded)
{
    const auto utf16 = guessUtf16(bytes);
    if (utf16 != Encoding::Auto && decodeText(bytes, utf16, decoded) && isText(*decoded))
        return utf16;
    if (decodeText(bytes, Encoding::Utf8, decoded))
        return Encoding::Utf8;

    decodeText(bytes, Encoding::Windows1256, decoded);
    if (hasArabicWord(*decoded))
        return Encoding::Windows1256;
    const QString persian = *decoded;
    decodeText(bytes, Encoding::Windows1252, decoded);
    if (isText(*decoded))
        return Encoding::Windows1252;
    *decoded = persian;
    return Encoding::Windows1256;
}

QString normalize(const QString &text, QList<Ending> *endings)
{
    if (!text.contains(u'\r')) {
        *endings = QList<Ending>(text.count(u'\n'), Ending::Lf);
        return text;
    }
    QString normalized;
    normalized.reserve(text.size());
    endings->clear();
    for (qsizetype index = 0; index < text.size(); ++index) {
        const QChar character = text[index];
        if (character == u'\r') {
            const bool followedByLf = index + 1 < text.size() && text[index + 1] == u'\n';
            endings->append(followedByLf ? Ending::CrLf : Ending::Cr);
            normalized.append(u'\n');
            index += followedByLf;
        } else {
            if (character == u'\n')
                endings->append(Ending::Lf);
            normalized.append(character);
        }
    }
    return normalized;
}

Ending preferredEnding(const QList<Ending> &endings)
{
    std::array<qsizetype, 3> counts {};
    for (const auto ending : endings)
        ++counts[static_cast<size_t>(ending)];
    return static_cast<Ending>(std::distance(counts.begin(), std::max_element(counts.begin(), counts.end())));
}

// Match unchanged text around insertions and deletions so mixed separators stay with their lines.
QList<Ending> endingsAfterEdit(const QString &before, const QList<Ending> &oldEndings, const QString &after)
{
    const qsizetype newCount = after.count(u'\n');
    if (newCount == oldEndings.size())
        return oldEndings;

    const auto sharedLength = qMin(before.size(), after.size());
    qsizetype prefix = 0;
    qsizetype prefixEndings = 0;
    while (prefix < sharedLength && before[prefix] == after[prefix]) {
        prefixEndings += before[prefix] == u'\n';
        ++prefix;
    }

    qsizetype suffix = 0;
    qsizetype suffixEndings = 0;
    while (suffix < sharedLength - prefix && before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix]) {
        suffixEndings += before[before.size() - 1 - suffix] == u'\n';
        ++suffix;
    }

    QList<Ending> endings(newCount, preferredEnding(oldEndings));
    std::copy_n(oldEndings.cbegin(), prefixEndings, endings.begin());
    std::copy_n(oldEndings.cend() - suffixEndings, suffixEndings, endings.end() - suffixEndings);

    const auto oldMiddleCount = oldEndings.size() - prefixEndings - suffixEndings;
    const auto newMiddleCount = newCount - prefixEndings - suffixEndings;
    if (!oldMiddleCount || !newMiddleCount)
        return endings;
    const auto oldLines = QStringView(before).sliced(prefix, before.size() - prefix - suffix).split(u'\n');
    const auto newLines = QStringView(after).sliced(prefix, after.size() - prefix - suffix).split(u'\n');
    QHash<QStringView, qsizetype> anchors;
    for (qsizetype index = 0; index < oldMiddleCount; ++index) {
        const auto line = oldLines[index];
        anchors.insert(line, anchors.contains(line) ? -1 : index);
    }

    qsizetype nextOld = 0;
    qsizetype nextNew = 0;
    const auto copyChangedLines = [&](qsizetype oldEnd, qsizetype newEnd) {
        const auto commonCount = qMin(oldEnd - nextOld, newEnd - nextNew);
        std::copy_n(oldEndings.cbegin() + prefixEndings + nextOld, commonCount,
                    endings.begin() + prefixEndings + nextNew);
    };
    for (qsizetype index = 0; index < newMiddleCount; ++index) {
        const auto oldIndex = anchors.value(newLines[index], -1);
        if (oldIndex < nextOld)
            continue;
        copyChangedLines(oldIndex, index);
        endings[prefixEndings + index] = oldEndings[prefixEndings + oldIndex];
        nextOld = oldIndex + 1;
        nextNew = index + 1;
    }
    copyChangedLines(oldMiddleCount, newMiddleCount);
    return endings;
}

QString reapplyEndings(const QString &source, const QList<Ending> &endings)
{
    if (endings.count(Ending::Lf) == endings.size())
        return source;
    QString formatted;
    formatted.reserve(source.size() + endings.count(Ending::CrLf));
    auto ending = endings.cbegin();
    for (const QChar character : source) {
        if (character != u'\n') {
            formatted.append(character);
            continue;
        }
        if (*ending != Ending::Lf)
            formatted.append(u'\r');
        if (*ending != Ending::Cr)
            formatted.append(u'\n');
        ++ending;
    }
    return formatted;
}

QString canonicalDestination(const QFileInfo &info)
{
    if (info.exists() || info.isSymLink())
        return info.canonicalFilePath();
    const QString parent = QFileInfo(info.absolutePath()).canonicalFilePath();
    return parent.isEmpty() ? QString() : QDir(parent).filePath(info.fileName());
}

bool samePath(const QString &first, const QString &second)
{
#ifdef Q_OS_WIN
    return first.compare(second, Qt::CaseInsensitive) == 0;
#else
    return first == second;
#endif
}

bool readRevision(const QString &path, QByteArray *revision, QString *error)
{
    const QFileInfo target(path);
    revision->clear();
    if (!target.exists() && !target.isSymLink())
        return true;
    if (!target.isFile())
        return fail(error, message("The destination is not a regular file."));

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || file.error() != QFileDevice::NoError)
        return fail(error, file.errorString());
    *revision = hash.result();
    return true;
}

} // namespace

bool MarkdownDocument::load(const QString &path, QString *error, MarkdownEncoding encoding)
{
    if (error)
        error->clear();
    const QFileInfo info(path);
    if (!info.isFile())
        return fail(error, message("The selected path is not a readable file."));
    const QString resolvedPath = info.canonicalFilePath();
    QFile file(resolvedPath);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return fail(error, file.errorString());

    const auto bom = detectBom(bytes);
    const QByteArrayView payload = QByteArrayView(bytes).sliced(bom.bytes.size());
    QString decoded;
    if (encoding != Encoding::Auto && bom.encoding != Encoding::Auto && encoding != bom.encoding)
        return fail(error, message("The selected encoding disagrees with the file's byte-order mark."));
    if (encoding == Encoding::Auto)
        encoding = bom.encoding;
    if (encoding == Encoding::Auto) {
        encoding = detectEncoding(payload, &decoded);
    } else if (!decodeText(payload, encoding, &decoded)) {
        return fail(error, message("The file contains invalid characters for its encoding."));
    }
    if (!isText(decoded))
        return fail(error, message("The selected file contains binary data or an unsupported text encoding."));

    m_source = normalize(decoded, &m_endings);
    m_path = QDir::cleanPath(info.absoluteFilePath());
    m_resolvedPath = resolvedPath;
    m_revision = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    m_bom = bom.bytes.toByteArray();
    m_encoding = encoding;
    return true;
}

bool MarkdownDocument::save(const QString &path, const QString &source, QString *error)
{
    if (error)
        error->clear();
    if (path.isEmpty())
        return fail(error, message("Choose a destination for this document."));
    const QFileInfo info(path);
    const QString absolute = QDir::cleanPath(info.absoluteFilePath());
    const QString resolved = canonicalDestination(info);
    if (resolved.isEmpty())
        return fail(error, message("The destination folder or linked file is unavailable."));

    const bool original = samePath(absolute, m_path) || samePath(resolved, m_resolvedPath);
    const QString conflict = message("The file changed on disk. Reopen it or save your edits to a different file.");
    if (original && !samePath(resolved, m_resolvedPath))
        return fail(error, conflict);

    QList<Ending> ignored;
    const QString normalized = source.contains(u'\r') ? normalize(source, &ignored) : source;
    auto endings = endingsAfterEdit(m_source, m_endings, normalized);
    QByteArray bytes = m_bom;
    if (!encodeText(reapplyEndings(normalized, endings), m_encoding, &bytes))
        return fail(error, message("Some characters cannot be saved using the document's %1 encoding.").arg(encodingName()));
    const QByteArray revision = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);

    QLockFile lock(resolved + QStringLiteral(".openit-save.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return fail(error, message("Openit could not lock the destination for a safe save."));

    QByteArray oldRevision;
    if (!readRevision(resolved, &oldRevision, error))
        return false;
    if (original && oldRevision != m_revision)
        return fail(error, conflict);

    if (oldRevision != revision) {
        QSaveFile file(resolved);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            return fail(error, file.errorString());

        QByteArray latestRevision;
        if (!readRevision(resolved, &latestRevision, error))
            return false;
        if (latestRevision != oldRevision || !samePath(canonicalDestination(QFileInfo(absolute)), resolved))
            return fail(error, conflict);
        if (!file.commit())
            return fail(error, file.errorString());
    }

    m_path = absolute;
    m_resolvedPath = resolved;
    m_source = normalized;
    m_revision = revision;
    m_endings = std::move(endings);
    return true;
}

QString MarkdownDocument::encodingName() const
{
    switch (m_encoding) {
    case Encoding::Utf8: return m_bom.isEmpty() ? QStringLiteral("UTF-8") : QStringLiteral("UTF-8 BOM");
    case Encoding::Utf16LE: return QStringLiteral("UTF-16 LE");
    case Encoding::Utf16BE: return QStringLiteral("UTF-16 BE");
    case Encoding::Utf32LE: return QStringLiteral("UTF-32 LE");
    case Encoding::Utf32BE: return QStringLiteral("UTF-32 BE");
    case Encoding::Windows1252: return QStringLiteral("Windows-1252");
    case Encoding::Windows1256: return QStringLiteral("Windows-1256");
    case Encoding::Auto: break;
    }
    return QStringLiteral("UTF-8");
}

QString MarkdownDocument::lineEndingName() const
{
    const auto ending = preferredEnding(m_endings);
    if (m_endings.count(ending) != m_endings.size())
        return message("Mixed line endings");
    switch (ending) {
    case Ending::Lf: return QStringLiteral("LF");
    case Ending::CrLf: return QStringLiteral("CRLF");
    case Ending::Cr: return QStringLiteral("CR");
    }
    return {};
}

namespace {

struct LinePrefix {
    qsizetype offset;
    int indentation;
    int quoteDepth;
};

LinePrefix linePrefix(QStringView line, int maxQuotes = std::numeric_limits<int>::max())
{
    qsizetype offset = 0;
    int depth = 0;
    while (depth < maxQuotes) {
        qsizetype next = offset;
        while (next < line.size() && next - offset < 3 && line[next] == u' ')
            ++next;
        if (next == line.size() || line[next] != u'>')
            break;
        offset = next + 1;
        if (offset < line.size() && (line[offset] == u' ' || line[offset] == u'\t'))
            ++offset;
        ++depth;
    }

    int indentation = 0;
    while (offset < line.size() && (line[offset] == u' ' || line[offset] == u'\t')) {
        indentation += line[offset] == u'\t' ? 4 - indentation % 4 : 1;
        ++offset;
    }
    return {offset, indentation, depth};
}

struct Fence {
    QChar marker;
    qsizetype length = 0;
    int quoteDepth = 0;
    int containerIndentation = 0;
};

qsizetype fenceLength(QStringView content, QChar marker)
{
    qsizetype length = 0;
    while (length < content.size() && content[length] == marker)
        ++length;
    return length;
}

Fence openFence(QStringView content, int quoteDepth, int containerIndentation)
{
    if (content.isEmpty() || (content.front() != u'`' && content.front() != u'~'))
        return {};
    const QChar marker = content.front();
    const auto length = fenceLength(content, marker);
    if (length < 3 || (marker == u'`' && content.sliced(length).contains(u'`')))
        return {};
    return {marker, length, quoteDepth, containerIndentation};
}

bool isInsideFence(QStringView line, Fence *fence)
{
    if (!fence->length)
        return false;
    const auto prefix = linePrefix(line, fence->quoteDepth);
    const auto content = line.sliced(prefix.offset);
    if (prefix.quoteDepth < fence->quoteDepth
        || (!content.isEmpty() && prefix.indentation < fence->containerIndentation)) {
        *fence = {};
        return false;
    }
    const auto length = fenceLength(content, fence->marker);
    if (prefix.indentation <= fence->containerIndentation + 3 && length >= fence->length
        && content.sliced(length).trimmed().isEmpty()) {
        *fence = {};
    }
    return true;
}

struct ListItem {
    int quoteDepth;
    int contentIndentation;
};

} // namespace

QList<MarkdownTask> markdownTasks(const QString &source)
{
    static const QRegularExpression bullet(QStringLiteral(R"(^([-*+]|[0-9]{1,9}[.)])([ \t]+|$))"));
    static const QRegularExpression marker(QStringLiteral(R"(^\[([ xX])\](?=[ \t]|$))"));
    QList<MarkdownTask> tasks;
    QList<ListItem> containers;
    Fence fence;

    const QStringView sourceView(source);
    qsizetype lineStart = 0;
    int lineNumber = 0;
    while (lineStart < source.size()) {
        const auto newline = source.indexOf(u'\n', lineStart);
        const auto lineEnd = newline < 0 ? source.size() : newline;
        const auto line = sourceView.sliced(lineStart, lineEnd - lineStart);
        const qsizetype offset = lineStart;
        const int number = lineNumber++;
        lineStart = lineEnd + 1;

        if (isInsideFence(line, &fence))
            continue;
        const auto prefix = linePrefix(line);
        const auto content = line.sliced(prefix.offset);
        if (content.isEmpty())
            continue;

        while (!containers.isEmpty()
               && (containers.last().quoteDepth != prefix.quoteDepth
                   || containers.last().contentIndentation > prefix.indentation)) {
            containers.removeLast();
        }
        const int baseIndentation = containers.isEmpty() ? 0 : containers.last().contentIndentation;
        if (prefix.indentation > baseIndentation + 3)
            continue;
        fence = openFence(content, prefix.quoteDepth, baseIndentation);
        if (fence.length)
            continue;

        const auto listMatch = bullet.matchView(content);
        if (!listMatch.hasMatch())
            continue;
        const int bulletEnd = prefix.indentation + static_cast<int>(listMatch.capturedLength(1));
        int contentIndentation = bulletEnd;
        for (const QChar space : listMatch.capturedView(2))
            contentIndentation += space == u'\t' ? 4 - contentIndentation % 4 : 1;
        const int padding = contentIndentation - bulletEnd;
        containers.append({prefix.quoteDepth, padding >= 1 && padding <= 4 ? contentIndentation : bulletEnd + 1});
        if (padding > 4)
            continue; // the item starts with indented code

        const auto item = content.sliced(listMatch.capturedLength());
        fence = openFence(item, prefix.quoteDepth, containers.last().contentIndentation);
        if (fence.length)
            continue;
        const auto taskMatch = marker.matchView(item);
        if (taskMatch.hasMatch()) {
            tasks.append({offset + prefix.offset + listMatch.capturedLength() + taskMatch.capturedStart(1),
                          number, taskMatch.capturedView(1) != u" ", item.sliced(3).trimmed().toString()});
        }
    }
    return tasks;
}
