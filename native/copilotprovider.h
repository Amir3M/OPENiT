#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>

#include <optional>

class QProcess;

// GitHub Copilot CLI owns sign-in and credentials. Openit sends the assistant
// text and explicitly attached image bytes to an SDK session with no tools.
class CopilotProvider final : public QObject {
    Q_OBJECT

public:
    explicit CopilotProvider(QObject *parent = nullptr);

    void setManagedExecutable(const QString &path);
    bool isInstalled() const;
    bool isBusy() const;
    void checkConnection();
    void signIn();
    void send(const QString &prompt, const QJsonArray &attachments = {});
    void cancel();

signals:
    void connectionChanged(bool connected, const QString &account);
    void busyChanged(bool busy);
    void responseReady(const QString &text);
    void failed(const QString &error);

private:
    enum class Operation { Idle, Check, SignIn, Generate };
    enum class Request {
        Connect = 1, AuthStatus, Create, Configure, InitializeTools, VerifyTools, Send, Delete, DenyPermission
    };

    void begin(Operation task);
    void startProcess(bool login);
    void releaseProcess(bool graceful);
    void finish(const QString &error = {}, const QString &answer = {}, bool graceful = true);
    void readOutput();
    void handleMessage(const QJsonObject &message);
    void handleResult(Request request, const QJsonObject &result);
    void handleEvent(const QJsonObject &params);
    void writeMessage(const QJsonObject &message);
    void sendRequest(Request request, const QString &method, const QJsonObject &params = {});

    QString executable() const;
    QString managedExecutable;
    std::optional<QTemporaryDir> workingDirectory;
    QTimer timeout;
    QProcess *process = nullptr;
    Operation operation = Operation::Idle;
    Request expected = Request::Connect;
    QString prompt;
    QJsonArray images;
    QString answer;
    QString sessionId;
    QByteArray input;
    int pendingLength = -1;
    bool loginAttempted = false;
    bool receivingAnswer = false;
};
