#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QString>

class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;

class ChatGptResponses final : public QObject {
    Q_OBJECT

public:
    explicit ChatGptResponses(QObject *parent = nullptr);
    ChatGptResponses(QNetworkAccessManager &network, QObject *parent = nullptr);

    bool isBusy() const;
    void generate(const QByteArray &accessToken, const QString &instructions, const QString &input,
                  const QJsonArray &history = {}, bool useWeb = false, const QJsonArray &attachments = {});
    void cancel();

signals:
    void outputUpdated(const QString &fullText);
    void finished(bool completed);
    void errorOccurred(const QString &message);
    void authenticationExpired();

private:
    void startResponse(const QByteArray &authorization, const QString &model,
                       const QString &instructions, const QJsonArray &input, bool useWeb);
    void readResponse(QNetworkReply *reply);
    void processEvent(const QJsonObject &event);
    void finishHttpError(QNetworkReply *reply, const QByteArray &body);
    void clearReply();
    void finish(bool completed, const QString &error = {}, bool authenticationExpired = false);

    QNetworkAccessManager *network;
    QPointer<QNetworkReply> activeReply;
    QByteArray received;
    QByteArray eventData;
    QString output;
    bool webSearchEnabled = false;
};
