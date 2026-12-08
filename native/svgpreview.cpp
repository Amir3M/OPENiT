#include "svgpreview.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>

namespace {
const QString svgNamespace = QStringLiteral("http://www.w3.org/2000/svg");

struct SvgSymbol {
    QString name;
    QString id;
};

struct SvgDocument {
    QByteArray image;
    QByteArray definitions;
    QList<SvgSymbol> symbols;
    bool drawsImage = false;
};

bool safeHref(QStringView value)
{
    const auto target = value.trimmed();
    return target.startsWith(u'#') || target.startsWith(u"data:image/png;", Qt::CaseInsensitive)
        || target.startsWith(u"data:image/jpeg;", Qt::CaseInsensitive)
        || target.startsWith(u"data:image/gif;", Qt::CaseInsensitive)
        || target.startsWith(u"data:image/webp;", Qt::CaseInsensitive);
}

void startElement(QXmlStreamWriter &writer, const QXmlStreamReader &reader, const QString &name,
                  const QString &newId = {}, bool galleryRoot = false)
{
    writer.writeStartElement(name);
    for (const auto &declaration : reader.namespaceDeclarations())
        writer.writeNamespace(declaration.namespaceUri(), declaration.prefix());
    for (const auto &attribute : reader.attributes()) {
        const auto key = attribute.name();
        if (key.startsWith(u"on", Qt::CaseInsensitive) || attribute.qualifiedName() == u"xml:base"
            || (key == u"href" && !safeHref(attribute.value())) || (!newId.isEmpty() && key == u"id"))
            continue;
        if (galleryRoot && (key == u"display" || key == u"visibility" || key == u"hidden"))
            continue;
        if (galleryRoot && key == u"style") {
            static const QRegularExpression visibility(QStringLiteral(R"((^|;)\s*(display|visibility)\s*:[^;]*)"),
                                                       QRegularExpression::CaseInsensitiveOption);
            const QString style = attribute.value().toString().remove(visibility);
            if (!style.trimmed().isEmpty())
                writer.writeAttribute(attribute.qualifiedName(), style);
        } else {
            writer.writeAttribute(attribute.qualifiedName(), attribute.value());
        }
    }
    if (!newId.isEmpty())
        writer.writeAttribute(u"id", newId);
}

SvgDocument parseSvg(QString source)
{
    QXmlStreamReader root(source);
    if (!root.readNextStartElement())
        return {};
    if (root.name() == u"symbol" || root.name() == u"defs") {
        static const QRegularExpression declaration(QStringLiteral(R"(^\s*<\?xml\s[^?]*\?>)"));
        source.remove(declaration);
        source = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" "
            "xmlns:xlink=\"http://www.w3.org/1999/xlink\">") + source + QStringLiteral("</svg>");
    } else if (root.name() != u"svg") {
        return {};
    }

    const QSet<QString> visibleTags{"a", "circle", "ellipse", "g", "image", "line", "path", "polygon",
                                    "polyline", "rect", "svg", "switch", "text", "use"};
    SvgDocument result;
    QXmlStreamReader reader(source);
    QXmlStreamWriter image(&result.image);
    QXmlStreamWriter definitions(&result.definitions);
    QSet<QString> symbolIds;
    QString idPrefix = QStringLiteral("openit-symbol");
    while (source.contains(idPrefix))
        idPrefix += u'_';
    int depth = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const auto tag = reader.name();
            if (tag == u"script" || tag == u"foreignObject") {
                reader.skipCurrentElement();
                continue;
            }
            if (depth == 0 && (tag != u"svg" || (!reader.namespaceUri().isEmpty()
                                               && reader.namespaceUri() != svgNamespace)))
                return {};
            if (depth == 1 && visibleTags.contains(tag.toString()))
                result.drawsImage = true;
            const QString name = reader.qualifiedName().toString();
            startElement(image, reader, name);
            if (tag == u"symbol") {
                const QString label = reader.attributes().value(u"id").toString();
                QString id = label;
                if (id.isEmpty() || symbolIds.contains(id))
                    id = QStringLiteral("%1-%2").arg(idPrefix).arg(result.symbols.size() + 1);
                symbolIds.insert(id);
                const QString group = name.left(name.size() - tag.size()) + u'g';
                startElement(definitions, reader, group, id);
                result.symbols.append({label, id});
            } else {
                startElement(definitions, reader, name, {}, depth == 0);
            }
            ++depth;
        } else if (reader.isEndElement()) {
            image.writeEndElement();
            definitions.writeEndElement();
            --depth;
        } else if (reader.isCharacters()) {
            image.writeCharacters(reader.text());
            definitions.writeCharacters(reader.text());
        }
    }
    return reader.hasError() || image.hasError() || definitions.hasError() ? SvgDocument() : result;
}

QRectF imageBounds(const QSvgRenderer *renderer, const QString &id)
{
    if (!renderer || !renderer->isValid())
        return {};
    QRectF bounds = id.isEmpty() ? renderer->viewBoxF() : renderer->boundsOnElement(id);
    if (id.isEmpty() && bounds.isEmpty())
        bounds = QRectF(QPointF(), renderer->defaultSize());
    if (bounds.isEmpty() || !std::isfinite(bounds.x()) || !std::isfinite(bounds.y())
        || !std::isfinite(bounds.width()) || !std::isfinite(bounds.height()))
        return {};
    return bounds;
}

void paintVector(QSvgRenderer *renderer, QPainter &painter, const QString &id, const QRectF &bounds)
{
    painter.setRenderHint(QPainter::Antialiasing);
    if (id.isEmpty())
        renderer->render(&painter, bounds);
    else
        renderer->render(&painter, id, bounds);
}
}

class SvgPreview::Canvas final : public QWidget {
public:
    explicit Canvas(QWidget *parent = nullptr) : QWidget(parent) {}
    QSvgRenderer *renderer = nullptr;
    QString id;

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!renderer || !renderer->isValid())
            return;
        QPainter painter(this);
        paintVector(renderer, painter, id, rect());
    }
};

SvgPreview::SvgPreview(QWidget *parent)
    : QWidget(parent),
      m_gallery(new QListWidget(this)), m_scroll(new QScrollArea(this)), m_canvas(new Canvas),
      m_status(new QLabel(this)), m_zoomOut(new QToolButton(this)), m_zoomIn(new QToolButton(this)),
      m_fit(new QToolButton(this)), m_documentRenderer(new QSvgRenderer(this)),
      m_symbolRenderer(new QSvgRenderer(this))
{
    setObjectName("svgPreview");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    auto *tools = new QHBoxLayout;
    tools->setContentsMargins(6, 3, 6, 0);
    m_status->setObjectName("svgStatus");
    tools->addWidget(m_status);
    tools->addStretch();
    const auto add = [&](QToolButton *button, const QString &name, const QString &text, const QString &label) {
        button->setObjectName(name);
        button->setText(text);
        button->setAccessibleName(label);
        button->setToolTip(label);
        tools->addWidget(button);
    };
    add(m_zoomOut, "svgZoomOut", QStringLiteral("−"), tr("Zoom out"));
    add(m_zoomIn, "svgZoomIn", QStringLiteral("+"), tr("Zoom in"));
    add(m_fit, "svgFit", tr("Fit"), tr("Fit SVG to view"));
    layout->addLayout(tools);

    auto *split = new QSplitter(Qt::Horizontal, this);
    m_gallery->setObjectName("svgGallery");
    m_gallery->setAccessibleName(tr("SVG symbols"));
    m_gallery->setViewMode(QListView::IconMode);
    m_gallery->setResizeMode(QListView::Adjust);
    m_gallery->setMovement(QListView::Static);
    m_gallery->setGridSize(QSize(96, 80));
    m_gallery->setIconSize(QSize(44, 44));
    m_gallery->setMinimumWidth(118);
    m_gallery->setMaximumWidth(360);
    m_gallery->hide();
    split->addWidget(m_gallery);
    m_scroll->setObjectName("svgScroll");
    m_scroll->setWidget(m_canvas);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setWidgetResizable(false);
    m_scroll->viewport()->installEventFilter(this);
    m_canvas->installEventFilter(this);
    m_canvas->setObjectName("svgCanvas");
    split->addWidget(m_scroll);
    split->setStretchFactor(1, 1);
    split->setSizes({218, 650});
    layout->addWidget(split, 1);

    connect(m_gallery, &QListWidget::currentRowChanged, this, &SvgPreview::selectImage);
    connect(m_zoomOut, &QToolButton::clicked, this, [this] { changeZoom(m_zoom / 1.25); });
    connect(m_zoomIn, &QToolButton::clicked, this, [this] { changeZoom(m_zoom * 1.25); });
    connect(m_fit, &QToolButton::clicked, this, [this] { changeZoom(1); });
    connect(m_documentRenderer, &QSvgRenderer::repaintNeeded, m_canvas, QOverload<>::of(&QWidget::update));
    connect(m_symbolRenderer, &QSvgRenderer::repaintNeeded, m_canvas, QOverload<>::of(&QWidget::update));
    updateCanvas();
}

void SvgPreview::setSource(const QString &source)
{
    if (m_source == source)
        return;
    const QString selected = m_gallery->currentItem() ? m_gallery->currentItem()->data(Qt::UserRole).toString() : QString();
    m_source = source;
    const auto parsed = parseSvg(source);
    const bool fullImage = !parsed.image.isEmpty() && m_documentRenderer->load(parsed.image);
    const bool symbols = !parsed.symbols.isEmpty() && m_symbolRenderer->load(parsed.definitions);
    const QSignalBlocker updateGallery(m_gallery);
    m_gallery->clear();

    if (fullImage && parsed.drawsImage && symbols)
        m_gallery->addItem(tr("Full image"));
    if (symbols) {
        for (const SvgSymbol &symbol : parsed.symbols) {
            const QRectF bounds = imageBounds(m_symbolRenderer, symbol.id);
            if (bounds.isEmpty() || !m_symbolRenderer->elementExists(symbol.id))
                continue;
            QPixmap thumbnail(44, 44);
            thumbnail.fill(Qt::transparent);
            {
                const QSizeF size = bounds.size().scaled(QSizeF(40, 40), Qt::KeepAspectRatio);
                const QRectF target(QPointF((44 - size.width()) / 2, (44 - size.height()) / 2), size);
                QPainter painter(&thumbnail);
                paintVector(m_symbolRenderer, painter, symbol.id, target);
            }
            const QString label = symbol.name.isEmpty() ? tr("Symbol %1").arg(m_gallery->count() + 1) : symbol.name;
            auto *item = new QListWidgetItem(QIcon(thumbnail), label, m_gallery);
            item->setData(Qt::UserRole, symbol.id);
            item->setToolTip(label);
        }
    }
    const int minimumEntries = fullImage && parsed.drawsImage ? 1 : 0;
    const bool displayGallery = m_gallery->count() > minimumEntries;
    m_gallery->setVisible(displayGallery);
    int row = 0;
    if (!selected.isEmpty()) {
        for (int i = 0; i < m_gallery->count(); ++i)
            if (m_gallery->item(i)->data(Qt::UserRole).toString() == selected)
                row = i;
    }
    if (displayGallery)
        m_gallery->setCurrentRow(row);
    else
        m_gallery->clear();
    m_valid = fullImage || displayGallery;
    if (!m_valid)
        m_zoom = 1;
    selectImage();
}

void SvgPreview::selectImage()
{
    const auto *selected = m_gallery->currentItem();
    m_canvas->id = selected ? selected->data(Qt::UserRole).toString() : QString();
    m_canvas->renderer = !m_valid ? nullptr
        : (m_canvas->id.isEmpty() ? m_documentRenderer : m_symbolRenderer);
    updateCanvas();
}

void SvgPreview::changeZoom(qreal scale)
{
    if (!m_valid)
        return;
    m_zoom = qBound(qreal(0.25), scale, qreal(8));
    updateCanvas();
}

void SvgPreview::updateCanvas()
{
    const QRectF bounds = imageBounds(m_canvas->renderer, m_canvas->id);
    const bool renderable = !bounds.isEmpty();
    m_zoomOut->setEnabled(renderable && m_zoom > 0.25);
    m_zoomIn->setEnabled(renderable && m_zoom < 8);
    m_fit->setEnabled(renderable && m_zoom != 1);
    if (!renderable) {
        m_canvas->hide();
        m_status->setText(m_source.isEmpty() ? tr("SVG preview") : tr("SVG preview is unavailable."));
        return;
    }

    const QSize viewport = m_scroll->viewport()->size();
    const QSizeF available(qMax(1, viewport.width() - 24), qMax(1, viewport.height() - 24));
    QSizeF size = bounds.size().scaled(available, Qt::KeepAspectRatio) * m_zoom;
    if (size.width() > 12000 || size.height() > 12000)
        size.scale(QSizeF(12000, 12000), Qt::KeepAspectRatio);
    m_canvas->resize(qMax(1, qRound(size.width())), qMax(1, qRound(size.height())));
    m_canvas->show();
    m_canvas->update();
    m_status->setText(tr("SVG · %1%").arg(qRound(m_zoom * 100)));
}

bool SvgPreview::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_scroll->viewport() && event->type() == QEvent::Resize)
        updateCanvas();
    if (event->type() == QEvent::Wheel) {
        auto *wheel = static_cast<QWheelEvent *>(event);
        if (wheel->modifiers() & Qt::ControlModifier && wheel->angleDelta().y() != 0) {
            changeZoom(m_zoom * (wheel->angleDelta().y() > 0 ? 1.25 : 0.8));
            wheel->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
