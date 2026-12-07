#include "credentials.h"
#include <qtkeychain/keychain.h>
#include <QUrl>

namespace {
QString accessError(QKeychain::Error error) {
    switch (error) {
    case QKeychain::EntryNotFound:
        return "No saved Neden credential exists for this endpoint/account.";
    case QKeychain::AccessDenied:
    case QKeychain::AccessDeniedByUser:
        return "Credential access was cancelled or denied. No request was sent.";
    case QKeychain::NoBackendAvailable:
    case QKeychain::NotImplemented:
        return "A system credential store is unavailable. Nothing was saved to preferences.";
    default:
        return "The system credential store could not complete the operation. Please try again.";
    }
}
}
QString CredentialStore::serviceName(const QString &endpoint) {
    // Retain the IINA namespace and account names: existing keys need no migration.
    return "io.github.hanifcarroll.iina-language-learning - api:" + endpoint;
}
QString CredentialStore::nedenServiceName(const QString &endpoint, bool alternate) {
    const auto host = QUrl(endpoint).host();
    QString provider = host;
    if (host == "api.deepseek.com") provider = "DeepSeek";
    else if (host == "api.openai.com") provider = "OpenAI";
    else if (host == "openrouter.ai") provider = "OpenRouter";
    return "Neden – " + provider + " API key (" + endpoint + ")" +
        (alternate ? QString(" (alternate)") : QString());
}
bool CredentialStore::hasNedenKey(const QString &endpoint, bool alternate) const {
    const auto service = nedenServiceName(endpoint, alternate);
    if (authorizedNedenKeys.contains(service)) return true;
    auto secret = readCredentialWithoutInteraction(service, "api-key");
    const auto present = validSecret(secret, "api-key");
    secret.fill(0);
    return present;
}
bool CredentialStore::validSecret(const QByteArray &secret, const QString &account) {
    return !secret.isEmpty() && secret.size() <= (account == "login" ? 8192 : 512)
        && !secret.contains('\r') && !secret.contains('\n');
}
QByteArray CredentialStore::read(const QString &endpoint, bool alternate) {
    const auto service = nedenServiceName(endpoint, alternate);
    if (authorizedNedenKeys.contains(service))
        return authorizedNedenKeys.value(service);
    auto key = readCredentialWithoutInteraction(service, "api-key");
    if (validSecret(key, "api-key")) {
        authorizedNedenKeys.insert(service, key);
        return key;
    }
    key.fill(0);
    return readShared(endpoint);
}
QByteArray CredentialStore::readShared(const QString &endpoint) {
    if (authorizedKeys.contains(endpoint))
        return authorizedKeys.value(endpoint);
    auto key = readCredentialWithoutInteraction(serviceName(endpoint), "api-key");
    if (validSecret(key, "api-key")) {
        authorizedKeys.insert(endpoint, key);
        return key;
    }
    key.fill(0);
    return {};
}
QByteArray CredentialStore::subtitleLogin() const {
    return authorizedKeys.value("opensubtitles-login");
}
void CredentialStore::authorize(const QString &endpoint, Completion completed, bool alternate,
                                bool sharedOnly) {
    if (operationPending) {
        completed("Finish the current credential operation first.");
        return;
    }
    operationPending = true;
    const QStringList accounts = endpoint == "https://api.opensubtitles.com/api/v1"
        ? QStringList{"api-key", "login"} : QStringList{"api-key"};
    readAccounts(endpoint, accounts, 0, {}, std::move(completed), alternate, sharedOnly);
}
void CredentialStore::readAccounts(const QString &endpoint, const QStringList &accounts, int index,
                                  QHash<QString, QByteArray> values, Completion completed, bool alternate, bool legacy) {
    if (index == accounts.size()) {
        // Publish only a complete successful authorization, including subtitle login.
        for (auto entry = values.cbegin(); entry != values.cend(); ++entry)
            authorizedKeys.insert(entry.key() == "login" ? "opensubtitles-login" : endpoint, entry.value());
        operationPending = false;
        completed("Connected. The saved credentials are available for this app session.");
        return;
    }
    const bool canUseNedenStore = !legacy && accounts.size() == 1 && accounts.at(index) == "api-key";
    const auto service = canUseNedenStore ? nedenServiceName(endpoint, alternate) : serviceName(endpoint);
    auto *job = new QKeychain::ReadPasswordJob(service, this);
    job->setKey(accounts.at(index));
    job->setInsecureFallback(false);
    connect(job, &QKeychain::Job::finished, this,
        [this, job, endpoint, accounts, index, service, alternate, canUseNedenStore,
         values = std::move(values), completed = std::move(completed)]() mutable {
            if (canUseNedenStore && job->error() == QKeychain::EntryNotFound) {
                readAccounts(endpoint, accounts, index, std::move(values), std::move(completed), alternate, true);
                return;
            }
            auto key = job->binaryData();
            if (job->error() != QKeychain::NoError || !validSecret(key, accounts.at(index))) {
                key.fill(0);
                operationPending = false;
                completed(job->error() == QKeychain::NoError ? "The saved credential has an invalid format." : accessError(job->error()));
                return;
            }
            if (canUseNedenStore)
                authorizedNedenKeys.insert(service, key);
            else
                values.insert(accounts.at(index), key);
            key.fill(0);
            readAccounts(endpoint, accounts, index + 1, std::move(values), std::move(completed), alternate);
        });
    job->start();
}
void CredentialStore::save(const QString &endpoint, QByteArray key, Completion completed) {
    saveKey(endpoint, serviceName(endpoint), std::move(key), std::move(completed));
}
void CredentialStore::saveNedenKey(const QString &endpoint, bool alternate, QByteArray key, Completion completed) {
    saveKey(endpoint, nedenServiceName(endpoint, alternate), std::move(key), std::move(completed));
}
void CredentialStore::removeNedenKey(const QString &endpoint, bool alternate, Completion completed) {
    if (operationPending) {
        completed("Finish the current credential operation first.");
        return;
    }
    operationPending = true;
    const auto activeService = nedenServiceName(endpoint, alternate);
    removeKey(nedenServiceName(endpoint, !alternate),
        [this, activeService, completed = std::move(completed)](bool removed, const QString &message) {
            if (!removed) {
                operationPending = false;
                completed(message);
                return;
            }
            removeKey(activeService, [this, completed](bool activeRemoved, const QString &activeMessage) {
                operationPending = false;
                completed(activeRemoved ? "Removed the saved Neden key. A shared key may still be available."
                                        : activeMessage);
            });
        });
}
void CredentialStore::removeKey(const QString &service, std::function<void(bool, QString)> completed) {
    auto *job = new QKeychain::DeletePasswordJob(service, this);
    job->setKey("api-key");
    job->setInsecureFallback(false);
    connect(job, &QKeychain::Job::finished, this, [this, job, service, completed = std::move(completed)] {
        if (job->error() != QKeychain::NoError && job->error() != QKeychain::EntryNotFound) {
            completed(false, accessError(job->error()));
            return;
        }
        auto secret = authorizedNedenKeys.take(service);
        secret.fill(0);
        completed(true, {});
    });
    job->start();
}
void CredentialStore::saveKey(const QString &endpoint, const QString &service, QByteArray key, Completion completed) {
    if (!validSecret(key, "api-key")) {
        key.fill(0);
        completed("Use a nonempty API key of at most 512 bytes without line breaks.");
        return;
    }
    if (operationPending) {
        key.fill(0);
        completed("Finish the current credential operation first.");
        return;
    }
    operationPending = true;
    auto *job = new QKeychain::WritePasswordJob(service, this);
    job->setKey("api-key");
    job->setInsecureFallback(false);
    job->setBinaryData(key);
    connect(job, &QKeychain::Job::finished, this,
        [this, job, endpoint, service, key, completed = std::move(completed)]() mutable {
            operationPending = false;
            if (job->error() == QKeychain::NoError) {
                if (service == serviceName(endpoint))
                    authorizedKeys.insert(endpoint, key);
                else
                    authorizedNedenKeys.insert(service, key);
            }
            key.fill(0);
            completed(job->error() == QKeychain::NoError ? "Key saved securely in the system credential store." : accessError(job->error()));
        });
    key.fill(0);
    job->start();
}
