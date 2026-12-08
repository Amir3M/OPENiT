#include "pdfviewer.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPdfBookmarkModel>
#include <QPdfDocument>
#include <QPdfLink>
#include <QPdfPageNavigator>
#include <QPdfPageSelector>
#include <QPdfSearchModel>
#include <QPdfSelection>
#include <QPdfView>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringView>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {

class ZoomablePdfView final : public QPdfView
{
public:
    using QPdfView::QPdfView;

    void adjustZoom(qreal multiplier)
    {
        qreal factor = zoomFactor();
        if (zoomMode() == ZoomMode::FitToWidth && document()) {
            // Qt's zoomFactor() reports the stored custom factor even in fit mode.
            const auto margins = documentMargins();
            const int availableWidth = viewport()->width() - margins.left() - margins.right();
            const auto page = document()->pagePointSize(pageNavigator()->currentPage());
            const auto *screen = QGuiApplication::primaryScreen();
            const int naturalWidth = qRound(page.width() * (screen ? screen->logicalDotsPerInch() : 96.0) / 72.0);
            if (availableWidth > 0 && naturalWidth > 0)
                factor = qreal(availableWidth) / naturalWidth;
        }
        setZoomFactor(std::clamp(factor * multiplier, qreal(0.2), qreal(5)));
        setZoomMode(ZoomMode::Custom);
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (!(event->modifiers() & Qt::ControlModifier)) {
            wheelRemainder_ = 0;
            QPdfView::wheelEvent(event);
            return;
        }
        const int angle = event->angleDelta().y();
        wheelRemainder_ += angle ? angle : event->pixelDelta().y() * 3;
        const auto steps = wheelRemainder_ / 120;
        wheelRemainder_ %= 120;
        if (steps)
            adjustZoom(std::pow(qreal(1.25), steps));
        event->accept();
    }

private:
    int wheelRemainder_ = 0;
};

class AnnotationPage final : public QWidget
{
public:
    AnnotationPage(QPdfDocument *document, int page, PdfAnnotation::Kind kind, QWidget *parent)
        : QWidget(parent), document_(document), page_(page), kind_(kind), pageSize_(document->pagePointSize(page))
    {
        setCursor(Qt::CrossCursor);
        const QSize display = pageSize_.toSize().scaled(680, 610, Qt::KeepAspectRatio);
        setFixedSize(display);
        image_ = document_->render(page_, display * devicePixelRatioF());
    }

    QList<QRectF> regions() const { return regions_; }
    QString selection() const { return selection_; }

    void setTint(const QColor &color)
    {
        tint_ = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::white);
        painter.drawImage(rect(), image_);
        painter.scale(width() / pageSize_.width(), height() / pageSize_.height());
        QColor overlay = tint_;
        overlay.setAlpha(110);
        for (const QRectF &region : regions_)
            painter.fillRect(region, overlay);
        if (dragging_) {
            painter.setBrush(overlay);
            painter.setPen(tint_.darker());
            painter.drawRect(QRectF(start_, end_).normalized());
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        dragging_ = true;
        start_ = end_ = pagePoint(event->position());
        regions_.clear();
        selection_.clear();
        update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (dragging_) {
            end_ = pagePoint(event->position());
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (!dragging_ || event->button() != Qt::LeftButton)
            return;
        dragging_ = false;
        end_ = pagePoint(event->position());
        if (kind_ == PdfAnnotation::Kind::Highlight) {
            const QPdfSelection range = document_->getSelection(page_, start_, end_);
            selection_ = range.text();
            for (const QPolygonF &polygon : range.bounds())
                regions_.append(polygon.boundingRect());
        } else {
            const QRectF box = QRectF(start_, end_).normalized();
            if (box.width() >= 20 && box.height() >= 15)
                regions_.append(box);
        }
        update();
    }

private:
    QPointF pagePoint(const QPointF &position) const
    {
        return {std::clamp(position.x() / width(), 0.0, 1.0) * pageSize_.width(),
                std::clamp(position.y() / height(), 0.0, 1.0) * pageSize_.height()};
    }

    QPdfDocument *document_;
    int page_;
    PdfAnnotation::Kind kind_;
    QSizeF pageSize_;
    QImage image_;
    QColor tint_{QStringLiteral("#FFFF98")};
    QList<QRectF> regions_;
    QString selection_;
    QPointF start_;
    QPointF end_;
    bool dragging_ = false;
};

} // namespace

PdfViewer::PdfViewer(const QString &path, QString *error, QWidget *parent, bool enableAnnotations)
    : QWidget(parent), source_(QFileInfo(path).absoluteFilePath())
{
    if (error)
        error->clear();
    auto *document = new QPdfDocument(this);
    auto loadError = document->load(path);
    while (loadError == QPdfDocument::Error::IncorrectPassword) {
        bool accepted = false;
        const QString password = QInputDialog::getText(parent, tr("Open PDF"),
            tr("PDF password"), QLineEdit::Password, {}, &accepted);
        if (!accepted)
            break;
        document->setPassword(password);
        loadError = document->load(path);
    }
    if (loadError != QPdfDocument::Error::None || document->pageCount() < 1) {
        if (error) {
            switch (loadError) {
            case QPdfDocument::Error::IncorrectPassword:
                *error = tr("The PDF requires its password.");
                break;
            case QPdfDocument::Error::UnsupportedSecurityScheme:
                *error = tr("This PDF uses unsupported encryption.");
                break;
            case QPdfDocument::Error::FileNotFound:
                *error = tr("The PDF file could not be opened.");
                break;
            default:
                *error = tr("The file contains no readable PDF pages.");
                break;
            }
        }
        return;
    }

    if (enableAnnotations && document->password().isEmpty()) {
        annotationTool_ = pdfAnnotationExecutable();
        const QFileInfo original(source_);
        sourceSize_ = original.size();
        sourceModified_ = original.lastModified().toMSecsSinceEpoch();
    }

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(8, 4, 8, 4);
    layout->addLayout(toolbar);
    auto *splitter = new QSplitter(this);
    layout->addWidget(splitter, 1);

    auto *bookmarks = new QPdfBookmarkModel(this);
    bookmarks->setDocument(document);
    auto *outline = new QTreeView(splitter);
    outline->setAccessibleName(tr("PDF outline"));
    outline->setHeaderHidden(true);
    outline->setModel(bookmarks);
    outline->hide();

    auto *pdfPages = new ZoomablePdfView(splitter);
    view_ = pdfPages;
    view_->setAccessibleName(tr("PDF pages"));
    view_->setDocument(document);
    view_->setPageMode(QPdfView::PageMode::MultiPage);
    view_->setZoomMode(QPdfView::ZoomMode::FitToWidth);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 800});

    auto *navigator = view_->pageNavigator();
    auto *outlineButton = new QPushButton(tr("Outline"), this);
    outlineButton->setCheckable(true);
    outlineButton->setEnabled(bookmarks->rowCount() > 0);
    connect(outlineButton, &QPushButton::toggled, outline, &QTreeView::setVisible);
    connect(outline, &QTreeView::activated, this, [navigator](const QModelIndex &item) {
        const QVariant page = item.data(int(QPdfBookmarkModel::Role::Page));
        if (page.isValid() && page.toInt() >= 0)
            navigator->jump(page.toInt(), item.data(int(QPdfBookmarkModel::Role::Location)).toPointF());
    });
    toolbar->addWidget(outlineButton);

    auto *page = new QPdfPageSelector(this);
    page->setAccessibleName(tr("Go to PDF page"));
    page->setDocument(document);
    toolbar->addWidget(page);
    toolbar->addWidget(new QLabel(tr("of %1").arg(document->pageCount()), this));
    connect(page, &QPdfPageSelector::currentPageChanged, this, [navigator](int index) {
        if (index >= 0)
            navigator->jump(index, {});
    });
    connect(navigator, &QPdfPageNavigator::currentPageChanged, page, [page](int index) {
        const QSignalBlocker blockSignals(page);
        page->setCurrentPage(index);
    });

    auto *zoomOut = new QPushButton(QStringLiteral("−"), this);
    zoomOut->setAccessibleName(tr("Zoom out"));
    zoomOut->setToolTip(tr("Zoom out"));
    toolbar->addWidget(zoomOut);
    auto *zoomIn = new QPushButton(QStringLiteral("+"), this);
    zoomIn->setAccessibleName(tr("Zoom in"));
    zoomIn->setToolTip(tr("Zoom in"));
    toolbar->addWidget(zoomIn);
    connect(zoomOut, &QPushButton::clicked, pdfPages, [pdfPages] { pdfPages->adjustZoom(0.8); });
    connect(zoomIn, &QPushButton::clicked, pdfPages, [pdfPages] { pdfPages->adjustZoom(1.25); });
    auto *fitWidth = new QPushButton(tr("Fit width"), this);
    connect(fitWidth, &QPushButton::clicked, this, [this] {
        view_->setZoomMode(QPdfView::ZoomMode::FitToWidth);
    });
    toolbar->addWidget(fitWidth);

    searchModel_ = new QPdfSearchModel(this);
    searchModel_->setDocument(document);
    view_->setSearchModel(searchModel_);
    search_ = new QLineEdit(this);
    search_->setAccessibleName(tr("Find in PDF"));
    search_->setPlaceholderText(tr("Find in PDF"));
    search_->setClearButtonEnabled(true);
    toolbar->addWidget(search_, 1);
    matches_ = new QLabel(this);
    toolbar->addWidget(matches_);
    auto *previous = new QPushButton(tr("Previous"), this);
    auto *next = new QPushButton(tr("Next"), this);
    toolbar->addWidget(previous);
    toolbar->addWidget(next);
    if (!annotationTool_.isEmpty()) {
        auto *highlight = new QPushButton(tr("Highlight"), this);
        auto *addText = new QPushButton(tr("Text box"), this);
        connect(highlight, &QPushButton::clicked, this, [this] { addAnnotation(PdfAnnotation::Kind::Highlight); });
        connect(addText, &QPushButton::clicked, this, [this] { addAnnotation(PdfAnnotation::Kind::FreeText); });
        toolbar->addWidget(highlight);
        toolbar->addWidget(addText);
    } else if (enableAnnotations) {
        auto *readOnly = new QLabel(tr("Read-only"), this);
        readOnly->setToolTip(tr("Adding PDF annotations requires qpdf and an unprotected PDF."));
        toolbar->addWidget(readOnly);
    }
    auto *searchTimer = new QTimer(this);
    searchTimer->setInterval(160);
    searchTimer->setSingleShot(true);
    connect(search_, &QLineEdit::textChanged, searchTimer, qOverload<>(&QTimer::start));
    connect(searchTimer, &QTimer::timeout, this, [this] {
        view_->setCurrentSearchResultIndex(-1);
        searchModel_->setSearchString(search_->text());
        updateSearchStatus();
    });
    connect(searchModel_, &QAbstractItemModel::rowsInserted, this, &PdfViewer::updateSearchStatus);
    connect(searchModel_, &QAbstractItemModel::modelReset, this, &PdfViewer::updateSearchStatus);
    connect(search_, &QLineEdit::returnPressed, this, [this] { moveSearchResult(1); });
    connect(previous, &QPushButton::clicked, this, [this] { moveSearchResult(-1); });
    connect(next, &QPushButton::clicked, this, [this] { moveSearchResult(1); });
}

void PdfViewer::focusSearch()
{
    if (search_) {
        search_->setFocus(Qt::ShortcutFocusReason);
        search_->selectAll();
    }
}

QString PdfViewer::articleTextForAssistant(qsizetype maxChars, bool *truncated) const
{
    return pdfArticleText(view_ ? view_->document() : nullptr, maxChars, truncated);
}

QString pdfArticleText(QPdfDocument *document, qsizetype maxChars, bool *truncated)
{
    if (truncated)
        *truncated = false;
    if (!document || document->status() != QPdfDocument::Status::Ready || maxChars <= 0)
        return {};

    QString article;
    const int pages = document->pageCount();
    for (int page = 0; page < pages; ++page) {
        const qsizetype separator = article.isEmpty() ? 0 : 2;
        const QString heading = QStringLiteral("[PDF page %1]\n").arg(page + 1);
        const qsizetype remaining = maxChars - article.size() - separator - heading.size();
        if (remaining <= 0) {
            if (truncated)
                *truncated = true;
            break;
        }

        QString text = document->getAllText(page).text();
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text.replace(u'\r', u'\n');
        text.remove(u'\0');
        text = text.trimmed();
        if (text.isEmpty())
            continue;

        const bool cutPage = text.size() > remaining;
        qsizetype count = qMin(text.size(), remaining);
        if (cutPage && text.at(count - 1).isHighSurrogate() && text.at(count).isLowSurrogate())
            --count;
        if (count > 0) {
            if (separator)
                article += QStringLiteral("\n\n");
            article += heading;
            article += QStringView(text).first(count);
        }
        if (cutPage) {
            if (truncated)
                *truncated = true;
            break;
        }
    }
    return article;
}

void PdfViewer::moveSearchResult(int direction)
{
    if (searchModel_->searchString() != search_->text()) {
        view_->setCurrentSearchResultIndex(-1);
        searchModel_->setSearchString(search_->text());
    }
    const int count = searchModel_->rowCount({});
    if (count < 1)
        return;
    const int current = view_->currentSearchResultIndex();
    const int result = current < 0 && direction < 0 ? count - 1 : (current + direction + count) % count;
    view_->setCurrentSearchResultIndex(result);
    view_->pageNavigator()->jump(searchModel_->resultAtIndex(result));
    updateSearchStatus();
}

void PdfViewer::updateSearchStatus()
{
    if (searchModel_->searchString().isEmpty()) {
        matches_->clear();
        return;
    }
    const int count = searchModel_->rowCount({});
    const int selected = view_->currentSearchResultIndex();
    matches_->setText(selected < 0 ? tr("%1 found").arg(count)
                                  : tr("%1 of %2").arg(selected + 1).arg(count));
}

void PdfViewer::addAnnotation(PdfAnnotation::Kind kind)
{
    const bool highlight = kind == PdfAnnotation::Kind::Highlight;
    QDialog picker(this);
    picker.setWindowTitle(highlight ? tr("Highlight PDF text") : tr("Add a PDF text box"));
    auto *layout = new QVBoxLayout(&picker);
    auto *instruction = new QLabel(highlight ? tr("Drag over the text to highlight.")
                                             : tr("Drag an area for the text box."), &picker);
    layout->addWidget(instruction);
    const int page = view_->pageNavigator()->currentPage();
    QPdfDocument *document = view_->document();
    auto *area = new AnnotationPage(document, page, kind, &picker);
    layout->addWidget(area, 0, Qt::AlignHCenter);
    auto *color = new QComboBox(&picker);
    color->setAccessibleName(tr("Highlight color"));
    QColor tint(QStringLiteral("#AAF36F"));
    if (highlight) {
        color->addItem(tr("Yellow"), QColor(QStringLiteral("#FFFF98")));
        color->addItem(tr("Green"), QColor(QStringLiteral("#53FFBC")));
        color->addItem(tr("Blue"), QColor(QStringLiteral("#80EBFF")));
        color->addItem(tr("Pink"), QColor(QStringLiteral("#FFCBE0")));
        tint = color->currentData().value<QColor>();
        connect(color, &QComboBox::currentIndexChanged, &picker, [color, area, &tint] {
            tint = color->currentData().value<QColor>();
            area->setTint(tint);
        });
        layout->addWidget(color);
    } else {
        color->hide();
    }
    area->setTint(tint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &picker);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Save a copy…"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &picker, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &picker, [&] {
        if (area->regions().isEmpty()) {
            instruction->setText(highlight ? tr("Drag across selectable text to continue.")
                                              : tr("Draw a larger area for the note."));
            return;
        }
        picker.accept();
    });
    if (picker.exec() != QDialog::Accepted)
        return;

    QString text = area->selection();
    if (!highlight) {
        bool accepted = false;
        text = QInputDialog::getMultiLineText(this, tr("PDF note"), tr("Text"), {}, &accepted);
        if (!accepted || text.trimmed().isEmpty())
            return;
    }
    const QFileInfo file(source_);
    const QString suggested = file.dir().filePath(file.completeBaseName() + tr(" - annotated.pdf"));
    QString destination = QFileDialog::getSaveFileName(this, tr("Save annotated PDF copy"), suggested,
                                                       tr("PDF documents (*.pdf)"));
    if (destination.isEmpty())
        return;
    if (QFileInfo(destination).suffix().isEmpty())
        destination += QStringLiteral(".pdf");
    const QFileInfo current(source_);
    if (current.size() != sourceSize_ || current.lastModified().toMSecsSinceEpoch() != sourceModified_) {
        QMessageBox::information(this, tr("PDF changed"), tr("Reopen the original PDF before adding an annotation."));
        return;
    }
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool saved = writePdfAnnotation(annotationTool_, source_, destination,
        PdfAnnotation{kind, page, document->pagePointSize(page), area->regions(), text, tint}, &error);
    QApplication::restoreOverrideCursor();
    if (!saved) {
        QMessageBox::warning(this, tr("Could not save PDF copy"), error);
        return;
    }
    QMessageBox::information(this, tr("PDF copy saved"),
                             tr("Open %1 to view your annotation.").arg(QFileInfo(destination).fileName()));
}
