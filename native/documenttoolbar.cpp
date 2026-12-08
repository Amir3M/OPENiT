#include "documenttoolbar.h"
#include "toolbaricons.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <utility>

DocumentToolbar::DocumentToolbar(QWidget *parent, bool preferLabels)
    : QFrame(parent), row(new QHBoxLayout(this)), more(new QToolButton(this)),
      overflow(new QMenu(more)), preferLabels(preferLabels)
{
    setObjectName("documentTools");
    setProperty("documentToolbar", true);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    row->setContentsMargins(8, 4, 8, 4);
    row->setSpacing(2);
    row->setSizeConstraint(QLayout::SetNoConstraint);
    row->addStretch();
    more->setObjectName(preferLabels ? "moreOfficeDocumentTools" : "moreDocumentTools");
    more->setProperty("overflowTool", true);
    more->setAccessibleName(tr("More tools"));
    more->setToolTip(tr("More tools"));
    more->setIconSize(QSize(18, 18));
    more->setFixedSize(34, 30);
    more->setPopupMode(QToolButton::InstantPopup);
    more->setMenu(overflow);
    more->setFocusPolicy(Qt::StrongFocus);
    more->hide();
    overflow->setObjectName("documentToolsOverflow");
    row->addWidget(more);
    setCompact(false);
}

QToolButton *DocumentToolbar::addCommand(QAction *action, bool showLabel)
{
    auto *button = new QToolButton(this);
    button->setDefaultAction(action);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setIconSize(QSize(18, 18));
    button->setToolButtonStyle(showLabel ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    button->setProperty("segment", showLabel);
    append({button, action, false, showLabel});
    return button;
}

void DocumentToolbar::addSeparator()
{
    auto *separator = new QFrame(this);
    separator->setObjectName("documentToolsSeparator");
    separator->setFixedSize(1, 21);
    append({separator, nullptr, true, false});
}

void DocumentToolbar::addAccessory(QWidget *widget)
{
    append({widget, nullptr, false, false});
}

void DocumentToolbar::clearCommands()
{
    overflow->hide();
    overflow->clear();
    for (const Entry &entry : std::as_const(entries))
        delete entry.widget;
    entries.clear();
    displayed = -1;
    more->hide();
}

void DocumentToolbar::setCompact(bool value)
{
    compact = value;
    setProperty("compact", value);
    setFixedHeight(compact ? 36 : 43);
    reflow();
}

QSize DocumentToolbar::minimumSizeHint() const
{
    return {50, compact ? 36 : 43};
}

void DocumentToolbar::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    reflow();
}

void DocumentToolbar::showEvent(QShowEvent *event)
{
    QFrame::showEvent(event);
    reflow();
}

void DocumentToolbar::changeEvent(QEvent *event)
{
    QFrame::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        more->setIcon(toolbarIcon("more", palette().color(QPalette::ButtonText)));
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        reflow();
}

void DocumentToolbar::append(Entry entry)
{
    row->insertWidget(static_cast<int>(entries.size()), entry.widget, 0, Qt::AlignVCenter);
    entries.append(entry);
    displayed = -1;
}

void DocumentToolbar::reflow()
{
    const int available = width() - row->contentsMargins().left() - row->contentsMargins().right();
    const int gap = row->spacing();
    const bool labels = preferLabels || available >= 1030;
    const int buttonHeight = compact ? 28 : 32;
    more->setFixedHeight(buttonHeight);
    if (more->icon().isNull())
        more->setIcon(toolbarIcon("more", palette().color(QPalette::ButtonText)));
    const auto entryWidth = [gap](const Entry &entry) {
        return qBound(entry.widget->minimumWidth(), entry.widget->sizeHint().width(),
                      entry.widget->maximumWidth()) + gap;
    };

    int remaining = available;
    for (const Entry &entry : std::as_const(entries)) {
        if (entry.action) {
            auto *button = static_cast<QToolButton *>(entry.widget);
            const bool includeLabel = entry.showLabel && labels;
            button->setToolButtonStyle(includeLabel ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
            button->setMinimumWidth(30);
            button->setMaximumWidth(includeLabel ? QWIDGETSIZE_MAX : 30);
            button->setFixedHeight(buttonHeight);
        }
        remaining -= entryWidth(entry);
    }

    int visible = static_cast<int>(entries.size());
    if (remaining < -gap) {
        remaining = available - more->width() - gap;
        visible = 0;
        while (visible < entries.size()) {
            remaining -= entryWidth(entries.at(visible));
            if (remaining < 0)
                break;
            ++visible;
        }
        while (visible && !entries.at(visible - 1).action)
            --visible;
    }
    if (displayed == visible)
        return;
    const int previouslyVisible = qMax(0, displayed);
    const bool moreWasFocused = more->hasFocus();
    displayed = visible;
    more->setVisible(visible < entries.size());
    overflow->clear();
    bool movedFocus = false;
    for (int i = 0; i < entries.size(); ++i) {
        const Entry &entry = entries.at(i);
        movedFocus |= i >= visible && entry.widget->hasFocus();
        entry.widget->setVisible(i < visible);
        if (i < visible)
            continue;
        if (entry.action)
            overflow->addAction(entry.action);
        else if (entry.separator && !overflow->actions().isEmpty())
            overflow->addSeparator();
    }
    if (movedFocus)
        more->setFocus(Qt::OtherFocusReason);
    if (moreWasFocused && more->isHidden()) {
        for (int i = previouslyVisible; i < visible; ++i) {
            const Entry &entry = entries.at(i);
            if (entry.action && entry.action->isEnabled()) {
                entry.widget->setFocus(Qt::OtherFocusReason);
                break;
            }
        }
    }
}
