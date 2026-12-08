#pragma once

#include <QWidget>
#include <functional>

class QAction;
class QListWidget;
class QTabWidget;

class DocumentRail final : public QWidget {
public:
    DocumentRail(QTabWidget *tabs, QAction *newDocument, QWidget *parent = nullptr);
    void synchronize();
    void updateTab(int index);

    std::function<void(int)> closeTab;
    std::function<void(int)> renameTab;

private:
    QTabWidget *tabs;
    QListWidget *documents;
};
