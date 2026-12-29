#pragma once
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <functional>
#include <memory>
class HostedAccount;
struct ChatRequest {
    QJsonObject hostedBody;
    QString endpoint, model;
    QJsonArray messages;
    bool streamResponse = true, requireJsonResponse = false, noKeyRequired = false;
    int maxTokens = 1600, timeoutMs = 60000;
    qint64 responseLimitBytes = 8 * 1024 * 1024;
};
// Tracks in-flight replies so resetting connections retires a busy manager instead of aborting sibling requests.
class ManagedNetwork : public QNetworkAccessManager {
public:
    explicit ManagedNetwork(QObject *parent) : QNetworkAccessManager(parent) {}
    ~ManagedNetwork() override { state->retired = false; }
    QNetworkReply *track(QNetworkReply *reply) {
        ++state->inFlight;
        QObject::connect(reply, &QObject::destroyed, this,
                         [state = state, self = QPointer<ManagedNetwork>(this)] {
                             if (--state->inFlight == 0 && state->retired && self)
                                 self->deleteLater();
                         });
        return reply;
    }
    bool idle() const { return state->inFlight == 0; }
    void retire() { state->retired = true; }

private:
    struct State {
        int inFlight = 0;
        bool retired = false;
    };
    std::shared_ptr<State> state = std::make_shared<State>();
};
// Feature code supplies messages; this client owns provider wire options and private authentication.
class AiClient {
public:
    using CredentialReader = std::function<QByteArray(const QString &)>;
    explicit AiClient(CredentialReader credentialReader);
    QNetworkReply *post(const ChatRequest &request, const CredentialReader &credentialOverride = {});
    void resetConnections();
    void setHostedAccount(HostedAccount *account) { hosted = account; }
    bool usesHostedAccount() const;
    static bool allowedEndpoint(const QUrl &url);

private:
    HostedAccount *hosted = nullptr;
    CredentialReader readCredential;
    QObject networkOwner;
    ManagedNetwork *activeNetwork = nullptr;
};
