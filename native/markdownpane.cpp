#include "markdownpane.h"
#include "appearance.h"
#include "markdowncommands.h"
#include "markdowneditor.h"
#include "mermaid.h"
#include "previewediting.h"
#include "readingguide.h"
#include "sourcepreview.h"
#include "svgpreview.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCache>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QScopeGuard>
#include <QSaveFile>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextLayout>
#include <QTextList>
#include <QTextTable>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <memory>
#include <utility>

namespace {
constexpr qreal readingGutter = 30;
constexpr qreal codePaddingX = 12;
constexpr qreal codePaddingY = 8;

bool isCodeBlock(const QTextBlockFormat &format)
{
    return format.hasProperty(QTextFormat::BlockCodeLanguage) || format.hasProperty(QTextFormat::BlockCodeFence);
}

bool belongsToCodeBlock(const QTextBlockFormat &format, const QTextBlock &other)
{
    if (!other.isValid() || !isCodeBlock(other.blockFormat()))
        return false;
    const auto next = other.blockFormat();
    return format.property(QTextFormat::BlockCodeLanguage) == next.property(QTextFormat::BlockCodeLanguage)
        && format.property(QTextFormat::BlockCodeFence) == next.property(QTextFormat::BlockCodeFence)
        && format.property(QTextFormat::BlockQuoteLevel) == next.property(QTextFormat::BlockQuoteLevel)
        && format.indent() == next.indent();
}

QString htmlForNativePreview(const QString &source)
{
    static const QRegularExpression link(QStringLiteral(R"(<link\b(?:[^>"']|"[^"]*"|'[^']*')*>)"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression attribute(QStringLiteral(
        R"attr(\s+([\w:-]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>/]+)))attr"));
    QString result;
    qsizetype start = 0;
    auto links = link.globalMatch(source);
    while (links.hasNext()) {
        const auto tag = links.next();
        bool stylesheet = false;
        bool hasType = false;
        auto attributes = attribute.globalMatchView(tag.capturedView());
        while (attributes.hasNext()) {
            const auto part = attributes.next();
            const auto name = part.capturedView(1);
            if (name.compare(u"type", Qt::CaseInsensitive) == 0) {
                hasType = true;
            } else if (name.compare(u"rel", Qt::CaseInsensitive) == 0) {
                const auto rel = part.capturedView(part.lastCapturedIndex()).toString().simplified();
                stylesheet = rel.split(u' ', Qt::SkipEmptyParts).contains(QStringLiteral("stylesheet"), Qt::CaseInsensitive);
            }
        }
        if (stylesheet && !hasType) {
            // Qt 6.8 requires a MIME type even though modern HTML pages omit it.
            const qsizetype offset = tag.capturedStart() + 5;
            result += QStringView(source).sliced(start, offset - start);
            result += QStringLiteral(" type=\"text/css\"");
            start = offset;
        }
    }
    if (!start)
        return source;
    result += QStringView(source).sliced(start);
    return result;
}

void styleMarkdownRuns(const QTextBlock &block, const AppTheme &theme)
{
    static const auto fixedFamilies = openitFixedFont().families();
    const bool fenced = isCodeBlock(block.blockFormat());
    QList<QPair<QTextCursor, QTextCharFormat>> changes;
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const auto piece = it.fragment();
        if (!piece.isValid())
            continue;
        auto format = piece.charFormat();
        if (fenced || format.fontFixedPitch()) {
            format.setFontFamilies(fixedFamilies);
            format.clearProperty(QTextFormat::FontPointSize);
            format.clearProperty(QTextFormat::FontPixelSize);
            if (!fenced) {
                format.setBackground(theme.raised);
                format.setForeground(theme.text);
            }
        }
        if (format.isAnchor())
            format.setForeground(theme.accent);
        if (format == piece.charFormat())
            continue;
        QTextCursor cursor(block);
        cursor.setPosition(piece.position());
        cursor.setPosition(piece.position() + piece.length(), QTextCursor::KeepAnchor);
        changes.emplaceBack(cursor, format);
    }
    for (auto &[cursor, format] : changes)
        cursor.setCharFormat(format);
}

class MarkdownPreview final : public QTextBrowser {
public:
    explicit MarkdownPreview(QWidget *parent) : QTextBrowser(parent)
    {
        // Diagram resources stay outside QTextDocument's image cache so they can change with the palette.
        document()->setResourceProvider([this](const QUrl &url) -> QVariant {
            const auto image = diagrams.constFind(url);
            return image == diagrams.constEnd() ? QVariant() : QVariant::fromValue(image.value());
        });
    }

    ~MarkdownPreview() override
    {
        document()->setResourceProvider({});
    }
    std::function<void(int)> activateTask;
    std::function<bool(int)> canActivateTask;
    std::function<bool(const QMimeData *)> pasteLinks;
    std::function<void(int, const QPoint &)> zoomBy;

    void setReadingWidth(int width)
    {
        readingWidth = width;
        const qreal leftRight = (width > 0 ? qMax(readingGutter, (viewport()->width() - width) / 2.0) : readingGutter)
            / documentScale();
        auto format = document()->rootFrame()->frameFormat();
        if (format.leftMargin() != leftRight || format.rightMargin() != leftRight) {
            format.setLeftMargin(leftRight);
            format.setRightMargin(leftRight);
            document()->rootFrame()->setFrameFormat(format);
        }
        if (!fitPending) {
            fitPending = true;
            QTimer::singleShot(0, this, [this] {
                fitPending = false;
                fitRichContent();
            });
        }
    }

    void setMediaZoom(qreal factor)
    {
        const qreal zoom = qBound(qreal(0.25), factor, qreal(4));
        if (qFuzzyCompare(mediaZoom, zoom))
            return;
        mediaZoom = zoom;
        lastContentWidth = -1;
        fitRichContent();
    }

    void clearRichContent()
    {
        tableLayouts.clear();
        mediaLayouts.clear();
        codeBlocks.clear();
        taskBlocks.clear();
        pressedMarker = -1;
        hoveredMarker = -1;
        ignoredNativeMarker = false;
        lastContentWidth = -1;
    }

    void prepareRichContent(const AppTheme &theme, Qt::LayoutDirection direction, bool markdown)
    {
        codeColor = theme.code;
        QTextCursor edit(document());
        edit.beginEditBlock();
        if (markdown) {
            for (auto *frame : document()->rootFrame()->childFrames()) {
                if (auto *table = qobject_cast<QTextTable *>(frame))
                    styleTable(table, theme, direction);
            }
        }
        for (auto block = document()->begin(); block.isValid(); block = block.next()) {
            if (markdown) {
                const auto format = block.blockFormat();
                if (isCodeBlock(format)) {
                    if (belongsToCodeBlock(format, block.previous()) && !codeBlocks.isEmpty())
                        codeBlocks.last().second = block;
                    else
                        codeBlocks.emplaceBack(block, block);
                }
                if (block.textList() && format.marker() != QTextBlockFormat::MarkerType::NoMarker)
                    taskBlocks.append(block);
            }
            QList<QTextFragment> images;
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto fragment = it.fragment();
                if (fragment.isValid() && fragment.charFormat().isImageFormat())
                    images.append(fragment);
            }
            for (const auto &fragment : images) {
                const auto format = fragment.charFormat().toImageFormat();
                const QImage image = imageResource(format.name());
                if (image.isNull())
                    continue;
                QSizeF size = image.deviceIndependentSize();
                if (format.width() > 0 && format.height() > 0)
                    size.scale(format.width(), format.height(), Qt::KeepAspectRatio);
                else if (format.width() > 0)
                    size *= format.width() / size.width();
                else if (format.height() > 0)
                    size *= format.height() / size.height();
                for (int offset = 0; offset < fragment.length(); ++offset) {
                    QTextCursor imageCursor(document());
                    imageCursor.setPosition(fragment.position() + offset + 1);
                    QTextTable *table = imageCursor.currentTable();
                    const int column = table ? table->cellAt(fragment.position() + offset).column() : -1;
                    mediaLayouts.append(MediaLayout{imageCursor, format.name(), size, table, column, format.maximumWidth()});
                    for (auto &layout : tableLayouts) {
                        if (layout.table == table && column >= 0 && column < layout.preferredWidths.size())
                            layout.preferredWidths[column] = qMax(layout.preferredWidths.at(column),
                                qMin(qreal(460), size.width() + 20));
                    }
                }
            }
            if (markdown && !images.isEmpty() && !QTextCursor(block).currentTable()
                && block.text().trimmed() == QString(QChar::ObjectReplacementCharacter)) {
                auto format = block.blockFormat();
                format.setAlignment(Qt::AlignHCenter);
                format.setTopMargin(qMax(format.topMargin(), qreal(8)));
                format.setBottomMargin(qMax(format.bottomMargin(), qreal(10)));
                QTextCursor(block).setBlockFormat(format);
            }
        }
        setReadingWidth(readingWidth);
        fitRichContent();
        edit.endEditBlock();
    }

    QString renderDiagrams(const QString &text)
    {
        if (!text.contains("mermaid", Qt::CaseInsensitive)) {
            diagrams.clear();
            diagramSources.clear();
            return text;
        }
        static const QRegularExpression opener(QStringLiteral(R"(^ {0,3}(`{3,}|~{3,})([^\r\n]*)$)"));
        renderedDiagramAppearance = diagramAppearance();
        const auto lines = text.split(u'\n');
        QHash<QUrl, QImage> resources;
        QHash<QUrl, QString> sources;
        QStringList rendered;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto opening = opener.match(lines.at(i));
            if (!opening.hasMatch()) {
                rendered.append(lines.at(i));
                continue;
            }
            const QString marker = opening.captured(1);
            const QRegularExpression closer(QStringLiteral("^ {0,3}%1{%2,} *$")
                                                .arg(marker.front()).arg(marker.size()));
            qsizetype end = i + 1;
            while (end < lines.size() && !closer.match(lines.at(end)).hasMatch())
                ++end;
            if (end < lines.size() && opening.captured(2).trimmed().compare("mermaid", Qt::CaseInsensitive) == 0) {
                const QString body = lines.mid(i + 1, end - i - 1).join(u'\n');
                const QString hash = QString::fromLatin1(QCryptographicHash::hash(body.toUtf8(), QCryptographicHash::Sha256).toHex());
                const QUrl url("openit-diagram:/" + hash);
                QString error;
                const QImage renderedImage = cachedDiagram(url, body, renderedDiagramAppearance, &error);
                if (!renderedImage.isNull()) {
                    resources.insert(url, renderedImage);
                    sources.insert(url, body);
                    rendered.append(QStringList{ {}, QStringLiteral("![Mermaid diagram](%1)").arg(url.toString()), {} });
                    i = end;
                    continue;
                }
                rendered.append(error.isEmpty() ? tr("Mermaid diagram syntax is outside the native preview's supported set.")
                                                : error);
                rendered.append(QString());
            }
            while (i <= end && i < lines.size())
                rendered.append(lines.at(i++));
            --i;
        }
        diagrams = std::move(resources);
        diagramSources = std::move(sources);
        return rendered.join(u'\n');
    }

    bool diagramAppearanceChanged() const
    {
        return !diagramSources.isEmpty() && renderedDiagramAppearance != diagramAppearance();
    }

    bool refreshDiagramAppearance()
    {
        if (!diagramAppearanceChanged())
            return true;
        const auto appearance = diagramAppearance();
        QHash<QUrl, QImage> resources;
        for (auto it = diagramSources.constBegin(); it != diagramSources.constEnd(); ++it) {
            const QImage image = cachedDiagram(it.key(), it.value(), appearance);
            if (image.isNull())
                return false;
            resources.insert(it.key(), image);
        }
        renderedDiagramAppearance = appearance;
        diagrams = std::move(resources);
        bool sizeChanged = false;
        for (auto &media : mediaLayouts) {
            const auto image = diagrams.constFind(QUrl(media.name));
            if (image != diagrams.constEnd() && media.size != image->deviceIndependentSize()) {
                media.size = image->deviceIndependentSize();
                sizeChanged = true;
            }
        }
        if (sizeChanged) {
            lastContentWidth = -1;
            fitRichContent();
        }
        viewport()->update();
        return true;
    }

    void recolorRichContent(const AppTheme &theme)
    {
        codeColor = theme.code;
        for (const auto &layout : std::as_const(tableLayouts)) {
            auto *table = layout.table.data();
            if (!table)
                continue;
            auto format = table->format();
            if (format.borderBrush() != QBrush(theme.border)) {
                format.setBorderBrush(theme.border);
                table->setFormat(format);
            }
            for (int row = 0; row < table->rows(); ++row) {
                for (int column = 0; column < table->columns(); ++column) {
                    auto cell = table->cellAt(row, column);
                    if (cell.row() != row || cell.column() != column)
                        continue;
                    auto style = cell.format().toTableCellFormat();
                    colorTableCell(style, row, theme);
                    if (style != cell.format())
                        cell.setFormat(style);
                }
            }
        }
        viewport()->update();
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (!(event->modifiers() & Qt::ControlModifier) || !zoomBy) {
            wheelRemainder = 0;
            QTextBrowser::wheelEvent(event);
            return;
        }
        const int angle = event->angleDelta().y();
        wheelRemainder += angle ? angle : event->pixelDelta().y() * 3;
        const int steps = wheelRemainder / 120;
        wheelRemainder %= 120;
        if (steps)
            zoomBy(steps, event->position().toPoint());
        event->accept();
    }

    void paintEvent(QPaintEvent *event) override
    {
        if (codeBlocks.isEmpty() && tableLayouts.isEmpty() && taskBlocks.isEmpty()) {
            QTextBrowser::paintEvent(event);
            return;
        }
        const auto firstBlock = cursorForPosition(QPoint(viewport()->width() / 2, event->rect().top())).block();
        const auto lastBlock = cursorForPosition(QPoint(viewport()->width() / 2, event->rect().bottom())).block();
        const int first = firstBlock.previous().isValid() ? firstBlock.previous().position() : 0;
        const int last = lastBlock.next().isValid() ? lastBlock.next().position() : document()->characterCount();
        if (!codeBlocks.isEmpty()) {
            QPainter painter(viewport());
            painter.setRenderHint(QPainter::Antialiasing);
            paintCodeBlocks(painter, first, last);
        }
        QTextBrowser::paintEvent(event);
        if (tableLayouts.isEmpty() && taskBlocks.isEmpty())
            return;
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing);
        paintTableCorners(painter, first, last);
        const auto start = std::lower_bound(taskBlocks.cbegin(), taskBlocks.cend(), first,
            [](const QTextBlock &block, int position) { return block.position() < position; });
        for (auto task = start; task != taskBlocks.cend() && task->position() <= last; ++task)
            paintTask(painter, *task);
    }

    bool viewportEvent(QEvent *event) override
    {
        if (event->type() == QEvent::Leave && std::exchange(hoveredMarker, -1) >= 0)
            viewport()->update();
        return QTextBrowser::viewportEvent(event);
    }

    bool canInsertFromMimeData(const QMimeData *source) const override
    {
        return (!isReadOnly() && source && source->hasHtml()) || QTextBrowser::canInsertFromMimeData(source);
    }

    void insertFromMimeData(const QMimeData *source) override
    {
        if (!pasteLinks || !pasteLinks(source))
            QTextBrowser::insertFromMimeData(source);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QTextBrowser::resizeEvent(event);
        setReadingWidth(readingWidth);
    }

    bool event(QEvent *event) override
    {
        const bool handled = QTextBrowser::event(event);
        if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::ScreenChangeInternal)
            setReadingWidth(readingWidth);
        return handled;
    }

    QVariant loadResource(int type, const QUrl &name) override
    {
        QUrl url = document()->baseUrl().resolved(name);
#ifdef Q_OS_WIN
        // QTextImageHandler can paint a raw drive path via QFile, but resource() treats its drive as a URL scheme.
        if (url.scheme().size() == 1 && url.authority().isEmpty() && !url.hasFragment() && !url.hasQuery()) {
            const QString path = QDir::fromNativeSeparators(url.path(QUrl::FullyDecoded));
            if (path.startsWith(u'/'))
                url = QUrl::fromLocalFile(url.scheme() + u':' + path);
        }
#endif
        const bool local = url.isLocalFile() && url.host().isEmpty();
        if (type == QTextDocument::StyleSheetResource && local) {
            QFile style(url.toLocalFile());
            return style.open(QIODevice::ReadOnly) && style.size() <= 1024 * 1024
                ? QVariant(QString::fromUtf8(style.readAll())) : QVariant();
        }
        if (type != QTextDocument::ImageResource)
            return {};
        if (local) {
            QImageReader reader(url.toLocalFile());
            reader.setAutoTransform(true);
            return reader.read();
        }
        if (url.scheme() == "data")
            return QTextBrowser::loadResource(type, url);
        return {};
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        const auto format = imageFormatAt(event->pos());
        if (format.name().isEmpty()) {
            QTextBrowser::contextMenuEvent(event);
            return;
        }
        const QUrl name(format.name());
        const QImage image = imageResource(format.name());
        if (!diagramSources.contains(name)) {
            if (image.isNull()) {
                QTextBrowser::contextMenuEvent(event);
                return;
            }
            std::unique_ptr<QMenu> menu(createStandardContextMenu(event->pos()));
            menu->addSeparator();
            auto *expand = menu->addAction(tr("Expand image…"));
            if (menu->exec(event->globalPos()) == expand)
                expandImage(image, tr("Image preview"));
            return;
        }
        QMenu menu(this);
        auto *expand = menu.addAction(tr("Expand diagram…"));
        auto *copy = menu.addAction(tr("Copy diagram source"));
        auto *save = menu.addAction(tr("Save diagram as SVG…"));
        const auto choice = menu.exec(event->globalPos());
        if (choice == copy) {
            QApplication::clipboard()->setText(diagramSources.value(name));
        } else if (choice == expand) {
            if (!image.isNull())
                expandImage(image, tr("Mermaid diagram"), renderMermaidSvg(diagramSources.value(name), palette()));
        } else if (choice == save) {
            QFileDialog dialog(this, tr("Save diagram"));
            dialog.setOption(QFileDialog::DontUseNativeDialog);
            dialog.setAcceptMode(QFileDialog::AcceptSave);
            dialog.setFileMode(QFileDialog::AnyFile);
            dialog.setNameFilter(tr("SVG image (*.svg)"));
            dialog.setDefaultSuffix("svg");
            dialog.selectFile("diagram.svg");
            if (dialog.exec() != QDialog::Accepted)
                return;
            const QByteArray vector = renderMermaidSvg(diagramSources.value(name), palette());
            QSaveFile file(dialog.selectedFiles().first());
            if (vector.isEmpty() || !file.open(QIODevice::WriteOnly)
                || file.write(vector) != vector.size() || !file.commit()) {
                QMessageBox::warning(this, tr("Openit"), tr("The diagram could not be saved."));
            }
        }
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (isReadOnly() && event->button() == Qt::LeftButton) {
            const auto format = imageFormatAt(event->position().toPoint());
            if (!format.name().isEmpty() && !format.isAnchor()) {
                const QImage image = imageResource(format.name());
                if (!image.isNull()) {
                    event->accept();
                    const auto source = diagramSources.constFind(QUrl(format.name()));
                    if (source != diagramSources.constEnd())
                        expandImage(image, tr("Mermaid diagram"), renderMermaidSvg(source.value(), palette()));
                    else
                        expandImage(image, tr("Image preview"));
                    return;
                }
            }
        }
        QTextBrowser::mouseDoubleClickEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && !taskBlocks.isEmpty()) {
            const auto block = taskAt(event->position());
            if (block.isValid() && canActivateTask && canActivateTask(block.position())) {
                pressedMarker = block.position();
                viewport()->update();
                event->accept();
                return;
            }
            if (!isReadOnly() && !block.isValid()) {
                const auto docPoint = event->position() + previewDocumentOffset(*this);
                if (document()->documentLayout()->blockWithMarkerAt(docPoint).isValid()) {
                    // Qt's original marker hit rectangle is always on the left, even in an RTL list.
                    ignoredNativeMarker = true;
                    setTextCursor(cursorForPosition(event->position().toPoint()));
                    event->accept();
                    return;
                }
            }
        }
        QTextBrowser::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        QTextBrowser::mouseMoveEvent(event);
        if (taskBlocks.isEmpty() || event->buttons() != Qt::NoButton)
            return;
        const auto block = taskAt(event->position());
        const int hovered = block.isValid() && canActivateTask && canActivateTask(block.position()) ? block.position() : -1;
        if (std::exchange(hoveredMarker, hovered) != hovered)
            viewport()->update();
        if (hovered >= 0)
            viewport()->setCursor(Qt::PointingHandCursor);
        else if (viewport()->cursor().shape() == Qt::PointingHandCursor && anchorAt(event->position().toPoint()).isEmpty())
            viewport()->setCursor(Qt::IBeamCursor);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && (pressedMarker >= 0 || ignoredNativeMarker)) {
            const int position = std::exchange(pressedMarker, -1);
            ignoredNativeMarker = false;
            const auto block = taskAt(event->position());
            if (block.isValid() && block.position() == position && activateTask)
                activateTask(position);
            viewport()->update();
            event->accept();
            return;
        }
        QTextBrowser::mouseReleaseEvent(event);
    }

private:
    struct TableLayout {
        QPointer<QTextTable> table;
        QList<qreal> preferredWidths;
        QList<qreal> fittedWidths;
        qreal minimumWidth;
        bool rightAligned;
    };

    struct MediaLayout {
        QTextCursor cursor;
        QString name;
        QSizeF size;
        QPointer<QTextTable> table;
        int column;
        QTextLength maximumWidth;
    };

    void paintCodeBlocks(QPainter &painter, int first, int last) const
    {
        const auto start = std::lower_bound(codeBlocks.cbegin(), codeBlocks.cend(), first,
            [](const auto &group, int position) { return group.second.position() < position; });
        const auto *layout = document()->documentLayout();
        const QPoint scroll = previewDocumentOffset(*this);
        painter.setBrush(codeColor);
        painter.setPen(QPen(palette().color(QPalette::Mid), 1));
        for (auto group = start; group != codeBlocks.cend() && group->first.position() <= last; ++group) {
            const auto &top = group->first;
            const auto &bottom = group->second;
            if (!top.isValid() || !bottom.isValid())
                continue;
            const QRectF topBounds = layout->blockBoundingRect(top);
            const QRectF bottomBounds = layout->blockBoundingRect(bottom);
            const QTextLine line = top.layout()->lineAt(0);
            if (!line.isValid())
                continue;
            const qreal left = top.layout()->position().x() + line.x() - codePaddingX;
            const QRectF card(left, topBounds.top() - codePaddingY, line.width() + 2 * codePaddingX,
                              bottomBounds.bottom() - topBounds.top() + 2 * codePaddingY);
            painter.drawRoundedRect(card.translated(-scroll).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
        }
    }

    void paintTableCorners(QPainter &painter, int first, int last) const
    {
        const auto *layout = document()->documentLayout();
        const QPoint scroll = previewDocumentOffset(*this);
        const qreal scale = documentScale();
        for (const auto &tableLayout : tableLayouts) {
            auto *table = tableLayout.table.data();
            if (!table || table->lastPosition() < first || table->firstPosition() > last)
                continue;
            const auto format = table->format();
            const qreal inset = (format.cellPadding() + format.border()) * scale;
            const auto topLeft = table->cellAt(0, 0).firstCursorPosition().block();
            const auto topRight = table->cellAt(0, table->columns() - 1).firstCursorPosition().block();
            const QRectF leftCell = layout->blockBoundingRect(topLeft);
            const QRectF rightCell = layout->blockBoundingRect(topRight);
            const QTextLine rightLine = topRight.layout()->lineAt(0);
            if (!rightLine.isValid())
                continue;
            qreal bottom = leftCell.bottom();
            for (int column = 0; column < table->columns(); ++column) {
                const auto cell = table->cellAt(table->rows() - 1, column);
                bottom = qMax(bottom, layout->blockBoundingRect(cell.lastCursorPosition().block()).bottom());
            }
            const QRectF bounds = QRectF(leftCell.topLeft(), QPointF(rightCell.left() + rightLine.width(), bottom))
                .adjusted(-inset, -inset, inset, inset).translated(-scroll);
            if (!bounds.isValid())
                continue;
            // Keep the native straight borders and change only the four corners of the cell grid.
            constexpr qreal radius = 9;
            constexpr qreal corner = radius + 2;
            QRegion corners(QRectF(bounds.topLeft() - QPointF(1, 1), QSizeF(corner, corner)).toAlignedRect());
            corners += QRectF(bounds.topRight() - QPointF(corner - 1, 1), QSizeF(corner, corner)).toAlignedRect();
            corners += QRectF(bounds.bottomLeft() - QPointF(1, corner - 1), QSizeF(corner, corner)).toAlignedRect();
            corners += QRectF(bounds.bottomRight() - QPointF(corner - 1, corner - 1), QSizeF(corner, corner)).toAlignedRect();
            const QRectF outline = bounds.adjusted(0.5, 0.5, -0.5, -0.5);
            QPainterPath mask;
            mask.addRect(bounds.adjusted(-1, -1, 1, 1));
            mask.addRoundedRect(outline, radius, radius);
            painter.save();
            painter.setClipRegion(corners, Qt::IntersectClip);
            painter.fillPath(mask, palette().brush(QPalette::Base));
            painter.setPen(QPen(format.borderBrush(), 1));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(outline, radius, radius);
            painter.restore();
        }
    }

    void paintTask(QPainter &painter, const QTextBlock &block) const
    {
        const QRectF check = previewTaskMarkerRect(*this, block);
        if (!check.isValid() || !check.intersects(viewport()->rect()))
            return;
        const bool checked = block.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked;
        const bool hovered = hoveredMarker == block.position();
        const bool pressed = pressedMarker == block.position();
        const QColor accent = palette().color(QPalette::Link);
        const QColor border = checked || hovered || pressed ? accent : palette().color(QPalette::PlaceholderText);
        painter.setBrush(checked ? accent : palette().color(hovered || pressed ? QPalette::AlternateBase : QPalette::Base));
        painter.setPen(QPen(border, 1.2));
        painter.drawRoundedRect(check.adjusted(0.65, 0.65, -0.65, -0.65), 4, 4);
        if (!checked)
            return;
        QPainterPath tick;
        tick.moveTo(check.left() + check.width() * 0.25, check.top() + check.height() * 0.51);
        tick.lineTo(check.left() + check.width() * 0.43, check.top() + check.height() * 0.69);
        tick.lineTo(check.left() + check.width() * 0.76, check.top() + check.height() * 0.32);
        painter.setPen(QPen(palette().color(QPalette::Base), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(tick);
    }

    class MediaCanvas final : public QWidget {
    public:
        MediaCanvas(const QImage &resource, const QByteArray &svg, QWidget *parent)
            : QWidget(parent), image(resource)
        {
            if (!svg.isEmpty())
                vector.load(svg);
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter painter(this);
            if (vector.isValid()) {
                painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
                vector.render(&painter, rect());
            } else {
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(rect(), image);
            }
        }

    private:
        QImage image;
        QSvgRenderer vector;
    };

    QTextImageFormat imageFormatAt(const QPoint &position) const
    {
        const QPointF point = position + previewDocumentOffset(*this);
        if (document()->documentLayout()->hitTest(point, Qt::ExactHit) < 0)
            return {};
        auto cursor = cursorForPosition(position);
        auto format = cursor.charFormat();
        if (!format.isImageFormat() && cursor.movePosition(QTextCursor::NextCharacter))
            format = cursor.charFormat();
        return format.isImageFormat() ? format.toImageFormat() : QTextImageFormat();
    }

    QImage imageResource(const QString &name) const
    {
        const QVariant resource = document()->resource(QTextDocument::ImageResource, QUrl(name));
        if (resource.canConvert<QImage>())
            return resource.value<QImage>();
        if (resource.canConvert<QPixmap>())
            return resource.value<QPixmap>().toImage();
        return QImage::fromData(resource.toByteArray());
    }

    qreal documentScale() const
    {
        // Qt scales image dimensions, frame margins and list indentation to the preview paint device.
        const int defaultDpi = QCoreApplication::testAttribute(Qt::AA_Use96Dpi) ? 96
            : QApplication::primaryScreen() ? qRound(QApplication::primaryScreen()->logicalDotsPerInchY()) : 100;
        const auto *device = document()->documentLayout()->paintDevice();
        return device && defaultDpi > 0 ? qreal(device->logicalDpiY()) / defaultDpi : 1;
    }

    qreal paragraphInset(const QTextBlock &block, qreal scale) const
    {
        const auto format = block.blockFormat();
        int indent = format.indent();
        if (const auto *list = block.textList())
            indent += list->format().indent();
        const qreal margins = format.leftMargin() + format.rightMargin() + qMax(qreal(0), format.textIndent());
        return qMax(qreal(0), indent * document()->indentWidth() + margins / scale);
    }

    QByteArray diagramAppearance() const
    {
        return QApplication::font().key().toUtf8() + '\0' + palette().color(QPalette::Base).name().toUtf8()
            + '\0' + palette().color(QPalette::Text).name().toUtf8() + '\0' + palette().color(QPalette::Link).name().toUtf8();
    }

    QImage cachedDiagram(const QUrl &name, const QString &source, const QByteArray &appearance,
                         QString *error = nullptr) const
    {
        static QCache<QByteArray, QImage> cache(64 * 1024);
        const QByteArray key = name.toEncoded() + '\0' + appearance;
        if (const auto *image = cache.object(key))
            return *image;
        const QImage image = renderMermaid(source, palette(), error);
        if (!image.isNull())
            cache.insert(key, new QImage(image), (image.sizeInBytes() + 1023) / 1024);
        return image;
    }

    static void colorTableCell(QTextTableCellFormat &style, int row, const AppTheme &theme)
    {
        style.setBorderBrush(theme.border);
        style.setBackground(row == 0 ? theme.raised : (row % 2 ? theme.paper : theme.surface));
    }

    void styleTable(QTextTable *table, const AppTheme &theme, Qt::LayoutDirection direction)
    {
        auto format = table->format();
        auto firstCell = table->cellAt(0, 0).firstCursorPosition();
        firstCell.setPosition(table->cellAt(0, 0).lastCursorPosition().position(), QTextCursor::KeepAnchor);
        const QString firstHeading = firstCell.selectedText();
        const bool rtl = direction == Qt::RightToLeft
            || (direction == Qt::LayoutDirectionAuto && firstHeading.isRightToLeft());
        format.setAlignment(Qt::AlignLeft);
        format.setBorder(1);
        format.setBorderBrush(theme.border);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderCollapse(true);
        format.setCellPadding(8);
        format.setTopMargin(8);
        format.setBottomMargin(12);
        format.setHeaderRowCount(1);
        table->setFormat(format);

        const QFontMetricsF metrics(document()->defaultFont());
        const qreal minimum = qBound(qreal(70), metrics.averageCharWidth() * 7 + 16, qreal(126));
        TableLayout layout{table, QList<qreal>(table->columns(), minimum), {}, minimum, rtl};
        for (int row = 0; row < table->rows(); ++row) {
            for (int column = 0; column < table->columns(); ++column) {
                auto cell = table->cellAt(row, column);
                if (cell.row() != row || cell.column() != column)
                    continue;
                auto style = cell.format().toTableCellFormat();
                style.setBorder(1);
                style.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                style.setVerticalAlignment(QTextCharFormat::AlignTop);
                colorTableCell(style, row, theme);
                cell.setFormat(style);

                auto first = cell.firstCursorPosition();
                const int end = cell.lastCursorPosition().position();
                Qt::Alignment columnAlignment;
                if (row == 0 && table->rows() > 1)
                    columnAlignment = table->cellAt(1, column).firstCursorPosition().blockFormat().alignment();
                for (auto block = first.block(); block.isValid() && block.position() <= end; block = block.next()) {
                    const QString text = block.text();
                    auto paragraph = block.blockFormat();
                    const bool textRtl = direction == Qt::RightToLeft
                        || (direction == Qt::LayoutDirectionAuto && text.isRightToLeft());
                    paragraph.setLayoutDirection(textRtl ? Qt::RightToLeft : Qt::LeftToRight);
                    const auto alignment = paragraph.hasProperty(QTextFormat::BlockAlignment)
                        ? paragraph.alignment() : columnAlignment;
                    if (alignment & (Qt::AlignRight | Qt::AlignHCenter))
                        paragraph.setAlignment(Qt::AlignAbsolute | alignment);
                    else
                        paragraph.setAlignment(Qt::AlignAbsolute | (textRtl ? Qt::AlignRight : Qt::AlignLeft));
                    paragraph.setTopMargin(0);
                    paragraph.setBottomMargin(0);
                    if (text.isEmpty() && block.position() < end)
                        paragraph.setLineHeight(1, QTextBlockFormat::FixedHeight);
                    QTextCursor(block).setBlockFormat(paragraph);
                    const qreal length = qMin(qreal(460), metrics.horizontalAdvance(text.left(160)) + 20);
                    layout.preferredWidths[column] = qMax(layout.preferredWidths.at(column), length);
                }
                if (row == 0 && first.position() < end) {
                    first.setPosition(end, QTextCursor::KeepAnchor);
                    QTextCharFormat strong;
                    strong.setFontWeight(QFont::DemiBold);
                    first.mergeCharFormat(strong);
                }
            }
        }
        tableLayouts.append(std::move(layout));
    }

    void fitRichContent()
    {
        const qreal scale = documentScale();
        const auto frame = document()->rootFrame()->frameFormat();
        const qreal insets = qRound(frame.leftMargin() * scale) + qRound(frame.rightMargin() * scale)
            + 2 * (qRound(frame.padding() * scale) + qRound(frame.border() * scale));
        const qreal width = qMax(qreal(1), (viewport()->width() - insets - 4) / scale);
        if (width == lastContentWidth && scale == lastDocumentScale)
            return;
        lastContentWidth = width;
        lastDocumentScale = scale;

        for (auto &layout : tableLayouts) {
            if (!layout.table)
                continue;
            const qreal minimum = layout.minimumWidth * layout.preferredWidths.size();
            qreal preferred = 0;
            for (const auto column : layout.preferredWidths)
                preferred += column;
            const qreal tableWidth = qBound(minimum, preferred * 1.15, qMax(minimum, width));
            const qreal available = tableWidth - minimum;
            const qreal wanted = preferred - minimum;
            QList<QTextLength> constraints;
            layout.fittedWidths.clear();
            for (const auto column : layout.preferredWidths) {
                const qreal share = wanted > 0 ? (column - layout.minimumWidth) / wanted
                                                : qreal(1) / layout.preferredWidths.size();
                const qreal fitted = layout.minimumWidth + available * share;
                layout.fittedWidths.append(fitted);
                constraints.append(QTextLength(QTextLength::FixedLength, fitted));
            }
            auto format = layout.table->format();
            // Qt adds the frame's origin twice when aligning a table right within nonzero document margins.
            const qreal leadingInset = layout.rightAligned ? qMax(qreal(0), width - tableWidth) : 0;
            format.setLeftMargin(leadingInset);
            format.setWidth(QTextLength(QTextLength::FixedLength, tableWidth + leadingInset));
            format.setColumnWidthConstraints(constraints);
            layout.table->setFormat(format);
        }

        QList<QPair<QTextCursor, QTextImageFormat>> changes;
        for (const auto &media : std::as_const(mediaLayouts)) {
            const int position = media.cursor.position();
            if (position < 1 || document()->characterAt(position - 1) != QChar::ObjectReplacementCharacter)
                continue;
            const auto format = media.cursor.charFormat();
            if (!format.isImageFormat() || format.toImageFormat().name() != media.name)
                continue;
            auto image = format.toImageFormat();
            qreal available = width;
            for (const auto &table : std::as_const(tableLayouts)) {
                if (table.table == media.table && media.column >= 0 && media.column < table.fittedWidths.size()) {
                    available = qMax(qreal(1), table.fittedWidths.at(media.column) - 20);
                    break;
                }
            }
            const QTextBlock block = document()->findBlock(position - 1);
            available = qMax(qreal(1), available - paragraphInset(block, scale));
            if (media.maximumWidth.type() != QTextLength::VariableLength && media.maximumWidth.rawValue() > 0)
                available = qMin(available, media.maximumWidth.value(available));
            const qreal ratio = qMin(mediaZoom, available / media.size.width());
            const qreal displayWidth = media.size.width() * ratio;
            const qreal displayHeight = media.size.height() * ratio;
            if (qAbs(image.width() - displayWidth) < 0.5 && qAbs(image.height() - displayHeight) < 0.5
                && !image.hasProperty(QTextFormat::ImageMaxWidth))
                continue;
            image.setWidth(displayWidth);
            image.setHeight(displayHeight);
            image.clearProperty(QTextFormat::ImageMaxWidth);
            auto cursor = media.cursor;
            cursor.setPosition(position - 1, QTextCursor::KeepAnchor);
            changes.emplaceBack(cursor, image);
        }
        if (!changes.isEmpty()) {
            QTextCursor edit(document());
            edit.beginEditBlock();
            for (auto &[cursor, format] : changes)
                cursor.setCharFormat(format);
            edit.endEditBlock();
        }
    }

    void expandImage(const QImage &image, const QString &title, const QByteArray &svg = {})
    {
        QDialog dialog(this);
        dialog.setWindowTitle(title);
        dialog.resize(780, 560);
        auto *box = new QVBoxLayout(&dialog);
        auto *scroll = new QScrollArea(&dialog);
        scroll->setAlignment(Qt::AlignCenter);
        auto *picture = new MediaCanvas(image, svg, scroll);
        scroll->setWidget(picture);
        box->addWidget(scroll, 1);
        auto *zoomRow = new QHBoxLayout();
        zoomRow->addWidget(new QLabel(tr("Zoom"), &dialog));
        auto *zoom = new QSlider(Qt::Horizontal, &dialog);
        zoom->setRange(1, 300);
        zoomRow->addWidget(zoom, 1);
        auto *fit = new QPushButton(tr("Fit"), &dialog);
        zoomRow->addWidget(fit);
        auto *actualSize = new QPushButton(tr("Actual size"), &dialog);
        zoomRow->addWidget(actualSize);
        box->addLayout(zoomRow);
        const QSizeF naturalSize = image.deviceIndependentSize();
        const auto resizeImage = [picture, naturalSize](int percent) {
            const QSize size = (naturalSize * (percent / 100.0)).toSize();
            picture->setFixedSize(size.expandedTo(QSize(1, 1)));
        };
        connect(zoom, &QSlider::valueChanged, &dialog, resizeImage);
        connect(actualSize, &QPushButton::clicked, &dialog, [zoom] { zoom->setValue(100); });
        picture->setFixedSize(1, 1);
        const auto fitImage = [scroll, zoom, naturalSize, resizeImage] {
            const QSize available = scroll->maximumViewportSize() - QSize(12, 12);
            const int percent = qBound(1, qFloor(100 * qMin(available.width() / naturalSize.width(),
                available.height() / naturalSize.height())), 100);
            zoom->setValue(percent);
            resizeImage(percent);
        };
        connect(fit, &QPushButton::clicked, &dialog, fitImage);
        QTimer::singleShot(0, &dialog, fitImage);
        dialog.exec();
    }

    QTextBlock taskAt(const QPointF &position) const
    {
        const auto block = cursorForPosition(position.toPoint()).block();
        const QRectF marker = previewTaskMarkerRect(*this, block);
        return marker.isValid() && marker.adjusted(-3, -2, 3, 2).contains(position) ? block : QTextBlock();
    }

    int pressedMarker = -1;
    int hoveredMarker = -1;
    bool ignoredNativeMarker = false;
    int readingWidth = 0;
    bool fitPending = false;
    qreal lastContentWidth = -1;
    qreal lastDocumentScale = -1;
    qreal mediaZoom = 1;
    QList<TableLayout> tableLayouts;
    QList<MediaLayout> mediaLayouts;
    int wheelRemainder = 0;
    QList<QPair<QTextBlock, QTextBlock>> codeBlocks;
    QList<QTextBlock> taskBlocks;
    QColor codeColor;
    QHash<QUrl, QImage> diagrams;
    QHash<QUrl, QString> diagramSources;
    QByteArray renderedDiagramAppearance;
};

QWidget *labeledPane(const QString &name, QWidget *body, QWidget *parent, QLabel *detail = nullptr)
{
    auto *pane = new QWidget(parent);
    auto *box = new QVBoxLayout(pane);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(0);
    auto *heading = new QFrame(pane);
    heading->setProperty("paneHeading", true);
    auto *headingRow = new QHBoxLayout(heading);
    headingRow->setContentsMargins(2, 0, 2, 0);
    auto *label = new QLabel(name, heading);
    label->setObjectName("paneLabel");
    headingRow->addWidget(label, 1);
    if (detail)
        headingRow->addWidget(detail);
    box->addWidget(heading);
    box->addWidget(body, 1);
    return pane;
}

constexpr int OutlineLevel = Qt::UserRole;

constexpr int minimumOutlineWidth = 144;
constexpr int maximumOutlineWidth = 480;

class OutlineItem final : public QListWidgetItem {
public:
    OutlineItem(const QString &title, int level, Qt::LayoutDirection direction, OutlineItem *parent)
        : QListWidgetItem(title), direction(direction), parent(parent)
    {
        setData(OutlineLevel, level);
    }

    Qt::LayoutDirection direction;
    OutlineItem *parent;
    OutlineItem *visibleParent = nullptr;
    OutlineItem *lastVisibleChild = nullptr;
    bool hasNextVisibleSibling = false;
    int visibleDepth = 0;
};

class OutlineDelegate final : public QStyledItemDelegate {
public:
    explicit OutlineDelegate(QListWidget *list) : QStyledItemDelegate(list), outline(list) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        const auto &heading = *static_cast<const OutlineItem *>(outline->item(index.row()));
        const int rowWidth = outline->viewport()->width();
        const auto area = textArea(QRect(0, 0, rowWidth, 0), heading.visibleDepth);
        return {rowWidth, qCeil(layoutTitle(nullptr, area, item, heading)) + 14};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        const auto &heading = *static_cast<const OutlineItem *>(outline->item(index.row()));
        const bool selected = item.state.testFlag(QStyle::State_Selected);
        const bool hovered = item.state.testFlag(QStyle::State_MouseOver);
        const bool focused = item.state.testFlag(QStyle::State_HasFocus);

        painter->save();
        painter->setClipRect(item.rect);
        painter->setRenderHint(QPainter::Antialiasing);
        if (selected || hovered || focused) {
            const int inset = heading.visibleDepth * levelIndent;
            const auto card = insetRow(item.rect, inset + 1, 2, 2);
            painter->setBrush(selected ? item.palette.highlight() : item.palette.light());
            painter->setPen(focused ? QPen(item.palette.accent().color()) : QPen(Qt::NoPen));
            painter->drawRoundedRect(card, 8, 8);
        }
        paintBranch(painter, item, heading, selected);
        painter->setPen(item.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        layoutTitle(painter, textArea(item.rect, heading.visibleDepth), item, heading);
        painter->restore();
    }

private:
    static constexpr int levelIndent = 10;
    static constexpr int nodeInset = 8;

    QRect insetRow(QRect row, int leading, int trailing, int vertical) const
    {
        if (outline->layoutDirection() == Qt::RightToLeft)
            return row.adjusted(trailing, vertical, -leading, -vertical);
        return row.adjusted(leading, vertical, -trailing, -vertical);
    }

    QRect textArea(QRect row, int depth) const
    {
        return insetRow(row, depth * levelIndent + 18, 8, 7);
    }

    void paintBranch(QPainter *painter, const QStyleOptionViewItem &item, const OutlineItem &heading,
                     bool selected) const
    {
        const QRectF row(item.rect);
        const auto lane = [this, &row](int depth) {
            const qreal inset = nodeInset + depth * levelIndent + 0.5;
            return outline->layoutDirection() == Qt::RightToLeft ? row.right() - inset : row.left() + inset;
        };
        const qreal nodeX = lane(heading.visibleDepth);
        const qreal nodeY = row.center().y();
        auto guideColor = item.palette.color(QPalette::PlaceholderText);
        guideColor.setAlphaF(0.62f);
        painter->setPen(QPen(guideColor, 1, Qt::SolidLine, Qt::FlatCap));

        for (auto *ancestor = heading.visibleParent; ancestor && ancestor->visibleParent;
             ancestor = ancestor->visibleParent) {
            if (ancestor->hasNextVisibleSibling) {
                const qreal x = lane(ancestor->visibleDepth - 1);
                painter->drawLine(QPointF(x, row.top()), QPointF(x, row.bottom()));
            }
        }
        if (heading.visibleParent) {
            const qreal parentX = lane(heading.visibleDepth - 1);
            const qreal end = heading.hasNextVisibleSibling ? row.bottom() : nodeY;
            painter->drawLine(QPointF(parentX, row.top()), QPointF(parentX, end));
            painter->drawLine(QPointF(parentX, nodeY), QPointF(nodeX, nodeY));
        }
        if (heading.lastVisibleChild)
            painter->drawLine(QPointF(nodeX, nodeY), QPointF(nodeX, row.bottom()));

        const bool root = !heading.parent;
        const qreal radius = root ? 3 : 2;
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected || root ? item.palette.accent() : QBrush(guideColor));
        painter->drawEllipse(QPointF(nodeX, nodeY), radius, radius);
    }

    qreal layoutTitle(QPainter *painter, const QRect &area, const QStyleOptionViewItem &item,
                      const OutlineItem &heading) const
    {
        QFont font(item.font);
        if (!heading.parent) {
            font.setWeight(QFont::Bold);
            if (font.pixelSize() > 0)
                font.setPixelSize(font.pixelSize() + 1);
            else
                font.setPointSizeF(font.pointSizeF() + 1);
        } else if (!heading.parent->parent) {
            font.setWeight(QFont::DemiBold);
        }
        QTextOption textOption;
        textOption.setTextDirection(heading.direction);
        textOption.setAlignment(Qt::AlignAbsolute | (outline->layoutDirection() == Qt::RightToLeft
                                                        ? Qt::AlignRight : Qt::AlignLeft));
        textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        QTextLayout layout(item.text, font);
        layout.setTextOption(textOption);
        const int width = qMax(1, area.width());
        QList<QTextLine> lines;
        qreal height = 0;
        layout.beginLayout();
        for (int i = 0; i < 2; ++i) {
            auto line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(width);
            line.setPosition(QPointF(0, height));
            height += line.height();
            lines.append(line);
        }
        layout.endLayout();
        if (painter && !lines.isEmpty()) {
            for (int i = 0; i < lines.size(); ++i) {
                const auto &line = lines.at(i);
                if (i == lines.size() - 1 && line.textStart() + line.textLength() < item.text.size()) {
                    const QFontMetrics metrics(font);
                    const auto remaining = item.text.mid(line.textStart());
                    const auto elided = metrics.elidedText(remaining, Qt::ElideRight, width);
                    QTextOption lastOption(textOption);
                    lastOption.setWrapMode(QTextOption::NoWrap);
                    painter->setFont(font);
                    painter->drawText(QRectF(area.left(), area.top() + line.y(), width, line.height()),
                                      elided, lastOption);
                } else {
                    line.draw(painter, area.topLeft());
                }
            }
        }
        return height;
    }

    QListWidget *outline;
};

QString headingKey(int level, const QString &title)
{
    return QString::number(level) + u'\n' + title.simplified();
}

QHash<QString, QList<int>> sourceHeadingBlocks(const QTextDocument *document)
{
    static const QRegularExpression quote(QStringLiteral(R"(^ {0,3}>[ \t]?)"));
    static const QRegularExpression atx(QStringLiteral(R"(^ {0,3}(#{1,6})(?:[ \t]+(.*)|$))"));
    static const QRegularExpression trailingHashes(QStringLiteral(R"((?:^|[ \t]+)#+[ \t]*$)"));
    static const QRegularExpression setext(QStringLiteral(R"(^ {0,3}(=+|-+)[ \t]*$)"));
    static const QRegularExpression fence(QStringLiteral(R"(^ {0,3}(`{3,}|~{3,})(.*)$)"));
    static const QRegularExpression inlineMarkup(QStringLiteral(R"([\[\]`*_~\\&<>!])"));
    QHash<QString, QList<int>> headings;
    QTextDocument inlinePreview;
    const auto add = [&](int block, int level, QString title) {
        title = title.simplified();
        if (title.contains(inlineMarkup)) {
            inlinePreview.setMarkdown(QString(level, u'#') + u' ' + title,
                {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
            title = inlinePreview.firstBlock().text().simplified();
        }
        if (!title.isEmpty())
            headings[headingKey(level, title)].append(block);
    };
    QString openFence;
    int fenceQuoteDepth = 0;
    int previousQuoteDepth = 0;
    bool inComment = false;
    int paragraphStart = -1;
    QStringList paragraph;
    const auto clearParagraph = [&] { paragraph.clear(); paragraphStart = -1; };
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        QString text = block.text();
        int quoteDepth = 0;
        for (auto marker = quote.match(text); marker.hasMatch(); marker = quote.match(text)) {
            text.remove(0, marker.capturedLength());
            ++quoteDepth;
        }
        if (quoteDepth != previousQuoteDepth)
            clearParagraph();
        previousQuoteDepth = quoteDepth;
        if (!openFence.isEmpty() && quoteDepth < fenceQuoteDepth)
            openFence.clear();
        const auto match = fence.match(text);
        if (match.hasMatch()) {
            const auto delimiter = match.captured(1);
            if (openFence.isEmpty() && !inComment) {
                openFence = delimiter;
                fenceQuoteDepth = quoteDepth;
            } else if (!openFence.isEmpty() && delimiter.front() == openFence.front()
                       && delimiter.size() >= openFence.size() && match.captured(2).trimmed().isEmpty()) {
                openFence.clear();
            }
            clearParagraph();
            continue;
        }
        if (!openFence.isEmpty())
            continue;
        if (inComment || text.trimmed().startsWith("<!--")) {
            inComment = !text.contains("-->");
            clearParagraph();
            continue;
        }
        const auto heading = atx.match(text);
        if (heading.hasMatch()) {
            add(block.blockNumber(), static_cast<int>(heading.capturedLength(1)), heading.captured(2).remove(trailingHashes));
            clearParagraph();
            continue;
        }
        const auto underline = setext.match(text);
        if (underline.hasMatch()) {
            if (paragraphStart >= 0)
                add(paragraphStart, underline.captured(1).startsWith(u'=') ? 1 : 2, paragraph.join(u' '));
            clearParagraph();
            continue;
        }
        if (text.trimmed().isEmpty()) {
            clearParagraph();
            continue;
        }
        if (paragraphStart < 0)
            paragraphStart = block.blockNumber();
        paragraph.append(text.trimmed());
    }
    return headings;
}
}

MarkdownPane::MarkdownPane(QWidget *parent) : QWidget(parent)
{
    editor = new MarkdownEditor(this);
    editor->setObjectName("markdownSource");
    editor->setAccessibleName(tr("Markdown source"));
    editor->setPlaceholderText(tr("Write Markdown here…"));
    editor->setTabStopDistance(32);
    editor->document()->setDocumentMargin(15);
    QFont sourceFont = font();
    sourceFont.setPixelSize(16);
    editor->setFont(sourceFont);

    auto *reading = new MarkdownPreview(this);
    preview = reading;
    preview->setObjectName("markdownPreview");
    preview->setAccessibleName(tr("Markdown preview"));
    preview->setOpenLinks(false);
    preview->setOpenExternalLinks(false);
    preview->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QFont readingFont = font();
    readingFont.setPixelSize(16);
    configuredReadingFont = readingFont;
    preview->setFont(readingFont);
    preview->document()->setDocumentMargin(20);
    reading->zoomBy = [this, reading](int steps, const QPoint &point) {
        const int next = qBound(-4, previewZoomSteps + steps, 12);
        if (next == previewZoomSteps)
            return;
        const auto anchor = preview->cursorForPosition(point);
        const int before = preview->cursorRect(anchor).top();
        previewZoomSteps = next;
        applyReadingFont();
        reading->setMediaZoom(1.0 + previewZoomSteps / 8.0);
        auto *bar = preview->verticalScrollBar();
        bar->setValue(bar->value() + preview->cursorRect(anchor).top() - before);
    };
    reading->activateTask = [this](int position) { toggleTask(position); };
    reading->canActivateTask = [this](int position) { return tasksEnabled && tasksByPreviewPosition.contains(position); };
    connect(preview, &QTextBrowser::anchorClicked, this, [this](const QUrl &link) {
        if (link.isRelative() && link.path().isEmpty() && link.hasFragment()) {
            preview->scrollToAnchor(link.fragment());
            goToFragment(link.fragment());
        } else if (openLink) {
            openLink(preview->document()->baseUrl().resolved(link));
        }
    });

    outline = new QListWidget(this);
    outline->setObjectName("documentOutline");
    outline->setAccessibleName(tr("Document outline"));
    outline->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outline->setResizeMode(QListView::Adjust);
    outline->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    outline->setMouseTracking(true);
    outline->setItemDelegate(new OutlineDelegate(outline));
    connect(outline, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        jumpHeading(outline->row(item));
    });
    connect(outline, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        jumpHeading(outline->row(item));
    });
    outlinePane = new QFrame(this);
    outlinePane->setObjectName("outlinePane");
    outlinePane->setMinimumWidth(minimumOutlineWidth);
    outlinePane->setMaximumWidth(maximumOutlineWidth);
    auto *outlineColumn = new QVBoxLayout(outlinePane);
    outlineColumn->setContentsMargins(8, 8, 8, 7);
    outlineColumn->setSpacing(6);
    auto *outlineHeading = new QLabel(tr("CONTENTS"), outlinePane);
    outlineHeading->setObjectName("outlineHeading");
    outlineColumn->addWidget(outlineHeading);
    outlineFilter = new QLineEdit(outlinePane);
    outlineFilter->setObjectName("outlineFilter");
    outlineFilter->setPlaceholderText(tr("Filter headings"));
    outlineFilter->setClearButtonEnabled(true);
    outlineColumn->addWidget(outlineFilter);
    outlineColumn->addWidget(outline, 1);
    outlineEmpty = new QLabel(outlinePane);
    outlineEmpty->setObjectName("outlineEmpty");
    outlineEmpty->setAlignment(Qt::AlignTop | Qt::AlignLeading);
    outlineEmpty->setWordWrap(true);
    outlineColumn->addWidget(outlineEmpty, 1);
    filterOutline();
    connect(outlineFilter, &QLineEdit::textChanged, this, &MarkdownPane::filterOutline);
    connect(outlineFilter, &QLineEdit::returnPressed, this, [this] {
        for (int row = 0; row < outline->count(); ++row) {
            if (!outline->item(row)->isHidden()) {
                outline->setCurrentRow(row);
                jumpHeading(row);
                break;
            }
        }
    });
    sourceCount = new QLabel(tr("1 line · 0 chars"), this);
    sourceCount->setObjectName("sourceCount");
    sourcePane = labeledPane(tr("SOURCE"), editor, this, sourceCount);
    readingViews = new QStackedWidget(this);
    readingViews->addWidget(preview);
    previewPane = labeledPane(tr("PREVIEW"), readingViews, this);
    splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(3);
    splitter->addWidget(sourcePane);
    splitter->addWidget(previewPane);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    contentsSplitter = new QSplitter(Qt::Horizontal, this);
    contentsSplitter->setObjectName("contentsSplitter");
    contentsSplitter->setChildrenCollapsible(false);
    contentsSplitter->setHandleWidth(6);
    contentsSplitter->addWidget(outlinePane);
    contentsSplitter->addWidget(splitter);
    contentsSplitter->setStretchFactor(0, 0);
    contentsSplitter->setStretchFactor(1, 1);
    contentsSplitter->handle(1)->setToolTip(tr("Drag to resize contents"));
    connect(contentsSplitter, &QSplitter::splitterMoved, this, [this] {
        const int width = outlinePane->width();
        if (width < minimumOutlineWidth || width == outlineWidth)
            return;
        outlineWidth = width;
        if (outlineResized)
            outlineResized(width);
    });
    setOutlineWidth(outlineWidth);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(contentsSplitter);

    renderTimer = new QTimer(this);
    renderTimer->setSingleShot(true);
    renderTimer->setInterval(160);
    editing = new PreviewEditing(preview, editor);
    reading->pasteLinks = [this](const QMimeData *mime) { return editing->pasteLinks(mime); };
    editing->requestRebuild = [this] { rebuild(); };
    editing->rejected = [this](const QString &message) {
        if (previewRejected)
            previewRejected(message);
    };
    editing->slashRequested = [this](const QPoint &point) {
        if (commands)
            commands->popupAfterSlash(point);
    };
    switchPreview();
    connect(renderTimer, &QTimer::timeout, this, &MarkdownPane::rebuild);
    connect(editor, &QPlainTextEdit::textChanged, this, [this] {
        const int lines = editor->blockCount();
        sourceCount->setText((lines == 1 ? tr("1 line") : tr("%1 lines").arg(lines)) + "  ·  "
                             + tr("%1 chars").arg(editor->document()->characterCount() - 1));
        tasksByPreviewPosition.clear();
        if (!editing->isForwardingEdit())
            renderTimer->start();
        if (changed)
            changed();
    });
    connect(editor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        synchronizeScroll(true);
    });
    connect(preview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        synchronizeScroll(false);
    });
}

MarkdownPane::~MarkdownPane()
{
    changed = {};
    // The source preview shares the editor's QTextDocument.
    delete sourceView;
}

QString MarkdownPane::source() const
{
    return editor->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
}

void MarkdownPane::setSource(const QString &text, bool modified)
{
    editor->setPlainText(text);
    editor->document()->setModified(modified);
    rebuild();
}

void MarkdownPane::setFileType(const QString &suffix)
{
    const QStringList markdown { "md", "markdown", "mdown", "mdwn", "mkd" };
    fileType = markdown.contains(suffix) ? QString() : suffix;
    const bool markdownFile = fileType.isEmpty();
    static_cast<MarkdownEditor *>(editor)->setRichMarkdownPasteEnabled(markdownFile);
    applySourceLayout();
    editor->setAccessibleName(markdownFile ? tr("Markdown source") : tr("Source code"));
    editor->setPlaceholderText(markdownFile ? tr("Write Markdown here…") : tr("Edit the source here…"));
    switchPreview();
}

QString MarkdownPane::formatLabel() const
{
    return fileType.isEmpty() ? QStringLiteral("Markdown") : fileType.toUpper();
}

bool MarkdownPane::renderedHtml() const
{
    const bool htmlFile = fileType == "html" || fileType == "htm" || fileType == "xhtml"
        || fileType == "xht" || fileType == "shtml";
    return formatOverride == "html" || (formatOverride.isEmpty() && htmlFile);
}

void MarkdownPane::setView(int mode, bool outlineVisible)
{
    viewMode = mode;
    sourcePane->setVisible(mode != 3);
    previewPane->setVisible(mode != 1);
    const bool showOutline = outlineVisible && outlinePane->isHidden();
    outlinePane->setVisible(outlineVisible);
    if (showOutline) {
        setOutlineWidth(outlineWidth);
        QTimer::singleShot(0, this, [this] { setOutlineWidth(outlineWidth); });
    }
    updatePreviewAppearance();
}

void MarkdownPane::setAppearance(const AppTheme &nextTheme, int size, const QString &sourceFont, int tabWidth,
                                 const QString &readingFont, const QString &persianFont, int width, int lineSpacing)
{
    previewColorsPending = previewColorsPending || theme.accent != nextTheme.accent || theme.code != nextTheme.code
        || theme.paper != nextTheme.paper || theme.surface != nextTheme.surface || theme.raised != nextTheme.raised
        || theme.border != nextTheme.border;
    theme = nextTheme;
    textSize = size;
    sourceFontFamily = sourceFont;
    readingFontFamily = readingFont;
    persianFontFamily = persianFont;
    applySourceLayout();
    const int spaces = qBound(0, tabWidth, 8);
    if (sourceTabWidth != spaces) {
        sourceTabWidth = spaces;
        static_cast<MarkdownEditor *>(editor)->setSourceTabWidth(spaces);
        if (sourceView)
            sourceView->setTabWidth(spaces);
    }
    const int spacing = qBound(100, lineSpacing, 180);
    const bool fontChanged = applyReadingFont();
    previewLayoutPending = previewLayoutPending || fontChanged || readingLineSpacing != spacing;
    readingLineSpacing = spacing;
    if (readingWidth != width) {
        readingWidth = width;
        static_cast<MarkdownPreview *>(preview)->setReadingWidth(width);
    }
    updatePreviewAppearance();
}

void MarkdownPane::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updatePreviewAppearance();
}

void MarkdownPane::setDirection(Qt::LayoutDirection nextDirection)
{
    if (direction == nextDirection)
        return;
    direction = nextDirection;
    auto option = editor->document()->defaultTextOption();
    option.setTextDirection(direction);
    if (direction == Qt::LayoutDirectionAuto)
        option.setAlignment(Qt::AlignLeading);
    else
        option.setAlignment(Qt::AlignAbsolute | (direction == Qt::RightToLeft ? Qt::AlignRight : Qt::AlignLeft));
    editor->document()->setDefaultTextOption(option);
    rebuild();
}

void MarkdownPane::setTextSize(int size)
{
    if (textSize == size)
        return;
    textSize = size;
    applySourceLayout();
    const bool fontChanged = applyReadingFont();
    previewLayoutPending = previewLayoutPending || fontChanged;
    updatePreviewAppearance();
}

void MarkdownPane::applySourceLayout()
{
    QFont sourceFont = fileType.isEmpty() ? openitReadingFont() : openitFixedFont();
    if (!sourceFontFamily.isEmpty())
        sourceFont.setFamily(sourceFontFamily);
    if (textSize > 0)
        sourceFont.setPixelSize(textSize);
    if (editor->font() != sourceFont)
        editor->setFont(sourceFont);
}

bool MarkdownPane::applyReadingFont()
{
    QFont readingFont = openitReadingFont(readingFontFamily, persianFontFamily);
    if (textSize > 0)
        readingFont.setPixelSize(qRound(textSize * (1.0 + previewZoomSteps / 8.0)));
    const bool fontChanged = configuredReadingFont != readingFont;
    configuredReadingFont = readingFont;
    if (preview->font() != readingFont)
        preview->setFont(readingFont);
    return fontChanged;
}

void MarkdownPane::updatePreviewAppearance()
{
    if (!isVisible() || viewMode == 1 || renderTimer->isActive())
        return;
    if (readingViews->currentWidget() != preview || renderedHtml()) {
        previewColorsPending = false;
        previewLayoutPending = false;
        return;
    }
    auto *markdown = static_cast<MarkdownPreview *>(preview);
    if (!previewLayoutPending && !previewColorsPending && !markdown->diagramAppearanceChanged())
        return;
    if (previewLayoutPending || !markdown->refreshDiagramAppearance()) {
        const auto previous = preview->textCursor();
        const int anchor = previous.anchor();
        const int position = previous.position();
        const bool restoreSelection = preview->isReadOnly() && previous.hasSelection();
        rebuild();
        if (restoreSelection) {
            const int scroll = preview->verticalScrollBar()->value();
            QTextCursor cursor(preview->document());
            const int end = preview->document()->characterCount() - 1;
            cursor.setPosition(qMin(anchor, end));
            cursor.setPosition(qMin(position, end), QTextCursor::KeepAnchor);
            preview->setTextCursor(cursor);
            preview->verticalScrollBar()->setValue(scroll);
        }
        return;
    }
    if (!std::exchange(previewColorsPending, false))
        return;

    QTextCursor edit(preview->document());
    edit.beginEditBlock();
    for (auto block = preview->document()->begin(); block.isValid(); block = block.next())
        styleMarkdownRuns(block, theme);
    markdown->recolorRichContent(theme);
    edit.endEditBlock();
}

void MarkdownPane::setWrap(bool enabled)
{
    editor->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
}

void MarkdownPane::setSyncScroll(bool enabled)
{
    syncScroll = enabled;
}

void MarkdownPane::setTasksEnabled(bool enabled)
{
    tasksEnabled = enabled;
    if (sourceView)
        sourceView->setEditingEnabled(enabled);
    editing->setEnabled(enabled && fileType.isEmpty()
        && (formatOverride.isEmpty() || formatOverride == "markdown"));
    rebuild();
}

void MarkdownPane::setPreviewFormat(const QString &format)
{
    formatOverride = format;
    switchPreview();
    setTasksEnabled(tasksEnabled);
}

QString MarkdownPane::previewFormat() const
{
    return formatOverride;
}

void MarkdownPane::switchPreview()
{
    const bool markdown = (fileType.isEmpty() && formatOverride.isEmpty()) || formatOverride == "markdown";
    if (markdown && !commands) {
        commands = new MarkdownCommands(editor);
        commands->rejected = [this](const QString &message) {
            if (previewRejected)
                previewRejected(message);
        };
    } else if (!markdown && commands) {
        delete commands;
        commands = nullptr;
    }
    if (fileType == "svg" && formatOverride.isEmpty()) {
        if (!svgView) {
            svgView = new SvgPreview(readingViews);
            svgView->setObjectName("svgPreview");
            readingViews->addWidget(svgView);
        }
        readingViews->setCurrentWidget(svgView);
        return;
    }
    if (markdown) {
        readingViews->setCurrentWidget(preview);
        delete sourceView;
        sourceView = nullptr;
        return;
    }
    if (!sourceView) {
        sourceView = new SourcePreview(editor, readingViews);
        sourceView->setTabWidth(sourceTabWidth);
        readingViews->addWidget(sourceView);
    }
    const bool html = renderedHtml();
    sourceView->setFileType(html ? QStringLiteral("html") : fileType);
    sourceView->setFormatOverride(html ? QStringLiteral("source") : formatOverride);
    sourceView->setEditingEnabled(tasksEnabled);
    readingViews->setCurrentWidget(html ? static_cast<QWidget *>(preview) : sourceView);
}

void MarkdownPane::rebuild()
{
    renderTimer->stop();
    previewLayoutPending = false;
    previewColorsPending = false;
    editing->beginRebuild();
    QElapsedTimer elapsed;
    const auto finishRebuild = qScopeGuard([this, &elapsed] {
        editing->endRebuild();
        lastRenderMs = elapsed.isValid() ? qMax<qint64>(1, elapsed.elapsed()) : 0;
        if (renderFinished)
            renderFinished();
    });
    const QString text = source();
    const int scroll = preview->verticalScrollBar()->value();
    const int activeHeading = outline->currentRow();
    const auto *activeItem = outline->currentItem();
    const QString activeTitle = activeItem ? activeItem->text() : QString{};
    const int activeLevel = activeItem ? activeItem->data(OutlineLevel).toInt() : 0;
    scrolling = true;

    QTextDocument *doc = preview->document();
    const bool activePreview = readingViews->currentWidget() == preview;
    if (activePreview) {
        static_cast<MarkdownPreview *>(preview)->clearRichContent();
        doc->setLayoutEnabled(false);
    }
    const auto finishLayout = qScopeGuard([this, doc, scroll, activePreview] {
        if (activePreview)
            doc->setLayoutEnabled(true);
        preview->verticalScrollBar()->setValue(scroll);
        scrolling = false;
    });
    doc->setUndoRedoEnabled(false);
    doc->setBaseUrl(file.path().isEmpty() ? QUrl() : QUrl::fromLocalFile(QFileInfo(file.path()).absolutePath() + '/'));
    if (readingViews->currentWidget() != preview || renderedHtml()) {
        outline->clear();
        filterOutline();
        headingSourceBlocks.clear();
        headingPreviewPositions.clear();
        tasksByPreviewPosition.clear();
        if (svgView && readingViews->currentWidget() == svgView)
            svgView->setSource(text);
        else if (readingViews->currentWidget() == preview) {
            if (!text.trimmed().isEmpty())
                elapsed.start();
            doc->setHtml(htmlForNativePreview(text));
            static_cast<MarkdownPreview *>(preview)->prepareRichContent(theme, direction, false);
        }
        return;
    }
    if (!text.trimmed().isEmpty())
        elapsed.start();
    const QString rendered = static_cast<MarkdownPreview *>(preview)->renderDiagrams(text);
    doc->setMarkdown(rendered, { QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML });
    doc->setDocumentMargin(20);
    outline->clear();
    headingPreviewPositions.clear();
    tasksByPreviewPosition.clear();
    QList<QTextBlock> headings;
    QList<QTextBlock> markedBlocks;
    QTextCursor edit(doc);
    edit.beginEditBlock();
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        QTextCursor cursor(block);
        auto format = block.blockFormat();
        const QString blockText = block.text();
        const bool code = isCodeBlock(format);
        const bool rtl = !code && (direction == Qt::RightToLeft
            || (direction == Qt::LayoutDirectionAuto && blockText.isRightToLeft()));
        if (!cursor.currentTable()) {
            format.setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);
            format.setAlignment(Qt::AlignAbsolute | (rtl ? Qt::AlignRight : Qt::AlignLeft));
        }
        if (code) {
            format.setLayoutDirection(Qt::LeftToRight);
            format.setAlignment(Qt::AlignAbsolute | Qt::AlignLeft);
            format.setLeftMargin(format.leftMargin() + codePaddingX);
            format.setRightMargin(format.rightMargin() + codePaddingX);
            if (!belongsToCodeBlock(format, block.previous()))
                format.setTopMargin(2 * codePaddingY + 2);
            if (!belongsToCodeBlock(format, block.next()))
                format.setBottomMargin(2 * codePaddingY + 2);
            format.setNonBreakableLines(false);
        } else if (readingLineSpacing != 100 && !cursor.currentTable()) {
            format.setLineHeight(readingLineSpacing, QTextBlockFormat::ProportionalHeight);
        }
        const bool task = block.textList() && format.marker() != QTextBlockFormat::MarkerType::NoMarker;
        if (task) {
            // Retain Markdown task semantics while painting the visible marker ourselves.
            format.setProperty(QTextFormat::ListStyle, QTextListFormat::ListStyleUndefined);
            format.setTopMargin(qMax(format.topMargin(), qreal(5)));
            format.setBottomMargin(qMax(format.bottomMargin(), qreal(5)));
        }
        if (format != block.blockFormat())
            cursor.setBlockFormat(format);
        const int level = format.headingLevel();
        if (level > 0 && !blockText.trimmed().isEmpty())
            headings.append(block);
        if (task)
            markedBlocks.append(block);

        styleMarkdownRuns(block, theme);
    }
    static_cast<MarkdownPreview *>(preview)->prepareRichContent(theme, direction, true);
    edit.endEditBlock();
    const auto tasks = markdownTasks(text);
    if (tasks.size() == markedBlocks.size()) {
        for (qsizetype i = 0; i < tasks.size(); ++i) {
            const auto marker = markedBlocks[i].blockFormat().marker();
            if (tasks[i].checked != (marker == QTextBlockFormat::MarkerType::Checked)) {
                tasksByPreviewPosition.clear();
                break;
            }
            tasksByPreviewPosition.insert(markedBlocks[i].position(), tasks[i]);
        }
    }
    // Keep the connector gutter on one side even when adjacent titles use different scripts.
    outline->setLayoutDirection(headings.isEmpty() ? layoutDirection()
                                                  : headings.constFirst().blockFormat().layoutDirection());
    QHash<QString, QList<int>> outlineRows;
    QList<OutlineItem *> ancestors;
    for (const auto &block : headings) {
        if (!block.isValid())
            continue;
        const QString title = block.text().simplified();
        const auto format = block.blockFormat();
        const int level = format.headingLevel();
        while (!ancestors.isEmpty() && ancestors.constLast()->data(OutlineLevel).toInt() >= level)
            ancestors.removeLast();
        auto *item = new OutlineItem(title, level, format.layoutDirection(),
                                     ancestors.isEmpty() ? nullptr : ancestors.constLast());
        item->setToolTip(QStringLiteral("<span>%1</span>").arg(title.toHtmlEscaped()));
        outline->addItem(item);
        ancestors.append(item);
        outlineRows[headingKey(level, title)].append(outline->count() - 1);
        headingPreviewPositions.append(block.position());
    }
    headingSourceBlocks = QList<int>(headingPreviewPositions.size(), -1);
    const auto sourceHeadings = sourceHeadingBlocks(editor->document());
    for (auto it = outlineRows.constBegin(); it != outlineRows.constEnd(); ++it) {
        const auto source = sourceHeadings.constFind(it.key());
        if (source != sourceHeadings.constEnd() && source->size() == it->size()) {
            for (qsizetype i = 0; i < it->size(); ++i)
                headingSourceBlocks[(*it)[i]] = (*source)[i];
        }
    }
    filterOutline();
    const auto previousRows = outlineRows.value(headingKey(activeLevel, activeTitle));
    if (!previousRows.isEmpty()) {
        const int row = previousRows.contains(activeHeading) ? activeHeading : previousRows.first();
        if (!outline->item(row)->isHidden())
            outline->setCurrentRow(row);
    }
}

void MarkdownPane::toggleTask(int previewPosition)
{
    if (!tasksEnabled)
        return;
    const auto task = tasksByPreviewPosition.constFind(previewPosition);
    if (task == tasksByPreviewPosition.constEnd())
        return;
    const bool checked = task->checked;
    QTextCursor cursor(editor->document());
    cursor.setPosition(static_cast<int>(task->offset));
    cursor.setPosition(static_cast<int>(task->offset + 1), QTextCursor::KeepAnchor);
    if (cursor.selectedText() != (checked ? QStringLiteral("x") : QStringLiteral(" "))
        && (!checked || cursor.selectedText() != "X"))
        return;
    cursor.beginEditBlock();
    cursor.insertText(checked ? QStringLiteral(" ") : QStringLiteral("x"));
    cursor.endEditBlock();
    rebuild();
}

void MarkdownPane::jumpHeading(int row)
{
    if (row < 0 || row >= headingPreviewPositions.size())
        return;
    scrolling = true;
    QTextCursor rendered(preview->document());
    rendered.setPosition(headingPreviewPositions.at(row));
    preview->setTextCursor(rendered);
    preview->ensureCursorVisible();
    const int sourceBlock = headingSourceBlocks.value(row, -1);
    if (sourceBlock >= 0) {
        const auto block = editor->document()->findBlockByNumber(sourceBlock);
        if (!block.isValid()) {
            scrolling = false;
            return;
        }
        editor->setTextCursor(QTextCursor(block));
        editor->centerCursor();
    }
    scrolling = false;
}

void MarkdownPane::filterOutline()
{
    const QString filter = outlineFilter->text().simplified();
    bool visible = false;
    for (int row = 0; row < outline->count(); ++row) {
        auto *item = static_cast<OutlineItem *>(outline->item(row));
        const bool matches = item->text().contains(filter, Qt::CaseInsensitive);
        item->setHidden(!matches);
        visible |= matches;

        // Parents precede their children, so a hidden parent already knows which ancestor to use.
        auto *parent = item->parent;
        item->visibleParent = parent && parent->isHidden() ? parent->visibleParent : parent;
        item->visibleDepth = item->visibleParent ? item->visibleParent->visibleDepth + 1 : 0;
        item->lastVisibleChild = nullptr;
        item->hasNextVisibleSibling = false;
        if (matches && item->visibleParent) {
            auto *&lastChild = item->visibleParent->lastVisibleChild;
            if (lastChild)
                lastChild->hasNextVisibleSibling = true;
            lastChild = item;
        }
    }
    if (outline->currentItem() && outline->currentItem()->isHidden())
        outline->setCurrentRow(-1);
    outline->setVisible(visible);
    outline->doItemsLayout();
    outlineEmpty->setText(outline->count() ? tr("No matching headings.") : tr("No headings found."));
    outlineEmpty->setVisible(!visible);
}

void MarkdownPane::synchronizeScroll(bool fromEditor)
{
    if (!syncScroll || scrolling || viewMode != 2)
        return;
    QScrollBar *from = fromEditor ? editor->verticalScrollBar() : preview->verticalScrollBar();
    QScrollBar *to = fromEditor ? preview->verticalScrollBar() : editor->verticalScrollBar();
    if (from->maximum() <= 0)
        return;
    scrolling = true;
    to->setValue(qRound(double(from->value()) * to->maximum() / from->maximum()));
    scrolling = false;
}

bool MarkdownPane::find(const QString &term, bool backwards)
{
    if (term.isEmpty()) {
        clearFind();
        return true;
    }
    const bool inPreview = viewMode == 3;
    if (inPreview && sourceView && readingViews->currentWidget() == sourceView)
        return sourceView->find(term, backwards);
    auto *document = inPreview ? preview->document() : editor->document();
    const auto start = inPreview ? preview->textCursor() : editor->textCursor();
    const auto flags = backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    auto match = document->find(term, start, flags);
    if (match.isNull())
        match = document->find(term, backwards ? document->characterCount() - 1 : 0, flags);
    if (match.isNull())
        return false;
    if (inPreview) {
        preview->setTextCursor(match);
        preview->ensureCursorVisible();
    } else {
        editor->setTextCursor(match);
        editor->ensureCursorVisible();
    }
    return true;
}

void MarkdownPane::clearFind()
{
    if (sourceView)
        sourceView->clearFind();
    auto sourceCursor = editor->textCursor();
    sourceCursor.clearSelection();
    editor->setTextCursor(sourceCursor);
    auto renderedCursor = preview->textCursor();
    renderedCursor.clearSelection();
    preview->setTextCursor(renderedCursor);
}

int MarkdownPane::splitPosition() const
{
    const auto sizes = splitter->sizes();
    return sizes[0] + sizes[1] > 0 ? 1000 * sizes[0] / (sizes[0] + sizes[1]) : 500;
}

void MarkdownPane::setSplitPosition(int position)
{
    splitter->setSizes({ position, 1000 - position });
}

void MarkdownPane::setOutlineWidth(int width)
{
    outlineWidth = qBound(minimumOutlineWidth, width, maximumOutlineWidth);
    if (!outlinePane->isHidden()) {
        const int available = contentsSplitter->width() - contentsSplitter->handleWidth();
        contentsSplitter->setSizes({outlineWidth, qMax(1, available - outlineWidth)});
    }
}

void MarkdownPane::goToFragment(const QString &fragment)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    static const QRegularExpression punctuation(QStringLiteral(R"([^\p{L}\p{M}\p{N}_-])"));
    const auto slug = [](QString title) {
        return title.toCaseFolded().trimmed().replace(spaces, "-").remove(punctuation);
    };
    const QString target = slug(fragment);
    for (int i = 0; i < outline->count(); ++i) {
        if (slug(outline->item(i)->text()) == target) {
            outline->setCurrentRow(i);
            jumpHeading(i);
            break;
        }
    }
}

void MarkdownPane::focusOutlineFilter()
{
    outlineFilter->setFocus();
    outlineFilter->selectAll();
}
