#include "readingguide.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSettings>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>

namespace {
QColor tint(QColor color, float opacity)
{
    color.setAlphaF(opacity);
    return color;
}

QIcon bookmarkIcon(const QColor &color, bool filled)
{
    QPixmap pixmap(32, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (filled)
        painter.setBrush(color);
    QPainterPath shape;
    shape.moveTo(4, 2.5);
    shape.lineTo(12, 2.5);
    shape.lineTo(12, 13.5);
    shape.lineTo(8, 10.5);
    shape.lineTo(4, 13.5);
    shape.closeSubpath();
    painter.drawPath(shape);
    return QIcon(pixmap);
}

QString bookmarkKey(const QString &path)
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
    const auto hash = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256);
    return QStringLiteral("lineBookmarks/%1").arg(QString::fromLatin1(hash.toHex()));
}
}

QPoint previewDocumentOffset(const QTextBrowser &preview)
{
    const auto *horizontal = preview.horizontalScrollBar();
    const int x = preview.isRightToLeft() ? horizontal->maximum() - horizontal->value() : horizontal->value();
    return {x, preview.verticalScrollBar()->value()};
}

QRectF previewTaskMarkerRect(const QTextBrowser &preview, const QTextBlock &block)
{
    if (!block.isValid() || !block.isVisible() || !block.textList()
        || block.blockFormat().marker() == QTextBlockFormat::MarkerType::NoMarker)
        return {};
    const auto origin = preview.document()->documentLayout()->blockBoundingRect(block).topLeft();
    const auto line = block.layout()->lineAt(0);
    if (!line.isValid())
        return {};
    const QRectF text = line.naturalTextRect().translated(origin - previewDocumentOffset(preview));
    const qreal size = qBound(qreal(13), line.height() - 5, qreal(18));
    const qreal x = block.textDirection() == Qt::RightToLeft ? text.right() + 8 : text.left() - 8 - size;
    return {x, text.center().y() - size / 2, size, size};
}

class ReadingGuide::Canvas final : public QWidget {
public:
    explicit Canvas(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
    }

    Line current;
    Line next;
    QColor accent;

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!current.valid())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint(accent, 0.095f));
        painter.drawRoundedRect(current.bounds.adjusted(-2, -1, 2, 1), 4, 4);
        if (!next.valid() || next.bounds.center().y() <= current.bounds.center().y() || width() < 24)
            return;

        const qreal exitSide = current.rtl ? -1 : 1;
        const qreal entrySide = next.rtl ? 1 : -1;
        const auto clamp = [&](qreal x) { return qBound(qreal(6), x, qreal(width() - 6)); };
        const qreal dotX = clamp((current.rtl ? current.bounds.left() : current.bounds.right()) + exitSide * 5);
        const qreal dotY = current.bounds.center().y();
        const qreal arrowY = next.bounds.center().y();
        const qreal tipX = clamp((next.rtl ? next.bounds.right() : next.bounds.left()) + entrySide * 2);
        const qreal tailX = clamp(tipX + entrySide * 6);
        const qreal railY = qBound(dotY, (current.bounds.bottom() + next.bounds.top()) / 2, arrowY);
        const qreal bend = qBound(qreal(4), (arrowY - dotY) * 0.32, qreal(9));

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(tint(accent, 0.38f), 1.5, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(dotX, railY), QPointF(tailX, railY));
        painter.setPen(QPen(tint(accent, 0.69f), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath ends(QPointF(dotX, dotY));
        ends.cubicTo(dotX + exitSide * bend, dotY, dotX + exitSide * bend, railY, dotX, railY);
        ends.moveTo(tailX, railY);
        ends.cubicTo(tailX + entrySide * bend, railY, tailX + entrySide * bend, arrowY, tailX, arrowY);
        painter.drawPath(ends);
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint(accent, 0.78f));
        painter.drawEllipse(QPointF(dotX, dotY), 2.5, 2.5);
        const QPolygonF arrow{QPointF(tipX, arrowY), QPointF(tailX + entrySide, arrowY - 3.5),
                              QPointF(tailX + entrySide, arrowY + 3.5)};
        painter.drawPolygon(arrow);
    }
};

ReadingGuide::ReadingGuide(QTextBrowser *preview, QSettings &settings)
    : QObject(preview), m_preview(preview), m_settings(settings),
      m_canvas(new Canvas(preview->viewport())), m_bookmark(new QToolButton(preview->viewport())),
      m_status(new QLabel(preview->viewport()))
{
    setObjectName("readingGuide");
    m_canvas->setObjectName("readingGuideCanvas");
    m_canvas->hide();
    m_bookmark->setObjectName("lineBookmark");
    m_bookmark->setIconSize(QSize(14, 14));
    m_bookmark->setFixedSize(20, 20);
    m_bookmark->setStyleSheet(QStringLiteral(
        "QToolButton { padding: 1px; background: palette(base); border: 1px solid palette(mid); border-radius: 4px; }"
        "QToolButton:hover, QToolButton:focus { background: palette(alternate-base); border-color: palette(link); }"));
    m_bookmark->setFocusPolicy(Qt::StrongFocus);
    m_bookmark->hide();
    m_status->setObjectName("readingLineStatus");
    m_status->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_status->setAutoFillBackground(true);
    m_status->setMargin(5);
    m_status->hide();
    m_preview->viewport()->setMouseTracking(true);
    m_preview->viewport()->installEventFilter(this);
    connect(m_bookmark, &QToolButton::clicked, this, &ReadingGuide::toggleBookmark);
    connect(m_preview->verticalScrollBar(), &QScrollBar::valueChanged, this, &ReadingGuide::schedule);
    connect(m_preview->horizontalScrollBar(), &QScrollBar::valueChanged, this, &ReadingGuide::schedule);
    connect(m_preview->document(), &QTextDocument::contentsChanged, this, [this] {
        m_revision.clear();
        m_text.clear();
        m_hover = -1;
        schedule();
    });
}

bool ReadingGuide::available() const
{
    return m_active && m_preview->isReadOnly() && m_preview->isVisible();
}

void ReadingGuide::setGuideEnabled(bool enabled)
{
    m_enabled = enabled;
    schedule();
}

void ReadingGuide::setActive(bool active)
{
    m_active = active;
    schedule();
}

void ReadingGuide::setPath(const QString &path)
{
    const QString key = bookmarkKey(path);
    if (key == m_key)
        return;
    const auto previous = m_bookmarks;
    m_key = key;
    m_bookmarks.clear();
    m_current.reset();
    m_hover = -1;
    m_storageReadable = true;
    if (!key.isEmpty() && m_settings.contains(key)) {
        const auto stored = QJsonDocument::fromJson(m_settings.value(key).toByteArray());
        m_storageReadable = stored.isArray();
        for (const QJsonValue &value : stored.array()) {
            const auto saved = value.toObject();
            Anchor entry{saved.value("position").toInt(-1), saved.value("before").toString(),
                saved.value("after").toString(), QByteArray::fromHex(saved.value("revision").toString().toLatin1())};
            if (entry.position < 0 || entry.before.size() > 28 || entry.after.isEmpty()
                || entry.after.size() > 56 || entry.revision.size() != 32) {
                m_storageReadable = false;
                m_bookmarks.clear();
                break;
            }
            m_bookmarks.append(entry);
        }
    } else if (!key.isEmpty() && !previous.isEmpty()) {
        saveBookmarks(previous);
    }
    schedule();
}

void ReadingGuide::cacheText()
{
    if (m_revision.isEmpty()) {
        m_text = m_preview->document()->toRawText();
        m_revision = QCryptographicHash::hash(m_text.toUtf8(), QCryptographicHash::Sha256);
    }
}

ReadingGuide::Line ReadingGuide::lineAt(int position) const
{
    if (position < 0)
        return {};
    const QTextBlock block = m_preview->document()->findBlock(position);
    if (!block.isValid() || !block.isVisible() || !block.layout())
        return {};
    const QTextLine line = block.layout()->lineForTextPosition(position - block.position());
    if (!line.isValid())
        return {};
    QString content = block.text().mid(line.textStart(), line.textLength());
    content.remove(QChar::ObjectReplacementCharacter);
    if (content.trimmed().isEmpty())
        return {};
    const auto origin = m_preview->document()->documentLayout()->blockBoundingRect(block).topLeft();
    const QRectF bounds = line.naturalTextRect().translated(origin - previewDocumentOffset(*m_preview));
    const QRectF marker = line.lineNumber() == 0 ? previewTaskMarkerRect(*m_preview, block) : QRectF();
    const auto direction = block.blockFormat().layoutDirection();
    return {bounds, marker, block.position() + line.textStart(), block.position() + line.textStart() + line.textLength(),
            block.firstLineNumber() + line.lineNumber() + 1,
            direction == Qt::RightToLeft || (direction == Qt::LayoutDirectionAuto && block.text().isRightToLeft())};
}

ReadingGuide::Line ReadingGuide::lineAt(const QPoint &point) const
{
    const Line line = lineAt(m_preview->cursorForPosition(point).position());
    if (line.valid() && line.bounds.adjusted(-3, -2, 3, 2).contains(point))
        return line;
    return {};
}

ReadingGuide::Line ReadingGuide::nextLine(const Line &current) const
{
    const auto *document = m_preview->document();
    const QTextBlock block = document->findBlock(current.position);
    const auto following = lineAt(current.end);
    if (following.valid() && following.position > current.position
        && following.bounds.center().y() > current.bounds.center().y())
        return following;
    for (QTextBlock candidate = block.next(); candidate.isValid(); candidate = candidate.next()) {
        const auto line = lineAt(candidate.position());
        if (line.valid() && line.bounds.center().y() > current.bounds.center().y())
            return line;
    }
    return {};
}

ReadingGuide::Anchor ReadingGuide::anchorFor(const Line &line)
{
    cacheText();
    const int left = qMax(0, line.position - 28);
    return {line.position, m_text.mid(left, line.position - left),
            m_text.mid(line.position, qMin(56, line.end - line.position)), m_revision};
}

int ReadingGuide::resolve(const Anchor &anchor)
{
    cacheText();
    if (anchor.revision == m_revision && anchor.position < m_text.size()
        && m_text.mid(anchor.position, anchor.after.size()) == anchor.after)
        return anchor.position;
    const QString context = anchor.before + anchor.after;
    auto found = m_text.indexOf(context);
    if (found >= 0 && m_text.indexOf(context, found + 1) < 0)
        return static_cast<int>(found + anchor.before.size());
    found = m_text.indexOf(anchor.after);
    if (found >= 0 && m_text.indexOf(anchor.after, found + 1) < 0)
        return static_cast<int>(found);
    return -1;
}

void ReadingGuide::schedule()
{
    if (m_pending)
        return;
    m_pending = true;
    QTimer::singleShot(0, this, [this] {
        m_pending = false;
        paint();
    });
}

void ReadingGuide::paint()
{
    const bool active = available();
    const Line selected = active && m_current ? lineAt(resolve(*m_current)) : Line();
    const Line next = selected.valid() && m_enabled ? nextLine(selected) : Line();
    const QColor accent = m_preview->palette().color(QPalette::Link);
    m_canvas->setGeometry(m_preview->viewport()->rect());
    m_canvas->current = selected;
    m_canvas->next = next;
    m_canvas->accent = accent;
    m_canvas->setVisible(selected.valid());
    m_canvas->update();

    const Line hovered = active ? lineAt(m_hover) : Line();
    const Line target = hovered.valid() ? hovered : selected;
    const auto viewport = m_preview->viewport()->rect();
    const QRectF lane = target.taskMarker.isValid() ? target.taskMarker : target.bounds;
    const qreal edge = target.rtl ? lane.right() : lane.left();
    const int proposedX = qRound(edge) + (target.rtl ? 6 : -6 - m_bookmark->width());
    const int x = qBound(0, proposedX, qMax(0, viewport.width() - m_bookmark->width()));
    const int y = qBound(0, qRound(target.bounds.center().y()) - m_bookmark->height() / 2,
                         qMax(0, viewport.height() - m_bookmark->height()));
    const QRect bookmarkRect(QPoint(x, y), m_bookmark->size());
    const bool showBookmark = target.valid() && viewport.contains(target.bounds.center().toPoint())
        && viewport.contains(bookmarkRect) && !target.taskMarker.intersects(bookmarkRect);
    m_bookmark->setVisible(showBookmark);
    m_buttonLine = showBookmark ? target.position : -1;
    if (showBookmark) {
        m_bookmark->move(bookmarkRect.topLeft());
        bool saved = false;
        for (const auto &entry : m_bookmarks)
            saved |= lineAt(resolve(entry)).position == target.position;
        m_bookmark->setIcon(bookmarkIcon(accent, saved));
        const auto label = saved ? tr("Remove line bookmark") : tr("Bookmark this line");
        m_bookmark->setAccessibleName(label);
        m_bookmark->setToolTip(label);
        m_bookmark->raise();
    }
    m_status->setVisible(selected.valid());
    if (selected.valid()) {
        QString text = tr("Line %1").arg(selected.number);
        if (m_enabled)
            text += next.valid() ? tr("  ·  Next %1").arg(next.number) : tr("  ·  Last line");
        m_status->setText(text);
        m_status->adjustSize();
        m_status->move(12, qMax(0, viewport.height() - m_status->height() - 10));
        m_status->raise();
    }
}

void ReadingGuide::toggleBookmark()
{
    const Line line = lineAt(m_buttonLine);
    if (!available() || !line.valid())
        return;
    QList<Anchor> updated;
    for (const auto &entry : m_bookmarks)
        if (lineAt(resolve(entry)).position != line.position)
            updated.append(entry);
    const Anchor current = anchorFor(line);
    if (updated.size() == m_bookmarks.size())
        updated.append(current);
    if (saveBookmarks(updated)) {
        m_current = current;
        m_hover = -1;
        schedule();
    }
}

bool ReadingGuide::saveBookmarks(const QList<Anchor> &bookmarks)
{
    if (!m_key.isEmpty()) {
        if (!m_storageReadable || m_settings.status() != QSettings::NoError) {
            QMessageBox::warning(m_preview, tr("Line bookmarks"), tr("Openit could not save the line bookmarks."));
            return false;
        }
        QJsonArray stored;
        for (const auto &entry : bookmarks) {
            stored.append(QJsonObject{{"position", entry.position}, {"before", entry.before}, {"after", entry.after},
                {"revision", QString::fromLatin1(entry.revision.toHex())}});
        }
        const QVariant previous = m_settings.value(m_key);
        m_settings.setValue(m_key, QJsonDocument(stored).toJson(QJsonDocument::Compact));
        m_settings.sync();
        if (m_settings.status() != QSettings::NoError) {
            if (previous.isValid())
                m_settings.setValue(m_key, previous);
            else
                m_settings.remove(m_key);
            QMessageBox::warning(m_preview, tr("Line bookmarks"), tr("Openit could not save the line bookmarks."));
            return false;
        }
    }
    m_bookmarks = bookmarks;
    return true;
}

void ReadingGuide::jump(const Anchor &anchor)
{
    const int position = resolve(anchor);
    if (position < 0)
        return;
    m_current = anchor;
    m_hover = -1;
    QTextCursor cursor(m_preview->document());
    cursor.setPosition(position);
    m_preview->setTextCursor(cursor);
    m_preview->ensureCursorVisible();
    m_preview->setFocus();
    schedule();
}

void ReadingGuide::showBookmarksMenu()
{
    QMenu menu(m_preview);
    if (m_bookmarks.isEmpty())
        menu.addAction(tr("No line bookmarks"))->setEnabled(false);
    else {
        QMenu *remove = menu.addMenu(tr("Remove bookmark"));
        for (qsizetype i = 0; i < m_bookmarks.size(); ++i) {
            const auto entry = m_bookmarks.at(i);
            const auto line = lineAt(resolve(entry));
            const auto quote = entry.after.simplified().replace(u'&', QStringLiteral("&&"));
            const auto label = line.valid() ? tr("Line %1  ·  %2").arg(line.number).arg(quote) : quote;
            auto *item = new QAction(label, &menu);
            menu.insertAction(remove->menuAction(), item);
            item->setEnabled(line.valid());
            connect(item, &QAction::triggered, this, [this, entry] { jump(entry); });
            remove->addAction(label, this, [this, i] {
                auto updated = m_bookmarks;
                updated.removeAt(i);
                if (saveBookmarks(updated))
                    schedule();
            });
        }
    }
    menu.exec(m_preview->viewport()->mapToGlobal(QPoint(14, 14)));
}

bool ReadingGuide::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_preview->viewport())
        return QObject::eventFilter(watched, event);
    const auto type = event->type();
    if (type == QEvent::Resize || type == QEvent::PaletteChange || type == QEvent::Show || type == QEvent::Hide)
        schedule();
    if (type == QEvent::Leave) {
        m_hover = -1;
        schedule();
    }
    if (!available())
        return QObject::eventFilter(watched, event);

    if (type == QEvent::MouseMove) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->buttons() == Qt::NoButton) {
            const QPoint point = mouse->position().toPoint();
            const Line line = lineAt(point);
            const auto gutter = m_bookmark->geometry().adjusted(-6, -1, 6, 1);
            if (line.position != m_hover && (line.valid() || !m_bookmark->isVisible() || !gutter.contains(point))) {
                m_hover = line.position;
                schedule();
            }
        }
    } else if (type == QEvent::MouseButtonPress) {
        m_press = static_cast<QMouseEvent *>(event)->position().toPoint();
    } else if (type == QEvent::MouseButtonRelease) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const QPoint point = mouse->position().toPoint();
        if (mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::NoModifier
            && (point - m_press).manhattanLength() < QApplication::startDragDistance()
            && m_preview->anchorAt(point).isEmpty()) {
            QTimer::singleShot(0, this, [this, point] {
                const Line line = lineAt(point);
                if (available() && line.valid() && !m_preview->textCursor().hasSelection()) {
                    m_current = anchorFor(line);
                    m_hover = -1;
                    paint();
                }
            });
        }
    }
    return QObject::eventFilter(watched, event);
}
