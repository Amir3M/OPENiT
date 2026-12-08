#include "documentrail.h"
#include "elidinglabel.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

DocumentRail::DocumentRail(QTabWidget *tabWidget, QAction *newDocument, QWidget *parent)
    : QWidget(parent), tabs(tabWidget)
{
    setObjectName("documentsRail");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(112);
    setMaximumWidth(440);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(6, 6, 6, 6);
    column->setSpacing(4);
    auto *header = new QWidget(this);
    header->setObjectName("documentsHeader");
    auto *headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(4, 0, 0, 0);
    auto *title = new QLabel(tr("Documents"), header);
    title->setObjectName("documentsHeading");
    headerRow->addWidget(title, 1);
    auto *add = new QToolButton(header);
    add->setText(QStringLiteral("+"));
    add->setToolButtonStyle(Qt::ToolButtonTextOnly);
    add->setAccessibleName(tr("New tab"));
    add->setToolTip(tr("New tab"));
    connect(add, &QToolButton::clicked, newDocument, &QAction::trigger);
    add->setObjectName("railButton");
    headerRow->addWidget(add);
    column->addWidget(header);

    documents = new QListWidget(this);
    documents->setObjectName("verticalDocuments");
    documents->setAccessibleName(tr("Document tabs"));
    documents->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    documents->setSelectionMode(QAbstractItemView::SingleSelection);
    documents->setSpacing(2);
    connect(documents, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index >= 0)
            tabs->setCurrentIndex(index);
    });
    column->addWidget(documents, 1);
}

void DocumentRail::synchronize()
{
    const QSignalBlocker updating(documents);
    documents->clear();
    for (int i = 0; i < tabs->count(); ++i) {
        auto *item = new QListWidgetItem(documents);
        item->setSizeHint(QSize(0, 35));
        auto *page = tabs->widget(i);
        auto *row = new QWidget(documents);
        auto *box = new QHBoxLayout(row);
        box->setContentsMargins(6, 0, 3, 0);
        box->setSpacing(0);
        auto *name = new ElidingLabel(row);
        name->setObjectName("railDocumentName");
        name->setTextFormat(Qt::PlainText);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->elideMode = Qt::ElideMiddle;
        box->addWidget(name, 1);

        auto *rename = new QToolButton(row);
        rename->setText(QStringLiteral("✎"));
        rename->setObjectName("railButton");
        rename->setAccessibleName(tr("Rename tab"));
        rename->setToolTip(tr("Rename tab"));
        connect(rename, &QToolButton::clicked, this, [this, page] {
            if (renameTab)
                renameTab(tabs->indexOf(page));
        });
        box->addWidget(rename);

        auto *close = new QToolButton(row);
        close->setText(QStringLiteral("×"));
        close->setObjectName("railButton");
        close->setAccessibleName(tr("Close tab"));
        close->setToolTip(tr("Close tab"));
        connect(close, &QToolButton::clicked, this, [this, page] {
            if (closeTab)
                closeTab(tabs->indexOf(page));
        });
        box->addWidget(close);
        documents->setItemWidget(item, row);
        updateTab(i);
    }
    documents->setCurrentRow(tabs->currentIndex());
}

void DocumentRail::updateTab(int index)
{
    auto *item = documents->item(index);
    if (!item)
        return;
    auto *row = documents->itemWidget(item);
    auto *name = row->findChild<QLabel *>("railDocumentName");
    const QString fullName = tabs->tabText(index);
    name->setText(fullName);
    name->setToolTip(tabs->tabToolTip(index).isEmpty() ? fullName : tabs->tabToolTip(index));
    item->setData(Qt::AccessibleTextRole, fullName);
}
