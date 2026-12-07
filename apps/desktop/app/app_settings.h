#pragma once
#include "profile_store.h"
#include "ai_client.h"
#include <memory>
#include "language_catalog.h"
#include <QObject>
#include <QVariantMap>
#include <QVariantList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <functional>
struct ConnectionSettings {
    QString endpoint = "https://api.deepseek.com", model = "deepseek-flash",
            dictionary = "https://en.wiktionary.org/wiki/%s";
    bool automaticSubtitles = false;
};
struct LearningSettings {
    QString sourceLanguage = "Auto-detect", explanationLanguage = LanguageCatalog::systemLanguage();
    enum class WordProvider { ContextualAi, Off };
    enum class PrimaryProvider { Configured, Luna };
    WordProvider wordProvider = WordProvider::ContextualAi;
    PrimaryProvider primaryProvider = PrimaryProvider::Configured;
    bool includeSecondary = true, noKeyRequired = false, fallbackEnabled = false;
    bool lookupHistoryEnabled = false;
    QJsonObject json() const;
    static LearningSettings parse(const QVariantMap &values);
};
class AppSettings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Settings are supplied by the application")
    Q_PROPERTY(QString endpoint READ endpoint NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString dictionaryTemplate READ dictionaryTemplate NOTIFY changed)
    Q_PROPERTY(bool automaticSubtitles READ automaticSubtitles NOTIFY changed)
    Q_PROPERTY(QString sourceLanguage READ sourceLanguage NOTIFY changed)
    Q_PROPERTY(QString explanationLanguage READ explanationLanguage NOTIFY changed)
    Q_PROPERTY(QVariantList sourceLanguages READ sourceLanguages CONSTANT)
    Q_PROPERTY(QVariantList explanationLanguages READ explanationLanguages CONSTANT)
    Q_PROPERTY(QVariantList subtitleLanguages READ subtitleLanguages CONSTANT)
    Q_PROPERTY(QString sourceLanguageCode READ sourceLanguageCode NOTIFY changed)
    Q_PROPERTY(QString explanationLanguageCode READ explanationLanguageCode NOTIFY changed)
    Q_PROPERTY(QString subtitleLanguageCode READ subtitleLanguageCode NOTIFY changed)
    Q_PROPERTY(bool includeSecondary READ includeSecondary NOTIFY changed)
    Q_PROPERTY(QVariantMap learningSettings READ learningSettings NOTIFY changed)
    Q_PROPERTY(QVariantList wordProviders READ wordProviders CONSTANT)
    Q_PROPERTY(QVariantList primaryProviders READ primaryProviders CONSTANT)
    Q_PROPERTY(QVariantList credentialServices READ credentialServices CONSTANT)
    Q_PROPERTY(QString wordProvider READ wordProvider NOTIFY changed)
    Q_PROPERTY(QString primaryProvider READ primaryProvider NOTIFY changed)
    Q_PROPERTY(bool noKeyRequired READ noKeyRequired NOTIFY changed)
    Q_PROPERTY(bool fallbackEnabled READ fallbackEnabled NOTIFY changed)
    Q_PROPERTY(bool hasAiCredential READ hasAiCredential NOTIFY messageChanged)
    Q_PROPERTY(bool testingConnection READ testingConnection NOTIFY messageChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
public:
    explicit AppSettings(ProfileStore &store, QObject *parent = nullptr);
    const ConnectionSettings &connection() const { return connectionValues; }
    const LearningSettings &learning() const { return learningValues; }
    QString endpoint() const { return connectionValues.endpoint; }
    QString model() const { return connectionValues.model; }
    QString dictionaryTemplate() const { return connectionValues.dictionary; }
    bool automaticSubtitles() const { return connectionValues.automaticSubtitles; }
    QString sourceLanguage() const { return learningValues.sourceLanguage; }
    QString explanationLanguage() const { return learningValues.explanationLanguage; }
    QVariantList sourceLanguages() const { return LanguageCatalog::options(true); }
    QVariantList explanationLanguages() const { return LanguageCatalog::options(); }
    QVariantList subtitleLanguages() const { return LanguageCatalog::subtitleOptions(); }
    QString sourceLanguageCode() const { return LanguageCatalog::code(sourceLanguage()); }
    QString explanationLanguageCode() const { return LanguageCatalog::code(explanationLanguage()); }
    QString subtitleLanguageCode() const { return LanguageCatalog::subtitleCode(sourceLanguage()); }
    Q_INVOKABLE QString subtitleCodeForLanguage(const QString &language) const {
        return LanguageCatalog::subtitleCode(language);
    }
    bool includeSecondary() const { return learningValues.includeSecondary; }
    QVariantMap learningSettings() const { return learningValues.json().toVariantMap(); }
    QJsonObject learningJson() const { return learningValues.json(); }
    QString wordProvider() const { return learningValues.json().value("wordProvider").toString(); }
    QString primaryProvider() const { return learningValues.json().value("primaryProvider").toString(); }
    bool noKeyRequired() const { return learningValues.noKeyRequired; }
    bool fallbackEnabled() const { return learningValues.fallbackEnabled; }
    QString message() const { return statusText; }
    bool testingConnection() const { return credentialPending; }
    QVariantList wordProviders() const;
    QVariantList primaryProviders() const;
    QVariantList credentialServices() const;
    // Qt form data is a draft; all fields validate and persist together before state changes.
    Q_INVOKABLE bool applyDraft(const QVariantMap &draft);
    bool configure(const QString &endpoint, const QString &model, const QString &dictionary, bool automatic);
    bool configureLearning(const QVariantMap &values);
    Q_INVOKABLE QUrl dictionaryUrl(const QString &term);
    static QUrl buildDictionaryUrl(const QString &pattern, const QString &term);
    using CredentialCompletion = std::function<void(QString)>;
    using CredentialAuthorizer = std::function<void(const QString &, bool, CredentialCompletion)>;
    void setCredentialAuthorizer(CredentialAuthorizer credentialHandler) {
        authorizer = std::move(credentialHandler);
    }
    void setCredentialWriter(std::function<void(const QString &, QByteArray, CredentialCompletion)> credentialHandler) {
        writer = std::move(credentialHandler);
    }
    Q_INVOKABLE bool validAiEndpoint(const QString &endpoint) const { return AiClient::allowedEndpoint(QUrl(endpoint.trimmed())); }
    Q_INVOKABLE void testAiConnection(const QString &endpoint, const QString &model,
                                      const QString &key, bool noKeyRequired);
    bool hasAiCredential() const;
    bool usesAlternateNedenKey(const QString &endpoint) const;
    Q_INVOKABLE bool hasNedenKey(const QString &endpoint) const;
    Q_INVOKABLE void removeNedenKey(const QString &endpoint);
    using CredentialWriter = std::function<void(const QString &, QByteArray, CredentialCompletion)>;
    using NedenCredentialWriter = std::function<void(const QString &, bool, QByteArray, CredentialCompletion)>;
    void setNedenCredentialAccess(
        NedenCredentialWriter save, std::function<bool(const QString &, bool)> exists,
        std::function<void(const QString &, bool, CredentialCompletion)> remove) {
        ownCredentialWriter = std::move(save);
        ownCredentialExists = std::move(exists);
        ownCredentialRemover = std::move(remove);
    }
    void setCredentialReader(AiClient::CredentialReader reader) { credentialReader = std::move(reader); }
    Q_INVOKABLE void saveServiceKey(const QString &service, const QString &key);
    Q_INVOKABLE void connectServiceKey(const QString &service);
signals:
    void changed();
    void messageChanged();
    void aiConnectionVerified();

private:
    bool commit(const ConnectionSettings &connection, const LearningSettings &learning);
    void setMessage(const QString &message) {
        statusText = message;
        emit messageChanged();
    }
    QString credentialService(const QString &service) const;
    ProfileStore &store;
    ConnectionSettings connectionValues;
    LearningSettings learningValues;
    QString statusText;
    bool credentialPending = false;
    AiClient::CredentialReader credentialReader;
    std::unique_ptr<AiClient> connectionProbe;
    CredentialAuthorizer authorizer;
    CredentialWriter writer;
    NedenCredentialWriter ownCredentialWriter;
    std::function<bool(const QString &, bool)> ownCredentialExists;
    std::function<void(const QString &, bool, CredentialCompletion)> ownCredentialRemover;
};
