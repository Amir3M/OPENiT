#include "previewediting.h"
#include "document.h"
#include "markdowneditor.h"

#include <QCoreApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <optional>

namespace {
struct Unit {
    qsizetype start;
    qsizetype end;
};

struct CodeSpan {
    qsizetype start, end, offset, length;
    int ticks;
};

struct Projection {
    QString visible;
    QList<Unit> units;
    QList<CodeSpan> code;
};

struct SourceLine {
    qsizetype position;
    QString text;
    QList<Unit> units;
    QList<CodeSpan> code;
};

constexpr QTextDocument::MarkdownFeatures markdownFeatures{QTextDocument::MarkdownDialectGitHub,
                                                            QTextDocument::MarkdownNoHTML};

QString sourceText(const QPlainTextEdit *source)
{
    return source->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

QStringView withoutTrailingSpace(QStringView text)
{
    qsizetype size = text.size();
    while (size > 0 && text[size - 1] == u' ')
        --size;
    return text.first(size);
}

bool escapedCharacter(QChar ch)
{
    const auto value = ch.unicode();
    return (value >= 33 && value <= 47) || (value >= 58 && value <= 64)
        || (value >= 91 && value <= 96) || (value >= 123 && value <= 126);
}

qsizetype findToken(QStringView source, QStringView token, qsizetype from)
{
    for (qsizetype start = source.indexOf(token, from); start >= 0; start = source.indexOf(token, start + 1)) {
        qsizetype previous = start;
        while (previous > 0 && source[previous - 1] == u'\\')
            --previous;
        if ((start - previous) % 2 == 0)
            return start;
    }
    return -1;
}

qsizetype endOfLink(QStringView source, qsizetype start, qsizetype end)
{
    int depth = 1;
    for (qsizetype i = start; i < end; ++i) {
        if (source[i] == u'\\')
            ++i;
        else if (source[i] == u'(')
            ++depth;
        else if (source[i] == u')' && --depth == 0)
            return i;
    }
    return -1;
}

bool project(QStringView source, qsizetype start, qsizetype end, Projection &result, int depth = 0)
{
    if (depth > 12)
        return false;
    const auto bounded = source.first(end);
    for (qsizetype i = start; i < end;) {
        const QChar character = source[i];
        if (character == u'\\' && i + 1 < end && escapedCharacter(source[i + 1])) {
            result.visible += source[i + 1];
            result.units.append({i, i + 2});
            i += 2;
            continue;
        }
        if (character == QChar(0x60)) {
            qsizetype begin = i;
            while (begin < end && source[begin] == character)
                ++begin;
            const auto width = begin - i;
            qsizetype close = begin;
            while ((close = bounded.indexOf(character, close)) >= 0) {
                qsizetype after = close + 1;
                while (after < end && source[after] == character)
                    ++after;
                if (after - close == width) {
                    qsizetype last = close;
                    if (source[begin] == u' ' && source[last - 1] == u' '
                        && !source.sliced(begin, last - begin).trimmed().isEmpty()) {
                        ++begin;
                        --last;
                    }
                    result.code.append({i, after, result.visible.size(), last - begin, int(width)});
                    result.visible += source.sliced(begin, last - begin);
                    for (auto n = begin; n < last; ++n)
                        result.units.append({n, n + 1});
                    i = after;
                    break;
                }
                close = after;
            }
            if (close >= 0)
                continue;
            while (i < begin) {
                result.visible += source[i];
                result.units.append({i, i + 1});
                ++i;
            }
            continue;
        }
        if (character == u'[' && (i == start || source[i - 1] != u'!')) {
            const auto bracket = findToken(bounded, u"](", i + 1);
            const auto close = bracket < 0 ? -1 : endOfLink(source, bracket + 2, end);
            if (close >= 0) {
                if (!project(source, i + 1, bracket, result, depth + 1))
                    return false;
                i = close + 1;
                continue;
            }
        }

        if (character == u'*' || character == u'_' || character == u'~') {
            qsizetype width = 1;
            while (i + width < end && source[i + width] == character && width < 3)
                ++width;
            if ((character != u'~' || width == 2) && i + width < end && !source[i + width].isSpace()) {
                const auto close = findToken(bounded, source.sliced(i, width), i + width + 1);
                if (close > i + width && !source[close - 1].isSpace()) {
                    if (!project(source, i + width, close, result, depth + 1))
                        return false;
                    i = close + width;
                    continue;
                }
            }
        }
        result.visible += character;
        result.units.append({i, i + 1});
        ++i;
    }
    return true;
}

bool rendersAs(const QString &markdown, const QString &text, int heading)
{
    QTextDocument document;
    document.setMarkdown(markdown, markdownFeatures);
    const auto block = document.firstBlock();
    const QString visible = block.text();
    return document.blockCount() == 1 && withoutTrailingSpace(visible) == withoutTrailingSpace(text) && !block.textList()
        && block.blockFormat().headingLevel() == heading;
}

QSet<QString> linkTargets(const QTextDocument &document)
{
    QSet<QString> targets;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isAnchor() && !format.anchorHref().isEmpty())
                targets.insert(format.anchorHref());
        }
    }
    return targets;
}

std::optional<SourceLine> findSourceLine(const QString &markdown, const QString &text, int heading)
{
    static const QRegularExpression headingPattern(QStringLiteral(R"(^ {0,3}(#{1,6})[ \t]+(.*)$)"));
    static const QRegularExpression closingHashes(QStringLiteral(R"([ \t]+#+[ \t]*$)"));
    static const QRegularExpression fencePattern(QStringLiteral(R"(^ {0,3}([\x60~])\1{2,})"));
    const auto lines = markdown.split(u'\n');
    std::optional<SourceLine> result;
    qsizetype offset = 0;
    QChar fence;
    qsizetype fenceLength = 0;
    bool inComment = false;
    for (qsizetype index = 0; index < lines.size(); ++index) {
        const auto &line = lines.at(index);
        const qsizetype position = offset;
        offset += line.size() + 1;
        if (inComment || line.contains("<!--")) {
            inComment = !line.contains("-->");
            continue;
        }
        const auto fenceStart = fencePattern.match(line);
        if (fenceStart.hasMatch()) {
            const QChar marker = line.at(fenceStart.capturedStart(1));
            const qsizetype length = fenceStart.capturedEnd() - fenceStart.capturedStart(1);
            if (fence.isNull()) {
                fence = marker;
                fenceLength = length;
            } else if (fence == marker && length >= fenceLength
                       && line.mid(fenceStart.capturedEnd()).trimmed().isEmpty()) {
                fence = QChar();
            }
            continue;
        }
        if (!fence.isNull() || line.size() < text.size())
            continue;

        const auto header = headingPattern.match(line);
        if (header.capturedLength(1) != heading)
            continue;
        qsizetype start = 0;
        qsizetype end = line.size();
        if (heading) {
            start = header.capturedStart(2);
            const auto trailing = closingHashes.match(line, start);
            if (trailing.hasMatch())
                end = trailing.capturedStart();
        } else {
            const auto isolated = [&](qsizetype neighbor) {
                return neighbor < 0 || neighbor >= lines.size() || lines.at(neighbor).trimmed().isEmpty()
                    || headingPattern.match(lines.at(neighbor)).hasMatch();
            };
            if (!isolated(index - 1) || !isolated(index + 1) || line.startsWith(u'\t'))
                continue;
            while (start < end && line[start] == u' ')
                ++start;
            if (start >= 4 || start == end || line[start] == u'>')
                continue;
        }
        Projection projection;
        if (!project(line, start, end, projection)
            || (projection.visible != text && withoutTrailingSpace(projection.visible) != text)
            || !rendersAs(line, text, heading))
            continue;
        if (result)
            return std::nullopt;
        projection.units.resize(text.size());
        result = SourceLine{position, line, std::move(projection.units), std::move(projection.code)};
    }
    return result;
}

QString escapeMarkdown(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (const QChar ch : text) {
        if (escapedCharacter(ch))
            result += u'\\';
        result += ch;
    }
    return result;
}

QString applyTextEdit(const SourceLine &line, int offset, int removed, const QString &inserted)
{
    QString changed = line.text;
    for (const auto &span : line.code) {
        const auto relative = offset - span.offset;
        if (span.length <= 0 || span.offset + span.length > line.units.size() || relative < 0
            || relative + removed > span.length || (!removed && !relative && offset > 0))
            continue;
        const auto start = line.units.at(span.offset).start;
        QString value = line.text.mid(start, span.length);
        value.replace(relative, removed, inserted);
        return changed.replace(span.start, span.end - span.start, value.isEmpty() ? QString() : markdownCodeSpan(value, span.ticks));
    }
    if (removed > 0) {
        for (int i = offset + removed - 1; i >= offset; --i) {
            const auto &unit = line.units.at(i);
            changed.remove(unit.start, unit.end - unit.start);
        }
        changed.insert(line.units.at(offset).start, inserted);
    } else {
        const auto position = line.units.isEmpty() ? 0
            : (offset > 0 ? line.units.at(offset - 1).end : line.units.first().start);
        changed.insert(position, inserted);
    }
    return changed;
}
}

PreviewEditing::PreviewEditing(QTextBrowser *preview, QPlainTextEdit *source)
    : QObject(preview), m_preview(preview), m_source(source),
      m_readInteraction(preview->textInteractionFlags()), m_acceptRichText(preview->acceptRichText())
{
    m_preview->installEventFilter(this);
    m_preview->viewport()->installEventFilter(this);
    connect(m_preview->document(), &QTextDocument::contentsChange, this, &PreviewEditing::forwardEdit);
}

void PreviewEditing::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (m_enabled) {
        m_readInteraction = m_preview->textInteractionFlags();
        m_acceptRichText = m_preview->acceptRichText();
        m_preview->setTextInteractionFlags(Qt::TextEditorInteraction);
        m_preview->setAcceptRichText(false);
        m_preview->setUndoRedoEnabled(false);
        remember();
        m_preview->setFocus();
    } else {
        m_preview->setTextInteractionFlags(m_readInteraction);
        m_preview->setAcceptRichText(m_acceptRichText);
        m_previewText.clear();
        m_sourceText.clear();
    }
}

PreviewEditing::Point PreviewEditing::locate(int position) const
{
    const auto block = m_preview->document()->findBlock(position);
    return block.isValid() ? Point{block.blockNumber(), position - block.position()} : Point();
}

int PreviewEditing::resolve(Point point) const
{
    const auto *document = m_preview->document();
    const auto block = document->findBlockByNumber(qBound(0, point.block, document->blockCount() - 1));
    return block.isValid() ? block.position() + qBound(0, point.offset, block.length() - 1) : 0;
}

void PreviewEditing::beginRebuild()
{
    if (m_rebuildDepth++ == 0 && m_enabled && !m_repairPending) {
        const auto cursor = m_preview->textCursor();
        m_caret = locate(cursor.position());
        m_anchor = locate(cursor.anchor());
    }
}

void PreviewEditing::endRebuild()
{
    if (m_rebuildDepth == 0 || --m_rebuildDepth != 0)
        return;
    m_repairPending = false;
    if (!m_enabled)
        return;
    remember();
    QTextCursor cursor(m_preview->document());
    cursor.setPosition(resolve(m_anchor));
    cursor.setPosition(resolve(m_caret), QTextCursor::KeepAnchor);
    m_preview->setTextCursor(cursor);
    if (m_preview->hasFocus())
        m_preview->ensureCursorVisible();
}

void PreviewEditing::remember()
{
    m_previewText = m_preview->document()->toRawText();
    m_sourceText = sourceText(m_source);
}

bool PreviewEditing::pasteLinks(const QMimeData *mime)
{
    if (!m_enabled || !requestRebuild || !mime || !mime->hasHtml())
        return false;
    const QString markdown = markdownFromClipboard(*mime).text;
    QTextDocument pasted;
    pasted.setMarkdown(markdown, markdownFeatures);
    const auto targets = linkTargets(pasted);
    if (targets.isEmpty())
        return false;

    const auto selection = m_preview->textCursor();
    const auto block = m_preview->document()->findBlock(selection.selectionStart());
    if (m_rebuildDepth || m_repairPending || sourceText(m_source) != m_sourceText
        || !block.isValid() || selection.selectionEnd() >= block.position() + block.length()
        || block.textList() || QTextCursor(block).currentTable()
        || block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)
        || block.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) {
        rejectEdit(tr("This selection crosses Markdown structure. Edit it in the source pane."));
        return true;
    }
    const auto text = block.text();
    auto line = findSourceLine(m_sourceText, text, block.blockFormat().headingLevel());
    if (m_sourceText.isEmpty() && text.isEmpty())
        line = SourceLine{0, {}, {}};
    if (!line) {
        rejectEdit(tr("Openit could not identify a unique source line for this selection."));
        return true;
    }

    const int offset = selection.selectionStart() - block.position();
    const int removed = selection.selectionEnd() - selection.selectionStart();
    const QString replacement = applyTextEdit(*line, offset, removed, markdown);
    QTextDocument updated;
    updated.setMarkdown(replacement, markdownFeatures);
    if (!linkTargets(updated).contains(targets)) {
        rejectEdit(tr("This change would alter the Markdown formatting. Edit it in the source pane."));
        return true;
    }

    QTextCursor cursor(m_source->document());
    cursor.setPosition(static_cast<int>(line->position));
    cursor.setPosition(static_cast<int>(line->position + line->text.size()), QTextCursor::KeepAnchor);
    m_forwardingEdit = true;
    cursor.beginEditBlock();
    cursor.insertText(replacement);
    cursor.endEditBlock();
    m_forwardingEdit = false;
    m_caret = {block.blockNumber() + pasted.blockCount() - 1,
               pasted.lastBlock().length() - 1 + (pasted.blockCount() == 1 ? offset : 0)};
    m_anchor = m_caret;
    m_repairPending = true;
    requestRebuild();
    return true;
}

void PreviewEditing::forwardEdit(int position, int removed, int added)
{
    if (!m_enabled || m_rebuildDepth || m_repairPending)
        return;
    const QString changed = m_preview->document()->toRawText();
    if (changed == m_previewText)
        return;

    if (position < 0 || removed < 0 || added < 0
        || position > m_previewText.size() - removed || position > changed.size() - added
        || sourceText(m_source) != m_sourceText
        || QStringView(m_previewText).first(position) != QStringView(changed).first(position)
        || QStringView(m_previewText).sliced(position + removed) != QStringView(changed).sliced(position + added)) {
        rejectEdit(tr("This edit could not be matched to the current source. Try again after the preview refreshes."));
        return;
    }
    // IME commits may report a whole format run, including unchanged text.
    while (removed > 0 && added > 0 && m_previewText[position] == changed[position]) {
        ++position;
        --removed;
        --added;
    }
    while (removed > 0 && added > 0 && m_previewText[position + removed - 1] == changed[position + added - 1]) {
        --removed;
        --added;
    }
    const auto block = m_preview->document()->findBlock(position);
    if (!block.isValid()) {
        rejectEdit(tr("This selection crosses Markdown structure. Edit it in the source pane."));
        return;
    }
    const QString insertion = changed.mid(position, added);
    const auto previousBlock = m_previewText.mid(block.position(), block.length() - 1 + removed - added);
    const int offset = position - block.position();
    const auto format = block.blockFormat();
    if (block.textList() || QTextCursor(block).currentTable() || format.hasProperty(QTextFormat::BlockCodeLanguage)
        || format.hasProperty(QTextFormat::BlockCodeFence)
        || offset < 0 || offset > previousBlock.size() - removed
        || previousBlock.contains(QChar::ParagraphSeparator) || insertion.contains(QChar::ParagraphSeparator)
        || insertion.contains(QChar::LineSeparator) || insertion.contains(QChar::ObjectReplacementCharacter)) {
        rejectEdit(tr("This selection crosses Markdown structure. Edit it in the source pane."));
        return;
    }
    const int heading = format.headingLevel();
    auto sourceLine = findSourceLine(m_sourceText, previousBlock, heading);
    if (m_sourceText.isEmpty() && previousBlock.isEmpty() && removed == 0)
        sourceLine = SourceLine{0, {}, {}};
    if (!sourceLine) {
        rejectEdit(tr("Openit could not identify a unique source line for this selection."));
        return;
    }
    QString replacement = applyTextEdit(*sourceLine, offset, removed, insertion);
    if (!rendersAs(replacement, block.text(), heading))
        replacement = applyTextEdit(*sourceLine, offset, removed, escapeMarkdown(insertion));
    if (!rendersAs(replacement, block.text(), heading)) {
        rejectEdit(tr("This change would alter the Markdown formatting. Edit it in the source pane."));
        return;
    }

    QTextCursor cursor(m_source->document());
    cursor.setPosition(static_cast<int>(sourceLine->position));
    cursor.setPosition(static_cast<int>(sourceLine->position + sourceLine->text.size()), QTextCursor::KeepAnchor);
    m_forwardingEdit = true;
    cursor.beginEditBlock();
    cursor.insertText(replacement);
    cursor.endEditBlock();
    m_forwardingEdit = false;
    remember();

    if (slashRequested && insertion == "/" && removed == 0 && heading == 0
        && sourceLine->text == previousBlock && (offset == 0 || previousBlock[offset - 1].isSpace())) {
        const int afterSlash = static_cast<int>(sourceLine->position) + offset + 1;
        const int documentRevision = m_source->document()->revision();
        QTimer::singleShot(0, this, [this, afterSlash, documentRevision] {
            if (!m_enabled || !slashRequested || documentRevision != m_source->document()->revision())
                return;
            QTextCursor sourceCaret(m_source->document());
            sourceCaret.setPosition(afterSlash);
            m_source->setTextCursor(sourceCaret);
            slashRequested(m_preview->viewport()->mapToGlobal(m_preview->cursorRect().bottomLeft()));
        });
    }
}

void PreviewEditing::rejectEdit(const QString &reason)
{
    const auto cursor = m_preview->textCursor();
    m_caret = locate(cursor.position());
    m_anchor = locate(cursor.anchor());
    m_repairPending = true;
    if (rejected)
        rejected(reason);
    QTimer::singleShot(0, this, [this] {
        if (requestRebuild)
            requestRebuild();
    });
}

bool PreviewEditing::eventFilter(QObject *watched, QEvent *event)
{
    if (m_enabled && event->type() == QEvent::InputMethod && !m_groupingInput
        && !static_cast<QInputMethodEvent *>(event)->commitString().isEmpty()) {
        QTextCursor transaction(m_preview->document());
        transaction.beginEditBlock();
        m_groupingInput = true;
        QCoreApplication::sendEvent(watched, event);
        m_groupingInput = false;
        transaction.endEditBlock();
        return true;
    }
    if (m_enabled && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto *key = static_cast<QKeyEvent *>(event);
        const bool undo = key->matches(QKeySequence::Undo);
        const bool redo = key->matches(QKeySequence::Redo);
        if (undo || redo) {
            if (event->type() == QEvent::KeyPress) {
                if (undo)
                    m_source->undo();
                else
                    m_source->redo();
                if (requestRebuild)
                    requestRebuild();
            }
            event->accept();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}
