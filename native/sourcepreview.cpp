#include "sourcepreview.h"

#include <QDir>
#include <QEvent>
#include <QFile>
#include "appearance.h"
#include <QHash>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPersistentModelIndex>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <algorithm>

#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
#include <QJSEngine>
#include <QResource>
#include <memory>

static void initializeSourceSyntax()
{
    static bool registered = false;
    if (!registered) {
        Q_INIT_RESOURCE(openit_syntax);
        registered = true;
    }
}
#endif

namespace {

constexpr qsizetype maxStructuredCharacters = 2 * 1024 * 1024;
constexpr int maxStructuredNodes = 16000;

enum class Kind { Group, Object, Array, String, Number, Boolean, Null, Ini, ReadOnlyValue };
enum Role { Position = Qt::UserRole + 1, Length, Type, Path, Original };

struct ConfigNode {
    QString key;
    QString value;
    QString path;
    int start = 0;
    int length = 0;
    Kind kind = Kind::Group;
    QList<ConfigNode> children;
};

QJsonValue jsonValue(const QString &source)
{
    const auto parsed = QJsonDocument::fromJson('[' + source.toUtf8() + ']');
    return parsed.isArray() && parsed.array().size() == 1
        ? parsed.array().first() : QJsonValue(QJsonValue::Undefined);
}

QString quotedJson(const QString &text)
{
    const auto bytes = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(bytes.mid(1, bytes.size() - 2));
}

QString childPath(const QString &parent, const QString &key)
{
    static const QRegularExpression simple(QStringLiteral(R"(^[a-zA-Z_$][a-zA-Z0-9_$]*$)"));
    return simple.match(key).hasMatch() ? parent + u'.' + key : parent + u'[' + quotedJson(key) + u']';
}

class JsonRanges {
public:
    explicit JsonRanges(const QString &text) : text_(text) {}

    bool parse(ConfigNode &root)
    {
        if (text_.size() > maxStructuredCharacters || jsonValue(text_).isUndefined())
            return false;
        root = readValue(QStringLiteral("$"), QStringLiteral("$"), 0);
        skipSpace();
        return valid_ && offset_ == text_.size();
    }

private:
    void skipSpace()
    {
        while (offset_ < text_.size() && text_.at(offset_).isSpace())
            ++offset_;
    }

    QString stringToken()
    {
        const qsizetype begin = offset_++;
        while (offset_ < text_.size()) {
            const QChar ch = text_.at(offset_++);
            if (ch == u'"')
                break;
            if (ch == u'\\' && offset_ < text_.size())
                ++offset_;
        }
        return text_.mid(begin, offset_ - begin);
    }

    ConfigNode readValue(QString key, QString path, int depth)
    {
        if (depth > 64 || ++nodes_ > maxStructuredNodes) {
            valid_ = false;
            return {};
        }
        skipSpace();
        ConfigNode node;
        node.key = std::move(key);
        node.path = std::move(path);
        node.start = int(offset_);
        const QChar leading = text_.at(offset_);
        if (leading == u'{' || leading == u'[') {
            const bool object = leading == u'{';
            node.kind = object ? Kind::Object : Kind::Array;
            const QChar end = object ? u'}' : u']';
            ++offset_;
            skipSpace();
            while (valid_ && offset_ < text_.size() && text_.at(offset_) != end) {
                QString member;
                QString memberPath;
                if (object) {
                    member = jsonValue(stringToken()).toString();
                    memberPath = childPath(node.path, member);
                    skipSpace();
                    ++offset_;
                } else {
                    member = QStringLiteral("[%1]").arg(node.children.size());
                    memberPath = node.path + member;
                }
                node.children.append(readValue(member, memberPath, depth + 1));
                skipSpace();
                if (offset_ < text_.size() && text_.at(offset_) == u',') {
                    ++offset_;
                    skipSpace();
                }
            }
            if (valid_)
                ++offset_;
        } else if (leading == u'"') {
            node.kind = Kind::String;
            node.value = jsonValue(stringToken()).toString();
        } else {
            while (offset_ < text_.size() && !text_.at(offset_).isSpace() &&
                   !QStringLiteral(",]}").contains(text_.at(offset_)))
                ++offset_;
            node.value = text_.mid(node.start, offset_ - node.start);
            node.kind = leading == u'n' ? Kind::Null :
                (leading == u't' || leading == u'f' ? Kind::Boolean : Kind::Number);
        }
        node.length = int(offset_) - node.start;
        return node;
    }

    const QString &text_;
    qsizetype offset_ = 0;
    int nodes_ = 0;
    bool valid_ = true;
};

qsizetype iniValueLength(QStringView value)
{
    QChar quote;
    bool escaped = false;
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar ch = value.at(i);
        if (escaped) {
            escaped = false;
        } else if (ch == u'\\') {
            escaped = true;
        } else if (!quote.isNull()) {
            if (ch == quote)
                quote = QChar();
        } else if (ch == u'"' || ch == u'\'') {
            quote = ch;
        } else if ((ch == u';' || ch == u'#') && i > 0 && value.at(i - 1).isSpace()) {
            value = value.first(i);
            break;
        }
    }
    while (!value.isEmpty() && value.back().isSpace())
        value.chop(1);
    return value.size();
}

QList<ConfigNode> iniRanges(const QString &text, bool allowFlat, bool forced)
{
    QList<ConfigNode> groups;
    if (text.size() > maxStructuredCharacters)
        return groups;
    static const QRegularExpression section(QStringLiteral(R"(^[ \t]*\[([^\]\r\n]+)\][ \t]*([;#].*)?$)"));
    static const QRegularExpression setting(QStringLiteral(R"(^[ \t]*([^=:#;\r\n]+?)[ \t]*[=:][ \t]*(.*)$)"));
    int nodes = 0;
    bool hasSection = false;
    bool hasAssignment = false;
    int lastIndent = -1;
    for (qsizetype offset = 0; offset < text.size();) {
        const auto newline = text.indexOf(u'\n', offset);
        const auto length = (newline < 0 ? text.size() : newline) - offset;
        const auto line = QStringView(text).mid(offset, length);
        const auto trimmedLine = line.trimmed();
        const auto header = section.matchView(line);
        if (header.hasMatch()) {
            const auto key = header.captured(1).trimmed();
            groups.append({key, {}, key, int(offset), int(length), Kind::Group, {}});
            hasSection = true;
            lastIndent = -1;
            ++nodes;
            if (!header.capturedView(2).isEmpty()) {
                groups.last().children.append({{}, header.captured(2), key, int(offset + header.capturedStart(2)),
                                               int(header.capturedLength(2)), Kind::ReadOnlyValue, {}});
                ++nodes;
            }
        } else if (trimmedLine.startsWith(u';') || trimmedLine.startsWith(u'#')) {
            if (groups.isEmpty())
                groups.append({QObject::tr("General"), {}, {}, int(offset), 0, Kind::Group, {}});
            groups.last().children.append({{}, trimmedLine.toString(), groups.last().path,
                int(offset), int(length), Kind::ReadOnlyValue, {}});
            ++nodes;
        } else if (const auto assignment = setting.matchView(line); assignment.hasMatch()) {
            const auto key = assignment.captured(1).trimmed();
            const auto raw = assignment.capturedView(2);
            const auto trimmed = raw.first(iniValueLength(raw));
            if (groups.isEmpty())
                groups.append({QObject::tr("General"), {}, {}, int(offset), 0, Kind::Group, {}});
            auto &group = groups.last();
            const auto path = group.path.isEmpty() ? key : group.path + u'.' + key;
            group.children.append({key, trimmed.toString(), path, int(offset + assignment.capturedStart(2)),
                                   int(trimmed.size()), Kind::Ini, {}});
            hasAssignment = true;
            lastIndent = int(line.indexOf(trimmedLine.front()));
            ++nodes;
        } else if (!trimmedLine.isEmpty()) {
            const auto indent = line.indexOf(trimmedLine.front());
            static const QRegularExpression standalone(QStringLiteral(R"(^[\w.-]+\s*(?:[;#].*)?$)"));
            if (!forced && !(hasSection && standalone.matchView(trimmedLine).hasMatch()) &&
                (lastIndent < 0 || indent <= lastIndent))
                return {};
            if (groups.isEmpty())
                groups.append({QObject::tr("General"), {}, {}, int(offset), 0, Kind::Group, {}});
            groups.last().children.append({{}, line.toString(), groups.last().path,
                int(offset), int(length), Kind::ReadOnlyValue, {}});
            ++nodes;
        }
        if (nodes > maxStructuredNodes)
            return {};
        offset += length + 1;
    }
    return forced || (hasAssignment && (hasSection || allowFlat)) ? groups : QList<ConfigNode>();
}

bool editable(Kind kind)
{
    return kind != Kind::Group && kind != Kind::Array && kind != Kind::Object && kind != Kind::ReadOnlyValue;
}

QString fieldText(const ConfigNode &node)
{
    switch (node.kind) {
    case Kind::Object: return QStringLiteral("{%1}").arg(node.children.size());
    case Kind::Array: return QStringLiteral("[%1]").arg(node.children.size());
    default: return node.value;
    }
}

void addTreeItem(QTreeWidget *tree, QTreeWidgetItem *parent, const ConfigNode &node)
{
    const QStringList columns{node.key, fieldText(node)};
    auto *item = parent ? new QTreeWidgetItem(parent, columns) : new QTreeWidgetItem(tree, columns);
    item->setData(0, Position, node.start);
    item->setData(0, Length, node.length);
    item->setData(0, Type, int(node.kind));
    item->setData(0, Path, node.path);
    item->setData(1, Original, fieldText(node));
    item->setToolTip(0, node.path);
    if (editable(node.kind))
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    for (const auto &child : node.children)
        addTreeItem(tree, item, child);
}

class TreeValueDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override
    {
        return index.column() == 1 ? QStyledItemDelegate::createEditor(parent, option, index) : nullptr;
    }
};

bool indentationLanguage(const QString &language)
{
    return QStringList{QStringLiteral("py"), QStringLiteral("python"), QStringLiteral("yaml"),
                       QStringLiteral("yml"), QStringLiteral("nim")}.contains(language);
}

int indentation(QStringView line)
{
    int spaces = 0;
    for (const QChar ch : line) {
        if (ch == u'\t')
            spaces += 4 - spaces % 4;
        else if (ch == u' ')
            ++spaces;
        else
            break;
    }
    return spaces;
}

int indentationUnit(QTextDocument *document)
{
    int frequencies[5]{};
    int previous = 0;
    for (auto block = document->begin(); block.isValid() && block.blockNumber() < 2000; block = block.next()) {
        const auto text = block.text();
        if (text.trimmed().isEmpty())
            continue;
        const int spaces = indentation(text);
        const int change = spaces - previous;
        if (change >= 2 && change <= 4)
            ++frequencies[change];
        previous = spaces;
    }
    int unit = 4;
    for (int candidate = 2; candidate < 4; ++candidate) {
        if (frequencies[candidate] > frequencies[unit])
            unit = candidate;
    }
    return unit;
}

QString punctuationOutsideStrings(const QString &line)
{
    static const QRegularExpression hidden(QStringLiteral(
        R"rx("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|`(?:\\.|[^`\\])*`|//.*$|/\*.*?\*/)rx"));
    auto visible = line;
    auto ranges = hidden.globalMatch(line);
    while (ranges.hasNext()) {
        const auto range = ranges.next();
        visible.replace(range.capturedStart(), range.capturedLength(), QString(range.capturedLength(), u' '));
    }
    return visible;
}

bool markupLanguage(const QString &language)
{
    return language == QStringLiteral("xml") || language == QStringLiteral("html") ||
        language == QStringLiteral("htm") || language == QStringLiteral("svg");
}

QMap<int, int> tagRanges(QTextDocument *document, bool html)
{
    static const QRegularExpression tag(QStringLiteral(
        R"rx(<!--.*?-->|<\s*(/?)\s*([A-Za-z_][\w:.-]*)(?:"[^"]*"|'[^']*'|[^'">])*>)rx"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QSet<QString> voidTags{QStringLiteral("area"), QStringLiteral("base"), QStringLiteral("br"),
        QStringLiteral("col"), QStringLiteral("embed"), QStringLiteral("hr"), QStringLiteral("img"),
        QStringLiteral("input"), QStringLiteral("link"), QStringLiteral("meta"), QStringLiteral("param"),
        QStringLiteral("source"), QStringLiteral("track"), QStringLiteral("wbr")};
    static const QSet<QString> rawTags{QStringLiteral("script"), QStringLiteral("style"),
        QStringLiteral("textarea"), QStringLiteral("title")};
    const auto text = document->toPlainText();
    auto tags = tag.globalMatch(text);
    QList<QPair<QString, int>> nesting;
    QMap<int, int> result;
    QString raw;
    while (tags.hasNext()) {
        const auto token = tags.next();
        const QString name = html ? token.captured(2).toLower() : token.captured(2);
        if (name.isEmpty())
            continue;
        const bool closing = !token.capturedView(1).isEmpty();
        if (!raw.isEmpty() && (!closing || name != raw))
            continue;
        const int line = document->findBlock(int(token.capturedStart())).blockNumber();
        if (closing) {
            qsizetype match = nesting.size() - 1;
            while (match >= 0 && nesting.at(match).first != name)
                --match;
            if (match < 0)
                continue;
            const int first = nesting.at(match).second;
            nesting.resize(match);
            if (line > first)
                result[first] = qMax(line, result.value(first));
            if (name == raw)
                raw.clear();
        } else if (!token.capturedView().endsWith(u"/>") && !(html && voidTags.contains(name))) {
            nesting.append({name, line});
            if (html && rawTags.contains(name))
                raw = name;
        }
    }
    return result;
}

QMap<int, int> foldableRanges(QTextDocument *document, const QString &language)
{
    QMap<int, int> ranges;
    if (document->blockCount() > 20000 || document->characterCount() > maxStructuredCharacters)
        return ranges;
    if (markupLanguage(language))
        return tagRanges(document, language == QStringLiteral("html") || language == QStringLiteral("htm"));
    if (indentationLanguage(language)) {
        QList<QPair<int, int>> indented;
        int previousIndent = -1;
        int previousLine = -1;
        for (auto block = document->begin(); block.isValid(); block = block.next()) {
            const auto text = block.text();
            if (text.trimmed().isEmpty())
                continue;
            const int indent = indentation(text);
            const int line = block.blockNumber();
            while (!indented.isEmpty() && indented.back().second >= indent) {
                ranges[indented.back().first] = previousLine;
                indented.removeLast();
            }
            if (previousLine >= 0 && indent > previousIndent)
                indented.append({previousLine, previousIndent});
            previousIndent = indent;
            previousLine = line;
        }
        for (const auto &fold : indented)
            ranges[fold.first] = previousLine;
        return ranges;
    }

    QList<QPair<QChar, int>> nested;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        const int line = block.blockNumber();
        for (const auto ch : punctuationOutsideStrings(block.text())) {
            if (ch == u'{' || ch == u'[' || ch == u'(') {
                nested.append({ch, line});
            } else if ((ch == u'}' || ch == u']' || ch == u')') && !nested.isEmpty()) {
                const auto [start, first] = nested.takeLast();
                if ((start == u'{' && ch == u'}') || (start == u'[' && ch == u']') || (start == u'(' && ch == u')')) {
                    if (first < line)
                        ranges[first] = qMax(line, ranges.value(first));
                }
            }
        }
    }
    return ranges;
}

#ifdef OPENIT_SOURCE_HIGHLIGHT_JS

enum class SyntaxRole { Plain, Keyword, String, Number, Comment, Name };

struct SyntaxSpan { int start; int length; SyntaxRole role; };

QString sourceAlphabet(const QString &source)
{
    auto points = source.toUcs4();
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    QString alphabet;
    for (ushort point = 32; point < 127; ++point)
        alphabet.append(QChar(point));
    for (const uint point : points) {
        if (point < 127)
            continue;
        if (QChar::requiresSurrogates(point)) {
            alphabet.append(QChar::highSurrogate(point));
            alphabet.append(QChar::lowSurrogate(point));
        } else {
            alphabet.append(QChar(ushort(point)));
        }
    }
    return alphabet;
}

QString regexCharacters(const QRegularExpression &property, const QString &alphabet)
{
    auto groups = property.globalMatch(alphabet);
    QString result;
    const auto append = [&result](char32_t point) {
        result += point <= 0xffff
            ? QStringLiteral("\\u%1").arg(ushort(point), 4, 16, QChar(u'0'))
            : QStringLiteral("\\u{%1}").arg(uint(point), 0, 16);
    };
    while (groups.hasNext()) {
        const auto group = groups.next();
        const auto text = group.capturedView();
        const char32_t first = text.front().isHighSurrogate()
            ? QChar::surrogateToUcs4(text[0], text[1]) : text.front().unicode();
        const char32_t last = text.back().isLowSurrogate()
            ? QChar::surrogateToUcs4(text[text.size() - 2], text.back()) : text.back().unicode();
        append(first);
        if (first != last) {
            result += u'-';
            append(last);
        }
    }
    return result;
}

QString portableGrammar(QString script, const QString &language, const QString &alphabet)
{
    // Restrict explicit ranges to characters that occur in this source. The large full-Unicode
    // expansions exceed Qt's combined regular-expression limit in the Python grammar.
    if (language == QStringLiteral("python")) {
        static const QRegularExpression start(QStringLiteral(R"([\p{XID_Start}]+)"));
        static const QRegularExpression more(QStringLiteral(R"([\p{XID_Continue}]+)"));
        script.replace(QStringLiteral(R"([\p{XID_Start}_])"),
                       QStringLiteral("[") + regexCharacters(start, alphabet) + QStringLiteral("_]"));
        script.replace(QStringLiteral(R"(\p{XID_Continue})"),
                       QStringLiteral("[") + regexCharacters(more, alphabet) + u']');
    } else {
        static const QRegularExpression symbol(QStringLiteral(R"([\p{S}\p{P}]+)"));
        auto characters = regexCharacters(symbol, alphabet);
        characters.replace(u'\\', QStringLiteral("\\\\"));
        script.replace(QStringLiteral(R"(\\p{S}|\\p{P})"), QStringLiteral("[") + characters + u']');
    }
    return script;
}

QString canonicalGrammar(const QString &language)
{
    static const QHash<QString, QString> aliases{
        {QStringLiteral("py"), QStringLiteral("python")}, {QStringLiteral("pyw"), QStringLiteral("python")},
        {QStringLiteral("ipython"), QStringLiteral("python")}, {QStringLiteral("gyp"), QStringLiteral("python")},
        {QStringLiteral("hs"), QStringLiteral("haskell")}, {QStringLiteral("js"), QStringLiteral("javascript")},
        {QStringLiteral("jsx"), QStringLiteral("javascript")}, {QStringLiteral("mjs"), QStringLiteral("javascript")},
        {QStringLiteral("cjs"), QStringLiteral("javascript")}, {QStringLiteral("ts"), QStringLiteral("typescript")},
        {QStringLiteral("tsx"), QStringLiteral("typescript")}, {QStringLiteral("rs"), QStringLiteral("rust")},
        {QStringLiteral("sh"), QStringLiteral("bash")}, {QStringLiteral("zsh"), QStringLiteral("bash")},
        {QStringLiteral("ps1"), QStringLiteral("powershell")}, {QStringLiteral("pwsh"), QStringLiteral("powershell")},
        {QStringLiteral("yml"), QStringLiteral("yaml")}, {QStringLiteral("toml"), QStringLiteral("ini")},
        {QStringLiteral("html"), QStringLiteral("xml")}, {QStringLiteral("htm"), QStringLiteral("xml")},
        {QStringLiteral("svg"), QStringLiteral("xml")}, {QStringLiteral("h"), QStringLiteral("c")},
        {QStringLiteral("hpp"), QStringLiteral("cpp")}, {QStringLiteral("cxx"), QStringLiteral("cpp")},
        {"pyi", "python"}, {"cc", "cpp"}, {"hh", "cpp"}, {"hxx", "cpp"}, {"ipp", "cpp"},
        {"cs", "csharp"}, {"vb", "vbnet"}, {"fs", "fsharp"}, {"fsx", "fsharp"},
        {"kt", "kotlin"}, {"kts", "kotlin"}, {"gradle", "groovy"},
        {"m", "objectivec"}, {"mm", "objectivec"}, {"phtml", "php"},
        {"rb", "ruby"}, {"pl", "perl"}, {"pm", "perl"}, {"jl", "julia"},
        {"ex", "elixir"}, {"exs", "elixir"}, {"erl", "erlang"}, {"hrl", "erlang"},
        {"clj", "clojure"}, {"cljs", "clojure"}, {"scm", "scheme"}, {"vhd", "vhdl"},
        {"asm", "x86asm"}, {"s", "x86asm"}, {"sv", "verilog"}, {"v", "verilog"},
        {"gql", "graphql"}, {"proto", "protobuf"}, {"mk", "makefile"},
        {"vue", "xml"}, {"svelte", "xml"}, {"xsl", "xml"}, {"xslt", "xml"},
        {"psm1", "powershell"}, {"psd1", "powershell"}, {"bat", "dos"}, {"cmd", "dos"},
        {"fish", "bash"}, {"jsonc", "json"}, {"jsonl", "json"}, {"sol", "solidity"},
    };
    return aliases.value(language, language);
}

SyntaxRole syntaxRole(const QString &classes, SyntaxRole fallback)
{
    const auto tag = classes.section(u' ', 0, 0);
    if (tag == QStringLiteral("hljs-keyword") || tag == QStringLiteral("hljs-literal") ||
        tag == QStringLiteral("hljs-type") || tag == QStringLiteral("hljs-built_in"))
        return SyntaxRole::Keyword;
    if (tag == QStringLiteral("hljs-string") || tag == QStringLiteral("hljs-regexp") ||
        tag == QStringLiteral("hljs-template-variable") || tag == QStringLiteral("hljs-meta-string"))
        return SyntaxRole::String;
    if (tag == QStringLiteral("hljs-number") || tag == QStringLiteral("hljs-symbol"))
        return SyntaxRole::Number;
    if (tag == QStringLiteral("hljs-comment") || tag == QStringLiteral("hljs-quote"))
        return SyntaxRole::Comment;
    if (tag == QStringLiteral("hljs-title") || tag == QStringLiteral("hljs-name") ||
        tag == QStringLiteral("hljs-selector-tag") || tag == QStringLiteral("hljs-attr") ||
        tag == QStringLiteral("hljs-attribute") || tag == QStringLiteral("hljs-meta"))
        return SyntaxRole::Name;
    if (tag == QStringLiteral("hljs-subst"))
        return SyntaxRole::Plain;
    return fallback;
}

class GrammarRuntime final {
public:
    GrammarRuntime()
    {
        initializeSourceSyntax();
        engine_.installExtensions(QJSEngine::ConsoleExtension);
        // Qt 6.8 leaves the null-prototype object-literal marker as an enumerable own property.
        auto restoreFreeze = engine_.evaluate(QStringLiteral(
            "(function () { var freeze = Object.freeze; Object.freeze = function (value) {"
            "if (value !== null && typeof value === 'object') {"
            "var prototype = Object.getOwnPropertyDescriptor(value, '__proto__');"
            "if (prototype && prototype.value === null && prototype.configurable) {"
            "delete value.__proto__; Object.setPrototypeOf(value, null); } }"
            "return freeze(value); }; return function () { Object.freeze = freeze; }; })();"));
        const bool loaded = evaluate(QStringLiteral(":/openit/syntax/highlight.min.js"));
        if (restoreFreeze.isCallable())
            restoreFreeze.call();
        if (!loaded)
            return;
        hasLanguage_ = engine_.evaluate(QStringLiteral(
            "(function (lang) { var grammar = hljs.getLanguage(lang);"
            "return !!grammar && (lang === 'plaintext' || grammar.name !== 'Plain text'); })"));
        highlight_ = engine_.evaluate(QStringLiteral(
            "(function (source, lang) { return hljs.highlight(source, {language: lang, ignoreIllegals: true}).value; })"));
    }

    QList<QList<SyntaxSpan>> spans(const QString &source, const QString &language)
    {
        if (!highlight_.isCallable() || !hasLanguage_.isCallable())
            return {};
        static const QRegularExpression slug(QStringLiteral(R"(^[a-z0-9][a-z0-9-]*$)"));
        const auto canonical = canonicalGrammar(language);
        if (!slug.match(canonical).hasMatch())
            return {};
        if (!loadGrammar(canonical, source))
            return {};
        const auto result = highlight_.call({source, canonical});
        if (result.isError() || !result.isString())
            return {};
        auto colored = readSpans(source, result.toString());
        static const QSet<QString> xmlTemplates{QStringLiteral("dust"), QStringLiteral("erb"),
            QStringLiteral("handlebars"), QStringLiteral("mojolicious"), QStringLiteral("parser3"),
            QStringLiteral("php-template"), QStringLiteral("twig"), QStringLiteral("vbscript-html")};
        // Qt can lose plain source segments in nested XML-template grammar output.
        // Recompute the same content with the bundled XML grammar in that case.
        if (colored.isEmpty() && xmlTemplates.contains(canonical))
            return spans(source, QStringLiteral("xml"));
        return colored;
    }

private:
    static QList<QList<SyntaxSpan>> readSpans(const QString &source, const QString &markup)
    {
        QXmlStreamReader tokens(QStringLiteral("<document>") + markup + QStringLiteral("</document>"));
        QList<SyntaxRole> stack{SyntaxRole::Plain};
        QList<QList<SyntaxSpan>> lines{QList<SyntaxSpan>()};
        qsizetype position = 0;
        int column = 0;
        while (!tokens.atEnd()) {
            tokens.readNext();
            if (tokens.isStartElement() && tokens.name() == u"span") {
                stack.append(syntaxRole(tokens.attributes().value(u"class").toString(), stack.back()));
            } else if (tokens.isEndElement() && tokens.name() == u"span") {
                stack.removeLast();
            } else if (tokens.isCharacters()) {
                const auto decoded = tokens.text();
                if (QStringView(source).mid(position, decoded.size()) != decoded)
                    return {};
                position += decoded.size();
                qsizetype offset = 0;
                while (offset < decoded.size()) {
                    const auto end = decoded.indexOf(u'\n', offset);
                    const int length = int((end < 0 ? decoded.size() : end) - offset);
                    if (length && stack.back() != SyntaxRole::Plain)
                        lines.last().append({column, length, stack.back()});
                    column += length;
                    offset += length;
                    if (end >= 0) {
                        lines.append(QList<SyntaxSpan>());
                        column = 0;
                        ++offset;
                    }
                }
            }
        }
        return !tokens.hasError() && position == source.size() ? lines : QList<QList<SyntaxSpan>>();
    }

    bool loadGrammar(const QString &canonical, const QString &source)
    {
        const QString path = QStringLiteral(":/openit/syntax/langs/") + canonical + QStringLiteral(".min.js");
        if (canonical == QStringLiteral("python") || canonical == QStringLiteral("haskell")) {
            const auto alphabet = sourceAlphabet(source);
            if (alphabets_.value(canonical) == alphabet)
                return true;
            QFile asset(path);
            if (!asset.open(QIODevice::ReadOnly))
                return false;
            const QString script = portableGrammar(QString::fromUtf8(asset.readAll()), canonical, alphabet);
            if (engine_.evaluate(script, path).isError() || !hasLanguage_.call({canonical}).toBool())
                return false;
            alphabets_.insert(canonical, alphabet);
            return true;
        }
        if (hasLanguage_.call({canonical}).toBool())
            return true;
        if (!unavailable_.contains(canonical) && evaluate(path) && hasLanguage_.call({canonical}).toBool())
            return true;
        unavailable_.insert(canonical);
        return false;
    }

    bool evaluate(const QString &path)
    {
        QFile asset(path);
        return asset.open(QIODevice::ReadOnly) && !engine_.evaluate(QString::fromUtf8(asset.readAll()), path).isError();
    }

    QJSEngine engine_;
    QJSValue hasLanguage_, highlight_;
    QSet<QString> unavailable_;
    QHash<QString, QString> alphabets_;
};

std::shared_ptr<GrammarRuntime> runtime()
{
    static std::weak_ptr<GrammarRuntime> shared;
    auto engine = shared.lock();
    if (!engine) {
        engine = std::make_shared<GrammarRuntime>();
        shared = engine;
    }
    return engine;
}

#endif

} // namespace

class SourcePreview::CodeView final : public QPlainTextEdit {
public:
    explicit CodeView(QTextDocument *document, QWidget *parent)
        : QPlainTextEdit(parent), gutter_(new Gutter(this))
    {
        setDocument(document);
        setFont(openitFixedFont());
        setTabStopDistance(4 * fontMetrics().horizontalAdvance(u' '));
        setReadOnly(true);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        setLayoutDirection(Qt::LeftToRight);
        setAccessibleName(tr("Source preview"));
        gutter_->setAccessibleName(tr("Source line numbers and folds"));
        gutter_->setToolTip(tr("Click a fold arrow to collapse or expand the block."));
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, gutter_, [this](const QRect &, int dy) {
            if (dy)
                gutter_->scroll(0, dy);
            gutter_->update();
        });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateCurrentLine(); });
        auto *fold = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+[")), this);
        fold->setContext(Qt::WidgetShortcut);
        connect(fold, &QShortcut::activated, this, [this] { toggleFold(textCursor().blockNumber()); });
        updateGutter();
    }

    void setLanguage(const QString &language, bool sourceChanged)
    {
        if (sourceChanged || language_ != language) {
            unfold();
            language_ = language;
            ranges_ = foldableRanges(document(), language);
            indentUnit_ = indentationUnit(document());
        }
        updateCurrentLine();
        gutter_->update();
    }

    void unfold()
    {
        if (folded_.isEmpty())
            return;
        folded_.clear();
        applyFolds();
    }

private:
    class Gutter final : public QWidget {
    public:
        explicit Gutter(CodeView *editor) : QWidget(editor), editor_(editor) {}

    protected:
        void paintEvent(QPaintEvent *event) override { editor_->paintGutter(event->rect()); }
        void mousePressEvent(QMouseEvent *event) override
        {
            if (event->button() == Qt::LeftButton) {
                const int line = editor_->cursorForPosition(QPoint(0, qRound(event->position().y()))).blockNumber();
                if (editor_->ranges_.contains(line))
                    editor_->toggleFold(line);
            }
        }

    private:
        CodeView *editor_;
    };

    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        const auto bounds = contentsRect();
        gutter_->setGeometry(bounds.x(), bounds.y(), marginWidth(), bounds.height());
    }

    void paintEvent(QPaintEvent *event) override
    {
        QPlainTextEdit::paintEvent(event);
        QPainter painter(viewport());
        QColor guide = palette().color(QPalette::Text);
        guide.setAlpha(43);
        painter.setPen(guide);
        const qreal unit = fontMetrics().horizontalAdvance(u' ');
        for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
            const auto y = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
            if (y > event->rect().bottom())
                break;
            if (!block.isVisible())
                continue;
            const auto height = qRound(blockBoundingRect(block).height());
            const int spaces = indentation(block.text());
            for (int indent = indentUnit_; indent <= spaces; indent += indentUnit_) {
                const int x = qRound(contentOffset().x() + document()->documentMargin() + (indent - 0.5) * unit);
                painter.drawLine(x, y, x, y + height);
            }
        }
    }

    int marginWidth() const
    {
        return 27 + fontMetrics().horizontalAdvance(u'9') * int(QString::number(blockCount()).size());
    }

    void updateGutter()
    {
        setViewportMargins(marginWidth(), 0, 0, 0);
        const auto area = contentsRect();
        gutter_->setGeometry(area.left(), area.top(), marginWidth(), area.height());
    }

    void paintGutter(const QRect &dirty)
    {
        QPainter painter(gutter_);
        painter.fillRect(dirty, palette().color(QPalette::AlternateBase));
        QColor label = palette().color(QPalette::Text);
        label.setAlpha(160);
        painter.setPen(label);
        for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
            const int y = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
            if (y > dirty.bottom())
                break;
            if (!block.isVisible())
                continue;
            const int height = qRound(blockBoundingRect(block).height());
            const int line = block.blockNumber();
            if (ranges_.contains(line)) {
                painter.drawText(QRect(3, y, 14, height), Qt::AlignCenter,
                                 folded_.contains(line) ? QStringLiteral("▸") : QStringLiteral("▾"));
            }
            painter.drawText(QRect(18, y, gutter_->width() - 24, height),
                             Qt::AlignRight | Qt::AlignVCenter, QString::number(line + 1));
        }
    }

    void updateCurrentLine()
    {
        QTextEdit::ExtraSelection current;
        current.cursor = textCursor();
        current.cursor.clearSelection();
        QColor color = palette().color(QPalette::Highlight);
        color.setAlpha(48);
        current.format.setBackground(color);
        current.format.setProperty(QTextFormat::FullWidthSelection, true);
        setExtraSelections({current});
    }

    void toggleFold(int first)
    {
        if (!ranges_.contains(first))
            return;
        if (!folded_.remove(first)) {
            folded_.insert(first);
            const int caret = textCursor().blockNumber();
            if (caret > first && caret <= ranges_.value(first))
                setTextCursor(QTextCursor(document()->findBlockByNumber(first)));
        }
        applyFolds();
    }

    void applyFolds()
    {
        int hiddenUntil = -1;
        for (auto block = document()->begin(); block.isValid(); block = block.next()) {
            const int number = block.blockNumber();
            const bool hidden = number <= hiddenUntil;
            block.setVisible(!hidden);
            block.setLineCount(hidden ? 0 : qMax(1, block.layout()->lineCount()));
            if (folded_.contains(number))
                hiddenUntil = qMax(hiddenUntil, ranges_.value(number));
        }
        document()->markContentsDirty(0, document()->characterCount());
        gutter_->update();
        viewport()->update();
    }

    Gutter *gutter_;
    QString language_;
    QMap<int, int> ranges_;
    QSet<int> folded_;
    int indentUnit_ = 4;
};

class SourcePreview::Highlighter final : public QSyntaxHighlighter {
public:
    Highlighter(QTextDocument *document, QObject *parent) : QSyntaxHighlighter(parent)
    {
        setDocument(document);
    }

    void update(const QString &language, const QPalette &palette)
    {
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
        const bool cacheable = !language.isEmpty() && language != QStringLiteral("plaintext") &&
            document()->characterCount() <= 220000 && document()->blockCount() <= 5000;
        const auto text = cacheable ? document()->toPlainText() : QString();
        if (text != grammarSource_ || language != language_) {
            grammarSource_ = text;
            grammarSpans_.clear();
            if (cacheable) {
                if (!engine_)
                    engine_ = runtime();
                grammarSpans_ = engine_->spans(text, language);
            }
        }
#endif
        language_ = language;
        setColors(darkPalette(palette));
        rehighlightSource();
    }

    void updatePalette(const QPalette &palette)
    {
        const bool dark = darkPalette(palette);
        if (dark == dark_ || language_.isEmpty() || language_ == QStringLiteral("plaintext"))
            return;
        setColors(dark);
        rehighlightSource();
    }

    bool usesBundledSyntax() const
    {
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
        return !grammarSpans_.isEmpty();
#else
        return false;
#endif
    }

private:
    static bool darkPalette(const QPalette &palette)
    {
        return palette.color(QPalette::Base).lightness() < 128;
    }

    void setColors(bool dark)
    {
        dark_ = dark;
        keyword_.setForeground(QColor(dark ? QStringLiteral("#FFC2E2") : QStringLiteral("#852758")));
        keyword_.setFontWeight(QFont::DemiBold);
        string_.setForeground(QColor(dark ? QStringLiteral("#B3EE84") : QStringLiteral("#267046")));
        number_.setForeground(QColor(dark ? QStringLiteral("#8DDFE5") : QStringLiteral("#067079")));
        comment_.setForeground(QColor(dark ? QStringLiteral("#9CB6AB") : QStringLiteral("#68796F")));
        comment_.setFontItalic(true);
        name_.setForeground(QColor(dark ? QStringLiteral("#EDD890") : QStringLiteral("#845718")));
    }

    void rehighlightSource()
    {
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
        applyingGrammar_ = true;
#endif
        rehighlight();
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
        applyingGrammar_ = false;
#endif
    }

protected:
    void highlightBlock(const QString &text) override
    {
        if (language_.isEmpty() || language_ == QStringLiteral("plaintext") || text.size() > 20000)
            return;
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
        const int row = currentBlock().blockNumber();
        if (applyingGrammar_ && row >= 0 && row < grammarSpans_.size()) {
            for (const auto &span : grammarSpans_.at(row)) {
                switch (span.role) {
                case SyntaxRole::Keyword: setFormat(span.start, span.length, keyword_); break;
                case SyntaxRole::String: setFormat(span.start, span.length, string_); break;
                case SyntaxRole::Number: setFormat(span.start, span.length, number_); break;
                case SyntaxRole::Comment: setFormat(span.start, span.length, comment_); break;
                case SyntaxRole::Name: setFormat(span.start, span.length, name_); break;
                default: break;
                }
            }
            return;
        }
#endif

        const bool hashComments = indentationLanguage(language_) ||
            QStringList{QStringLiteral("sh"), QStringLiteral("bash"), QStringLiteral("ps1"),
                        QStringLiteral("powershell"), QStringLiteral("toml"), QStringLiteral("ini"),
                        QStringLiteral("rb"), QStringLiteral("ruby")}.contains(language_);
        const bool ini = language_ == QStringLiteral("ini");
        const bool json = language_ == QStringLiteral("json");
        const bool xml = markupLanguage(language_);
        static const QRegularExpression sourceToken(QStringLiteral(
            R"rx(/\*|//|<!--|[#;]|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|`(?:\\.|[^`\\])*`|\b(?:0x[0-9a-fA-F]+|\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)\b|\b[A-Za-z_$][\w$]*\b)rx"));
        static const QRegularExpression builtin(QStringLiteral(
            R"(^(?:as|async|await|and|bool|break|case|catch|char|class|const|continue|def|del|do|elif|else|enum|except|export|extends|false|False|final|finally|fn|for|from|func|function|if|import|in|int|interface|let|match|mod|mut|new|None|not|null|or|package|pass|private|public|return|self|static|struct|super|switch|this|throw|trait|True|true|try|type|undefined|use|var|void|while|with|yield)$)"));

        const auto closeComment = [&](qsizetype start, const QString &closing, int state) {
            const auto end = text.indexOf(closing, start);
            if (end < 0) {
                setFormat(int(start), int(text.size() - start), comment_);
                setCurrentBlockState(state);
                return text.size();
            }
            return end + closing.size();
        };
        qsizetype start = 0;
        setCurrentBlockState(0);
        if (previousBlockState() == 1 || previousBlockState() == 2) {
            start = closeComment(0, previousBlockState() == 1 ? QStringLiteral("*/") : QStringLiteral("-->"),
                                 previousBlockState());
            setFormat(0, int(start), comment_);
            if (currentBlockState() > 0)
                return;
        }
        while (start < text.size()) {
            const auto token = sourceToken.match(text, start);
            if (!token.hasMatch())
                break;
            const auto word = token.capturedView();
            const int begin = int(token.capturedStart());
            const int length = int(token.capturedLength());
            start = token.capturedEnd();
            if ((word == u"//" && !hashComments && !json && !xml) ||
                (word == u"#" && hashComments) || (word == u";" && ini)) {
                setFormat(begin, int(text.size()) - begin, comment_);
                break;
            }
            if ((word == u"/*" && !hashComments && !json && !xml) || (word == u"<!--" && xml)) {
                const int kind = word == u"/*" ? 1 : 2;
                start = closeComment(start, kind == 1 ? QStringLiteral("*/") : QStringLiteral("-->"), kind);
                setFormat(begin, int(start) - begin, comment_);
                continue;
            }
            if (word.front() == u'"' || word.front() == u'\'' || word.front() == u'`') {
                const bool key = json && QStringView(text).mid(start).trimmed().startsWith(u':');
                setFormat(begin, length, key ? name_ : string_);
            } else if (word.front().isDigit()) {
                setFormat(begin, length, number_);
            } else if (builtin.matchView(word).hasMatch()) {
                setFormat(begin, length, keyword_);
            } else if ((xml && begin > 0 && (text.at(begin - 1) == u'<' || text.at(begin - 1) == u'/')) ||
                (ini && QStringView(text).mid(start).trimmed().startsWith(u'='))) {
                setFormat(begin, length, name_);
            }
        }
    }

private:
    QString language_;
    QTextCharFormat keyword_, string_, number_, comment_, name_;
    bool dark_ = false;
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
    std::shared_ptr<GrammarRuntime> engine_;
    QList<QList<SyntaxSpan>> grammarSpans_;
    QString grammarSource_;
    bool applyingGrammar_ = false;
#endif
};

SourcePreview::SourcePreview(QPlainTextEdit *sourceEditor, QWidget *parent)
    : QWidget(parent), source_(sourceEditor), code_(new CodeView(sourceEditor->document(), this)),
      highlighter_(new Highlighter(sourceEditor->document(), this)), path_(new QLabel(this)),
      status_(new QLabel(this)), tree_(new QTreeWidget(this)), view_(new QStackedWidget(this)),
      structure_(new QToolButton(this)), refreshTimer_(new QTimer(this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(10, 4, 10, 4);
    layout->addLayout(bar);
    bar->addWidget(path_, 1);
    path_->setAccessibleName(tr("Selected configuration path"));
    path_->setTextFormat(Qt::PlainText);
    path_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    structure_->setText(tr("Structure"));
    structure_->setCheckable(true);
    structure_->setChecked(true);
    structure_->setToolTip(tr("Switch between structured values and source code"));
    structure_->hide();
    bar->addWidget(structure_);
    status_->setContentsMargins(10, 4, 10, 4);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->hide();

    tree_->setAccessibleName(tr("Configuration structure"));
    tree_->setHeaderLabels({tr("Key"), tr("Value")});
    tree_->setAlternatingRowColors(true);
    tree_->setUniformRowHeights(true);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree_->header()->resizeSection(0, 190);
    tree_->setItemDelegate(new TreeValueDelegate(tree_));
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->addWidget(code_);
    view_->addWidget(tree_);
    layout->addWidget(view_, 1);
    layout->addWidget(status_);

    connect(structure_, &QToolButton::toggled, this, &SourcePreview::updateVisiblePage);
    connect(tree_, &QTreeWidget::itemChanged, this, &SourcePreview::changeValue);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        navigateTo(item);
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int column) {
        const auto kind = Kind(item->data(0, Type).toInt());
        if (column == 1 && (kind == Kind::Object || kind == Kind::Array))
            editRawJson(item);
    });
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &position) {
        auto *item = tree_->itemAt(position);
        if (!item || !editingEnabled_ || effectiveFormat_ != QStringLiteral("json"))
            return;
        QMenu menu;
        const QPointer<SourcePreview> guard(this);
        auto *edit = menu.addAction(tr("Edit JSON value…"));
        QPersistentModelIndex target(tree_->indexAt(position));
        if (menu.exec(tree_->viewport()->mapToGlobal(position)) == edit && guard && target.isValid()) {
            const auto stable = tree_->itemAt(tree_->visualRect(target).center());
            if (stable)
                editRawJson(stable);
        }
    });
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(110);
    connect(refreshTimer_, &QTimer::timeout, this, &SourcePreview::refresh);
    code_->installEventFilter(this);
    source_->installEventFilter(this);
    connect(source_, &QPlainTextEdit::textChanged, this, [this] {
        if (source_ && source_->document()->revision() != sourceRevision_)
            refreshTimer_->start();
    });
}

SourcePreview::~SourcePreview()
{
    if (source_)
        code_->unfold();
}

void SourcePreview::setFileType(const QString &suffix)
{
    suffix_ = suffix.trimmed().toLower();
    if (suffix_.startsWith(u'.'))
        suffix_.remove(0, 1);
    refresh();
}

void SourcePreview::setFormatOverride(const QString &format)
{
    formatOverride_ = format.trimmed().toLower();
    if (formatOverride_ == QStringLiteral("auto"))
        formatOverride_.clear();
    refresh();
}

void SourcePreview::setEditingEnabled(bool enabled)
{
    editingEnabled_ = enabled;
    code_->setReadOnly(!enabled);
    if (enabled)
        tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    else
        tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
}

void SourcePreview::setTabWidth(int spaces)
{
    code_->setTabStopDistance((spaces > 0 ? spaces : 4) * code_->fontMetrics().horizontalAdvance(u' '));
}

QString SourcePreview::effectiveFormat() const
{
    return effectiveFormat_;
}

QStringList SourcePreview::availableSyntaxLanguages()
{
#ifdef OPENIT_SOURCE_HIGHLIGHT_JS
    initializeSourceSyntax();
    auto files = QDir(QStringLiteral(":/openit/syntax/langs")).entryList({QStringLiteral("*.min.js")}, QDir::Files);
    for (auto &file : files)
        file.chop(7);
    return files;
#else
    return {};
#endif
}

bool SourcePreview::usesBundledSyntax() const
{
    return highlighter_->usesBundledSyntax();
}

void SourcePreview::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        updateSyntaxPalette();
}

bool SourcePreview::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Show && (watched == code_ || watched == source_.data()))
        updateSyntaxPalette();
    return QWidget::eventFilter(watched, event);
}

void SourcePreview::updateSyntaxPalette()
{
    // Both editors share syntax formats. A queued edit refresh will apply the current palette
    // with the new syntax ranges, even if neither editor is visible when it runs.
    if (highlighter_ && refreshTimer_ && source_ && !refreshTimer_->isActive()
        && (source_->isVisible() || code_->isVisible()))
        highlighter_->updatePalette(palette());
}

void SourcePreview::refresh()
{
    if (!source_)
        return;
    refreshTimer_->stop();
    const auto text = source_->toPlainText();
    const bool sourceChanged = sourceSnapshot_ != text || sourceRevision_ < 0;
    sourceSnapshot_ = text;

    QString format = formatOverride_.isEmpty() ? suffix_ : formatOverride_;
    const bool automatic = formatOverride_.isEmpty();
    const bool rawSource = format == QStringLiteral("source") || format == QStringLiteral("code");
    if (rawSource)
        format = suffix_;
    const bool forcedIni = format == QStringLiteral("ini");
    const bool flatConfig = QStringList{QStringLiteral("conf"), QStringLiteral("cfg"),
                                        QStringLiteral("cnf"), QStringLiteral("properties")}.contains(suffix_);
    QList<ConfigNode> roots;
    const QStringView trimmed = QStringView(text).trimmed();
    if (!rawSource && (format == QStringLiteral("json") || (automatic && !forcedIni &&
        (trimmed.startsWith(u'{') || trimmed.startsWith(u'['))))) {
        ConfigNode root;
        if (JsonRanges(text).parse(root)) {
            format = QStringLiteral("json");
            roots.append(std::move(root));
        }
    }
    if (!rawSource && roots.isEmpty() && (forcedIni || (automatic && format != QStringLiteral("json") &&
        (flatConfig || trimmed.startsWith(u'[') || trimmed.startsWith(u';') || trimmed.startsWith(u'#'))))) {
        roots = iniRanges(text, flatConfig, forcedIni);
        if (!roots.isEmpty())
            format = QStringLiteral("ini");
    }
    if (format.isEmpty() || format == QStringLiteral("source") || format == QStringLiteral("code") ||
        format == QStringLiteral("txt"))
        format = QStringLiteral("plaintext");
    const bool formatChangedNow = effectiveFormat_ != format;
    effectiveFormat_ = format;
    code_->setLanguage(format, sourceChanged);
    highlighter_->update(format, palette());

    const QString selectionPath = tree_->currentItem()
        ? tree_->currentItem()->data(0, Path).toString() : QString();
    QSet<QString> openPaths;
    for (QTreeWidgetItemIterator iterator(tree_); *iterator; ++iterator) {
        if ((*iterator)->isExpanded())
            openPaths.insert((*iterator)->data(0, Path).toString());
    }
    const bool newStructure = tree_->topLevelItemCount() == 0 || formatChangedNow;
    {
        const QSignalBlocker block(tree_);
        tree_->clear();
        for (const auto &root : roots)
            addTreeItem(tree_, nullptr, root);
        for (QTreeWidgetItemIterator iterator(tree_); *iterator; ++iterator) {
            auto *item = *iterator;
            const auto path = item->data(0, Path).toString();
            if (openPaths.contains(path) || (newStructure && !item->parent()))
                item->setExpanded(true);
            if (!selectionPath.isEmpty() && selectionPath == path)
                tree_->setCurrentItem(item);
        }
    }
    hasStructure_ = !roots.isEmpty();
    structure_->setVisible(hasStructure_);
    status_->setVisible(!rawSource && !hasStructure_ && format == QStringLiteral("json"));
    status_->setText(tr("A JSON structure is available when the document contains valid JSON within the preview limit."));
    updateVisiblePage();
    sourceRevision_ = source_->document()->revision();
    refreshTimer_->stop();
    if (formatChangedNow)
        emit formatChanged();
}

void SourcePreview::updateVisiblePage()
{
    const bool structured = hasStructure_ && structure_->isChecked();
    view_->setCurrentWidget(structured ? static_cast<QWidget *>(tree_) : static_cast<QWidget *>(code_));
    if (structured) {
        path_->setText(tree_->currentItem() ? tree_->currentItem()->data(0, Path).toString()
                                           : effectiveFormat_.toUpper());
    } else {
        path_->setText(effectiveFormat_ == QStringLiteral("plaintext") ? tr("Source") : effectiveFormat_.toUpper());
    }
}

void SourcePreview::navigateTo(QTreeWidgetItem *item)
{
    updateVisiblePage();
    if (!source_ || !item || (source_->document()->revision() != sourceRevision_ &&
                             source_->toPlainText() != sourceSnapshot_))
        return;
    code_->unfold();
    auto cursor = source_->textCursor();
    cursor.setPosition(item->data(0, Position).toInt());
    source_->setTextCursor(cursor);
    source_->centerCursor();
    code_->setTextCursor(cursor);
    code_->centerCursor();
}

void SourcePreview::changeValue(QTreeWidgetItem *item, int column)
{
    if (!item || column != 1)
        return;
    const auto previous = item->data(1, Original).toString();
    const auto next = item->text(1);
    if (previous == next)
        return;
    const auto kind = Kind(item->data(0, Type).toInt());
    const auto restore = [&] {
        const QSignalBlocker block(tree_);
        item->setText(1, previous);
    };
    if (!editingEnabled_ || !editable(kind) || !source_ ||
        (source_->document()->revision() != sourceRevision_ && source_->toPlainText() != sourceSnapshot_)) {
        restore();
        return;
    }
    QString replacement = next;
    if (kind == Kind::String) {
        replacement = quotedJson(next);
    } else if (kind != Kind::Ini) {
        replacement = next.trimmed();
        if (jsonValue(replacement).isUndefined()) {
            restore();
            status_->setText(tr("Enter a valid JSON value."));
            status_->show();
            return;
        }
    }
    replaceRange(item->data(0, Position).toInt(), item->data(0, Length).toInt(), replacement);
}

void SourcePreview::editRawJson(QTreeWidgetItem *item)
{
    if (!editingEnabled_ || !source_ || !item || effectiveFormat_ != QStringLiteral("json") ||
        source_->toPlainText() != sourceSnapshot_)
        return;
    const int position = item->data(0, Position).toInt();
    const int length = item->data(0, Length).toInt();
    const QString snapshot = sourceSnapshot_;
    const QString currentValue = snapshot.mid(position, length);
    const QPointer<SourcePreview> guard(this);
    bool accepted = false;
    const QString replacement = QInputDialog::getMultiLineText(this, tr("Edit JSON value"),
        tr("JSON value"), currentValue, &accepted);
    if (!guard || !accepted || replacement == currentValue)
        return;
    if (!source_ || source_->toPlainText() != snapshot || jsonValue(replacement).isUndefined()) {
        status_->setText(tr("The source changed or the replacement is invalid JSON."));
        status_->show();
        return;
    }
    replaceRange(position, length, replacement);
}

void SourcePreview::replaceRange(int position, int length, const QString &replacement)
{
    QTextCursor cursor(source_->document());
    cursor.beginEditBlock();
    cursor.setPosition(position);
    cursor.setPosition(position + length, QTextCursor::KeepAnchor);
    cursor.insertText(replacement);
    cursor.endEditBlock();
    code_->setTextCursor(cursor);
    source_->setTextCursor(cursor);
}

bool SourcePreview::find(const QString &term, bool backwards)
{
    if (term.isEmpty())
        return false;
    if (view_->currentWidget() == tree_) {
        QList<QTreeWidgetItem *> matching;
        for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
            auto *item = *it;
            if (item->text(0).contains(term, Qt::CaseInsensitive) ||
                item->text(1).contains(term, Qt::CaseInsensitive) ||
                item->data(0, Path).toString().contains(term, Qt::CaseInsensitive))
                matching.append(item);
        }
        if (matching.isEmpty())
            return false;
        const auto active = matching.indexOf(tree_->currentItem());
        const auto next = active < 0 ? (backwards ? matching.size() - 1 : 0) :
            (active + (backwards ? -1 : 1) + matching.size()) % matching.size();
        auto *item = matching.at(next);
        for (auto *parent = item->parent(); parent; parent = parent->parent())
            parent->setExpanded(true);
        tree_->setCurrentItem(item);
        tree_->scrollToItem(item);
        return true;
    }

    const auto current = code_->textCursor();
    const auto flags = backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    code_->unfold();
    if (code_->find(term, flags))
        return true;
    code_->moveCursor(backwards ? QTextCursor::End : QTextCursor::Start);
    if (code_->find(term, flags))
        return true;
    code_->setTextCursor(current);
    return false;
}

void SourcePreview::clearFind()
{
    auto cursor = code_->textCursor();
    cursor.clearSelection();
    code_->setTextCursor(cursor);
    tree_->clearSelection();
}
