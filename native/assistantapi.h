#pragma once

#include <QHash>
#include <QJsonArray>
#include <QObject>

class QNetworkAccessManager;
class QNetworkReply;
class QSettings;
class QWidget;
struct AssistantAttachmentSupport;

class AssistantApi final : public QObject {
    Q_OBJECT
public:
    explicit AssistantApi(QSettings &settings, QObject *parent = nullptr);
    bool isConfigured(const QString &id) const;
    QString connectionLabel(const QString &id) const;
    AssistantAttachmentSupport attachmentSupport(const QString &id) const;
    bool configure(const QString &id, QWidget *parent);
    void disconnectProvider(const QString &id);
    void send(const QString &id, const QString &instructions, const QJsonArray &history, const QString &input,
              const QJsonArray &attachments = {});
    void cancel();

signals:
    void responseReady(const QString &response);
    void failed(const QString &message);

private:
    struct Configuration {
        QString model;
        QString workspace;
        QByteArray key;
    };
    Configuration configuration(const QString &id) const;

    QSettings &settings;
    QNetworkAccessManager *network;
    QNetworkAccessManager *localNetwork;
    QHash<QString, QByteArray> keys;
    QNetworkReply *reply = nullptr;
};
