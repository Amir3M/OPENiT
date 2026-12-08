#pragma once

#include <QFrame>
#include <QList>

class QAction;
class QHBoxLayout;
class QMenu;
class QToolButton;

class DocumentToolbar final : public QFrame {
public:
    explicit DocumentToolbar(QWidget *parent, bool preferLabels = false);

    QToolButton *addCommand(QAction *action, bool showLabel = false);
    void addSeparator();
    void addAccessory(QWidget *widget);
    void clearCommands();
    void setCompact(bool compact);
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    struct Entry {
        QWidget *widget;
        QAction *action;
        bool separator;
        bool showLabel;
    };

    void append(Entry entry);
    void reflow();

    QHBoxLayout *row;
    QToolButton *more;
    QMenu *overflow;
    QList<Entry> entries;
    int displayed = -1;
    bool compact = false;
    bool preferLabels;
};
