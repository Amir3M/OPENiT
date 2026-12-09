#include "copilotsetup.h"

#include "copilotprovider.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressBar>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
class CopilotSetupDialog final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(CopilotSetupDialog)

public:
    CopilotSetupDialog(CopilotProvider &provider, QSettings &settings,
                       bool connected, QWidget *parent)
        : QDialog(parent), provider(provider), settings(settings), connected(connected)
    {
        setWindowTitle(tr("Set up GitHub Copilot"));
        setMinimumWidth(440);
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(new QLabel(tr("1. Install GitHub Copilot CLI"), this));
        installStatus = addDescription(layout);
        installButton = new QPushButton(tr("Choose install location…"), this);
        layout->addWidget(installButton);
        progress = new QProgressBar(this);
        progress->hide();
        layout->addWidget(progress);
        connect(installButton, &QPushButton::clicked, this, &CopilotSetupDialog::install);
        layout->addSpacing(8);
        layout->addWidget(new QLabel(tr("2. Check your Copilot plan"), this));
        auto *plan = addDescription(layout);
        plan->setText(tr("Check that Copilot is enabled on your GitHub account. You can use Copilot Free within its usage limits."));
        auto *model = addDescription(layout);
        model->setText(tr("Model: Fusion Standard (automatic selection)"));
        auto *account = new QPushButton(tr("Open GitHub Copilot account settings"), this);
        layout->addWidget(account);
        connect(account, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/settings/copilot")));
        });

        layout->addSpacing(8);
        layout->addWidget(new QLabel(tr("3. Sign in to GitHub"), this));
        signInStatus = addDescription(layout);
        signInButton = new QPushButton(tr("Sign in with GitHub"), this);
        layout->addWidget(signInButton);
        connect(signInButton, &QPushButton::clicked, this, &CopilotSetupDialog::signIn);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(&provider, &CopilotProvider::connectionChanged, this, [this](bool signedIn, const QString &) {
            this->connected = signedIn;
            refresh();
        });
        connect(&provider, &CopilotProvider::failed, this, [this](const QString &error) {
            signInError = error;
            refresh();
        });
        connect(&provider, &CopilotProvider::busyChanged, this, [this](bool busy) {
            if (!busy && signingIn) {
                signingIn = false;
                if (this->connected)
                    accept();
            }
            refresh();
        });
        connect(this, &QDialog::finished, this, [this] {
            if (signingIn)
                this->provider.cancel();
        });
        refresh();
    }

private:
    void signIn()
    {
        if (connected) {
            accept();
            return;
        }
        signInError.clear();
        signingIn = true;
        provider.signIn();
    }

    QLabel *addDescription(QVBoxLayout *layout)
    {
        auto *label = new QLabel(this);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
        return label;
    }

    void refresh()
    {
        const bool installed = provider.isInstalled();
        installButton->setVisible(!installed);
        installButton->setEnabled(!installing);
        installStatus->setVisible(installed || !installMessage.isEmpty());
        installStatus->setText(installMessage.isEmpty() ? tr("GitHub Copilot CLI is installed.") : installMessage);
        const bool busy = provider.isBusy();
        signInButton->setEnabled(installed && !installing && !busy);
        signInButton->setText(connected ? tr("Connect to OPENiT") : tr("Sign in with GitHub"));
        signInStatus->setText(busy ? tr("Complete GitHub sign-in in your browser if prompted.")
            : !signInError.isEmpty() ? signInError
            : connected ? tr("Signed in to GitHub.")
            : tr("OPENiT can use your existing CLI sign-in or open GitHub in your browser."));
    }

    void install()
    {
        // Ship a release tested with the SDK protocol used by Openit.
        const auto cpu = QSysInfo::currentCpuArchitecture();
        const bool arm = cpu == QStringLiteral("arm64");
        if (!arm && cpu != QStringLiteral("x86_64")) {
            installMessage = tr("The Copilot CLI installer requires an x64 or ARM64 system.");
            refresh();
            return;
        }
#ifdef Q_OS_WIN
        wchar_t system[MAX_PATH];
        const auto length = GetSystemDirectoryW(system, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
            tar = QStandardPaths::findExecutable(QStringLiteral("tar.exe"),
                {QString::fromWCharArray(system, length)});
        const auto asset = arm ? QStringLiteral("copilot-win32-arm64.zip") : QStringLiteral("copilot-win32-x64.zip");
        expectedHash = arm ? QByteArrayLiteral("66c0e3144cc0cfc9db7fdbc7bf97b512ad1604dbcb3afbc93e94423e5ebcbca4")
                           : QByteArrayLiteral("10aac74d5507fa6b1a00760cebb7fce48a85a2bc068fd7ef2c71e30524295f62");
#else
        tar = QStandardPaths::findExecutable(QStringLiteral("tar"), {QStringLiteral("/usr/bin"), QStringLiteral("/bin")});
        const auto asset = arm ? QStringLiteral("copilot-linux-arm64.tar.gz") : QStringLiteral("copilot-linux-x64.tar.gz");
        expectedHash = arm ? QByteArrayLiteral("cb0fd49a801a577c86ddc5bf860f428d128f18a1cb9e86c580f45751235d274c")
                           : QByteArrayLiteral("bf75bd960dc6e33b8293bc838bf70e0425d63e1f8ff8b8dae8cde00e24b3f103");
#endif
        if (tar.isEmpty()) {
            installMessage = tr("The system tar command is required to unpack GitHub Copilot CLI.");
            refresh();
            return;
        }
        const auto parentDirectory = QFileDialog::getExistingDirectory(this,
            tr("Choose where to create the GitHubCopilotCLI folder"),
            QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
        if (parentDirectory.isEmpty())
            return;

        destination = QDir(parentDirectory).filePath(QStringLiteral("GitHubCopilotCLI"));
        const auto existing = QFileInfo(destination);
        if (existing.exists() || existing.isSymLink()) {
            installMessage = tr("A GitHubCopilotCLI folder already exists there. Choose another location.");
            refresh();
            return;
        }
        stage = std::make_unique<QTemporaryDir>(
            QDir(parentDirectory).filePath(QStringLiteral(".openit-copilot-XXXXXX")));
        if (!stage->isValid()) {
            finishInstall(tr("OPENiT could not write to the selected location."));
            return;
        }
        archive.setFileName(QDir(stage->path()).filePath(asset));
        if (!archive.open(QIODevice::WriteOnly)) {
            finishInstall(tr("OPENiT could not write to the selected location."));
            return;
        }
        hash.reset();
        downloadFailed = false;
        const auto url = QStringLiteral("https://github.com/github/copilot-cli/releases/download/v1.0.123/") + asset;
        QNetworkRequest request{QUrl(url)};
        request.setTransferTimeout(120000);
        auto *reply = network.get(request);
        connect(this, &QDialog::finished, reply, [this, reply] {
            reply->disconnect(this);
            reply->abort();
        });
        installing = true;
        installMessage = tr("Downloading GitHub Copilot CLI to %1…").arg(QDir::toNativeSeparators(destination));
        progress->setRange(0, 0);
        progress->show();
        refresh();

        const auto saveChunk = [this, reply] {
            const auto bytes = reply->readAll();
            if (bytes.isEmpty() || downloadFailed)
                return;
            if (archive.pos() + bytes.size() > 256 * 1024 * 1024 || archive.write(bytes) != bytes.size()) {
                downloadFailed = true;
                reply->abort();
                return;
            }
            hash.addData(bytes);
        };
        connect(reply, &QNetworkReply::readyRead, this, saveChunk);
        connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 bytes, qint64 total) {
            if (total > 0) {
                progress->setRange(0, 100);
                progress->setValue(int(100 * bytes / total));
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, saveChunk] {
            if (!downloadFailed && reply->error() == QNetworkReply::NoError)
                saveChunk();
            const bool written = archive.flush();
            archive.close();
            reply->deleteLater();
            if (downloadFailed || !written)
                finishInstall(tr("OPENiT could not save the Copilot CLI download."));
            else if (reply->error() != QNetworkReply::NoError)
                finishInstall(tr("Could not download GitHub Copilot CLI. Check your connection and try again."));
            else if (hash.result().toHex() != expectedHash)
                finishInstall(tr("The Copilot CLI download did not pass its checksum check. Try again."));
            else
                extract();
        });
    }

    void extract()
    {
        const auto folder = QStringLiteral("GitHubCopilotCLI");
        const auto extracted = QDir(stage->path()).filePath(folder);
        if (!QDir().mkdir(extracted)) {
            finishInstall(tr("OPENiT could not write to the selected location."));
            return;
        }
        installMessage = tr("Unpacking GitHub Copilot CLI…");
        progress->setRange(0, 0);
        refresh();
        auto *process = new QProcess(this);
        // Windows tar handles ASCII arguments in a working directory with Unicode characters.
        process->setWorkingDirectory(stage->path());
#ifdef Q_OS_WIN
        const auto binary = QStringLiteral("copilot.exe");
        process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
            arguments->flags |= CREATE_NO_WINDOW;
        });
#else
        const auto binary = QStringLiteral("copilot");
#endif
        connect(this, &QDialog::finished, process, [process] {
            if (process->state() != QProcess::NotRunning) {
                process->kill();
                process->waitForFinished(1000);
            }
        });
        connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                process->deleteLater();
                finishInstall(tr("OPENiT could not unpack the Copilot CLI download."));
            }
        });
        connect(process, &QProcess::finished, this, [this, process, extracted, binary](int code, QProcess::ExitStatus status) {
            process->deleteLater();
            if (closing)
                return;
            if (code != 0 || status != QProcess::NormalExit
                || !QFileInfo(QDir(extracted).filePath(binary)).isExecutable()) {
                finishInstall(tr("OPENiT could not unpack the Copilot CLI download."));
                return;
            }
            if (!QDir().rename(extracted, destination)) {
                finishInstall(tr("OPENiT could not move Copilot CLI into the selected location."));
                return;
            }
            const auto executable = QDir(destination).filePath(binary);
            settings.setValue(QStringLiteral("assistant/copilotExecutable"), executable);
            settings.remove(QStringLiteral("assistant/copilotEnabled"));
            settings.remove(QStringLiteral("assistant/copilotFinishSetup"));
            provider.setManagedExecutable(executable);
            finishInstall(tr("Installed in %1.").arg(QDir::toNativeSeparators(destination)));
        });
        process->start(tar, {QStringLiteral("-xf"), QFileInfo(archive.fileName()).fileName(),
                             QStringLiteral("-C"), folder, binary});
    }

    void done(int result) override
    {
        closing = true;
        QDialog::done(result);
    }

    void finishInstall(const QString &message)
    {
        archive.close();
        stage.reset();
        installing = false;
        progress->hide();
        installMessage = message;
        refresh();
    }

    std::unique_ptr<QTemporaryDir> stage;
    QFile archive;
    QNetworkAccessManager network;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QByteArray expectedHash;
    QString destination;
    QString tar;
    QProgressBar *progress = nullptr;
    bool downloadFailed = false;
    bool closing = false;
    CopilotProvider &provider;
    QSettings &settings;
    bool connected;
    bool installing = false;
    bool signingIn = false;
    QString installMessage;
    QString signInError;
    QLabel *installStatus = nullptr;
    QLabel *signInStatus = nullptr;
    QPushButton *installButton = nullptr;
    QPushButton *signInButton = nullptr;
};
}

bool runCopilotSetup(CopilotProvider &provider, QSettings &settings, bool connected, QWidget *parent)
{
    CopilotSetupDialog dialog(provider, settings, connected, parent);
    return dialog.exec() == QDialog::Accepted;
}
