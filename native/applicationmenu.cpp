#include "applicationmenu.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QFrame>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QScrollArea>
#include <QTabBar>
#include <QVBoxLayout>

namespace {
QString displayText(QString text)
{
    const QChar marker(0x001f);
    text.replace(QStringLiteral("&&"), marker);
    text.remove(u'&');
    return text.replace(marker, u'&');
}

QColor popoverColor(const QPalette &palette)
{
    const QColor base = palette.color(QPalette::AlternateBase);
    const QColor tint = palette.color(QPalette::Light);
    return QColor::fromRgbF((3 * base.redF() + tint.redF()) / 4,
                            (3 * base.greenF() + tint.greenF()) / 4,
                            (3 * base.blueF() + tint.blueF()) / 4);
}

QFrame *divider(QWidget *parent, int height)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName("applicationMenuDivider");
    frame->setFixedHeight(height);
    return frame;
}

class MenuRow final : public QAbstractButton {
public:
    MenuRow(QAction *action, QWidget *parent)
        : QAbstractButton(parent), action_(action)
    {
        setObjectName("applicationMenuRow");
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_Hover);
        syncAction();
        connect(action, &QAction::changed, this, &MenuRow::syncAction);
        connect(action, &QObject::destroyed, this, [this] { hide(); });
    }

    QSize sizeHint() const override
    {
        return {180, qMax(32, fontMetrics().height() + 12)};
    }

    bool hasSubmenu() const { return action_ && action_->menu(); }

    void setExpanded(bool expanded)
    {
        expanded_ = expanded;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const QPalette colors = palette();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF target = QRectF(rect()).adjusted(1.0, 0.5, -1.0, -0.5);
        if (isEnabled() && (underMouse() || isDown() || isChecked() || expanded_)) {
            painter.setBrush(colors.color(isChecked() ? QPalette::Highlight : QPalette::Light));
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(target, 5, 5);
        }
        if (hasFocus() && !underMouse()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(colors.color(QPalette::Accent), 1));
            painter.drawRoundedRect(target.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
        }

        const auto group = isEnabled() ? QPalette::Active : QPalette::Disabled;
        const int space = 10;
        auto label = rect().adjusted(space, 0, -space, 0);
        const bool rtl = layoutDirection() == Qt::RightToLeft;
        const auto leftOrRight = rtl ? Qt::AlignRight : Qt::AlignLeft;
        const auto opposite = rtl ? Qt::AlignLeft : Qt::AlignRight;
        if (hasSubmenu()) {
            const QPointF center(rtl ? label.left() + 4.0 : label.right() - 4.0, label.center().y());
            const qreal shift = rtl ? -1.0 : 1.0;
            painter.setPen(QPen(colors.color(group, QPalette::WindowText), 1.2,
                                Qt::SolidLine, Qt::RoundCap));
            if (expanded_) {
                painter.drawLine(center + QPointF(-3, -1.5), center + QPointF(0, 1.5));
                painter.drawLine(center + QPointF(0, 1.5), center + QPointF(3, -1.5));
            } else {
                painter.drawLine(center + QPointF(-1.5 * shift, -3), center + QPointF(1.5 * shift, 0));
                painter.drawLine(center + QPointF(1.5 * shift, 0), center + QPointF(-1.5 * shift, 3));
            }
            if (rtl)
                label.adjust(18, 0, 0, 0);
            else
                label.adjust(0, 0, -18, 0);
        } else if (!shortcut_.isEmpty()) {
            QFont shortcutFont = font();
            shortcutFont.setPointSizeF(qMax(8.0, shortcutFont.pointSizeF() - 1.0));
            painter.setFont(shortcutFont);
            painter.setPen(colors.color(QPalette::PlaceholderText));
            painter.drawText(label, opposite | Qt::AlignVCenter | Qt::TextSingleLine, shortcut_);
            const int reserved = painter.fontMetrics().horizontalAdvance(shortcut_) + 12;
            if (rtl)
                label.adjust(reserved, 0, 0, 0);
            else
                label.adjust(0, 0, -reserved, 0);
        }
        painter.setFont(font());
        painter.setPen(colors.color(group, QPalette::WindowText));
        painter.drawText(label, leftOrRight | Qt::AlignVCenter | Qt::TextSingleLine,
                         fontMetrics().elidedText(text(), Qt::ElideRight, qMax(0, label.width())));
    }

private:
    void syncAction()
    {
        if (!action_)
            return;
        const QString label = displayText(action_->text());
        shortcut_ = action_->shortcut().toString(QKeySequence::NativeText);
        setText(label);
        setAccessibleName(label);
        setAccessibleDescription(shortcut_);
        setToolTip(action_->toolTip());
        setCheckable(action_->isCheckable());
        setChecked(action_->isChecked());
        setEnabled(action_->isEnabled());
        setVisible(action_->isVisible());
        update();
    }

    QPointer<QAction> action_;
    QString shortcut_;
    bool expanded_ = false;
};
}

ApplicationMenu::ApplicationMenu(QMenu *commands, QWidget *parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
{
    setObjectName("applicationMenuPopup");
    setAccessibleName(tr("Application menu"));
    setAttribute(Qt::WA_TranslucentBackground);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    categories_ = new QTabBar(this);
    categories_->setObjectName("applicationMenuCategories");
    categories_->setAccessibleName(tr("Menu categories"));
    categories_->setExpanding(true);
    categories_->setUsesScrollButtons(false);
    categories_->setElideMode(Qt::ElideRight);
    categories_->installEventFilter(this);
    layout->addWidget(categories_);
    layout->addWidget(divider(this, 1));

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName("applicationMenuScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setWidgetResizable(true);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->viewport()->setAutoFillBackground(false);
    layout->addWidget(scroll_);
    for (auto *action : commands->actions()) {
        if (auto *group = action->menu()) {
            commands_.append(group);
            categories_->addTab(displayText(action->text()));
        }
    }
    connect(categories_, &QTabBar::currentChanged, this, &ApplicationMenu::showCategory);
}

void ApplicationMenu::popup(QWidget *anchor)
{
    if (!anchor || commands_.isEmpty())
        return;
    anchor_ = anchor;
    setLayoutDirection(anchor->window()->layoutDirection());
    applyCategoryStyle();
    if (categories_->currentIndex() == 0)
        showCategory(0);
    else
        categories_->setCurrentIndex(0);
    show();
    categories_->setFocus(Qt::PopupFocusReason);
}

void ApplicationMenu::applyCategoryStyle()
{
    const QPalette colors = palette();
    setStyleSheet(QStringLiteral(R"(
QTabBar#applicationMenuCategories, QScrollArea#applicationMenuScroll,
QWidget#applicationMenuContents { background: transparent; border: 0; }
QFrame#applicationMenuDivider { background: %5; border: 0; }
QTabBar#applicationMenuCategories::tab { background: transparent; color: %1;
    padding: 6px 6px; min-width: 22px; min-height: 16px;
    border: 1px solid transparent; border-radius: 6px; }
QTabBar#applicationMenuCategories::tab:hover { background: %2; color: %1; }
QTabBar#applicationMenuCategories::tab:selected { background: %2; color: %3; }
QTabBar#applicationMenuCategories::tab:selected:focus { border-color: %4; }
)").arg(colors.color(QPalette::WindowText).name(), colors.color(QPalette::Light).name(),
        colors.color(QPalette::Link).name(), colors.color(QPalette::Accent).name(),
        colors.color(QPalette::Mid).name()));
}

void ApplicationMenu::showCategory(int index)
{
    if (index < 0 || index >= commands_.size() || !commands_.at(index))
        return;
    if (auto *old = scroll_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    contents_ = new QWidget;
    contents_->setObjectName("applicationMenuContents");
    auto *layout = new QVBoxLayout(contents_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    addCommands(layout, commands_.at(index));
    layout->addStretch();
    scroll_->setWidget(contents_);
    contents_->setAutoFillBackground(false);
    updateGeometryFromAnchor();
}

void ApplicationMenu::addCommands(QVBoxLayout *layout, QMenu *menu)
{
    auto *container = layout->parentWidget();
    for (auto *action : menu->actions()) {
        if (action->isSeparator()) {
            if (action->isVisible()) {
                layout->addSpacing(4);
                layout->addWidget(divider(container, 1));
                layout->addSpacing(4);
            }
            continue;
        }
        auto *row = new MenuRow(action, container);
        layout->addWidget(row);
        row->installEventFilter(this);
        if (auto *submenu = action->menu()) {
            auto *nested = new QWidget(container);
            auto *nestedLayout = new QVBoxLayout(nested);
            nestedLayout->setContentsMargins(6, 1, 6, 4);
            nestedLayout->setSpacing(0);
            addCommands(nestedLayout, submenu);
            layout->addWidget(nested);
            nested->hide();
            connect(row, &QAbstractButton::clicked, this, [this, row, nested] {
                const bool open = nested->isHidden();
                nested->setVisible(open);
                row->setExpanded(open);
                updateGeometryFromAnchor();
                if (open && nested->layout()->count() > 0) {
                    if (auto *last = nested->layout()->itemAt(nested->layout()->count() - 1)->widget())
                        scroll_->ensureWidgetVisible(last, 0, 0);
                }
            });
        } else {
            connect(row, &QAbstractButton::clicked, this, [this, action = QPointer<QAction>(action)] {
                close();
                if (anchor_)
                    anchor_->setFocus(Qt::PopupFocusReason);
                if (action)
                    action->trigger();
            });
        }
    }
}

void ApplicationMenu::updateGeometryFromAnchor()
{
    if (!anchor_ || !contents_)
        return;
    const QRect anchor(anchor_->mapToGlobal(QPoint()), anchor_->size());
    const auto *screen = QGuiApplication::screenAt(anchor.center());
    if (!screen)
        screen = anchor_->screen();
    if (!screen)
        return;
    const auto *owner = anchor_->window();
    const QRect ownerBounds(owner->mapToGlobal(QPoint()), owner->size());
    const QRect available = screen->availableGeometry().intersected(ownerBounds).adjusted(4, 4, -4, -4);
    if (available.width() < 1 || available.height() < 1)
        return;
    const int width = qMin(296, available.width());
    const int x = qBound(available.left(), anchor.left(), available.right() + 1 - width);
    const int top = qMin(available.bottom(), anchor.bottom() + 3);
    const int height = qMin(available.bottom() + 1 - top,
                            contents_->sizeHint().height() + categories_->sizeHint().height() + 21);
    setGeometry(x, top, width, height);
}

bool ApplicationMenu::navigateRows(QAbstractButton *current, int key)
{
    if (key != Qt::Key_Up && key != Qt::Key_Down && key != Qt::Key_Home && key != Qt::Key_End)
        return false;
    QList<QAbstractButton *> available;
    for (auto *button : contents_->findChildren<QAbstractButton *>("applicationMenuRow"))
        if (button->isVisible() && button->isEnabled())
            available.append(button);
    if (available.isEmpty())
        return false;
    const qsizetype index = available.indexOf(current);
    const qsizetype last = available.size() - 1;
    qsizetype target = index;
    if (key == Qt::Key_Home || (key == Qt::Key_Down && index == last))
        target = 0;
    else if (key == Qt::Key_End || (key == Qt::Key_Up && index <= 0))
        target = last;
    else
        target += key == Qt::Key_Down ? 1 : -1;
    available.at(target)->setFocus(Qt::TabFocusReason);
    scroll_->ensureWidgetVisible(available.at(target), 0, 4);
    return true;
}

bool ApplicationMenu::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::KeyPress || !contents_)
        return QWidget::eventFilter(watched, event);
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->key() == Qt::Key_Escape || key->key() == Qt::Key_F10) {
        close();
        if (anchor_)
            anchor_->setFocus(Qt::PopupFocusReason);
        return true;
    }
    auto *row = dynamic_cast<MenuRow *>(watched);
    const int outward = layoutDirection() == Qt::RightToLeft ? Qt::Key_Left : Qt::Key_Right;
    if (row && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
                || (row->hasSubmenu() && key->key() == outward))) {
        row->click();
        return true;
    }
    return navigateRows(row, key->key()) || QWidget::eventFilter(watched, event);
}

void ApplicationMenu::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    emit dismissed();
}

void ApplicationMenu::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        close();
        if (anchor_)
            anchor_->setFocus(Qt::PopupFocusReason);
        return;
    }
    QWidget::keyPressEvent(event);
}

void ApplicationMenu::mousePressEvent(QMouseEvent *event)
{
    if (!rect().contains(event->position().toPoint()) && anchor_
        && anchor_->rect().contains(anchor_->mapFromGlobal(event->globalPosition().toPoint())))
        setAttribute(Qt::WA_NoMouseReplay);
    QWidget::mousePressEvent(event);
}

void ApplicationMenu::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(popoverColor(palette()));
    painter.setPen(QPen(palette().color(QPalette::Mid), 1));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
}
