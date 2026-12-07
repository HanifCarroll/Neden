#pragma once
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <functional>

// Privileged service only: secret bytes never become QML properties or settings.
class CredentialStore : public QObject {
    Q_OBJECT
public:
    using Completion = std::function<void(QString)>;
    explicit CredentialStore(QObject *parent = nullptr) : QObject(parent) {}
    QByteArray read(const QString &endpoint, bool alternate = false);
    QByteArray readShared(const QString &endpoint);
    QByteArray subtitleLogin() const;
    void authorize(const QString &endpoint, Completion completed, bool alternate = false,
                   bool sharedOnly = false);
    void save(const QString &endpoint, QByteArray key, Completion completed);
    void saveNedenKey(const QString &endpoint, bool alternate, QByteArray key, Completion completed);
    void removeNedenKey(const QString &endpoint, bool alternate, Completion completed);
    bool hasNedenKey(const QString &endpoint, bool alternate) const;
    static QString serviceName(const QString &endpoint);
    static bool validSecret(const QByteArray &secret, const QString &account);
private:
    static QString nedenServiceName(const QString &endpoint, bool alternate);
    void removeKey(const QString &service, std::function<void(bool, QString)> completed);
    void saveKey(const QString &endpoint, const QString &service, QByteArray key, Completion completed);
    void readAccounts(const QString &endpoint, const QStringList &accounts, int index,
                      QHash<QString, QByteArray> values, Completion completed, bool alternate,
                      bool legacy = false);
    QHash<QString, QByteArray> authorizedKeys;
    QHash<QString, QByteArray> authorizedNedenKeys;
    bool operationPending = false;
};

// macOS compatibility path: background requests may read already-approved items,
// but only an explicit Connect/Save action can invoke QtKeychain and display a prompt.
QByteArray readCredentialWithoutInteraction(const QString &service, const QString &account);
