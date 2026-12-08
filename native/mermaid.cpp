#include "mermaid.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStringList>
#include <QSvgGenerator>
#include <QTextLayout>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace {

using namespace Qt::StringLiterals;

constexpr int maxSourceLength = 50000;
constexpr int maxNodes = 160;
constexpr int maxEdges = 500;
constexpr qreal outerMargin = 24;
constexpr qreal edgeLabelWidth = 164;

QString tr(const char *text)
{
    return QCoreApplication::translate("Mermaid", text);
}

struct DiagramColors {
    QColor background;
    QColor surface;
    QColor edge;
    QColor accent;
    QColor text;
};

QColor mix(QColor base, QColor accent, qreal weight)
{
    const auto blend = [weight](qreal first, qreal second) { return first * (1 - weight) + second * weight; };
    return QColor::fromRgbF(blend(base.redF(), accent.redF()), blend(base.greenF(), accent.greenF()),
                            blend(base.blueF(), accent.blueF()));
}

DiagramColors diagramColors(const QPalette &palette)
{
    const QColor base = palette.color(QPalette::Base);
    const QColor text = palette.color(QPalette::Text);
    const QColor accent = palette.color(QPalette::Link);
    return {base, mix(base, accent, 0.10), mix(text, accent, 0.40), accent, text};
}

QImage canvas(QSizeF bounds, const DiagramColors &colors)
{
    constexpr int maxSide = 4096;
    if (bounds.isEmpty() || bounds.width() > maxSide || bounds.height() > maxSide
        || bounds.width() * bounds.height() > 9000000) {
        return {};
    }
    QImage image(QSize(qCeil(bounds.width()), qCeil(bounds.height())), QImage::Format_ARGB32_Premultiplied);
    if (!image.isNull())
        image.fill(colors.background);
    return image;
}

class DiagramOutput {
public:
    DiagramOutput(QImage &image, QByteArray *svg)
        : buffer(svg), target(&image)
    {
        if (svg && buffer.open(QIODevice::WriteOnly)) {
            generator.setOutputDevice(&buffer);
            generator.setSize(image.size());
            generator.setViewBox(image.rect());
            generator.setTitle(QStringLiteral("Openit Mermaid diagram"));
            target = &generator;
        }
    }

    QPaintDevice *device() const { return target; }

private:
    QBuffer buffer;
    QSvgGenerator generator;
    QPaintDevice *target;
};

QFont diagramFont()
{
    auto font = QGuiApplication::font();
    font.setPixelSize(15);
    return font;
}

// Measure and draw with the same text layout so wrapping, bidirectional text,
// and fallback fonts occupy the same space in the preview and the SVG export.
class DiagramLabel {
public:
    DiagramLabel(const QString &label, const QFont &font, qreal width,
                 Qt::Alignment alignment = Qt::AlignHCenter)
        : layout(QString(label).replace(u'\n', QChar(QChar::LineSeparator)), font),
          width(width), alignment(alignment)
    {
        QTextOption option(alignment | Qt::AlignAbsolute);
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);
        layout.beginLayout();
        for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(width);
            line.setPosition(QPointF(0, size.height()));
            size.setWidth(qMax(size.width(), qreal(qCeil(line.naturalTextWidth()))));
            size.rheight() += qCeil(line.height());
        }
        layout.endLayout();
    }

    QSizeF extent() const { return size; }

    void draw(QPainter &painter, QRectF box) const
    {
        const qreal x = alignment == Qt::AlignHCenter ? box.center().x() - width / 2 : box.left();
        layout.draw(&painter, QPointF(x, box.center().y() - size.height() / 2));
    }

private:
    QTextLayout layout;
    qreal width;
    Qt::Alignment alignment;
    QSizeF size{0, 0};
};

QString labelText(QString label)
{
    label = label.trimmed();
    if (label.size() >= 2 && label.front() == u'"' && label.back() == u'"')
        label = label.sliced(1, label.size() - 2);
    static const QRegularExpression lineBreak(u"<br\\s*/?>"_s, QRegularExpression::CaseInsensitiveOption);
    return label.replace(lineBreak, u"\n"_s).replace(u"\\\""_s, u"\""_s);
}

QStringList statements(const QString &line)
{
    QStringList result;
    bool quoted = false;
    int nesting = 0;
    qsizetype start = 0;
    for (qsizetype index = 0; index < line.size(); ++index) {
        const QChar character = line[index];
        if (character == u'"' && (index == 0 || line[index - 1] != u'\\'))
            quoted = !quoted;
        if (quoted)
            continue;
        if (character == u'[' || character == u'(' || character == u'{')
            ++nesting;
        if (character == u']' || character == u')' || character == u'}')
            --nesting;
        if (character == u';' && nesting == 0) {
            const auto part = line.sliced(start, index - start).trimmed();
            if (!part.isEmpty())
                result.append(part);
            start = index + 1;
        }
    }
    const auto last = line.sliced(start).trimmed();
    if (!last.isEmpty())
        result.append(last);
    return result;
}

enum class Shape { Box, Rounded, Pill, Circle, Diamond, Subroutine };

struct ParsedNode {
    QString id;
    QString label;
    Shape shape = Shape::Box;
    bool hasLabel = false;
};

void skipSpaces(QStringView text, qsizetype &offset)
{
    while (offset < text.size() && text[offset].isSpace())
        ++offset;
}

bool takeNode(QStringView text, qsizetype &offset, ParsedNode &node)
{
    skipSpaces(text, offset);
    const auto start = offset;
    while (offset < text.size()) {
        const auto character = text[offset];
        if (character.isLetterOrNumber() || character == u'_') {
            ++offset;
        } else if (character == u'-' && offset > start && offset + 1 < text.size()
                   && (text[offset + 1].isLetterOrNumber() || text[offset + 1] == u'_')) {
            ++offset;
        } else {
            break;
        }
    }
    if (offset == start)
        return false;
    node.id = text.sliced(start, offset - start).toString();
    skipSpaces(text, offset);

    struct Wrapper { QStringView open; QStringView close; Shape shape; };
    static constexpr std::array<Wrapper, 7> wrappers = {{
        {u"((", u"))", Shape::Circle}, {u"([", u"])", Shape::Pill},
        {u"[[", u"]]", Shape::Subroutine}, {u"{{", u"}}", Shape::Diamond},
        {u"[", u"]", Shape::Box}, {u"(", u")", Shape::Rounded}, {u"{", u"}", Shape::Diamond},
    }};
    for (const auto &wrapper : wrappers) {
        if (!text.sliced(offset).startsWith(wrapper.open))
            continue;
        const auto labelStart = offset + wrapper.open.size();
        bool quoted = false;
        for (auto end = labelStart; end < text.size(); ++end) {
            if (text[end] == u'"' && (end == labelStart || text[end - 1] != u'\\'))
                quoted = !quoted;
            if (quoted || !text.sliced(end).startsWith(wrapper.close))
                continue;
            node.label = labelText(text.sliced(labelStart, end - labelStart).toString());
            node.shape = wrapper.shape;
            node.hasLabel = true;
            offset = end + wrapper.close.size();
            return !node.label.isEmpty();
        }
        return false;
    }
    return true;
}

struct EdgeStyle {
    QString label;
    bool arrow = true;
    bool startArrow = false;
    bool dashed = false;
    bool thick = false;
    QString startCardinality;
    QString endCardinality;
};

bool takeEdge(QStringView text, qsizetype &offset, EdgeStyle &edge)
{
    skipSpaces(text, offset);
    struct Operator { QStringView value; bool arrow; bool startArrow; bool dashed; bool thick; };
    static constexpr std::array<Operator, 8> operators = {{
        {u"<-->", true, true, false, false}, {u"-.->", true, false, true, false},
        {u"-->", true, false, false, false}, {u"==>", true, false, false, true},
        {u"---", false, false, false, false}, {u"-.-", false, false, true, false},
        {u"===", false, false, false, true}, {u"<---", false, true, false, false},
    }};
    for (const auto &candidate : operators) {
        if (!text.sliced(offset).startsWith(candidate.value))
            continue;
        offset += candidate.value.size();
        edge.arrow = candidate.arrow;
        edge.startArrow = candidate.startArrow;
        edge.dashed = candidate.dashed;
        edge.thick = candidate.thick;
        skipSpaces(text, offset);
        if (offset < text.size() && text[offset] == u'|') {
            const auto end = text.indexOf(u'|', offset + 1);
            if (end < 0)
                return false;
            edge.label = labelText(text.sliced(offset + 1, end - offset - 1).toString());
            offset = end + 1;
        }
        return true;
    }

    static const QRegularExpression labeled(uR"(^(--|-\.|==)[ \t]+(.+?)[ \t]+(-->|\.->|==>))"_s);
    const auto match = labeled.matchView(text.sliced(offset));
    if (!match.hasMatch())
        return false;
    const auto head = match.capturedView(1);
    const auto tail = match.capturedView(3);
    if ((head == u"--" && tail != u"-->") || (head == u"-." && tail != u".->")
        || (head == u"==" && tail != u"==>")) {
        return false;
    }
    edge.label = labelText(match.captured(2));
    edge.dashed = head == u"-.";
    edge.thick = head == u"==";
    offset += match.capturedLength();
    return true;
}

struct FlowNode {
    QString label;
    Shape shape;
    int group;
    QRectF rectangle;
};

struct FlowEdge {
    int from;
    int to;
    EdgeStyle style;
};

struct FlowGroup {
    QString label;
    int parent;
};

struct FlowDiagram {
    QList<FlowNode> nodes;
    QList<FlowEdge> edges;
    QList<FlowGroup> groups;
    QHash<QString, int> indexes;
    bool vertical = true;
    bool reverse = false;

    int nodeIndex(const ParsedNode &node, int group)
    {
        auto found = indexes.constFind(node.id);
        if (found != indexes.constEnd()) {
            auto &known = nodes[*found];
            if (node.hasLabel) {
                known.label = node.label;
                known.shape = node.shape;
            }
            if (known.group < 0 && group >= 0)
                known.group = group;
            return *found;
        }
        const int index = static_cast<int>(nodes.size());
        indexes.insert(node.id, index);
        nodes.append({node.hasLabel ? node.label : node.id, node.shape, group, {}});
        return index;
    }
};

bool parseFlow(const QStringList &lines, FlowDiagram &diagram)
{
    static const QRegularExpression header(uR"(^(?:flowchart|graph)[ \t]+(TD|TB|BT|LR|RL)$)"_s);
    const auto match = header.match(lines.value(0));
    if (!match.hasMatch())
        return false;
    const auto direction = match.capturedView(1);
    diagram.vertical = direction != u"LR" && direction != u"RL";
    diagram.reverse = direction == u"RL" || direction == u"BT";
    int group = -1;
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const QStringView line(lines[index]);
        if (line.startsWith(u"subgraph ")) {
            const auto argument = line.sliced(9).trimmed();
            ParsedNode node;
            qsizetype position = 0;
            const bool named = takeNode(argument, position, node) && node.hasLabel && position == argument.size();
            const QString title = named ? node.label : labelText(argument.toString());
            if (title.isEmpty() || diagram.groups.size() >= 40)
                return false;
            diagram.groups.append({title, group});
            group = static_cast<int>(diagram.groups.size()) - 1;
            continue;
        }
        if (line == u"end") {
            if (group < 0)
                return false;
            group = diagram.groups[group].parent;
            continue;
        }
        if (line.startsWith(u"direction ") && group >= 0 && line.sliced(10).trimmed() == direction)
            continue;

        qsizetype position = 0;
        ParsedNode first;
        if (!takeNode(line, position, first))
            return false;
        auto from = diagram.nodeIndex(first, group);
        skipSpaces(line, position);
        while (position < line.size()) {
            EdgeStyle style;
            ParsedNode node;
            if (!takeEdge(line, position, style) || !takeNode(line, position, node))
                return false;
            const auto to = diagram.nodeIndex(node, group);
            diagram.edges.append({from, to, style});
            if (diagram.edges.size() > maxEdges || diagram.nodes.size() > maxNodes)
                return false;
            from = to;
            skipSpaces(line, position);
        }
    }
    return group < 0 && !diagram.nodes.isEmpty() && diagram.nodes.size() <= maxNodes;
}

QList<int> flowRanks(const FlowDiagram &diagram)
{
    QList<QList<int>> outgoing(diagram.nodes.size());
    for (const auto &edge : diagram.edges) {
        if (edge.from != edge.to)
            outgoing[edge.from].append(edge.to);
    }
    QList<int> order;
    QList<bool> visited(diagram.nodes.size(), false);
    const std::function<void(int)> visit = [&](int node) {
        if (visited[node])
            return;
        visited[node] = true;
        for (const int next : outgoing[node])
            visit(next);
        order.append(node);
    };
    for (int node = 0; node < diagram.nodes.size(); ++node)
        visit(node);

    QList<int> ranks(diagram.nodes.size(), 0);
    QList<bool> ranked(diagram.nodes.size(), false);
    for (auto it = order.crbegin(); it != order.crend(); ++it) {
        ranked[*it] = true;
        for (const int next : outgoing[*it]) {
            if (!ranked[next])
                ranks[next] = qMax(ranks[next], ranks[*it] + 1);
        }
    }
    return ranks;
}

qreal nodeLabelWidth(Shape shape)
{
    return shape == Shape::Diamond ? 162.0 : shape == Shape::Circle ? 186.0 : 228.0;
}

void placeFlow(FlowDiagram &diagram, const QFont &font)
{
    const auto ranks = flowRanks(diagram);
    QList<QList<int>> layers(1 + *std::max_element(ranks.cbegin(), ranks.cend()));
    for (int index = 0; index < diagram.nodes.size(); ++index) {
        auto &node = diagram.nodes[index];
        const auto text = DiagramLabel(node.label, font, nodeLabelWidth(node.shape)).extent();
        qreal width = qMax<qreal>(82, text.width() + 28);
        qreal height = qMax<qreal>(42, text.height() + 18);
        if (node.shape == Shape::Diamond) {
            // The centered half-width by half-height rectangle lies inside the diamond.
            width = qMax<qreal>(82, 2 * text.width() + 32);
            height = qMax<qreal>(52, 2 * text.height() + 20);
        }
        if (node.shape == Shape::Circle) {
            width = qMax<qreal>(60, std::hypot(text.width() + 18, text.height() + 18));
            height = width;
        }
        if (node.shape == Shape::Pill) {
            const qreal radius = height / 2;
            const qreal labelHalfHeight = text.height() / 2;
            width = qMax(width, height + text.width() - 2 * std::sqrt(radius * radius - labelHalfHeight * labelHalfHeight) + 22);
        }
        node.rectangle.setSize(QSizeF(width, height));
        layers[ranks[index]].append(index);
    }
    if (diagram.reverse)
        std::reverse(layers.begin(), layers.end());

    const qreal gutter = diagram.groups.isEmpty() ? 34 : 56;
    const qreal layerGap = diagram.groups.isEmpty() ? 64 : 82;
    QList<qreal> gaps(layers.size(), layerGap);
    for (const auto &edge : diagram.edges) {
        if (edge.style.label.isEmpty() || qAbs(ranks[edge.from] - ranks[edge.to]) != 1)
            continue;
        const int rank = qMin(ranks[edge.from], ranks[edge.to]);
        const auto gap = diagram.reverse ? layers.size() - 2 - rank : rank;
        const auto caption = DiagramLabel(edge.style.label, font, edgeLabelWidth).extent();
        gaps[gap] = qMax(gaps[gap], 24 + (diagram.vertical ? caption.height() : caption.width()));
    }
    const auto laneSize = [&](const QList<int> &layer) {
        qreal total = 0;
        for (const int index : layer)
            total += diagram.vertical ? diagram.nodes[index].rectangle.width() : diagram.nodes[index].rectangle.height();
        return total + gutter * (layer.size() - 1);
    };
    qreal widest = 0;
    for (const auto &layer : layers)
        widest = qMax(widest, laneSize(layer));

    qreal mainOffset = 0;
    for (qsizetype rank = 0; rank < layers.size(); ++rank) {
        auto &layer = layers[rank];
        std::stable_sort(layer.begin(), layer.end(), [&](int a, int b) { return diagram.nodes[a].group < diagram.nodes[b].group; });
        qreal crossOffset = (widest - laneSize(layer)) / 2;
        qreal layerSize = 0;
        for (const int index : layer) {
            const auto &rectangle = diagram.nodes[index].rectangle;
            layerSize = qMax(layerSize, diagram.vertical ? rectangle.height() : rectangle.width());
        }
        for (const int index : layer) {
            auto &rectangle = diagram.nodes[index].rectangle;
            const qreal size = diagram.vertical ? rectangle.height() : rectangle.width();
            const qreal position = mainOffset + (layerSize - size) / 2;
            rectangle.moveTopLeft(diagram.vertical ? QPointF(crossOffset, position) : QPointF(position, crossOffset));
            crossOffset += (diagram.vertical ? rectangle.width() : rectangle.height()) + gutter;
        }
        mainOffset += layerSize + gaps[rank];
    }
}

void arrowHead(QPainter &painter, QPointF end, QPointF tangent, const QColor &color)
{
    constexpr qreal length = 9;
    const qreal size = std::hypot(tangent.x(), tangent.y());
    if (size < 1)
        return;
    const QPointF direction = tangent / size;
    const QPointF perpendicular(-direction.y(), direction.x());
    const QPointF base = end - direction * length;
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPolygon({end, base + perpendicular * 4.5, base - perpendicular * 4.5});
}

void cardinality(QPainter &painter, QPointF end, QPointF tangent, QStringView symbols, const DiagramColors &colors)
{
    const qreal size = std::hypot(tangent.x(), tangent.y());
    if (symbols.isEmpty() || size < 1)
        return;
    const QPointF direction = tangent / size;
    const QPointF perpendicular(-direction.y(), direction.x());
    painter.setPen(QPen(colors.edge, 1.4));
    for (qsizetype index = 0; index < symbols.size(); ++index) {
        const auto center = end - direction * (5 + 9 * index);
        if (symbols[index] == u'o') {
            painter.setBrush(colors.background);
            painter.drawEllipse(center, 3.2, 3.2);
        } else if (symbols[index] == u'|') {
            painter.drawLine(center - perpendicular * 5, center + perpendicular * 5);
        } else {
            const auto tip = center - direction * 7;
            painter.drawLine(tip, center - perpendicular * 5);
            painter.drawLine(tip, center + perpendicular * 5);
        }
    }
}

QPointF boundary(const FlowNode &node, QPointF target)
{
    const QPointF center = node.rectangle.center();
    const QPointF delta = target - center;
    const qreal x = qAbs(delta.x()) / (node.rectangle.width() / 2);
    const qreal y = qAbs(delta.y()) / (node.rectangle.height() / 2);
    qreal denominator = qMax(x, y);
    if (node.shape == Shape::Diamond)
        denominator = x + y;
    if (node.shape == Shape::Circle)
        denominator = std::hypot(x, y);
    return denominator > 0 ? center + delta / denominator : center;
}

struct FlowConnection {
    QPainterPath path;
    QRectF caption;
};

QList<FlowConnection> layoutFlowEdges(const FlowDiagram &diagram, const QFont &font)
{
    QList<FlowConnection> connections;
    for (const auto &edge : diagram.edges) {
        const auto &from = diagram.nodes[edge.from];
        const auto &to = diagram.nodes[edge.to];
        const auto captionSize = edge.style.label.isEmpty() ? QSizeF(0, 0)
            : DiagramLabel(edge.style.label, font, edgeLabelWidth).extent();
        QPointF start = boundary(from, to.rectangle.center());
        QPointF end = boundary(to, from.rectangle.center());
        QPointF startControl = start;
        QPointF endControl = end;
        if (edge.from == edge.to) {
            const qreal top = from.rectangle.top();
            const qreal right = from.rectangle.right();
            start = boundary(from, QPointF(right, top + from.rectangle.height() * 0.24));
            end = boundary(from, QPointF(right, top + from.rectangle.height() * 0.76));
            const qreal reach = qMax<qreal>(44, captionSize.width() * 0.75 + 22);
            startControl = start + QPointF(reach, -20);
            endControl = end + QPointF(reach, 20);
        } else if (diagram.vertical) {
            const qreal midpoint = (start.y() + end.y()) / 2;
            startControl = QPointF(start.x(), midpoint);
            endControl = QPointF(end.x(), midpoint);
        } else {
            const qreal midpoint = (start.x() + end.x()) / 2;
            startControl = QPointF(midpoint, start.y());
            endControl = QPointF(midpoint, end.y());
        }
        QPainterPath path(start);
        path.cubicTo(startControl, endControl, end);
        QRectF caption;
        if (!edge.style.label.isEmpty()) {
            caption = QRectF(QPointF(), captionSize + QSizeF(10, 4));
            caption.moveCenter(path.pointAtPercent(0.5));
        }
        connections.append({path, caption});
    }
    return connections;
}

void paintFlowEdges(QPainter &painter, const FlowDiagram &diagram, const QList<FlowConnection> &connections,
                    const DiagramColors &colors, const QFont &font)
{
    for (qsizetype index = 0; index < diagram.edges.size(); ++index) {
        const auto &edge = diagram.edges[index];
        const auto &[path, caption] = connections[index];
        const auto point = [&path](int position) {
            const auto element = path.elementAt(position);
            return QPointF(element.x, element.y);
        };
        const auto start = point(0);
        const auto startControl = point(1);
        const auto endControl = point(2);
        const auto end = point(3);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(colors.edge, edge.style.thick ? 2.8 : 1.45,
                            edge.style.dashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(path);
        const auto endTangent = end == endControl ? end - start : end - endControl;
        const auto startTangent = start == startControl ? start - end : start - startControl;
        if (edge.style.arrow)
            arrowHead(painter, end, endTangent, colors.edge);
        if (edge.style.startArrow)
            arrowHead(painter, start, startTangent, colors.edge);
        cardinality(painter, start, startTangent, edge.style.startCardinality, colors);
        cardinality(painter, end, endTangent, edge.style.endCardinality, colors);
        if (!caption.isEmpty()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors.background);
            painter.drawRoundedRect(caption, 4, 4);
            painter.setPen(colors.text);
            DiagramLabel(edge.style.label, font, edgeLabelWidth).draw(painter, caption);
        }
    }
}

constexpr qreal groupLabelWidth = 240;

struct FlowGroupBox {
    QRectF bounds;
    qreal headerHeight = 0;
};

QList<FlowGroupBox> layoutGroups(const FlowDiagram &diagram, const QFont &font)
{
    QList<FlowGroupBox> boxes(diagram.groups.size());
    for (const auto &node : diagram.nodes) {
        if (node.group >= 0) {
            auto &bounds = boxes[node.group].bounds;
            bounds = bounds.united(node.rectangle);
        }
    }
    for (qsizetype index = diagram.groups.size(); index > 0; --index) {
        const auto group = index - 1;
        auto &[bounds, headerHeight] = boxes[group];
        if (bounds.isEmpty())
            continue;
        const auto title = DiagramLabel(diagram.groups[group].label, font, groupLabelWidth).extent();
        headerHeight = title.height() + 10;
        const qreal inset = qMax<qreal>(14, (title.width() + 20 - bounds.width()) / 2);
        bounds.adjust(-inset, -headerHeight, inset, 14);
        const auto parent = diagram.groups[group].parent;
        if (parent >= 0)
            boxes[parent].bounds = boxes[parent].bounds.united(bounds);
    }
    return boxes;
}

void paintGroups(QPainter &painter, const FlowDiagram &diagram, const QList<FlowGroupBox> &boxes,
                 const DiagramColors &colors, const QFont &font)
{
    for (qsizetype index = 0; index < boxes.size(); ++index) {
        const auto &[bounds, headerHeight] = boxes[index];
        if (bounds.isEmpty())
            continue;
        painter.setPen(QPen(mix(colors.background, colors.accent, 0.65), 1));
        painter.setBrush(mix(colors.background, colors.accent, 0.045));
        painter.drawRoundedRect(bounds, 9, 9);
        painter.setPen(colors.text);
        DiagramLabel(diagram.groups[index].label, font, groupLabelWidth)
            .draw(painter, QRectF(bounds.topLeft(), QSizeF(bounds.width(), headerHeight)));
    }
}

QImage paintFlow(FlowDiagram &diagram, const DiagramColors &colors, QByteArray *svg)
{
    const auto font = diagramFont();
    placeFlow(diagram, font);
    const auto groups = layoutGroups(diagram, font);
    const auto connections = layoutFlowEdges(diagram, font);
    QRectF bounds;
    for (const auto &node : diagram.nodes)
        bounds |= node.rectangle;
    for (const auto &group : groups)
        bounds |= group.bounds;
    for (const auto &connection : connections)
        bounds = bounds.united(connection.path.controlPointRect()).united(connection.caption);
    bounds.adjust(-outerMargin, -outerMargin, outerMargin, outerMargin);
    auto image = canvas(bounds.size(), colors);
    if (image.isNull())
        return {};
    DiagramOutput output(image, svg);
    QPainter painter(output.device());
    if (svg)
        painter.fillRect(image.rect(), colors.background);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.translate(-bounds.topLeft());
    paintGroups(painter, diagram, groups, colors, font);
    paintFlowEdges(painter, diagram, connections, colors, font);

    for (const auto &node : diagram.nodes) {
        const auto box = node.rectangle;
        painter.setPen(QPen(colors.accent, 1.35));
        painter.setBrush(colors.surface);
        switch (node.shape) {
        case Shape::Box: painter.drawRect(box); break;
        case Shape::Rounded: painter.drawRoundedRect(box, 8, 8); break;
        case Shape::Pill: painter.drawRoundedRect(box, box.height() / 2, box.height() / 2); break;
        case Shape::Circle: painter.drawEllipse(box); break;
        case Shape::Diamond:
            painter.drawPolygon({QPointF(box.center().x(), box.top()), QPointF(box.right(), box.center().y()),
                                 QPointF(box.center().x(), box.bottom()), QPointF(box.left(), box.center().y())});
            break;
        case Shape::Subroutine:
            painter.drawRect(box);
            painter.drawLine(box.topLeft() + QPointF(7, 0), box.bottomLeft() + QPointF(7, 0));
            painter.drawLine(box.topRight() - QPointF(7, 0), box.bottomRight() - QPointF(7, 0));
            break;
        }
        painter.setPen(colors.text);
        DiagramLabel(node.label, font, nodeLabelWidth(node.shape)).draw(painter, box);
    }
    painter.end();
    return image;
}

struct SequenceParticipant { QString name; };
struct SequenceMessage { int from; int to; QString label; bool dashed; bool arrow; };

QImage renderSequence(const QStringList &lines, const DiagramColors &colors, QByteArray *svg)
{
    static const QRegularExpression participant(uR"(^(?:participant|actor)[ \t]+([\p{L}\p{N}_-]+)(?:[ \t]+as[ \t]+(.+))?$)"_s);
    static const QRegularExpression message(uR"(^([\p{L}\p{N}_-]+?)[ \t]*(-->>|->>|-->|->)[ \t]*([\p{L}\p{N}_-]+)[ \t]*:[ \t]*(.*)$)"_s);
    QList<SequenceParticipant> participants;
    QList<SequenceMessage> messages;
    QHash<QString, int> indexes;
    bool numbering = false;
    const auto participantIndex = [&](const QString &id, const QString &title) {
        if (indexes.contains(id)) {
            const int index = indexes.value(id);
            if (!title.isEmpty())
                participants[index].name = title;
            return index;
        }
        const int index = static_cast<int>(participants.size());
        indexes.insert(id, index);
        participants.append({title.isEmpty() ? id : title});
        return index;
    };
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const auto &line = lines[index];
        if (line == u"autonumber") {
            numbering = true;
            continue;
        }
        const auto declaration = participant.match(line);
        if (declaration.hasMatch()) {
            participantIndex(declaration.captured(1), labelText(declaration.captured(2)));
        } else {
            const auto signal = message.match(line);
            if (!signal.hasMatch())
                return {};
            const auto from = participantIndex(signal.captured(1), {});
            const auto to = participantIndex(signal.captured(3), {});
            const auto op = signal.capturedView(2);
            messages.append({from, to, labelText(signal.captured(4)), op.startsWith(u"--"), op.endsWith(u">>")});
        }
        if (participants.size() > 24 || messages.size() > 100)
            return {};
    }
    if (participants.isEmpty())
        return {};

    const auto font = diagramFont();
    constexpr qreal spacing = 162;
    constexpr qreal actorTextWidth = spacing - 36;
    qreal headerHeight = 42;
    for (const auto &actor : participants)
        headerHeight = qMax(headerHeight, DiagramLabel(actor.name, font, actorTextWidth).extent().height() + 14);
    const auto messageTextWidth = [=](const SequenceMessage &item) {
        return item.from == item.to ? spacing / 2 - 8 : std::abs(item.to - item.from) * spacing - 14;
    };
    const auto messageLabel = [numbering](const SequenceMessage &item, qsizetype index) {
        return numbering ? QString::number(index + 1) + u". "_s + item.label : item.label;
    };
    QList<qreal> rowHeights;
    qreal chartHeight = 0;
    for (qsizetype index = 0; index < messages.size(); ++index) {
        const auto &item = messages[index];
        const auto labelHeight = DiagramLabel(messageLabel(item, index), font, messageTextWidth(item)).extent().height();
        const auto height = qMax<qreal>(47, labelHeight + (item.from == item.to ? 34 : 23));
        rowHeights.append(height);
        chartHeight += height;
    }
    chartHeight = qMax<qreal>(chartHeight, 48);
    auto image = canvas(QSizeF(outerMargin * 2 + spacing * participants.size(),
                               outerMargin * 2 + headerHeight + chartHeight + 20), colors);
    if (image.isNull())
        return {};
    DiagramOutput output(image, svg);
    QPainter painter(output.device());
    if (svg)
        painter.fillRect(image.rect(), colors.background);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.setFont(font);
    const auto lane = [&](int index) { return outerMargin + (index + 0.5) * spacing; };
    const qreal timeline = outerMargin + headerHeight;
    for (int index = 0; index < participants.size(); ++index) {
        const qreal x = lane(index);
        const QRectF box(x - spacing / 2 + 11, outerMargin, spacing - 22, headerHeight);
        painter.setBrush(colors.surface);
        painter.setPen(QPen(colors.accent, 1.3));
        painter.drawRoundedRect(box, 7, 7);
        painter.setPen(colors.text);
        DiagramLabel(participants[index].name, font, actorTextWidth).draw(painter, box);
        painter.setPen(QPen(mix(colors.text, colors.background, 0.50), 1, Qt::DashLine));
        painter.drawLine(QPointF(x, timeline), QPointF(x, timeline + chartHeight + 12));
    }
    qreal y = timeline;
    for (qsizetype index = 0; index < messages.size(); ++index) {
        const auto &item = messages[index];
        const qreal left = lane(item.from);
        const qreal right = lane(item.to);
        const qreal rowHeight = rowHeights[index];
        const qreal endY = y + rowHeight - 8;
        const bool self = item.from == item.to;
        const qreal labelX = self ? left + 5 : qMin(left, right) + 6;
        const qreal labelWidth = messageTextWidth(item);
        painter.setPen(colors.text);
        DiagramLabel(messageLabel(item, index), font, labelWidth)
            .draw(painter, QRectF(labelX, y + 3, labelWidth, rowHeight - (self ? 28 : 14)));
        painter.setPen(QPen(colors.edge, 1.4, item.dashed ? Qt::DashLine : Qt::SolidLine));
        if (self) {
            QPainterPath loop(QPointF(left, endY - 13));
            loop.lineTo(left + 33, endY - 13);
            loop.lineTo(left + 33, endY);
            loop.lineTo(left, endY);
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(loop);
        } else {
            painter.drawLine(QPointF(left, endY), QPointF(right, endY));
        }
        if (item.arrow)
            arrowHead(painter, QPointF(right, endY), QPointF(self ? -1 : right - left, 0), colors.edge);
        y += rowHeight;
    }
    painter.end();
    return image;
}

QImage renderPie(const QStringList &lines, const DiagramColors &colors, QByteArray *svg)
{
    static const QRegularExpression header(uR"(^(pie)(?:[ \t]+showData)?(?:[ \t]+title[ \t]+(.*))?$)"_s);
    static const QRegularExpression entry(uR"pie(^"((?:\\"|[^"])*)"[ \t]*:[ \t]*([0-9]+(?:\.[0-9]+)?)$)pie"_s);
    const auto title = header.match(lines.value(0));
    if (!title.hasMatch() || lines.size() < 2 || lines.size() > 25)
        return {};

    struct Sector { QString label; qreal value; };
    QList<Sector> sectors;
    qreal total = 0;
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const auto match = entry.match(lines[index]);
        if (!match.hasMatch())
            return {};
        bool converted = false;
        const auto value = match.captured(2).toDouble(&converted);
        if (!converted || !std::isfinite(value))
            return {};
        sectors.append({labelText(match.captured(1)), value});
        total += value;
    }
    if (total <= 0 || !std::isfinite(total))
        return {};

    const auto font = diagramFont();
    const QString titleText = labelText(title.captured(2));
    constexpr qreal diameter = 208;
    constexpr qreal legendLabelWidth = 224;
    constexpr qreal markerWidth = 24;
    constexpr qreal titleWidth = diameter + outerMargin + markerWidth + legendLabelWidth;
    const DiagramLabel chartTitle(titleText, font, titleWidth);
    const qreal titleHeight = titleText.isEmpty() ? 0 : chartTitle.extent().height() + 14;
    QStringList labels;
    QList<qreal> rowHeights;
    qreal legendHeight = 0;
    for (const auto &sector : sectors) {
        const auto label = sector.label + u" ("_s + QString::number(100 * sector.value / total, 'f', 1) + u"%)"_s;
        const auto rowHeight = qMax<qreal>(28, DiagramLabel(label, font, legendLabelWidth, Qt::AlignLeft).extent().height() + 10);
        labels.append(label);
        rowHeights.append(rowHeight);
        legendHeight += rowHeight;
    }
    const qreal contentHeight = qMax(diameter, legendHeight);
    const auto pieStart = outerMargin + titleHeight;
    auto image = canvas(QSizeF(titleWidth + 2 * outerMargin, pieStart + contentHeight + outerMargin), colors);
    if (image.isNull())
        return {};
    DiagramOutput output(image, svg);
    QPainter painter(output.device());
    if (svg)
        painter.fillRect(image.rect(), colors.background);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(colors.text);
    chartTitle.draw(painter, QRectF(outerMargin, outerMargin, titleWidth, titleHeight));

    const QRectF disc(outerMargin, pieStart + (contentHeight - diameter) / 2, diameter, diameter);
    constexpr int fullCircle = 360 * 16;
    int start = 90 * 16;
    qreal consumed = 0;
    qreal labelY = pieStart + (contentHeight - legendHeight) / 2;
    const qreal labelX = disc.right() + outerMargin;
    for (qsizetype index = 0; index < sectors.size(); ++index) {
        const auto &sector = sectors[index];
        const auto hue = std::fmod(0.36 + static_cast<double>(index) * 0.618, 1.0);
        const auto shade = QColor::fromHsvF(static_cast<float>(hue), 0.55f, 0.74f);
        const auto fill = index == 0 ? colors.accent : mix(shade, colors.accent, 0.18);
        consumed += sector.value;
        const int end = 90 * 16 - qRound(fullCircle * consumed / total);
        painter.setBrush(fill);
        painter.setPen(QPen(colors.background, 2));
        painter.drawPie(disc, start, end - start);
        const qreal rowHeight = rowHeights[index];
        painter.drawRoundedRect(QRectF(labelX, labelY + (rowHeight - 16) / 2, 16, 16), 3, 3);
        start = end;
        painter.setPen(colors.text);
        DiagramLabel(labels[index], font, legendLabelWidth, Qt::AlignLeft)
            .draw(painter, QRectF(labelX + markerWidth, labelY, legendLabelWidth, rowHeight));
        labelY += rowHeight;
    }
    painter.end();
    return image;
}

QImage renderMindmap(const QStringList &rawLines, const DiagramColors &colors, QByteArray *svg)
{
    FlowDiagram diagram;
    struct Level { int indentation; int node; };
    QList<Level> levels;
    for (qsizetype index = 1; index < rawLines.size(); ++index) {
        const auto &raw = rawLines[index];
        int indentation = 0;
        for (const auto character : raw) {
            if (!character.isSpace())
                break;
            indentation += character == u'\t' ? 4 - indentation % 4 : 1;
        }
        while (!levels.isEmpty() && levels.last().indentation >= indentation)
            levels.removeLast();
        if (levels.isEmpty() && !diagram.nodes.isEmpty())
            return {};

        const auto title = raw.trimmed();
        ParsedNode parsed;
        qsizetype position = 0;
        const bool shaped = takeNode(QStringView(title), position, parsed) && parsed.hasLabel && position == title.size();
        const QString label = shaped ? parsed.label : labelText(title);
        if (label.isEmpty() || label.startsWith(u"::") || diagram.nodes.size() >= maxNodes)
            return {};
        const auto node = static_cast<int>(diagram.nodes.size());
        diagram.nodes.append({label, shaped ? parsed.shape : Shape::Rounded, -1, {}});
        if (!levels.isEmpty()) {
            EdgeStyle style;
            style.arrow = false;
            diagram.edges.append({levels.last().node, node, style});
        }
        levels.append({indentation, node});
    }
    return diagram.nodes.isEmpty() ? QImage() : paintFlow(diagram, colors, svg);
}

QImage renderRelationships(const QStringList &lines, const DiagramColors &colors, QByteArray *svg)
{
    static const QRegularExpression relationship(uR"(^([\p{L}\p{N}_-]+)[ \t]+([|}o]{2})(--|\.\.)([|{o]{2})[ \t]+([\p{L}\p{N}_-]+)[ \t]*:[ \t]*(.+)$)"_s);
    static const QRegularExpression entity(uR"(^([\p{L}\p{N}_-]+)([ \t]*\{)?$)"_s);
    FlowDiagram diagram;
    int fieldsFor = -1;
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const auto &line = lines[index];
        if (fieldsFor >= 0) {
            if (line == u"}")
                fieldsFor = -1;
            else
                diagram.nodes[fieldsFor].label += u'\n' + line;
            continue;
        }
        const auto match = relationship.match(line);
        if (match.hasMatch()) {
            const auto from = diagram.nodeIndex({match.captured(1), {}, Shape::Box, false}, -1);
            const auto to = diagram.nodeIndex({match.captured(5), {}, Shape::Box, false}, -1);
            EdgeStyle style;
            style.arrow = false;
            style.dashed = match.capturedView(3) == u"..";
            style.startCardinality = match.captured(2);
            style.endCardinality = match.captured(4);
            std::reverse(style.endCardinality.begin(), style.endCardinality.end());
            style.label = labelText(match.captured(6));
            diagram.edges.append({from, to, style});
        } else {
            const auto declaration = entity.match(line);
            if (!declaration.hasMatch())
                return {};
            const auto start = diagram.nodeIndex({declaration.captured(1), {}, Shape::Box, false}, -1);
            if (declaration.hasCaptured(2))
                fieldsFor = start;
        }
        if (diagram.nodes.size() > maxNodes || diagram.edges.size() > maxEdges)
            return {};
    }
    return fieldsFor < 0 && !diagram.nodes.isEmpty() ? paintFlow(diagram, colors, svg) : QImage();
}

QImage renderArchitecture(const QStringList &lines, const DiagramColors &colors, QByteArray *svg)
{
    static const QRegularExpression service(uR"(^service[ \t]+([\p{L}\p{N}_-]+)\(([\p{L}\p{N}_-]+)\)\[(.+)\]$)"_s);
    static const QRegularExpression relation(uR"(^([\p{L}\p{N}_-]+):([LRTB])[ \t]*(<)?--(>)?[ \t]*([LRTB]):([\p{L}\p{N}_-]+)$)"_s);
    FlowDiagram diagram;
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const auto &line = lines[index];
        const auto declaration = service.match(line);
        if (declaration.hasMatch()) {
            const auto label = labelText(declaration.captured(3)) + u'\n' + declaration.captured(2);
            diagram.nodeIndex({declaration.captured(1), label, Shape::Rounded, true}, -1);
        } else {
            const auto link = relation.match(line);
            if (!link.hasMatch())
                return {};
            const auto from = diagram.nodeIndex({link.captured(1), {}, Shape::Rounded, false}, -1);
            const auto to = diagram.nodeIndex({link.captured(6), {}, Shape::Rounded, false}, -1);
            EdgeStyle style;
            style.arrow = link.hasCaptured(4);
            style.startArrow = link.hasCaptured(3);
            diagram.edges.append({from, to, style});
            if (diagram.edges.size() == 1) {
                const auto port = link.capturedView(2);
                diagram.vertical = port == u"T" || port == u"B";
                diagram.reverse = port == u"L" || port == u"T";
            }
        }
        if (diagram.nodes.size() > maxNodes || diagram.edges.size() > maxEdges)
            return {};
    }
    return diagram.nodes.isEmpty() ? QImage() : paintFlow(diagram, colors, svg);
}

} // namespace

static QImage renderDiagram(const QString &source, const QPalette &palette, QString *error, QByteArray *svg)
{
    if (error)
        error->clear();
    if (source.size() > maxSourceLength) {
        if (error)
            *error = tr("This Mermaid diagram exceeds the preview size limit.");
        return {};
    }
    QStringList lines;
    QStringList rawLines;
    for (const auto &raw : source.split(u'\n')) {
        const auto line = raw.trimmed();
        if (line.startsWith(u"%%{") || line.contains(u"$$")) {
            if (error)
                *error = tr("This diagram uses Mermaid configuration or mathematical labels.");
            return {};
        }
        if (!line.isEmpty() && !line.startsWith(u"%%")) {
            lines.append(statements(line));
            rawLines.append(raw);
        }
    }
    const auto colors = diagramColors(palette);
    QImage result;
    const auto header = lines.value(0);
    if (header == u"sequenceDiagram") {
        result = renderSequence(lines, colors, svg);
    } else if (header.startsWith(u"pie")) {
        result = renderPie(lines, colors, svg);
    } else if (header == u"mindmap") {
        result = renderMindmap(rawLines, colors, svg);
    } else if (header == u"erDiagram") {
        result = renderRelationships(lines, colors, svg);
    } else if (header == u"architecture-beta") {
        result = renderArchitecture(lines, colors, svg);
    } else {
        FlowDiagram diagram;
        if (parseFlow(lines, diagram))
            result = paintFlow(diagram, colors, svg);
    }
    if (result.isNull() && error)
        *error = tr("This Mermaid syntax or layout is outside the native preview's supported range.");
    return result;
}

QImage renderMermaid(const QString &source, const QPalette &palette, QString *error)
{
    return renderDiagram(source, palette, error, nullptr);
}

QByteArray renderMermaidSvg(const QString &source, const QPalette &palette, QString *error)
{
    QByteArray bytes;
    const QImage extent = renderDiagram(source, palette, error, &bytes);
    if (extent.isNull() || bytes.isEmpty())
        return {};
    QString svg = QString::fromUtf8(bytes);
    const qsizetype start = svg.indexOf("<svg");
    const qsizetype end = svg.indexOf(u'>', start);
    if (start >= 0 && end > start) {
        QString tag = svg.mid(start, end - start);
        tag.replace(QRegularExpression(QStringLiteral(R"(\bwidth="[^"]*")")),
                    QStringLiteral("width=\"%1px\"").arg(extent.width()));
        tag.replace(QRegularExpression(QStringLiteral(R"(\bheight="[^"]*")")),
                    QStringLiteral("height=\"%1px\"").arg(extent.height()));
        svg.replace(start, end - start, tag);
    }
    return svg.toUtf8();
}
