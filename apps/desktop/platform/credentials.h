#pragma once
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <functional>

// Privileged service only: secret bytes never become QML properties or settings.
class CredentialStore : public QObject {
    Q_OBJECT
public:
    using Completion = std::function<void(QString)>;
    explicit CredentialStore(QObject *parent = nullptr) : QObject(parent) {}
    QByteArray read(const QString &endpoint);
    QByteArray subtitleLogin() const;
    void authorize(const QString &endpoint, Completion completed);
    void save(const QString &endpoint, QByteArray key, Completion completed);
    void saveNedenKey(const QString &endpoint, QByteArray key, Completion completed);
    void removeNedenKey(const QString &endpoint, Completion completed);
    bool hasNedenKey(const QString &endpoint) const;
    static QString serviceName(const QString &endpoint);
    static bool validSecret(const QByteArray &secret, const QString &account);
private:
    static QString nedenServiceName(const QString &endpoint);
    void saveKey(const QString &endpoint, const QString &service, QByteArray key, Completion completed);
    void readAccounts(const QString &endpoint, const QStringList &accounts, int index,
                      QHash<QString, QByteArray> values, Completion completed, bool legacy = false);
    QHash<QString, QByteArray> authorizedKeys;
    QSet<QString> authorizedNedenKeys;
    bool operationPending = false;
};

// macOS compatibility path: background requests may read already-approved items,
// but only an explicit Connect/Save action can invoke QtKeychain and display a prompt.
QByteArray readCredentialWithoutInteraction(const QString &service, const QString &account);
