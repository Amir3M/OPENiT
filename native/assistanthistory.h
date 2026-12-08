#pragma once

#include <QList>
#include <QPair>
#include <QString>

#include <optional>

struct AssistantHistoryChat {
    QString id;
    QString draft;
    QString output;
    QList<QPair<QString, QString>> turns;
    bool contentMode = true;
    bool outputComplete = false;
    bool usedContext = false;

    bool hasContent() const;
    QString title() const;
};

class AssistantHistory {
public:
    AssistantHistory(const QString &profile, const QString &workspace, const QString &provider);

    QString selectionKey() const;
    QList<QPair<QString, QString>> entries() const;
    std::optional<AssistantHistoryChat> load(const QString &id) const;
    bool save(const AssistantHistoryChat &chat) const;

private:
    QString directory;
    QString scope;
};
