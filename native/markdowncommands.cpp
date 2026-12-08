#include "markdowncommands.h"
#include "document.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>
#include <QTimer>
#include <QUrl>
#include <optional>

namespace {
struct LineRange {
    int first = -1;
    int last = -1;
};

struct Row {
    QStringList cells;
    qsizetype insertion = 0;
    bool trailingPipe = false;
};

struct Table {
    LineRange lines;
    QList<Row> rows;
};

QString sourceText(const QPlainTextEdit *source)
{
    return source->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

LineRange fenceAt(const QStringList &lines, int target)
{
    static const QRegularExpression fence(QStringLiteral(R"(^ {0,3}([\x60~])\1{2,})"));
    int opening = -1;
    qsizetype length = 0;
    QChar delimiter;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto match = fence.match(lines.at(i));
        if (!match.hasMatch())
            continue;
        const auto marker = lines.at(i).at(match.capturedStart(1));
        const auto width = match.capturedEnd() - match.capturedStart(1);
        if (opening < 0) {
            if (i > target)
                break;
            opening = static_cast<int>(i);
            delimiter = marker;
            length = width;
        } else if (marker == delimiter && width >= length
                   && lines.at(i).mid(match.capturedEnd()).trimmed().isEmpty()) {
            if (target <= i)
                return {opening, static_cast<int>(i)};
            opening = -1;
        }
    }
    return opening >= 0 ? LineRange{opening, static_cast<int>(lines.size()) - 1} : LineRange();
}

Row parseRow(const QString &line)
{
    QList<qsizetype> cuts;
    qsizetype code = 0;
    for (qsizetype i = 0; i < line.size();) {
        if (line[i] == u'\\' && i + 1 < line.size()) {
            i += 2;
        } else if (line[i] == QChar(0x60)) {
            qsizetype width = 1;
            while (i + width < line.size() && line[i + width] == QChar(0x60))
                ++width;
            if (code == 0)
                code = width;
            else if (code == width)
                code = 0;
            i += width;
        } else {
            if (line[i] == u'|' && code == 0)
                cuts.append(i);
            ++i;
        }
    }
    if (code || cuts.isEmpty())
        return {};
    qsizetype first = 0;
    qsizetype last = line.size();
    while (first < last && line[first].isSpace())
        ++first;
    while (last > first && line[last - 1].isSpace())
        --last;
    if (first >= 4 || first == last || line[first] == u'>')
        return {};

    Row row;
    row.insertion = last;
    row.trailingPipe = cuts.last() == last - 1;
    qsizetype start = cuts.first() == first ? cuts.takeFirst() + 1 : first;
    for (const qsizetype cut : cuts) {
        row.cells.append(line.mid(start, cut - start));
        start = cut + 1;
    }
    if (!row.trailingPipe)
        row.cells.append(line.mid(start, last - start));
    return row;
}

bool rendersTable(const QStringList &lines, int rows, int columns)
{
    QTextDocument document;
    document.setMarkdown(lines.join(u'\n'), {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    const auto frames = document.rootFrame()->childFrames();
    if (frames.size() != 1)
        return false;
    const auto *table = qobject_cast<QTextTable *>(frames.first());
    return table && table->rows() == rows && table->columns() == columns;
}

std::optional<Table> tableAt(const QStringList &lines, int target)
{
    static const QRegularExpression rule(QStringLiteral(R"(^\s*:?-{3,}:?\s*$)"));
    if (fenceAt(lines, target).first >= 0 || parseRow(lines.at(target)).cells.isEmpty())
        return std::nullopt;
    int header = target;
    while (header > 0 && !parseRow(lines.at(header - 1)).cells.isEmpty())
        --header;
    if ((header > 0 && !lines.at(header - 1).trimmed().isEmpty()) || header + 1 >= lines.size())
        return std::nullopt;
    Table table{{header, header + 1}, {parseRow(lines.at(header)), parseRow(lines.at(header + 1))}};
    const auto columns = table.rows.first().cells.size();
    const auto &separator = table.rows.last().cells;
    if (separator.size() != columns)
        return std::nullopt;
    for (const auto &cell : separator) {
        if (!rule.match(cell).hasMatch())
            return std::nullopt;
    }
    while (table.lines.last + 1 < lines.size()) {
        const auto &line = lines.at(table.lines.last + 1);
        const Row row = parseRow(line);
        if (row.cells.isEmpty()) {
            if (line.trimmed().isEmpty())
                break;
            return std::nullopt;
        }
        if (row.cells.size() != columns)
            return std::nullopt;
        table.rows.append(row);
        ++table.lines.last;
    }
    if (target > table.lines.last
        || !rendersTable(lines.mid(header, table.rows.size()), static_cast<int>(table.rows.size()) - 1,
                         static_cast<int>(columns)))
        return std::nullopt;
    return table;
}

QString tableRow(int columns, const QString &cell = QString())
{
    QString row = QStringLiteral("|");
    for (int i = 0; i < columns; ++i)
        row += u' ' + cell + QStringLiteral(" |");
    return row;
}

QString tableText(int rows, int columns)
{
    const QString empty = tableRow(columns);
    QString result = empty + u'\n' + tableRow(columns, QStringLiteral("---"));
    for (int i = 1; i < rows; ++i)
        result += u'\n' + empty;
    return result;
}

bool dimensions(QWidget *parent, int &rows, int &columns)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Insert table"));
    auto *layout = new QFormLayout(&dialog);
    auto *rowInput = new QSpinBox(&dialog);
    auto *columnInput = new QSpinBox(&dialog);
    rowInput->setRange(1, 500);
    columnInput->setRange(1, 50);
    rowInput->setValue(rows);
    columnInput->setValue(columns);
    layout->addRow(QObject::tr("Rows including header"), rowInput);
    layout->addRow(QObject::tr("Columns"), columnInput);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    rows = rowInput->value();
    columns = columnInput->value();
    return true;
}

QString linkText(QWidget *parent, const QString &selected)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Insert link"));
    auto *layout = new QFormLayout(&dialog);
    auto *label = new QLineEdit(selected.simplified(), &dialog);
    auto *address = new QLineEdit(&dialog);
    layout->addRow(QObject::tr("Text"), label);
    layout->addRow(QObject::tr("Address"), address);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    address->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return {};
    const auto url = QUrl::fromEncoded(address->text().trimmed().toUtf8(), QUrl::StrictMode);
    const auto scheme = url.scheme().toLower();
    if (!url.isValid() || url.isEmpty() || (!url.isRelative() && scheme != "http" && scheme != "https" && scheme != "mailto"))
        return {};
    const QString encoded = QString::fromUtf8(url.toEncoded());
    QString title = label->text().simplified();
    if (title.isEmpty())
        title = encoded;
    title.replace(u'\\', QStringLiteral("\\\\")).replace(u'[', QStringLiteral("\\[")).replace(u']', QStringLiteral("\\]"));
    return QStringLiteral("[%1](<%2>)").arg(title, encoded);
}

bool startsBlock(const QString &line)
{
    static const QRegularExpression starts(QStringLiteral(R"(^ {0,3}(?:[#>]|[-+*][ \t]+|\d+[.)][ \t]+|[\x60~]{3,}))"));
    return line.trimmed().isEmpty() || starts.match(line).hasMatch() || !parseRow(line).cells.isEmpty();
}
}

MarkdownCommands::MarkdownCommands(QPlainTextEdit *source)
    : QObject(source), m_source(source)
{
    m_source->installEventFilter(this);
}

void MarkdownCommands::popup()
{
    popupAt(m_source->textCursor(), m_source->viewport()->mapToGlobal(m_source->cursorRect().bottomLeft()));
}

void MarkdownCommands::popupAfterSlash(const QPoint &globalPosition)
{
    auto slash = m_source->textCursor();
    if (slash.position() == 0 || slash.hasSelection())
        return;
    slash.setPosition(slash.position() - 1, QTextCursor::KeepAnchor);
    if (slash.selectedText() == "/")
        popupAt(slash, globalPosition, QApplication::focusWidget());
}

void MarkdownCommands::popupAt(QTextCursor cursor, const QPoint &globalPosition, QWidget *returnFocus)
{
    auto *menu = new QMenu(m_source);
    menu->setObjectName("markdownCommandMenu");
    const QPointer<QWidget> focus(returnFocus);
    const auto add = [this, menu, cursor, focus](const QString &title, Tool command) {
        menu->addAction(title, this, [this, command, cursor, focus] {
            insertAt(command, cursor);
            if (focus)
                focus->setFocus();
        });
    };
    add(tr("Table 2 × 2"), Tool::Table);
    add(tr("Custom table…"), Tool::CustomTable);
    add(tr("To-do checkbox"), Tool::Todo);
    add(tr("Code block"), Tool::Code);
    add(tr("Link…"), Tool::Link);
    add(tr("Inline code"), Tool::InlineCode);
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->popup(globalPosition);
    menu->setActiveAction(menu->actions().first());
}

void MarkdownCommands::insert(Tool tool)
{
    insertAt(tool, m_source->textCursor());
}

void MarkdownCommands::insertAt(Tool tool, QTextCursor cursor)
{
    if (m_source->isReadOnly())
        return;
    const int revision = m_source->document()->revision();
    QString insertion;
    int caret = 0;
    if (tool == Tool::Table || tool == Tool::CustomTable) {
        int rows = 2;
        int columns = 2;
        if (tool == Tool::CustomTable && !dimensions(m_source, rows, columns))
            return;
        insertion = tableText(rows, columns);
        caret = 2;
    } else if (tool == Tool::Todo) {
        insertion = QStringLiteral("- [ ] ");
        caret = static_cast<int>(insertion.size());
    } else if (tool == Tool::Code) {
        insertion = QString(3, QChar(0x60)) + QStringLiteral("\n\n") + QString(3, QChar(0x60));
        caret = 4;
    } else if (tool == Tool::InlineCode) {
        const bool placeholder = !cursor.hasSelection() || cursor.selectedText() == "/";
        const QString contents = placeholder ? QStringLiteral("code") : cursor.selectedText();
        insertion = markdownCodeSpan(contents);
        replace(cursor, insertion, placeholder ? 1 : int(insertion.size()));
        if (placeholder) {
            auto selected = m_source->textCursor();
            selected.setPosition(selected.position() + contents.size(), QTextCursor::KeepAnchor);
            m_source->setTextCursor(selected);
        }
        return;
    } else {
        insertion = linkText(m_source, cursor.selectedText() == "/" ? QString() : cursor.selectedText());
        if (insertion.isEmpty())
            return;
        caret = static_cast<int>(insertion.size());
    }
    if (revision != m_source->document()->revision())
        return;
    if (tool != Tool::Link) {
        const QString text = sourceText(m_source);
        const auto before = QStringView(text).first(cursor.selectionStart());
        const auto after = QStringView(text).sliced(cursor.selectionEnd());
        if (!before.isEmpty() && !before.endsWith(u"\n\n")) {
            const int padding = before.endsWith(u'\n') ? 1 : 2;
            insertion.prepend(QString(padding, u'\n'));
            caret += padding;
        }
        if (!after.isEmpty() && !after.startsWith(u"\n\n"))
            insertion.append(after.startsWith(u'\n') ? QStringLiteral("\n") : QStringLiteral("\n\n"));
    }
    replace(cursor, insertion, caret);
}

void MarkdownCommands::replace(QTextCursor cursor, const QString &text, int caretOffset)
{
    const int start = cursor.selectionStart();
    cursor.beginEditBlock();
    cursor.insertText(text);
    cursor.endEditBlock();
    cursor.setPosition(start + caretOffset);
    m_source->setTextCursor(cursor);
    m_source->setFocus();
}

void MarkdownCommands::addTableRow()
{
    if (m_source->isReadOnly())
        return;
    const auto lines = sourceText(m_source).split(u'\n');
    const auto table = tableAt(lines, m_source->textCursor().blockNumber());
    if (!table) {
        if (rejected)
            rejected(tr("Place the caret in a Markdown table with matching cell counts."));
        return;
    }
    const auto block = m_source->document()->findBlockByNumber(table->lines.last);
    QTextCursor cursor(block);
    cursor.movePosition(QTextCursor::EndOfBlock);
    replace(cursor, u'\n' + tableRow(static_cast<int>(table->rows.first().cells.size())), 3);
}

void MarkdownCommands::addTableColumn()
{
    if (m_source->isReadOnly())
        return;
    const auto lines = sourceText(m_source).split(u'\n');
    const auto table = tableAt(lines, m_source->textCursor().blockNumber());
    if (!table) {
        if (rejected)
            rejected(tr("Place the caret in a Markdown table with matching cell counts."));
        return;
    }

    QStringList suffixes;
    QStringList updated = lines.mid(table->lines.first, table->rows.size());
    for (qsizetype i = 0; i < table->rows.size(); ++i) {
        const auto &row = table->rows.at(i);
        QString suffix = row.trailingPipe ? QString() : QStringLiteral(" |");
        suffix += i == 1 ? QStringLiteral(" --- |") : QStringLiteral("  |");
        updated[i].insert(row.insertion, suffix);
        suffixes.append(suffix);
    }
    if (!rendersTable(updated, static_cast<int>(table->rows.size()) - 1,
                      static_cast<int>(table->rows.first().cells.size()) + 1)) {
        if (rejected)
            rejected(tr("Adding a column here would change the existing table structure."));
        return;
    }
    QTextCursor edit(m_source->document());
    edit.beginEditBlock();
    for (qsizetype i = table->rows.size(); i-- > 0;) {
        const auto block = m_source->document()->findBlockByNumber(table->lines.first + static_cast<int>(i));
        edit.setPosition(block.position() + static_cast<int>(table->rows.at(i).insertion));
        edit.insertText(suffixes.at(i));
    }
    edit.endEditBlock();
}

void MarkdownCommands::deleteBlock()
{
    if (m_source->isReadOnly())
        return;
    const auto text = sourceText(m_source);
    const auto lines = text.split(u'\n');
    const int target = m_source->textCursor().blockNumber();
    LineRange range = fenceAt(lines, target);
    if (range.first < 0) {
        if (const auto table = tableAt(lines, target)) {
            range = table->lines;
        } else {
            range = {target, target};
            if (!startsBlock(lines.at(target))) {
                while (range.first > 0 && !startsBlock(lines.at(range.first - 1)))
                    --range.first;
                while (range.last + 1 < lines.size() && !startsBlock(lines.at(range.last + 1)))
                    ++range.last;
            }
        }
    }
    const auto first = m_source->document()->findBlockByNumber(range.first);
    const auto after = m_source->document()->findBlockByNumber(range.last + 1);
    QTextCursor cursor(m_source->document());
    cursor.setPosition(first.position() - (!after.isValid() && first.position() > 0 ? 1 : 0));
    cursor.setPosition(after.isValid() ? after.position() : static_cast<int>(text.size()), QTextCursor::KeepAnchor);
    if (cursor.hasSelection())
        replace(cursor, {}, 0);
}

bool MarkdownCommands::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress && !m_source->isReadOnly()) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->text() == "/" && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            const auto cursor = m_source->textCursor();
            const auto prefix = cursor.block().text().left(cursor.positionInBlock());
            if (!cursor.hasSelection() && (prefix.isEmpty() || prefix.back().isSpace())
                && fenceAt(sourceText(m_source).split(u'\n'), cursor.blockNumber()).first < 0) {
                const int start = cursor.position();
                QTimer::singleShot(0, this, [this, start] {
                    QTextCursor slash = m_source->textCursor();
                    if (slash.position() == start + 1) {
                        slash.setPosition(start, QTextCursor::KeepAnchor);
                        if (slash.selectedText() == "/")
                            popupAt(slash, m_source->viewport()->mapToGlobal(m_source->cursorRect().bottomLeft()));
                    }
                });
            }
        }
    }
    return QObject::eventFilter(watched, event);
}
