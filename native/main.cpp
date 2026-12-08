#include "mainwindow.h"
#include "interface_language.h"
#include "openit_version.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStyleFactory>

namespace {
QString profilePath(const QString &requested)
{
    const QString path = requested.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
        : QDir(requested).absolutePath();
    return QDir::cleanPath(path);
}

bool forwardDocuments(const QString &name, const QStringList &paths)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(1500))
        return false;
    const QByteArray message = QJsonDocument(QJsonArray::fromStringList(paths)).toJson(QJsonDocument::Compact) + '\n';
    socket.write(message);
    if (socket.bytesToWrite() && !socket.waitForBytesWritten(1500))
        return false;
    if (!socket.bytesAvailable())
        socket.waitForReadyRead(4000);
    return socket.readLine().trimmed() == "ok";
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QApplication::setApplicationDisplayName("OPENiT");
    QApplication::setApplicationName("OpenitNative");
    QApplication::setApplicationVersion(OPENIT_VERSION_STRING);
    QApplication::setOrganizationName("OpenitNativePreview");
    QApplication::setWindowIcon(QIcon(":/openit/icon.svg"));

    QCommandLineParser arguments;
    arguments.setApplicationDescription("OPENiT Native document viewer and editor");
    arguments.addHelpOption();
    arguments.addVersionOption();
    const QCommandLineOption profile("profile-directory", "Use a separate local settings and draft folder.",
                                     "directory");
    arguments.addOption(profile);
    arguments.addPositionalArgument("documents", "Documents or folders containing README files.", "[documents...]");
    arguments.process(app);

    const QString storage = profilePath(arguments.value(profile));
    if (!QDir().mkpath(storage)) {
        QMessageBox::critical(nullptr, "Openit", QObject::tr("The settings folder could not be created."));
        return 1;
    }
    const QString identifier = QFileInfo(storage).canonicalFilePath();
    const QString endpoint = QStringLiteral("OpenitNative-")
        + QString::fromLatin1(QCryptographicHash::hash(identifier.toUtf8(), QCryptographicHash::Sha256).toHex());
    QStringList paths;
    for (const auto &path : arguments.positionalArguments())
        paths.append(QFileInfo(path).absoluteFilePath());
    QLockFile lock(QDir(storage).filePath("instance.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        if (forwardDocuments(endpoint, paths))
            return 0;
        QMessageBox::warning(nullptr, "Openit", QObject::tr("Another window is using this settings folder."));
        return 1;
    }

    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(endpoint);
    if (!server.listen(endpoint)) {
        QMessageBox::critical(nullptr, "Openit", QObject::tr("The document opening service could not start."));
        return 1;
    }
    const QSettings startupSettings(QDir(storage).filePath("preferences.ini"), QSettings::IniFormat);
    applyInterfaceLanguage(app, startupSettings.value("interface/language", "en").toString());
    MainWindow window(storage);
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&server, &window] {
        while (server.hasPendingConnections()) {
            auto *socket = server.nextPendingConnection();
            socket->setReadBufferSize(1024 * 1024);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            const auto openRequest = [socket, &window] {
                if (!socket->canReadLine()) {
                    if (socket->bytesAvailable() >= 1024 * 1024)
                        socket->abort();
                    return;
                }
                const auto request = QJsonDocument::fromJson(socket->readLine()).array();
                socket->write("ok\n");
                socket->flush();
                for (const auto &path : request)
                    if (path.isString())
                        window.openDocument(path.toString());
                if (window.isMinimized())
                    window.showNormal();
                window.raise();
                window.activateWindow();
            };
            QObject::connect(socket, &QLocalSocket::readyRead, &window, openRequest);
            openRequest();
        }
    });
    window.restoreSession();
    for (const auto &path : paths)
        window.openDocument(path);
    window.show();
    return app.exec();
}
