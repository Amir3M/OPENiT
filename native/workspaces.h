#pragma once

#include <QList>
#include <QToolButton>
#include <functional>

class QSettings;
class QJsonObject;
class QPaintEvent;

// The caller passes a file in its locked profile and keeps the source until the destination commits.
bool transferTabToRecovery(const QString &destinationRecoveryFile, const QJsonObject &document,
                           QString *error = nullptr);

class WorkspaceSelector final : public QToolButton {
public:
    struct SessionLocation {
        QString name;
        QString recoveryFile;
    };

    explicit WorkspaceSelector(QSettings &settings, QWidget *parent = nullptr);

    QString activeRecoveryFile() const;
    // The navigator can inspect each snapshot independently, then open its owning session.
    QList<SessionLocation> currentWorkspaceSessions() const;
    QString activeWorkspaceId() const;
    bool selectRecoveryFile(const QString &relativeFile);
    void setTabMoveEnabled(bool enabled);
    void setTitleWidth(int maximum);

    // Called with the destination path before the catalog selection changes.
    std::function<bool(const QString &)> prepareSwitch;
    std::function<void()> switched;
    // The destination is relative to the profile, like activeRecoveryFile().
    std::function<bool(const QString &)> moveActiveTab;
    std::function<void()> browseAllTabs;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Session {
        QString id;
        QString name;
    };

    struct Workspace {
        QString id;
        QString name;
        QString icon;
        QList<Session> sessions;
        qsizetype activeSession = 0;
    };

    struct Catalog {
        QList<Workspace> workspaces;
        qsizetype activeWorkspace = 0;
    };

    static QString recoveryFile(const Catalog &catalog);
    static QString recoveryFile(const Workspace &workspace, const Session &session);
    bool loadCatalog(const QByteArray &bytes);
    bool saveCatalog(const Catalog &catalog);
    bool activate(Catalog catalog);
    void rebuildMenu();
    void updateLabel();
    void editWorkspace(bool create);
    void deleteWorkspace();
    void editSession(bool create);

    QSettings &m_settings;
    Catalog m_catalog;
    bool m_catalogReadable = true;
    bool m_tabMoveEnabled = false;
};
