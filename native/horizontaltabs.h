#pragma once

#include <QTabBar>

class HorizontalTabs final : public QTabBar {
public:
    explicit HorizontalTabs(QWidget *parent);

    void setDocument(int index, const QString &name, const QString &path);
    void setActiveDocument(int index);
    void setTabWidthLimit(int width);
    QSize minimumSizeHint() const override;

protected:
    void tabInserted(int index) override;
    void tabLayoutChange() override;
    QSize tabSizeHint(int index) const override;
    QSize minimumTabSizeHint(int index) const override;
    void changeEvent(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void updateCloseButton(int index);
    void updateCloseButtonsVisibility();
    int tabWidthLimit = 222;
};
