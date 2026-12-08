#include "theme.h"

#include <QApplication>
#include <QComboBox>
#include <QListView>
#include <QPainter>
#include <QPalette>
#include <QStyleHints>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QWidget>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

namespace {
class OpenitChoice final : public QComboBox {
public:
    explicit OpenitChoice(QWidget *parent) : QComboBox(parent)
    {
        setProperty("openitChoice", true);
        setMinimumContentsLength(12);
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMaxVisibleItems(8);
        setIconSize(QSize(18, 18));

        auto *list = new QListView(this);
        list->setObjectName("openitChoiceList");
        list->setUniformItemSizes(true);
        list->setMouseTracking(true);
        list->setTextElideMode(Qt::ElideMiddle);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setView(list);

        auto *popup = list->window();
        if (popup->windowType() == Qt::Popup) {
            popup->setObjectName("openitChoicePopup");
            popup->setAttribute(Qt::WA_StyledBackground);
        }
    }

    void showPopup() override
    {
        QComboBox::showPopup();
        update();
    }

    void hidePopup() override
    {
        QComboBox::hidePopup();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QStylePainter painter(this);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const QRect arrow = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        option.subControls.setFlag(QStyle::SC_ComboBoxArrow, false);
        painter.drawComplexControl(QStyle::CC_ComboBox, option);
        painter.drawControl(QStyle::CE_ComboBoxLabel, option);
        const bool expanded = view()->isVisible();
        const auto color = expanded || hasFocus() ? QPalette::Accent : QPalette::ButtonText;
        const auto group = isEnabled() ? option.palette.currentColorGroup() : QPalette::Disabled;
        drawOpenitChevron(painter, QRectF(arrow).center(), option.palette.color(group, color), expanded);
    }
};
}

QComboBox *createOpenitChoice(QWidget *parent)
{
    return new OpenitChoice(parent);
}

void drawOpenitChevron(QPainter &painter, const QPointF &center, const QColor &color, bool expanded)
{
    const qreal direction = expanded ? -1 : 1;
    const QPointF points[] {
        center + QPointF(-3.5, -1.5 * direction),
        center + QPointF(0, 2 * direction),
        center + QPointF(3.5, -1.5 * direction)
    };
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(points, 3);
}

AppTheme openitTheme(const QString &preference)
{
    const bool dark = preference == "dark"
        || (preference == "system" && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    if (dark) {
        return { "#0b1710", "#080f0b", "#101e15", "#213a2b", "#f0f6de", "#b7c8ac",
                 "#293f33", "#aaf36f", "#aaf36f", "#294935", "#f0f6de", "#132419",
                 "#ff9b94", "#f5c780", "#0b1810", "#182f22", true };
    }
    return { "#f0f3ed", "#fffefa", "#f8f9f4", "#eef6eb", "#103d33", "#50665a",
             "#e4e9e1", "#20834a", "#20834a", "#e1efdc", "#103d33", "#f5f7f1",
             "#a53f42", "#855111", "#fdfcf8", "#fffdf8", false };
}

void applyOpenitTheme(const AppTheme &t, QWidget *window)
{
    QPalette palette;
    const auto set = [&palette](QPalette::ColorRole role, const QColor &color) {
        palette.setColor(role, color);
    };
    set(QPalette::Window, t.window);
    set(QPalette::WindowText, t.text);
    set(QPalette::Base, t.paper);
    set(QPalette::AlternateBase, t.surface);
    set(QPalette::Text, t.text);
    set(QPalette::Button, t.surface);
    set(QPalette::ButtonText, t.text);
    set(QPalette::ToolTipBase, t.raised);
    set(QPalette::ToolTipText, t.text);
    set(QPalette::Link, t.accent);
    set(QPalette::LinkVisited, t.accent);
    set(QPalette::Highlight, t.selection);
    set(QPalette::HighlightedText, t.selectionText);
    set(QPalette::Accent, t.focus);
    set(QPalette::PlaceholderText, t.muted);
    set(QPalette::Mid, t.border);
    set(QPalette::Dark, t.border);
    set(QPalette::Light, t.raised);
    set(QPalette::BrightText, t.error);
    for (const auto role : { QPalette::Text, QPalette::WindowText, QPalette::ButtonText })
        palette.setColor(QPalette::Disabled, role, t.muted);
    if (QApplication::palette() != palette)
        QApplication::setPalette(palette);

    QString style = QStringLiteral(R"(
QMainWindow { background: %1; color: %5; }
QDialog, QFileDialog { background: %12; color: %5; }
QMenuBar, QFrame#findBar { background: %3; color: %5; }
QMenuBar { padding: 2px 6px; border-bottom: 1px solid %7; }
QMenuBar::item { padding: 5px 10px; border-radius: 4px; }
QMenuBar::item:selected, QMenu::item:selected { background: %4; }
QMenu { background: %12; color: %5; border: 1px solid %7; border-radius: 8px; padding: 6px; }
QMenu::item { padding: 6px 26px; border-radius: 4px; }
QMenu::separator { height: 1px; background: %7; margin: 3px 8px; }
QMenu#workspaceMenu { padding: 2px; border-radius: 12px; }
QMenu#workspaceMenu::item:selected { background: transparent; }
QComboBox[openitChoice="true"] { combobox-popup: 0; min-height: 27px; padding: 3px 10px;
  background: %3; color: %5; border: 1px solid %7; border-radius: 8px; }
QComboBox[openitChoice="true"]:enabled:hover { background: %4; }
QComboBox[openitChoice="true"]:focus, QComboBox[openitChoice="true"]:on { border-color: %9; }
QComboBox[openitChoice="true"]:disabled { color: %6; }
QComboBox[openitChoice="true"]::drop-down {
  subcontrol-origin: padding; subcontrol-position: top right; width: 25px; border: 0;
}
QFrame#openitChoicePopup { background: %12; border: 0; }
QListView#openitChoiceList { background: %12; border: 1px solid %7;
  border-radius: 8px; padding: 4px; outline: 0; }
QListView#openitChoiceList::item { background: transparent; border: 1px solid transparent;
  min-height: 23px; padding: 3px 8px; border-radius: 5px; }
QListView#openitChoiceList::item:hover { background: %3; border-color: %7; }
QListView#openitChoiceList::item:selected { background: %4; color: %8; font-weight: 600; }
QListView#openitChoiceList::item:focus { border-color: %9; }
QPushButton#deleteWorkspace:enabled { color: %14; }
QWidget#workspacePanel { background: %12; border-radius: 12px; }
QLabel#workspacePanelTitle { color: %5; font-weight: 700; font-size: 15px; }
QLabel#workspacePanelLabel { color: %6; font-weight: 600; }
QFrame#workspaceSectionDivider { background: %7; max-height: 1px; }
QFrame[documentToolbar="true"] { background: %3; color: %5; border: 1px solid %7; border-radius: 12px; }
QFrame#documentToolsSeparator { background: %7; border: 0; }
QToolButton, QPushButton { color: %5; background: %3; border: 1px solid transparent;
  border-radius: 6px; padding: 4px 7px; }
QPushButton { border-color: %7; min-height: 20px; }
QToolButton:hover, QPushButton:hover { background: %4; border-color: %7; }
QToolButton:checked, QPushButton:pressed { background: %4; border-color: transparent; }
QToolButton[segment="true"] { font-weight: 600; }
QFrame[documentToolbar="true"] QToolButton { padding: 3px 5px; }
QFrame[documentToolbar="true"] QToolButton[overflowTool="true"] { background: %4; border-color: %7; padding: 0; }
QFrame[documentToolbar="true"] QToolButton[overflowTool="true"]:focus { border-color: %9; }
QToolButton[overflowTool="true"]::menu-indicator { image: none; width: 0; }
QFrame#officeDocumentTools[workbookTools="true"] { background: transparent; border: none; }
QFrame#officeDocumentTools[workbookTools="true"] QToolButton { background: transparent; border-color: transparent; }
QFrame#officeDocumentTools[workbookTools="true"] QToolButton:hover,
QFrame#officeDocumentTools[workbookTools="true"] QToolButton:pressed { background: %4; }
QFrame#officeDocumentTools[workbookTools="true"] QToolButton:focus { border-color: %9; }
QToolButton:focus, QPushButton:focus, QLineEdit:focus, QListView:focus { border: 1px solid %9; }
QToolButton:disabled, QPushButton:disabled, QMenu::item:disabled { color: %6; }
QToolButton#workspaceSelector { min-height: 24px; padding: 3px 9px; background: transparent; border-radius: 8px; }
QToolButton#workspaceSelector:hover, QToolButton#workspaceSelector:pressed { background: %4; }
QToolButton#workspaceSelector:focus { border-color: %9; }
QFrame#workspaceIsland { background: %2; border: 1px solid %7; border-radius: 10px; }
QLabel#openitTitleWordmark { color: %5; font-size: 14px; font-weight: 700; padding-left: 2px; }
QSplitter#assistantColumns::handle:horizontal { background: %7; margin: 6px 3px; border-radius: 1px; }
QSplitter#assistantColumns::handle:horizontal:hover { background: %9; }
QWidget#documentsRail, QWidget#documentsHeader { background: %3; }
QLabel#documentsHeading { color: %5; font-weight: 700; }
QListWidget#verticalDocuments { border: 0; background: %3; }
QListWidget#verticalDocuments::item { border: 0; background: transparent; border-radius: 7px; }
QListWidget#verticalDocuments::item:hover { background: %4; }
QListWidget#verticalDocuments::item:selected {
  background: %4; color: %5; border-bottom: 2px solid #aaf36f; }
QToolButton#railButton { background: transparent; color: %6; padding: 1px 3px; }
QToolButton#railButton:hover { background: %4; color: %5; }
QLabel#railDocumentName { color: %5; font-weight: 600; }
QTabBar { background: %3; }
QTabBar::tab { background: %3; color: %6; min-width: 90px; max-width: 230px;
  padding: 8px 11px; border: 1px solid %7; border-top: 3px solid transparent; }
QTabBar::tab:hover { background: %4; color: %5; }
QTabBar::tab:selected { background: %2; color: %5; border-top: 3px solid #aaf36f;
  border-bottom-color: %2; }
QTabBar#horizontalDocuments { background: transparent; }
QTabBar#horizontalDocuments::tab { background: transparent; color: %6; border: 1px solid transparent;
  border-radius: 7px; margin-right: 3px; padding: 5px 7px 5px 10px; min-width: 0; }
QTabBar#horizontalDocuments::tab:hover { background: %3; color: %5; }
QTabBar#horizontalDocuments::tab:selected { background: %4; color: %5; border: 1px solid %7;
  border-bottom: 2px solid #aaf36f; font-weight: 600; }
QTabBar#horizontalDocuments::tab:focus { border-color: %9; }
QTabBar#horizontalDocuments::scroller { width: 44px; }
QTabBar#horizontalDocuments::tear { image: none; width: 0; }
QTabBar#horizontalDocuments QToolButton { background: %3; border-color: %7; padding: 1px; }
QTabBar#horizontalDocuments QToolButton#horizontalTabClose, QToolButton#horizontalTabAuxiliary {
  background: transparent; border: 1px solid transparent; padding: 0; }
QTabBar#horizontalDocuments QToolButton#horizontalTabClose:hover, QToolButton#horizontalTabAuxiliary:hover {
  background: %4; border-color: %7; }
QTabBar#horizontalDocuments QToolButton#horizontalTabClose:focus, QToolButton#horizontalTabAuxiliary:focus {
  border-color: %9; }
QTabWidget::pane { border: 0; border-top: 1px solid %7; }
QSplitter::handle { background: %7; }
QSplitter::handle:hover { background: %9; }
QSplitter#documentColumns::handle:horizontal, QSplitter#contentsSplitter::handle:horizontal {
  background: %7; margin: 0 2px; }
QSplitter#documentColumns::handle:horizontal:hover, QSplitter#contentsSplitter::handle:horizontal:hover {
  background: %9; }
QFrame#outlinePane { background: %3; border: 1px solid %7; border-radius: 11px; }
QLabel#outlineHeading { color: %5; font-weight: 700; padding: 3px 3px 1px; }
QLineEdit#outlineFilter { background: %2; border-radius: 8px; padding: 3px 7px; }
QListWidget#documentOutline { background: transparent; border: 0; outline: 0; }
QListWidget#documentOutline::item { padding: 0; }
QLabel#outlineEmpty { color: %6; padding: 5px 3px; }
QLabel[paneLabel="true"], QFrame[paneHeading="true"] { font-weight: 700; color: %6; background: %3;
  padding: 4px 9px; border-bottom: 1px solid %7; }
QFrame[paneHeading="true"] QLabel#paneLabel { color: %6; font-weight: 700; }
QLabel#sourceCount { color: %6; }
QScrollArea#welcomePage, QWidget#welcomeCanvas { background: %2; border: 0; }
QLabel#emptyTitle { color: %5; font-size: 22px; font-weight: 700; }
QLabel#emptyHint, QLabel#findCount { color: %6; }
QPushButton#homeOpen, QPushButton#homeSample { min-height: 24px; padding: 5px 12px; border-radius: 8px; }
QPushButton#homeOpen { background: %8; color: %10; border-color: %8; font-weight: 600; }
QPushButton#homeOpen:hover, QPushButton#homeOpen:focus { border-color: %5; }
QLabel#recentHeading { color: %5; font-weight: 700; }
QPushButton#recentFileCard { background: %3; border: 1px solid %7; border-radius: 10px; padding: 0; }
QPushButton#recentFileCard:hover, QPushButton#recentFileCard:pressed { background: %4; }
QPushButton#recentFileCard:focus { border-color: %9; }
QLabel#recentFileIcon { background: %4; border-radius: 8px; }
QLabel#recentFileName { color: %5; font-weight: 600; }
QLabel#recentFilePath { color: %6; font-size: 11px; }
QWidget#chatGptSidebar { background: %3; border: 1px solid %7; border-radius: 10px; }
QToolButton#chatGptButton { background: transparent; border: 1px solid transparent; border-radius: 10px; padding: 0; }
QToolButton#chatGptButton:checked, QToolButton#chatGptButton:hover { background: %4; }
QToolButton#chatGptButton:focus { border-color: %9; }
QToolButton#chatGptProfile { background: %4; border: 1px solid %7; border-radius: 14px; padding: 0; }
QToolButton#chatGptProfile:hover, QToolButton#chatGptProfile:focus { border-color: %9; }
QToolButton#chatGptProfile::menu-indicator { image: none; width: 0; }
QWidget#chatGptProfileHeader { background: %3; border: 1px solid %7; border-radius: 6px; }
QLabel#chatGptProfileAccount { color: %6; }
QFrame#chatGptAttachmentChip { background: %4; border: 1px solid %7; border-radius: 7px; }
QToolButton#chatGptRemoveAttachment { padding: 1px 3px; }
QWidget#chatGptComposer, QScrollArea#chatGptComposerScroll { background: %3; border: 0; }
QFrame#chatGptAccountCard, QFrame#chatGptContextCard { background: %12;
  border: 1px solid %7; border-radius: 8px; }
QLabel#chatGptTitle { color: %5; font-size: 16px; font-weight: 700; }
QToolButton#chatGptProviderSelect { border-color: %7; font-weight: 650; padding: 4px 8px; }
QToolButton#chatGptProviderSelect:focus { border-color: %9; }
QMenu#chatGptProviderMenu { padding: 4px; }
QWidget#chatGptProviderChoice { background: transparent; border-radius: 6px; }
QWidget#chatGptProviderChoice[active="true"], QWidget#chatGptProviderChoice[hovered="true"] { background: %4; }
QLabel#chatGptProviderBadge { background: %4; color: %8; font-size: 10px; font-weight: 700;
  border-radius: 5px; padding: 2px 5px; }
QLabel#chatGptProviderBadge[trial="true"] { color: %13; }
QLabel#chatGptProviderConnection { color: %6; }
QLabel#chatGptSectionTitle, QLabel#chatGptContextName, QLabel#chatGptPlan { color: %5; font-weight: 600; }
QLabel#chatGptMuted, QLabel#chatGptContextText, QLabel#chatGptSendNotice, QLabel#chatGptStatus { color: %6; }
QLabel#chatGptStatus[error="true"] { color: %14; }
QPushButton[chatGptMode="true"]:checked { background: %4; border-color: %9; font-weight: 600; }
QPushButton#chatGptSignIn { background: #171717; color: white; border-color: #4f4f4f; font-weight: 600; }
QPushButton#chatGptSignIn:hover { background: #303030; }
QPushButton#chatGptSignIn:focus { border-color: %9; }
QPushButton#chatGptGenerate:enabled { background: %8; color: %10; border-color: %8; font-weight: 600; }
QPushButton#chatGptGenerate:focus:enabled, QPushButton#chatGptGenerate:hover:enabled { border-color: %5; }
QPlainTextEdit#chatGptPrompt, QTextBrowser#chatGptOutput, QTextBrowser#chatGptHistory { border: 1px solid %7;
  border-radius: 7px; padding: 3px; }
QPlainTextEdit#chatGptPrompt:focus, QTextBrowser#chatGptOutput:focus { border-color: %9; }
QPlainTextEdit, QTextBrowser { background: %2; color: %5; border: 1px solid transparent; }
QPlainTextEdit#markdownSource { background: %11; }
QPlainTextEdit:focus, QTextBrowser:focus { border: 1px solid %9; }
QListWidget, QTreeWidget, QTableView { background: %2; color: %5; border: 1px solid %7; }
QListWidget::item { padding: 5px 5px; }
QLineEdit, QComboBox, QSpinBox { background: %2; color: %5; border: 1px solid %7;
  border-radius: 4px; min-height: 24px; padding: 2px 6px; }
QStatusBar#openitStatus { color: %6; background: transparent; border: 0; }
QStatusBar#openitStatus::item { border: 0; }
QFrame#statusIsland { background: %3; border: 1px solid %7; border-radius: 10px; }
QFrame#statusIsland QLabel { background: transparent; color: %6; font-size: 11px; }
QFrame#statusIsland QLabel#statusFile { color: %5; font-weight: 500; }
QFrame#statusIsland QLabel#statusFile[dirty="true"] { color: %13; }
QFrame#statusIsland QLabel#statusLanguage { color: %8; }
QFrame#statusSeparator { background: %7; border: 0; }
QScrollBar:vertical { width: 12px; background: %3; margin: 0; }
QScrollBar:horizontal { height: 12px; background: %3; margin: 0; }
QScrollBar::handle { background: %7; border: 2px solid %3; border-radius: 6px;
  min-width: 24px; min-height: 24px; }
QScrollBar::handle:hover { background: %6; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: %3; }
)")
        .arg(t.window.name(), t.paper.name(), t.surface.name(), t.raised.name(), t.text.name(),
             t.muted.name(), t.border.name(), t.accent.name(), t.focus.name())
        .arg(t.dark ? QStringLiteral("#103d33") : QStringLiteral("#ffffff"),
             t.editor.name(), t.dialog.name(), t.warning.name(), t.error.name());
    if (qApp->styleSheet() != style)
        qApp->setStyleSheet(style);

#ifdef Q_OS_WIN
    if (window) {
        const BOOL dark = t.dark;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 20, &dark, sizeof(dark));
        const COLORREF caption = RGB(t.window.red(), t.window.green(), t.window.blue());
        const COLORREF captionText = RGB(t.text.red(), t.text.green(), t.text.blue());
        DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 35, &caption, sizeof(caption));
        DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 36, &captionText, sizeof(captionText));
    }
#else
    Q_UNUSED(window);
#endif
}
