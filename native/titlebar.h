#pragma once

#include <QPointer>
#include <QWidget>

class QAction;
class ApplicationMenu;
class QContextMenuEvent;
class QHBoxLayout;
class QLabel;
class QMenu;
class QMouseEvent;
class QShowEvent;
class QToolButton;

class OpenitTitleBar final : public QWidget {
public:
    explicit OpenitTitleBar(QWidget *parent = nullptr);

    void setApplicationMenu(QMenu *menu);
    void setTabLayoutAction(QAction *action);
    void setDocumentTabs(QWidget *tabs);
    void setVerticalTabs(bool enabled);
    void setWorkspaceWidget(QWidget *workspace);
    void setReadingFocus(bool enabled);
    bool isDragPosition(const QPoint &localPosition) const;

protected:
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void toggleMaximize();
    void toggleApplicationMenu();
    void refreshWindowButtons();
    void updateTabOrder();
    void showSystemMenu(const QPoint &globalPosition);

    QToolButton *m_applicationMenu;
    ApplicationMenu *m_menuPopup = nullptr;
    QToolButton *m_tabLayout;
    QLabel *m_wordmark;
    QToolButton *m_minimize;
    QToolButton *m_maximize;
    QToolButton *m_close;
    QHBoxLayout *m_documentsLayout;
    QHBoxLayout *m_workspaceLayout;
    QPointer<QWidget> m_documents;
    QPointer<QWidget> m_workspace;
    QPointer<QWidget> m_observedWindow;
    QPointF m_dragOrigin;
    bool m_dragPending = false;
    bool m_readingFocus = false;
    bool m_verticalTabs = false;
};
