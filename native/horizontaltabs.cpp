#include "horizontaltabs.h"
#include "toolbaricons.h"

#include <QEvent>
#include <QMouseEvent>
#include <QToolButton>

HorizontalTabs::HorizontalTabs(QWidget *parent)
    : QTabBar(parent)
{
    setObjectName("horizontalDocuments");
    setAccessibleName(tr("Document tabs"));
    setFixedHeight(36);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setMinimumWidth(148);
    setMovable(true);
    setUsesScrollButtons(true);
    setExpanding(false);
    setElideMode(Qt::ElideMiddle);
    setDrawBase(false);
    connect(this, &QTabBar::currentChanged, this, &HorizontalTabs::updateCloseButtonsVisibility);
}

void HorizontalTabs::setDocument(int index, const QString &name, const QString &path)
{
    if (tabText(index) != name) {
        setTabText(index, name);
        updateCloseButton(index);
    }
    setTabToolTip(index, path.isEmpty() ? name : path);
    setAccessibleTabName(index, name);
}

QSize HorizontalTabs::minimumSizeHint() const
{
    return {148, 36};
}

void HorizontalTabs::setActiveDocument(int index)
{
    setCurrentIndex(index);
    updateCloseButtonsVisibility();
}

void HorizontalTabs::setTabWidthLimit(int width)
{
    const int limit = qBound(104, width, 400);
    if (limit == tabWidthLimit)
        return;
    tabWidthLimit = limit;
    // A style change invalidates QTabBar's cached tab geometry.
    QEvent layoutChanged(QEvent::StyleChange);
    QTabBar::changeEvent(&layoutChanged);
    updateGeometry();
}

void HorizontalTabs::tabInserted(int index)
{
    QTabBar::tabInserted(index);
    auto *close = new QToolButton(this);
    close->setObjectName("horizontalTabClose");
    close->setIconSize(QSize(16, 16));
    close->setFixedSize(21, 21);
    close->setAutoRaise(true);
    close->setFocusPolicy(Qt::StrongFocus);
    close->setToolTip(tr("Close tab"));
    connect(close, &QToolButton::clicked, this, [this, close] {
        for (int current = 0; current < count(); ++current) {
            if (tabButton(current, QTabBar::RightSide) == close) {
                emit tabCloseRequested(current);
                break;
            }
        }
    });
    setTabButton(index, QTabBar::RightSide, close);
    updateCloseButton(index);
    updateCloseButtonsVisibility();
}

void HorizontalTabs::tabLayoutChange()
{
    QTabBar::tabLayoutChange();
    updateCloseButtonsVisibility();
}

QSize HorizontalTabs::tabSizeHint(int index) const
{
    QSize size = QTabBar::tabSizeHint(index);
    size.setWidth(qBound(104, size.width(), tabWidthLimit));
    return size;
}

QSize HorizontalTabs::minimumTabSizeHint(int index) const
{
    return {104, QTabBar::minimumTabSizeHint(index).height()};
}

void HorizontalTabs::changeEvent(QEvent *event)
{
    QTabBar::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        for (int i = 0; i < count(); ++i)
            updateCloseButton(i);
}

void HorizontalTabs::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton) {
        const int index = tabAt(event->position().toPoint());
        if (index >= 0) {
            emit tabCloseRequested(index);
            event->accept();
            return;
        }
    }
    QTabBar::mouseReleaseEvent(event);
}

void HorizontalTabs::updateCloseButton(int index)
{
    if (auto *button = static_cast<QToolButton *>(tabButton(index, QTabBar::RightSide))) {
        button->setAccessibleName(tr("Close tab: %1").arg(tabText(index)));
        button->setIcon(toolbarIcon("close", palette().color(QPalette::WindowText)));
    }
}

void HorizontalTabs::updateCloseButtonsVisibility()
{
    if (!count())
        return;
    const bool scrolling = tabRect(0).united(tabRect(count() - 1)).width() > width();
    for (int i = 0; i < count(); ++i)
        if (auto *button = tabButton(i, QTabBar::RightSide))
            button->setVisible(!scrolling || i == currentIndex());
}
