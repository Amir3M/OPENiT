#pragma once

#include <QPointer>
#include <QWidget>

class QAbstractButton;
class QAction;
class QKeyEvent;
class QMenu;
class QScrollArea;
class QTabBar;
class QVBoxLayout;

class ApplicationMenu final : public QWidget {
    Q_OBJECT

public:
    explicit ApplicationMenu(QMenu *commands, QWidget *parent = nullptr);
    void popup(QWidget *anchor);

signals:
    void dismissed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void showCategory(int index);
    void addCommands(QVBoxLayout *layout, QMenu *menu);
    bool navigateRows(QAbstractButton *current, int key);
    void updateGeometryFromAnchor();
    void applyCategoryStyle();

    QPointer<QWidget> anchor_;
    QTabBar *categories_;
    QScrollArea *scroll_;
    QWidget *contents_ = nullptr;
    QList<QPointer<QMenu>> commands_;
};
