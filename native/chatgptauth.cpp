#include "chatgptauth.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPalette>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#else
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#endif

namespace {
const auto issuer = QStringLiteral("https://auth.openai.com");
const auto authorizationEndpoint = issuer + QStringLiteral("/api/accounts/authorize");
const auto tokenEndpoint = issuer + QStringLiteral("/api/accounts/oauth/token");
const auto revocationEndpoint = issuer + QStringLiteral("/api/accounts/oauth/revoke");
const auto jwksEndpoint = issuer + QStringLiteral("/.well-known/jwks.json");
const auto resource = QStringLiteral("https://api.openai.com/v1");
const auto dynamicClient = QStringLiteral("dynamic_agent_client");
const auto scopes = QStringLiteral("openid profile email offline_access resource.invoke chatgpt.tokens.use.direct");
const auto callbackPath = QStringLiteral("/auth/callback");
constexpr int callbackLimit = 16 * 1024;

QByteArray base64Url(const QByteArray &value)
{
    return value.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QByteArray decodeBase64Url(const QByteArray &value)
{
    const auto result = QByteArray::fromBase64Encoding(value, QByteArray::Base64UrlEncoding |
                                                               QByteArray::AbortOnBase64DecodingErrors);
    return result ? result.decoded : QByteArray();
}

QString randomValue()
{
    std::array<quint32, 8> bytes;
    QRandomGenerator::system()->fillRange(bytes.data(), bytes.size());
    return QString::fromLatin1(base64Url(QByteArray(reinterpret_cast<const char *>(bytes.data()), sizeof(bytes))));
}

using Form = QList<QPair<QString, QString>>;
using FormField = QPair<QString, QString>;

QByteArray encodeForm(const Form &fields)
{
    QByteArray result;
    for (const auto &[key, value] : fields) {
        if (!result.isEmpty())
            result += '&';
        result += QUrl::toPercentEncoding(key) + '=' + QUrl::toPercentEncoding(value);
    }
    return result;
}

QNetworkRequest requestFor(const QString &endpoint)
{
    QNetworkRequest request { QUrl(endpoint) };
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(15000);
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    return request;
}

QNetworkReply *postForm(QNetworkAccessManager *network, const QString &endpoint, const Form &fields)
{
    auto request = requestFor(endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    return network->post(request, encodeForm(fields));
}

int statusCode(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

bool successful(QNetworkReply *reply)
{
    return statusCode(reply) == 200 && reply->error() == QNetworkReply::NoError;
}

QJsonObject jsonBody(QNetworkReply *reply)
{
    constexpr qsizetype ceiling = 1024 * 1024;
    const auto bytes = reply->read(ceiling + 1);
    return bytes.size() > ceiling ? QJsonObject() : QJsonDocument::fromJson(bytes).object();
}

void replyToBrowser(QTcpSocket *socket, bool success, const QString &message)
{
    static const QByteArray style = R"css(
html{color-scheme:light;--canvas:#f7faf4;--panel:#fffefa;--text:#103d33;--muted:#4d6358;
--border:#dce8dc;--badge:#edf8e7;--accent:#20834a;--shadow:#25443318;--error:#a53f42;}
html.dark{color-scheme:dark;--canvas:#080f0b;--panel:#101e15;--text:#f0f6de;--muted:#b7c8ac;
--border:#293f33;--badge:#213a2b;--accent:#aaf36f;--shadow:#02060475;--error:#ff9b94;}
*{box-sizing:border-box}body{min-height:100vh;margin:0;padding:24px;display:grid;place-items:center;
background:radial-gradient(ellipse at 50% 12%,var(--badge),transparent 66%),var(--canvas);
color:var(--text);font:16px/1.6 system-ui,sans-serif}
main{width:min(100%,32rem);background:var(--panel);border:1px solid var(--border);border-radius:22px;
padding:clamp(24px,6vw,44px);text-align:center;box-shadow:0 16px 54px var(--shadow)}
img{display:block;width:164px;max-width:100%;height:auto;margin:0 auto 18px}
.status{display:grid;place-items:center;width:48px;height:48px;margin:auto;border-radius:16px;
font-size:25px;font-weight:700;background:var(--badge);color:var(--accent)}.error .status{color:var(--error)}
h1{font-size:clamp(1.35rem,4vw,1.7rem);line-height:1.35;margin:16px 0 8px}p{color:var(--muted);margin:0}
)css";
    static const QByteArray script = "history.replaceState(null, '', '/auth/complete');";
    const bool dark = QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    const bool rtl = QGuiApplication::layoutDirection() == Qt::RightToLeft;
    QFile logo(dark ? QStringLiteral(":/openit/logo-dark.svg") : QStringLiteral(":/openit/logo.svg"));
    const QByteArray mark = logo.open(QIODevice::ReadOnly) ? "<img alt=\"Openit\" src=\"data:image/svg+xml;base64,"
        + logo.readAll().toBase64() + "\">" : QByteArray();
    const QString title = success ? QCoreApplication::translate("ChatGptAuth", "Return to Openit")
                                  : QCoreApplication::translate("ChatGptAuth", "Sign-in could not continue");
    const QByteArray body = QByteArray("<!doctype html><html ") + (rtl ? "lang=fa dir=rtl" : "lang=en dir=ltr")
        + (dark ? " class=dark" : "") + "><head><meta charset=utf-8><meta name=viewport "
        "content=\"width=device-width, initial-scale=1\"><title>Openit</title><style>" + style
        + "</style><script>" + script + "</script></head><body><main" + (success ? "" : " class=error") + ">"
        + mark + "<div class=status aria-hidden=true>" + (success ? "&#10003;" : "!") + "</div><h1>"
        + title.toHtmlEscaped().toUtf8() + "</h1><p>" + message.toHtmlEscaped().toUtf8() + "</p></main></body></html>";
    const auto hash = [](const QByteArray &content) { return QCryptographicHash::hash(content, QCryptographicHash::Sha256).toBase64(); };
    socket->write((success ? QByteArray("HTTP/1.1 200 OK\r\n") : QByteArray("HTTP/1.1 400 Bad Request\r\n")) +
        "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
        "X-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'none'; frame-ancestors 'none'; "
        "base-uri 'none'; img-src data:; style-src 'sha256-" + hash(style) + "'; script-src 'sha256-"
        + hash(script) + "'\r\nConnection: close\r\n"
        "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    socket->disconnectFromHost();
}

bool issuedClientId(const QString &id)
{
    static const QRegularExpression format(QStringLiteral("\\A[A-Za-z0-9._~-]{1,256}\\z"));
    return id != dynamicClient && format.match(id).hasMatch();
}

bool planPermission(const QString &granted)
{
    const auto values = granted.split(u' ', Qt::SkipEmptyParts);
    return values.contains(QStringLiteral("chatgpt.tokens.use.direct")) &&
           values.contains(QStringLiteral("resource.invoke"));
}

QByteArray credential(const QJsonValue &value)
{
    const auto bytes = value.toString().toUtf8();
    if (bytes.size() > 64 * 1024 || std::any_of(bytes.cbegin(), bytes.cend(), [](unsigned char byte) {
            return byte <= 0x20 || byte >= 0x7f;
        }))
        return {};
    return bytes;
}

qint64 timestamp(const QJsonValue &value)
{
    if (value.isDouble())
        return value.toInteger();
    bool numeric = false;
    const auto seconds = value.toString().toLongLong(&numeric);
    if (numeric)
        return seconds;
    const auto date = QDateTime::fromString(value.toString(), Qt::ISODate);
    return date.isValid() ? date.toSecsSinceEpoch() : 0;
}

bool verifySignature(const QByteArray &modulus, const QByteArray &exponent, QByteArray signature,
                     const QByteArray &signedData)
{
    if (modulus.size() < 256 || modulus.size() > 1024 || signature.size() != modulus.size() ||
        exponent.isEmpty() || exponent.size() > 8)
        return false;
#ifdef Q_OS_WIN
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_RSA_ALGORITHM, nullptr, 0) != 0)
        return false;
    const BCRYPT_RSAKEY_BLOB header { BCRYPT_RSAPUBLIC_MAGIC, static_cast<ULONG>(modulus.size() * 8),
                                    static_cast<ULONG>(exponent.size()), static_cast<ULONG>(modulus.size()), 0, 0 };
    QByteArray blob(reinterpret_cast<const char *>(&header), sizeof(header));
    blob += exponent + modulus;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool verified = false;
    if (BCryptImportKeyPair(algorithm, nullptr, BCRYPT_RSAPUBLIC_BLOB, &key,
                           reinterpret_cast<PUCHAR>(blob.data()), static_cast<ULONG>(blob.size()), 0) == 0) {
        auto hash = QCryptographicHash::hash(signedData, QCryptographicHash::Sha256);
        BCRYPT_PKCS1_PADDING_INFO padding { BCRYPT_SHA256_ALGORITHM };
        verified = BCryptVerifySignature(key, &padding, reinterpret_cast<PUCHAR>(hash.data()),
                                        static_cast<ULONG>(hash.size()), reinterpret_cast<PUCHAR>(signature.data()),
                                        static_cast<ULONG>(signature.size()), BCRYPT_PAD_PKCS1) == 0;
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return verified;
#else
    const auto number = [](const QByteArray &bytes) {
        return std::unique_ptr<BIGNUM, decltype(&BN_free)>(
            BN_bin2bn(reinterpret_cast<const unsigned char *>(bytes.constData()), static_cast<int>(bytes.size()),
                      nullptr), BN_free);
    };
    const auto n = number(modulus);
    const auto e = number(exponent);
    const std::unique_ptr<OSSL_PARAM_BLD, decltype(&OSSL_PARAM_BLD_free)> builder(OSSL_PARAM_BLD_new(),
                                                                                OSSL_PARAM_BLD_free);
    if (!n || !e || !builder || !OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_N, n.get()) ||
        !OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_E, e.get()))
        return false;
    const std::unique_ptr<OSSL_PARAM, decltype(&OSSL_PARAM_free)> params(OSSL_PARAM_BLD_to_param(builder.get()),
                                                                       OSSL_PARAM_free);
    const std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> import(EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr),
                                                                           EVP_PKEY_CTX_free);
    EVP_PKEY *rawKey = nullptr;
    if (!params || !import || EVP_PKEY_fromdata_init(import.get()) != 1 ||
        EVP_PKEY_fromdata(import.get(), &rawKey, EVP_PKEY_PUBLIC_KEY, params.get()) != 1)
        return false;
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(rawKey, EVP_PKEY_free);
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    return context && EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) == 1 &&
           EVP_DigestVerify(context.get(), reinterpret_cast<const unsigned char *>(signature.constData()),
                            static_cast<size_t>(signature.size()), reinterpret_cast<const unsigned char *>(signedData.constData()),
                            static_cast<size_t>(signedData.size())) == 1;
#endif
}

QJsonObject verifiedIdentity(const QByteArray &token, const QJsonArray &keys, const QString &audience,
                             const QString &nonce)
{
    const auto parts = token.split('.');
    if (parts.size() != 3)
        return {};
    const auto header = QJsonDocument::fromJson(decodeBase64Url(parts[0])).object();
    const QString keyId = header.value("kid").toString();
    if (header.value("alg").toString() != QStringLiteral("RS256") || keyId.isEmpty() || header.contains("crit"))
        return {};
    const auto signature = decodeBase64Url(parts[2]);
    const QByteArray signedData = parts[0] + '.' + parts[1];
    bool verified = false;
    for (const auto &entry : keys) {
        const auto key = entry.toObject();
        if (key.value("kid").toString() != keyId || key.value("kty").toString() != QStringLiteral("RSA") ||
            (key.contains("alg") && key.value("alg").toString() != QStringLiteral("RS256")) ||
            (key.contains("use") && key.value("use").toString() != QStringLiteral("sig")))
            continue;
        verified = verifySignature(decodeBase64Url(key.value("n").toString().toLatin1()),
                                   decodeBase64Url(key.value("e").toString().toLatin1()), signature, signedData);
        if (verified)
            break;
    }
    if (!verified)
        return {};
    const auto identity = QJsonDocument::fromJson(decodeBase64Url(parts[1])).object();
    const auto aud = identity.value("aud");
    const auto audArray = aud.toArray();
    const bool validAudience = aud.toString() == audience ||
        (audArray.contains(audience) && (audArray.size() == 1 || identity.value("azp").toString() == audience));
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (!validAudience || (identity.contains("azp") && identity.value("azp").toString() != audience) ||
        identity.value("iss").toString() != issuer ||
        identity.value("nonce").toString() != nonce || identity.value("sub").toString().isEmpty() ||
        identity.value("exp").toInteger() <= now || identity.value("nbf").toInteger() > now + 60)
        return {};
    return identity;
}

#ifdef Q_OS_WIN
QByteArray protectCredentials(QByteArray bytes, bool encrypt)
{
    DATA_BLOB input { static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE *>(bytes.data()) };
    DATA_BLOB output {};
    const auto ok = encrypt
        ? CryptProtectData(&input, L"Openit ChatGPT credentials", nullptr, nullptr, nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN, &output)
        : CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (encrypt)
        SecureZeroMemory(input.pbData, input.cbData);
    if (!ok)
        return {};
    const QByteArray result(reinterpret_cast<const char *>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return result;
}
#endif
}

ChatGptAuth::ChatGptAuth(QSettings &settings, QObject *parent)
    : QObject(parent), settings(settings), network(new QNetworkAccessManager(this)), callback(new QTcpServer(this)),
      authorizationTimeout(new QTimer(this))
{
    host = settings.value("chatgpt/hostId").toString();
    if (!host.startsWith(QStringLiteral("urn:uuid:")) || QUuid::fromString(host.mid(9)).isNull()) {
        host = QStringLiteral("urn:uuid:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue("chatgpt/hostId", host);
        settings.sync();
    }
    loadRegistrations();
    loadCredentials();
    callback->setMaxPendingConnections(8);
    connect(callback, &QTcpServer::newConnection, this, &ChatGptAuth::acceptConnections);
    authorizationTimeout->setSingleShot(true);
    connect(authorizationTimeout, &QTimer::timeout, this, [this] {
        finishAuthorization(tr("ChatGPT sign-in took too long. Please try again."));
    });
}

bool ChatGptAuth::isSignedIn() const
{
    const auto session = sessions.constFind(active);
    return session != sessions.cend() && (!session->refresh.isEmpty() ||
           (!session->access.isEmpty() && session->expiresAt > QDateTime::currentSecsSinceEpoch()));
}

bool ChatGptAuth::isSigningIn() const
{
    return pending.has_value();
}

QString ChatGptAuth::accountLabel() const
{
    return savedAccountLabel(active);
}

QByteArray ChatGptAuth::accessToken() const
{
    const auto session = sessions.constFind(active);
    if (session == sessions.cend())
        return {};
    const auto now = QDateTime::currentSecsSinceEpoch();
    const bool canRefreshSoon = !session->refresh.isEmpty() && session->refreshAfter <= now;
    return session->expiresAt > now + (canRefreshSoon ? 30 : 0) ? session->access : QByteArray();
}

QStringList ChatGptAuth::savedAccounts() const
{
    auto ids = registrations.keys();
    std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
        return QString::localeAwareCompare(savedAccountLabel(a), savedAccountLabel(b)) < 0;
    });
    return ids;
}

QString ChatGptAuth::savedAccountLabel(const QString &id) const
{
    return registrations.value(id).label;
}

void ChatGptAuth::signIn()
{
    startAuthorization(dynamicClient);
}

void ChatGptAuth::signInTo(const QString &registrationId)
{
    if (pending || !registrations.contains(registrationId))
        return;
    const auto session = sessions.constFind(registrationId);
    if (session != sessions.cend() && (!session->refresh.isEmpty() ||
        (!session->access.isEmpty() && session->expiresAt > QDateTime::currentSecsSinceEpoch()))) {
        active = registrationId;
        saveCredentials();
        emit stateChanged();
        return;
    }
    startAuthorization(registrationId);
}

void ChatGptAuth::startAuthorization(const QString &client, bool retried)
{
    if (pending)
        return;
    if (!callback->listen(QHostAddress::LocalHost, 0)) {
        emit errorOccurred(tr("Openit could not receive the local ChatGPT sign-in callback."));
        return;
    }
    const QString redirect = QStringLiteral("http://127.0.0.1:%1%2").arg(callback->serverPort()).arg(callbackPath);
    pending.emplace(Authorization { ++authorizationSerial, client, randomValue(), randomValue(), randomValue(),
                                    redirect, retried });
    const auto challenge = QCryptographicHash::hash(pending->verifier.toLatin1(), QCryptographicHash::Sha256);
    Form fields {
        { "client_id", client }, { "ext_agent_host_id", host }, { "response_type", "code" },
        { "redirect_uri", pending->redirect }, { "scope", scopes }, { "resource", resource },
        { "state", pending->state }, { "nonce", pending->nonce }, { "code_challenge_method", "S256" },
        { "code_challenge", QString::fromLatin1(base64Url(challenge)) }
    };
    if (client == dynamicClient) {
        fields.append(FormField { "agent_name_hint", "Openit" });
    } else {
        const auto stored = registrations.value(client);
        if (stored.needsConsent)
            fields.append(FormField { "prompt", "consent" });
        if (!stored.email.isEmpty())
            fields.append(FormField { "login_hint", stored.email });
        const auto identity = sessions.value(client).identity;
        if (!identity.isEmpty())
            fields.append(FormField { "id_token_hint", QString::fromLatin1(identity) });
    }
    authorizationTimeout->start(5 * 60 * 1000);
    emit stateChanged();
    if (!QDesktopServices::openUrl(QUrl::fromEncoded(authorizationEndpoint.toLatin1() + '?' + encodeForm(fields))))
        finishAuthorization(tr("Openit could not open your browser for ChatGPT sign-in."));
}

void ChatGptAuth::acceptConnections()
{
    while (auto *socket = callback->nextPendingConnection()) {
        socket->setReadBufferSize(callbackLimit + 1);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(10000, socket, &QTcpSocket::abort);
        if (!pending) {
            socket->disconnectFromHost();
            continue;
        }
        const auto serial = pending->serial;
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, serial] { receiveCallback(socket, serial); });
        if (socket->bytesAvailable())
            receiveCallback(socket, serial);
    }
}

void ChatGptAuth::receiveCallback(QTcpSocket *socket, quint64 serial)
{
    const auto request = socket->peek(callbackLimit + 1);
    if (request.size() <= callbackLimit && !request.contains("\r\n\r\n"))
        return;
    socket->readAll();
    const auto line = request.first(qMax<qsizetype>(0, request.indexOf('\r'))).split(' ');
    if (request.size() > callbackLimit || line.size() != 3 || line[0] != "GET" || !line[2].startsWith("HTTP/1.") ||
        !line[1].startsWith('/') || !callback->isListening() || !pending || pending->serial != serial) {
        replyToBrowser(socket, false, tr("This ChatGPT sign-in request is invalid or has expired."));
        return;
    }
    const auto url = QUrl::fromEncoded("http://127.0.0.1" + line[1], QUrl::StrictMode);
    const QUrlQuery query(url);
    const auto result = [&query](const QString &field) {
        const auto values = query.allQueryItemValues(field, QUrl::FullyDecoded);
        return values.size() == 1 ? values.first() : QString();
    };
    if (!url.isValid() || url.path() != callbackPath || url.hasFragment() || result("state") != pending->state) {
        replyToBrowser(socket, false, tr("This ChatGPT sign-in request is invalid or has expired."));
        return;
    }
    if (query.hasQueryItem("error")) {
        replyToBrowser(socket, false, tr("ChatGPT did not authorize Openit. You can close this tab."));
        finishAuthorization(tr("ChatGPT did not authorize Openit to use your plan."));
        return;
    }
    const auto issued = result("client_id");
    const auto code = result("code");
    const bool validClient = pending->client == dynamicClient ? issuedClientId(issued) :
                             (!query.hasQueryItem("client_id") || issued == pending->client);
    if (code.isEmpty() || code.size() > 4096 || !validClient) {
        replyToBrowser(socket, false, tr("ChatGPT sent an incomplete sign-in response. You can close this tab."));
        finishAuthorization(tr("ChatGPT sent an incomplete sign-in response."));
        return;
    }
    if (pending->client == dynamicClient)
        pending->client = issued;
    callback->close();
    replyToBrowser(socket, true, tr("Return to Openit to finish connecting your ChatGPT account."));
    exchangeCode(code);
}

void ChatGptAuth::exchangeCode(const QString &code)
{
    const auto serial = pending->serial;
    auto *reply = postForm(network, tokenEndpoint,
        { { "grant_type", "authorization_code" }, { "client_id", pending->client }, { "code", code },
          { "code_verifier", pending->verifier }, { "redirect_uri", pending->redirect }, { "resource", resource } });
    connect(reply, &QNetworkReply::finished, this, [this, reply, serial] {
        reply->deleteLater();
        if (!pending || pending->serial != serial)
            return;
        if (successful(reply)) {
            validateIdentity(jsonBody(reply));
            return;
        }
        if (jsonBody(reply).value("error").toString() == QStringLiteral("invalid_grant") && !pending->retried) {
            const auto client = pending->client;
            finishAuthorization();
            startAuthorization(client, true);
            return;
        }
        const auto status = statusCode(reply);
        finishAuthorization(status == 403 ? tr("This ChatGPT account or region could not authorize plan usage.") :
                                            tr("Openit could not exchange the ChatGPT sign-in response."));
    });
}

void ChatGptAuth::validateIdentity(const QJsonObject &tokenResponse)
{
    const auto credentials = readTokens(tokenResponse, {});
    if (credentials.identity.isEmpty()) {
        finishAuthorization(tr("ChatGPT did not return a verifiable account identity."));
        return;
    }
    const auto attempt = *pending;
    auto *reply = network->get(requestFor(jwksEndpoint));
    connect(reply, &QNetworkReply::finished, this, [this, reply, attempt, credentials] {
        reply->deleteLater();
        if (!pending || pending->serial != attempt.serial)
            return;
        if (!successful(reply)) {
            finishAuthorization(tr("Openit could not retrieve the OpenAI sign-in verification keys."));
            return;
        }
        const auto identity = verifiedIdentity(credentials.identity, jsonBody(reply).value("keys").toArray(),
                                               attempt.client, attempt.nonce);
        if (identity.isEmpty()) {
            finishAuthorization(tr("Openit could not verify the ChatGPT account identity."));
            return;
        }
        finishSignIn(identity, credentials);
    });
}

void ChatGptAuth::finishSignIn(const QJsonObject &identity, Credentials credentials)
{
    const auto client = pending->client;
    const auto subject = identity.value("sub").toString();
    const auto existing = registrations.constFind(client);
    if (existing != registrations.cend() && existing->subject != subject) {
        finishAuthorization(tr("ChatGPT returned a different account. Choose the original saved account or add a new one."));
        return;
    }
    const auto email = identity.value("email").toString().left(256);
    auto name = email.isEmpty() ? identity.value("name").toString().left(128) : email;
    if (name.isEmpty())
        name = tr("ChatGPT account");
    const bool hasPlanPermission = planPermission(credentials.scope);
    registrations.insert(client, { subject, email, tr("%1 (%2)").arg(name, client.right(6)), !hasPlanPermission });
    saveRegistrations();
    if (!hasPlanPermission || credentials.access.isEmpty() ||
        credentials.expiresAt <= QDateTime::currentSecsSinceEpoch()) {
        finishAuthorization(tr("This ChatGPT sign-in did not grant permission to use your Plus or Pro plan."));
        return;
    }
    sessions.insert(client, std::move(credentials));
    active = client;
    saveCredentials();
    finishAuthorization();
}

void ChatGptAuth::finishAuthorization(const QString &error)
{
    if (!pending)
        return;
    callback->close();
    authorizationTimeout->stop();
    pending.reset();
    emit stateChanged();
    if (!error.isEmpty())
        emit errorOccurred(error);
}

void ChatGptAuth::cancelSignIn()
{
    finishAuthorization();
}

ChatGptAuth::Credentials ChatGptAuth::readTokens(const QJsonObject &response, const Credentials &previous)
{
    Credentials result;
    result.identity = previous.identity.isEmpty() ? credential(response.value("id_token")) : previous.identity;
    result.scope = response.value("scope").toString(previous.scope);
    result.refresh = credential(response.value("refresh_token"));
    const qint64 lifetime = response.value("expires_in").toInteger();
    if (response.value("token_type").toString().compare(QStringLiteral("Bearer"), Qt::CaseInsensitive) == 0 &&
        lifetime > 0 && lifetime <= 86400) {
        result.access = credential(response.value("access_token"));
        result.expiresAt = QDateTime::currentSecsSinceEpoch() + lifetime;
        result.refreshAfter = qMin(timestamp(response.value("earliest_refresh_at")), result.expiresAt);
    }
    return result;
}

void ChatGptAuth::refresh()
{
    if (!refreshingClient.isEmpty())
        return;
    const auto client = active;
    const auto previous = sessions.value(client);
    if (previous.refresh.isEmpty() || previous.refreshAfter > QDateTime::currentSecsSinceEpoch()) {
        emit errorOccurred(tr("Openit could not renew this ChatGPT session. Reconnect the account to continue."));
        emit refreshed(false);
        return;
    }
    refreshingClient = client;
    auto *reply = postForm(network, tokenEndpoint,
        { { "grant_type", "refresh_token" }, { "client_id", client },
          { "refresh_token", QString::fromLatin1(previous.refresh) }, { "resource", resource } });
    connect(reply, &QNetworkReply::finished, this, [this, reply, client, previous] {
        reply->deleteLater();
        refreshingClient.clear();
        const auto body = jsonBody(reply);
        const auto renewed = readTokens(body, previous);
        if (deferredRevocation == client) {
            deferredRevocation.clear();
            const auto token = successful(reply) && !renewed.refresh.isEmpty() ? renewed.refresh : previous.refresh;
            revoke(client, token);
            emit refreshed(false);
            return;
        }
        if (successful(reply) && !renewed.access.isEmpty() && !renewed.refresh.isEmpty() && planPermission(renewed.scope)) {
            sessions.insert(client, renewed);
            saveCredentials();
            emit refreshed(active == client);
            return;
        }
        const QString error = body.value("error").toString(body.value("error").toObject().value("code").toString());
        static const QStringList unusable { "invalid_grant", "invalid_refresh_token", "token_expired",
            "refresh_token_expired", "refresh_token_invalidated", "refresh_token_reused", "invalid_client" };
        if (successful(reply) || unusable.contains(error)) {
            sessions.remove(client);
            if (active == client)
                active.clear();
            saveCredentials();
            emit stateChanged();
            emit errorOccurred(tr("Your ChatGPT session ended. Sign in again to continue."));
        } else {
            emit errorOccurred(tr("Openit could not renew your ChatGPT session. Try again in a moment."));
        }
        emit refreshed(false);
    });
}

void ChatGptAuth::signOut()
{
    cancelSignIn();
    if (active.isEmpty())
        return;
    const auto client = std::exchange(active, QString());
    const auto credentials = sessions.take(client);
    saveCredentials();
    emit stateChanged();
    if (refreshingClient == client) {
        deferredRevocation = client;
    } else if (!credentials.refresh.isEmpty()) {
        revoke(client, credentials.refresh);
    }
}

void ChatGptAuth::revoke(const QString &client, const QByteArray &token, int attempts)
{
    auto *reply = postForm(network, revocationEndpoint,
        { { "token", QString::fromLatin1(token) }, { "token_type_hint", "refresh_token" }, { "client_id", client } });
    connect(reply, &QNetworkReply::finished, this, [this, reply, client, token, attempts] {
        reply->deleteLater();
        if (successful(reply))
            return;
        const int status = statusCode(reply);
        if ((status == 0 || status >= 500) && attempts < 2) {
            QTimer::singleShot(1000 * (attempts + 1), this, [this, client, token, attempts] {
                revoke(client, token, attempts + 1);
            });
            return;
        }
        emit errorOccurred(tr("You signed out in Openit. To verify disconnection, check ChatGPT Settings."));
    });
}

void ChatGptAuth::loadRegistrations()
{
    const auto saved = QJsonDocument::fromJson(settings.value("chatgpt/registrations").toByteArray()).object();
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        const auto account = it.value().toObject();
        const auto subject = account.value("subject").toString();
        const auto label = account.value("label").toString();
        if (issuedClientId(it.key()) && !subject.isEmpty() && !label.isEmpty())
            registrations.insert(it.key(), { subject, account.value("email").toString(), label,
                                             account.value("needsConsent").toBool() });
    }
}

void ChatGptAuth::saveRegistrations()
{
    QJsonObject saved;
    for (auto it = registrations.cbegin(); it != registrations.cend(); ++it) {
        saved.insert(it.key(), QJsonObject { { "subject", it->subject }, { "email", it->email },
                                             { "label", it->label }, { "needsConsent", it->needsConsent } });
    }
    settings.setValue("chatgpt/registrations", QJsonDocument(saved).toJson(QJsonDocument::Compact));
}

void ChatGptAuth::loadCredentials()
{
#ifdef Q_OS_WIN
    const auto encrypted = settings.value("chatgpt/secureSessions").toByteArray();
    if (encrypted.isEmpty())
        return;
    auto plaintext = protectCredentials(encrypted, false);
    const auto data = QJsonDocument::fromJson(plaintext).object();
    if (!plaintext.isEmpty())
        SecureZeroMemory(plaintext.data(), static_cast<SIZE_T>(plaintext.size()));
    if (data.value("host").toString() != host)
        return;
    const auto saved = data.value("sessions").toObject();
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        const auto row = it.value().toObject();
        const auto registration = registrations.constFind(it.key());
        const auto scope = row.value("scope").toString();
        if (registration == registrations.cend() || row.value("subject").toString() != registration->subject ||
            !planPermission(scope))
            continue;
        sessions.insert(it.key(), { credential(row.value("access")), credential(row.value("refresh")),
                                    credential(row.value("identity")), scope, row.value("expiresAt").toInteger(),
                                    row.value("refreshAfter").toInteger() });
    }
    const auto previouslyActive = data.value("active").toString();
    if (sessions.contains(previouslyActive))
        active = previouslyActive;
#endif
}

void ChatGptAuth::saveCredentials()
{
#ifdef Q_OS_WIN
    if (sessions.isEmpty()) {
        settings.remove("chatgpt/secureSessions");
        return;
    }
    QJsonObject saved;
    for (auto it = sessions.cbegin(); it != sessions.cend(); ++it) {
        saved.insert(it.key(), QJsonObject { { "subject", registrations.value(it.key()).subject },
            { "access", QString::fromLatin1(it->access) }, { "refresh", QString::fromLatin1(it->refresh) },
            { "identity", QString::fromLatin1(it->identity) }, { "scope", it->scope },
            { "expiresAt", it->expiresAt }, { "refreshAfter", it->refreshAfter } });
    }
    const QJsonObject data { { "host", host }, { "active", active }, { "sessions", saved } };
    const auto protectedData = protectCredentials(QJsonDocument(data).toJson(QJsonDocument::Compact), true);
    if (protectedData.isEmpty()) {
        settings.remove("chatgpt/secureSessions");
    } else {
        settings.setValue("chatgpt/secureSessions", protectedData);
    }
#endif
}
