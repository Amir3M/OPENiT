#include "readingmarks.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QTextBrowser>
#include <QTimer>
#include <array>
#include <utility>

namespace {
constexpr int contextLength = 24;
constexpr auto markStyles = std::array{1, 2, 4};

QByteArray fingerprint(const QString &text)
{
    return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
}

QString storageKey(const QString &path)
{
    if (path.isEmpty())
        return {};
    const QFileInfo file(path);
    QString identity = file.canonicalFilePath();
    if (identity.isEmpty())
        identity = file.absoluteFilePath();
#ifdef Q_OS_WIN
    identity = identity.toCaseFolded();
#endif
    return QStringLiteral("readingMarks/%1").arg(QString::fromLatin1(fingerprint(identity).toHex()));
}

int contextScore(QStringView text, qsizetype start, const QString &before, qsizetype end, const QString &after)
{
    int score = 0;
    for (qsizetype i = 1; i <= before.size() && i <= start; ++i) {
        if (text[start - i] != before[before.size() - i])
            break;
        ++score;
    }
    for (qsizetype i = 0; i < after.size() && end + i < text.size(); ++i) {
        if (text[end + i] != after[i])
            break;
        ++score;
    }
    return score;
}
}

ReadingMarks::ReadingMarks(QTextBrowser *preview, QSettings &settings)
    : QObject(preview), m_preview(preview), m_settings(settings)
{
    setObjectName("readingMarks");
    m_preview->installEventFilter(this);
    m_preview->viewport()->installEventFilter(this);
    connect(m_preview->document(), &QTextDocument::contentsChanged, this, &ReadingMarks::scheduleRefresh);
}

void ReadingMarks::setPath(const QString &path)
{
    const QString key = storageKey(path);
    if (m_key == key)
        return;
    const bool copyMarks = !key.isEmpty() && !m_settings.contains(key);
    QList<Anchor> previous;
    if (copyMarks)
        previous = m_marks;
    m_key = key;
    m_marks.clear();
    m_undo.clear();
    m_storageReadable = true;

    if (!key.isEmpty() && m_settings.contains(key)) {
        const auto stored = QJsonDocument::fromJson(m_settings.value(key).toByteArray());
        m_storageReadable = stored.isArray();
        for (const QJsonValue &value : stored.array()) {
            const auto mark = value.toObject();
            Anchor entry{mark.value("position").toInt(-1), mark.value("quote").toString(),
                mark.value("before").toString(), mark.value("after").toString(),
                QByteArray::fromHex(mark.value("revision").toString().toLatin1()), mark.value("styles").toInt()};
            if (entry.position < 0 || entry.quote.isEmpty() || entry.revision.size() != 32
                || entry.before.size() > contextLength || entry.after.size() > contextLength
                || entry.styles < 1 || entry.styles > 7) {
                m_storageReadable = false;
                m_marks.clear();
                break;
            }
            m_marks.append(std::move(entry));
        }
    } else if (copyMarks && !previous.isEmpty() && persist(previous)) {
        m_marks = std::move(previous);
    }
    refresh();
}

ReadingMarks::Anchor ReadingMarks::anchor(const QString &rendered, const QByteArray &revision,
                                          Span span, int styles)
{
    const int left = qMax(0, span.start - contextLength);
    return {span.start, rendered.mid(span.start, span.end - span.start),
            rendered.mid(left, span.start - left), rendered.mid(span.end, contextLength), revision, styles};
}

ReadingMarks::Span ReadingMarks::locate(const QString &rendered, const QByteArray &revision, const Anchor &entry)
{
    const auto length = entry.quote.size();
    if (revision == entry.revision && entry.position <= rendered.size() - length
        && QStringView(rendered).mid(entry.position, length) == entry.quote)
        return {entry.position, entry.position + static_cast<int>(length)};

    qsizetype current = rendered.indexOf(entry.quote);
    if (current < 0)
        return {};
    qsizetype next = rendered.indexOf(entry.quote, current + 1);
    if (next < 0)
        return {static_cast<int>(current), static_cast<int>(current + length)};

    qsizetype best = -1;
    int bestScore = 0;
    while (current >= 0) {
        const int score = contextScore(rendered, current, entry.before, current + length, entry.after);
        if (score > bestScore) {
            bestScore = score;
            best = current;
        } else if (score == bestScore) {
            best = -1;
        }
        current = next;
        next = current < 0 ? -1 : rendered.indexOf(entry.quote, current + 1);
    }
    if (best < 0 || bestScore < 4)
        return {};
    return {static_cast<int>(best), static_cast<int>(best + length)};
}

void ReadingMarks::scheduleRefresh()
{
    if (m_marks.isEmpty() || m_refreshPending)
        return;
    m_refreshPending = true;
    QTimer::singleShot(0, this, [this] {
        m_refreshPending = false;
        refresh();
    });
}

void ReadingMarks::refresh()
{
    QList<QTextEdit::ExtraSelection> selections;
    if (!m_marks.isEmpty()) {
        const QString rendered = m_preview->document()->toRawText();
        const auto revision = fingerprint(rendered);
        QMap<int, std::array<int, 3>> boundaries;
        for (const Anchor &entry : m_marks) {
            const Span span = locate(rendered, revision, entry);
            if (span.start < 0)
                continue;
            for (size_t i = 0; i < markStyles.size(); ++i) {
                if (entry.styles & markStyles[i]) {
                    ++boundaries[span.start][i];
                    --boundaries[span.end][i];
                }
            }
        }

        const bool dark = m_preview->palette().color(QPalette::Base).lightnessF() < 0.45;
        std::array<int, 3> counts {};
        int previous = 0;
        for (auto it = boundaries.cbegin(); it != boundaries.cend(); ++it) {
            if (counts[0] || counts[1] || counts[2]) {
                QTextEdit::ExtraSelection selection;
                selection.cursor = QTextCursor(m_preview->document());
                selection.cursor.setPosition(previous);
                selection.cursor.setPosition(it.key(), QTextCursor::KeepAnchor);
                if (counts[0])
                    selection.format.setBackground(dark ? QColor(249, 205, 72, 72) : QColor(246, 196, 36, 104));
                if (counts[1])
                    selection.format.setFontUnderline(true);
                if (counts[2])
                    selection.format.setFontStrikeOut(true);
                selections.append(std::move(selection));
            }
            for (size_t i = 0; i < counts.size(); ++i)
                counts[i] += it.value()[i];
            previous = it.key();
        }
    }
    m_preview->setExtraSelections(selections);
}

bool ReadingMarks::persist(const QList<Anchor> &marks)
{
    if (m_key.isEmpty())
        return true;
    if (!m_storageReadable || m_settings.status() != QSettings::NoError)
        return false;
    const QVariant previous = m_settings.value(m_key);
    QJsonArray stored;
    for (const Anchor &entry : marks) {
        stored.append(QJsonObject{{"position", entry.position}, {"quote", entry.quote},
            {"before", entry.before}, {"after", entry.after},
            {"revision", QString::fromLatin1(entry.revision.toHex())}, {"styles", entry.styles}});
    }
    // Keep an empty entry after a clear so Save As cannot copy marks over that choice.
    m_settings.setValue(m_key, QJsonDocument(stored).toJson(QJsonDocument::Compact));
    m_settings.sync();
    if (m_settings.status() == QSettings::NoError)
        return true;
    if (previous.isValid())
        m_settings.setValue(m_key, previous);
    else
        m_settings.remove(m_key);
    return false;
}

void ReadingMarks::applyToSelection(Style style)
{
    const QTextCursor cursor = m_preview->textCursor();
    if (!cursor.hasSelection())
        return;
    const QString rendered = m_preview->document()->toRawText();
    apply(anchor(rendered, fingerprint(rendered), {cursor.selectionStart(), cursor.selectionEnd()}, 0), style);
}

void ReadingMarks::apply(const Anchor &selection, Style style)
{
    const QString rendered = m_preview->document()->toRawText();
    const auto revision = fingerprint(rendered);
    const Span target = locate(rendered, revision, selection);
    if (target.start < 0 || target.end <= target.start)
        return;

    QList<Anchor> next;
    if (style == Style::Clear) {
        bool changed = false;
        for (const Anchor &entry : m_marks) {
            const Span span = locate(rendered, revision, entry);
            if (span.start < 0 || span.end <= target.start || span.start >= target.end) {
                next.append(entry);
                continue;
            }
            changed = true;
            if (span.start < target.start)
                next.append(anchor(rendered, revision, {span.start, target.start}, entry.styles));
            if (span.end > target.end)
                next.append(anchor(rendered, revision, {target.end, span.end}, entry.styles));
        }
        if (!changed)
            return;
    } else {
        const int styles = static_cast<int>(style);
        for (const Anchor &entry : m_marks) {
            if (!(entry.styles & styles))
                continue;
            const Span span = locate(rendered, revision, entry);
            if (span.start >= 0 && span.start <= target.start && span.end >= target.end)
                return;
        }
        next = m_marks;
        next.append(anchor(rendered, revision, target, styles));
    }

    if (!persist(next)) {
        QMessageBox::warning(m_preview, tr("Reading marks"), tr("Openit could not save the reading marks."));
        return;
    }
    m_undo.append(std::move(m_marks));
    if (m_undo.size() > 50)
        m_undo.removeFirst();
    m_marks = std::move(next);
    auto cursor = m_preview->textCursor();
    cursor.clearSelection();
    m_preview->setTextCursor(cursor);
    refresh();
}

void ReadingMarks::undo()
{
    if (m_undo.isEmpty())
        return;
    if (!persist(m_undo.last())) {
        QMessageBox::warning(m_preview, tr("Reading marks"), tr("Openit could not save the reading marks."));
        return;
    }
    m_marks = m_undo.takeLast();
    refresh();
}

bool ReadingMarks::eventFilter(QObject *watched, QEvent *event)
{
    if (!m_preview->isReadOnly())
        return QObject::eventFilter(watched, event);
    const auto type = event->type();
    if (type == QEvent::PaletteChange)
        scheduleRefresh();
    if ((type == QEvent::ShortcutOverride || type == QEvent::KeyPress)
        && !m_undo.isEmpty() && static_cast<QKeyEvent *>(event)->matches(QKeySequence::Undo)) {
        if (type == QEvent::KeyPress)
            undo();
        event->accept();
        return true;
    }
    if (type != QEvent::ContextMenu || !m_preview->textCursor().hasSelection())
        return QObject::eventFilter(watched, event);

    const QString rendered = m_preview->document()->toRawText();
    const QTextCursor cursor = m_preview->textCursor();
    const auto selection = anchor(rendered, fingerprint(rendered), {cursor.selectionStart(), cursor.selectionEnd()}, 0);
    auto *menu = m_preview->createStandardContextMenu();
    menu->setParent(m_preview, Qt::Popup);
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    const auto actions = menu->actions();
    QAction *first = actions.isEmpty() ? nullptr : actions.first();
    const auto add = [&](const QString &title, Style style) {
        auto *action = new QAction(title, menu);
        menu->insertAction(first, action);
        connect(action, &QAction::triggered, this, [this, selection, style] { apply(selection, style); });
    };
    add(tr("Highlight"), Style::Highlight);
    add(tr("Underline"), Style::Underline);
    add(tr("Strikethrough"), Style::Strikethrough);
    add(tr("Clear marks"), Style::Clear);
    menu->insertSeparator(first);
    menu->popup(static_cast<QContextMenuEvent *>(event)->globalPos());
    event->accept();
    return true;
}
