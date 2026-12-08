#include "titlebar.h"
#include "applicationmenu.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QStyleOptionToolButton>
#include <QToolButton>
#include <QWindow>

namespace {
enum class Glyph { Menu, TabLayout, Minimize, Maximize, Close };

class TitleBarButton final : public QToolButton {
public:
    TitleBarButton(Glyph glyph, QSize size, QWidget *parent)
        : QToolButton(parent), m_glyph(glyph)
    {
        setFixedSize(size);
        setToolButtonStyle(Qt::ToolButtonIconOnly);
        setFocusPolicy(Qt::StrongFocus);
        setAutoRaise(true);
        setAttribute(Qt::WA_Hover);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QStyleOptionToolButton state;
        initStyleOption(&state);
        const QPalette colors = state.palette;
        const bool enabled = state.state.testFlag(QStyle::State_Enabled);
        const bool hovered = state.state.testFlag(QStyle::State_MouseOver);
        const bool down = state.state.testFlag(QStyle::State_Sunken);
        const bool selected = state.state.testFlag(QStyle::State_On);
        const bool focused = state.state.testFlag(QStyle::State_HasFocus);
        const bool closeHover = enabled && m_glyph == Glyph::Close && (hovered || down);
        const auto colorGroup = enabled ? colors.currentColorGroup() : QPalette::Disabled;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF bounds = rect();
        if (closeHover) {
            painter.fillRect(bounds, QColor(0xc4, 0x2b, 0x1c));
        } else if (enabled && (hovered || down || selected)) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors.color(selected ? QPalette::AlternateBase : QPalette::Button));
            const bool caption = m_glyph != Glyph::Menu && m_glyph != Glyph::TabLayout;
            painter.drawRoundedRect(bounds.adjusted(1.0, 1.0, -1.0, -1.0),
                                     caption ? 3.0 : 6.0, caption ? 3.0 : 6.0);
        }

        const QRectF focus = bounds.adjusted(2.5, 2.5, -2.5, -2.5);
        if (focused) {
            painter.setPen(QPen(colors.color(QPalette::Accent), 1.2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(focus, 5.0, 5.0);
        }

        painter.setPen(QPen(closeHover ? QColor(Qt::white) : colors.color(colorGroup, QPalette::ButtonText),
                            1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        const QPointF center = bounds.center();
        painter.translate(center);
        switch (m_glyph) {
        case Glyph::Menu: {
            const QIcon brand(QStringLiteral(":/openit/icon.svg"));
            brand.paint(&painter, QRect(-16, -10, 20, 20), Qt::AlignCenter,
                        enabled ? QIcon::Normal : QIcon::Disabled);
            const qreal tip = isChecked() ? -1.5 : 1.5;
            painter.drawLine(QPointF(8.0, -tip), QPointF(10.5, tip));
            painter.drawLine(QPointF(10.5, tip), QPointF(13.0, -tip));
            break;
        }
        case Glyph::TabLayout:
            painter.drawRoundedRect(QRectF(-6.0, -5.0, 12.0, 10.0), 1.1, 1.1);
            painter.drawLine(QPointF(-2.0, -4.5), QPointF(-2.0, 4.5));
            painter.drawLine(QPointF(-5.0, -1.0), QPointF(-3.2, -1.0));
            painter.drawLine(QPointF(-5.0, 1.5), QPointF(-3.2, 1.5));
            break;
        case Glyph::Minimize:
            painter.drawLine(QPointF(-4.75, 0), QPointF(4.75, 0));
            break;
        case Glyph::Maximize:
            if (window()->isMaximized()) {
                painter.drawLine(QPointF(-2.3, -3.2), QPointF(-2.3, -5.1));
                painter.drawLine(QPointF(-2.3, -5.1), QPointF(5.1, -5.1));
                painter.drawLine(QPointF(5.1, -5.1), QPointF(5.1, 2.3));
                painter.drawLine(QPointF(5.1, 2.3), QPointF(3.2, 2.3));
                painter.drawRect(QRectF(-4.75, -2.75, 7.5, 7.5));
            } else {
                painter.drawRect(QRectF(-4.75, -4.75, 9.5, 9.5));
            }
            break;
        case Glyph::Close:
            painter.drawLine(QPointF(-3.75, -3.75), QPointF(3.75, 3.75));
            painter.drawLine(QPointF(-3.75, 3.75), QPointF(3.75, -3.75));
            break;
        }
    }

private:
    Glyph m_glyph;
};

QHBoxLayout *singleWidgetLayout(QWidget *parent)
{
    auto *layout = new QHBoxLayout(parent);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    return layout;
}

void setWidget(QHBoxLayout *layout, QPointer<QWidget> &previous, QWidget *widget)
{
    if (previous == widget)
        return;
    if (previous) {
        layout->removeWidget(previous);
        previous->hide();
    }
    previous = widget;
    if (widget) {
        layout->addWidget(widget, 0, Qt::AlignVCenter);
        widget->show();
    }
}
}

OpenitTitleBar::OpenitTitleBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("openitTitleBar");
    setAccessibleName(tr("Window title bar"));
    setFixedHeight(46);
    setLayoutDirection(Qt::LeftToRight);
    setAutoFillBackground(true);

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(8, 0, 0, 0);
    row->setSpacing(6);

    m_applicationMenu = new TitleBarButton(Glyph::Menu, QSize(36, 34), this);
    m_applicationMenu->setObjectName("openitApplicationMenu");
    m_applicationMenu->setAccessibleName(tr("Application menu"));
    m_applicationMenu->setToolTip(tr("Application menu (F10)"));
    m_applicationMenu->setCheckable(true);
    m_applicationMenu->setEnabled(false);
    row->addWidget(m_applicationMenu, 0, Qt::AlignVCenter);

    m_tabLayout = new TitleBarButton(Glyph::TabLayout, QSize(32, 34), this);
    m_tabLayout->setObjectName("openitTabLayout");
    m_tabLayout->setAccessibleName(tr("Vertical tabs"));
    m_tabLayout->setToolTip(tr("Switch tab layout"));
    m_tabLayout->setEnabled(false);

    m_wordmark = new QLabel(QStringLiteral("OPENiT"), this);
    m_wordmark->setObjectName("openitTitleWordmark");
    m_wordmark->setTextFormat(Qt::PlainText);
    m_wordmark->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_wordmark->hide();
    row->addWidget(m_wordmark, 0, Qt::AlignVCenter);
    row->addWidget(m_tabLayout, 0, Qt::AlignVCenter);

    auto *documents = new QWidget(this);
    documents->hide();
    documents->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_documentsLayout = singleWidgetLayout(documents);
    row->addWidget(documents);
    row->addSpacing(14);
    row->addStretch(1);

    auto *workspace = new QWidget(this);
    workspace->hide();
    m_workspaceLayout = singleWidgetLayout(workspace);
    row->addWidget(workspace);

    auto *caption = new QWidget(this);
    caption->setObjectName("openitCaptionControls");
    caption->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *captionButtons = singleWidgetLayout(caption);
    const QSize captionSize(42, 30);
    m_minimize = new TitleBarButton(Glyph::Minimize, captionSize, caption);
    m_minimize->setObjectName("openitMinimizeWindow");
    m_minimize->setAccessibleName(tr("Minimize"));
    m_minimize->setToolTip(tr("Minimize"));
    captionButtons->addWidget(m_minimize);
    m_maximize = new TitleBarButton(Glyph::Maximize, captionSize, caption);
    m_maximize->setObjectName("openitMaximizeWindow");
    m_maximize->setAccessibleName(tr("Maximize"));
    m_maximize->setToolTip(tr("Maximize"));
    captionButtons->addWidget(m_maximize);
    m_close = new TitleBarButton(Glyph::Close, captionSize, caption);
    m_close->setObjectName("openitCloseWindow");
    m_close->setAccessibleName(tr("Close window"));
    m_close->setToolTip(tr("Close window"));
    captionButtons->addWidget(m_close);
    row->addWidget(caption, 0, Qt::AlignTop);

    connect(m_minimize, &QToolButton::clicked, this, [this] { window()->showMinimized(); });
    connect(m_maximize, &QToolButton::clicked, this, &OpenitTitleBar::toggleMaximize);
    connect(m_close, &QToolButton::clicked, this, [this] { window()->close(); });

    connect(m_applicationMenu, &QToolButton::clicked, this, &OpenitTitleBar::toggleApplicationMenu);
    auto *applicationMenuShortcut = new QShortcut(QKeySequence(Qt::Key_F10), this);
    connect(applicationMenuShortcut, &QShortcut::activated, this, &OpenitTitleBar::toggleApplicationMenu);
    auto *systemMenuShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Space), this);
    connect(systemMenuShortcut, &QShortcut::activated, this, [this] {
        if (isVisible())
            showSystemMenu(mapToGlobal(QPoint(8, height())));
    });
    updateTabOrder();
}

void OpenitTitleBar::setApplicationMenu(QMenu *menu)
{
    delete m_menuPopup;
    m_menuPopup = nullptr;
    m_applicationMenu->setEnabled(menu != nullptr);
    m_applicationMenu->setChecked(false);
    if (!menu)
        return;
    m_menuPopup = new ApplicationMenu(menu, this);
    connect(m_menuPopup, &ApplicationMenu::dismissed, m_applicationMenu,
            [button = m_applicationMenu] { button->setChecked(false); });
}

void OpenitTitleBar::toggleApplicationMenu()
{
    if (!m_menuPopup || !m_applicationMenu->isVisible())
        return;
    if (m_menuPopup->isVisible()) {
        m_menuPopup->close();
    } else {
        m_menuPopup->popup(m_applicationMenu);
        m_applicationMenu->setChecked(m_menuPopup->isVisible());
    }
}

void OpenitTitleBar::setTabLayoutAction(QAction *action)
{
    m_tabLayout->setDefaultAction(action);
    m_tabLayout->setEnabled(action && action->isEnabled());
}

void OpenitTitleBar::setDocumentTabs(QWidget *tabs)
{
    setWidget(m_documentsLayout, m_documents, tabs);
    m_documentsLayout->parentWidget()->setVisible(!m_readingFocus && m_documents);
    updateTabOrder();
}

void OpenitTitleBar::setVerticalTabs(bool enabled)
{
    m_verticalTabs = enabled;
    m_wordmark->setVisible(enabled && !m_readingFocus);
}

void OpenitTitleBar::setWorkspaceWidget(QWidget *workspace)
{
    setWidget(m_workspaceLayout, m_workspace, workspace);
    m_workspaceLayout->parentWidget()->setVisible(!m_readingFocus && m_workspace);
    updateTabOrder();
}

void OpenitTitleBar::setReadingFocus(bool enabled)
{
    m_readingFocus = enabled;
    if (enabled && m_menuPopup)
        m_menuPopup->close();
    m_applicationMenu->setVisible(!enabled);
    m_tabLayout->setVisible(!enabled);
    m_wordmark->setVisible(!enabled && m_verticalTabs);
    m_documentsLayout->parentWidget()->setVisible(!enabled && m_documents);
    m_workspaceLayout->parentWidget()->setVisible(!enabled && m_workspace);
}

bool OpenitTitleBar::isDragPosition(const QPoint &localPosition) const
{
    if (!rect().contains(localPosition))
        return false;
    const auto *child = childAt(localPosition);
    return child == nullptr || child == m_documentsLayout->parentWidget()
        || child == m_workspaceLayout->parentWidget();
}

void OpenitTitleBar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_observedWindow != window()) {
        if (m_observedWindow)
            m_observedWindow->removeEventFilter(this);
        m_observedWindow = window();
        m_observedWindow->installEventFilter(this);
    }
    refreshWindowButtons();
}

bool OpenitTitleBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_observedWindow && event->type() == QEvent::WindowStateChange)
        refreshWindowButtons();
    return QWidget::eventFilter(watched, event);
}

void OpenitTitleBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && isDragPosition(event->position().toPoint())) {
        m_dragOrigin = event->globalPosition();
        m_dragPending = true;
        event->accept();
    } else {
        QWidget::mousePressEvent(event);
    }
}

void OpenitTitleBar::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragPending || !event->buttons().testFlag(Qt::LeftButton)) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    if ((event->globalPosition() - m_dragOrigin).manhattanLength() >= QApplication::startDragDistance()) {
        m_dragPending = false;
        if (auto *handle = window()->windowHandle())
            handle->startSystemMove();
    }
    event->accept();
}

void OpenitTitleBar::mouseReleaseEvent(QMouseEvent *event)
{
    m_dragPending = false;
    QWidget::mouseReleaseEvent(event);
}

void OpenitTitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && isDragPosition(event->position().toPoint())) {
        m_dragPending = false;
        toggleMaximize();
        event->accept();
    } else {
        QWidget::mouseDoubleClickEvent(event);
    }
}

void OpenitTitleBar::contextMenuEvent(QContextMenuEvent *event)
{
    if (isDragPosition(event->pos())) {
        showSystemMenu(event->globalPos());
        event->accept();
    } else {
        QWidget::contextMenuEvent(event);
    }
}

void OpenitTitleBar::toggleMaximize()
{
    if (window()->isMaximized())
        window()->showNormal();
    else if (!window()->isFullScreen())
        window()->showMaximized();
}

void OpenitTitleBar::refreshWindowButtons()
{
    const auto maximizeLabel = window()->isMaximized() ? tr("Restore window") : tr("Maximize");
    m_maximize->setAccessibleName(maximizeLabel);
    m_maximize->setToolTip(maximizeLabel);
    m_maximize->update();
}

void OpenitTitleBar::updateTabOrder()
{
    QWidget *last = m_applicationMenu;
    const QList<QWidget *> buttons = { m_tabLayout, m_documents, m_workspace, m_minimize, m_maximize, m_close };
    for (auto *button : buttons) {
        if (!button)
            continue;
        QWidget::setTabOrder(last, button);
        last = button;
    }
}

void OpenitTitleBar::showSystemMenu(const QPoint &globalPosition)
{
    QMenu menu;
    auto *restore = menu.addAction(tr("&Restore"));
    auto *minimize = menu.addAction(tr("Mi&nimize"));
    auto *maximize = menu.addAction(tr("Ma&ximize"));
    menu.addSeparator();
    auto *close = menu.addAction(tr("&Close"));
    restore->setEnabled(window()->isMaximized());
    maximize->setEnabled(!window()->isMaximized() && !window()->isFullScreen());
    const auto *action = menu.exec(globalPosition);
    if (action == restore)
        window()->showNormal();
    else if (action == minimize)
        window()->showMinimized();
    else if (action == maximize)
        window()->showMaximized();
    else if (action == close)
        window()->close();
}
