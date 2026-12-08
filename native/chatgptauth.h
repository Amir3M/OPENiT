#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>

#include <optional>

class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;
class QSettings;
class QTcpServer;
class QTcpSocket;
class QTimer;

class ChatGptAuth final : public QObject {
    Q_OBJECT

public:
    explicit ChatGptAuth(QSettings &settings, QObject *parent = nullptr);

    bool isSignedIn() const;
    bool isSigningIn() const;
    QString accountLabel() const;
    QByteArray accessToken() const;
    QString hostId() const { return host; }
    QString activeRegistrationId() const { return active; }
    QStringList savedAccounts() const;
    QString savedAccountLabel(const QString &id) const;

public slots:
    void signIn();
    void signInTo(const QString &registrationId);
    void signOut();
    void cancelSignIn();
    void refresh();

signals:
    void stateChanged();
    void errorOccurred(const QString &message);
    void refreshed(bool success);

private:
    struct Registration {
        QString subject;
        QString email;
        QString label;
        bool needsConsent = false;
    };

    struct Credentials {
        QByteArray access;
        QByteArray refresh;
        QByteArray identity;
        QString scope;
        qint64 expiresAt = 0;
        qint64 refreshAfter = 0;
    };

    struct Authorization {
        quint64 serial;
        QString client;
        QString state;
        QString nonce;
        QString verifier;
        QString redirect;
        bool retried;
    };

    void startAuthorization(const QString &client, bool retried = false);
    void acceptConnections();
    void receiveCallback(QTcpSocket *socket, quint64 serial);
    void exchangeCode(const QString &code);
    void validateIdentity(const QJsonObject &tokenResponse);
    void finishSignIn(const QJsonObject &identity, Credentials credentials);
    void finishAuthorization(const QString &error = {});
    void revoke(const QString &client, const QByteArray &refreshToken, int attempts = 0);
    void loadRegistrations();
    void saveRegistrations();
    void loadCredentials();
    void saveCredentials();
    static Credentials readTokens(const QJsonObject &tokenResponse, const Credentials &previous);

    QSettings &settings;
    QNetworkAccessManager *network;
    QTcpServer *callback;
    QTimer *authorizationTimeout;
    QHash<QString, Registration> registrations;
    QHash<QString, Credentials> sessions;
    QString host;
    QString active;
    std::optional<Authorization> pending;
    quint64 authorizationSerial = 0;
    QString refreshingClient;
    QString deferredRevocation;
};
