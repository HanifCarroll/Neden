#include <QPointer>
#include "app_settings.h"
#include "network_error.h"
#include <QTimer>
#include <QJsonArray>
#include <stdexcept>
namespace {
const QStringList wordIds{"ai", "off"};
const QStringList primaryIds{"configured", "luna"};
QVariantList choices(const QStringList &ids, const QStringList &names) {
    QVariantList result;
    for (int optionIndex = 0; optionIndex < ids.size(); ++optionIndex)
        result.append(QVariantMap{{"id", ids[optionIndex]}, {"name", names[optionIndex]}});
    return result;
}
QJsonObject connectionFields(const ConnectionSettings &connection, const LearningSettings &learning) {
    return {{"endpoint", connection.endpoint},
            {"model", connection.model},
            {"dictionary", connection.dictionary},
            {"automaticSubtitles", connection.automaticSubtitles},
            {"learning", learning.json()}};
}
} // namespace
QJsonObject LearningSettings::json() const {
    return {{"sourceLanguage", sourceLanguage},
            {"explanationLanguage", explanationLanguage},
            {"includeSecondary", includeSecondary},
            {"noKeyRequired", noKeyRequired},
            {"fallbackEnabled", fallbackEnabled},
            {"lookupHistoryEnabled", lookupHistoryEnabled},
            {"primaryProvider", primaryIds[static_cast<int>(primaryProvider)]},
            {"wordProvider", wordIds[static_cast<int>(wordProvider)]}};
}
LearningSettings LearningSettings::parse(const QVariantMap &values) {
    LearningSettings next;
    next.sourceLanguage = LanguageCatalog::canonicalName(
        values.value("sourceLanguage", next.sourceLanguage).toString(), true);
    next.explanationLanguage = LanguageCatalog::canonicalName(
        values.value("explanationLanguage", next.explanationLanguage).toString());
    const auto word = wordIds.indexOf(values.value("wordProvider", "ai").toString());
    const auto primary = primaryIds.indexOf(values.value("primaryProvider", "configured").toString());
    if (next.sourceLanguage.isEmpty() || next.explanationLanguage.isEmpty() ||
        next.sourceLanguage.size() > 100 || next.explanationLanguage.size() > 100 || word < 0 || primary < 0)
        throw std::runtime_error("Choose a language from the list and a supported provider.");
    next.wordProvider = static_cast<WordProvider>(word);
    next.primaryProvider = static_cast<PrimaryProvider>(primary);
    next.includeSecondary = values.value("includeSecondary", true).toBool();
    next.noKeyRequired = values.value("noKeyRequired", false).toBool();
    next.fallbackEnabled = values.value("fallbackEnabled", false).toBool();
    next.lookupHistoryEnabled = values.value("lookupHistoryEnabled", false).toBool();
    return next;
}
AppSettings::AppSettings(ProfileStore &profile, QObject *parent) : QObject(parent), store(profile) {
    const auto data = store.snapshot();
    if (AiClient::allowedEndpoint(QUrl(data.value("endpoint").toString())))
        connectionValues.endpoint = data.value("endpoint").toString();
    connectionValues.model = data.value("model").toString(connectionValues.model);
    connectionValues.dictionary = data.value("dictionary").toString(connectionValues.dictionary);
    connectionValues.automaticSubtitles = data.value("automaticSubtitles").toBool();
    try {
        auto savedLearning = data.value("learning").toObject().toVariantMap();
        // Older versions accepted free text. Migrate each unrecognized language independently.
        const LearningSettings defaults;
        for (const auto &field : {QString("sourceLanguage"), QString("explanationLanguage")}) {
            if (savedLearning.contains(field) &&
                LanguageCatalog::canonicalName(savedLearning.value(field).toString(), field == "sourceLanguage")
                    .isEmpty())
                savedLearning.insert(field, field == "sourceLanguage" ? defaults.sourceLanguage
                                                                      : defaults.explanationLanguage);
        }
        const auto savedWordProvider = savedLearning.value("wordProvider").toString();
        // Retired translation providers migrate without discarding languages or AI preferences.
        if (savedWordProvider == "google" || savedWordProvider == "microsoft")
            savedLearning.insert("wordProvider", "ai");
        learningValues = LearningSettings::parse(savedLearning);
    } catch (...) {
        statusText =
            "Saved learning settings are invalid. Defaults are active; the original file is preserved.";
    }
    if (!store.readable())
        statusText = store.error();
}
bool AppSettings::commit(const ConnectionSettings &next, const LearningSettings &learning) {
    if (!AiClient::allowedEndpoint(QUrl(next.endpoint)) || next.model.trimmed().isEmpty() ||
        next.model.size() > 200 || buildDictionaryUrl(next.dictionary, "test").isEmpty()) {
        setMessage("Use an HTTPS API base URL, a model ID, and an HTTPS dictionary URL containing %s.");
        return false;
    }
    if (!store.update(connectionFields(next, learning))) {
        setMessage(store.error());
        return false;
    }
    connectionValues = next;
    learningValues = learning;
    emit changed();
    setMessage("Settings saved. Existing conversations keep their original context.");
    return true;
}
bool AppSettings::configure(const QString &endpoint, const QString &model, const QString &dictionary,
                            bool automatic) {
    return commit(
        {QUrl(endpoint.trimmed()).toString(QUrl::StripTrailingSlash), model.trimmed(), dictionary, automatic},
        learningValues);
}
bool AppSettings::configureLearning(const QVariantMap &values) {
    try {
        return commit(connectionValues, LearningSettings::parse(values));
    } catch (const std::exception &error) {
        setMessage(QString::fromUtf8(error.what()));
        return false;
    }
}
bool AppSettings::applyDraft(const QVariantMap &draft) {
    if (credentialPending) return false;
    try {
        const ConnectionSettings connection{
            QUrl(draft.value("endpoint").toString().trimmed()).toString(QUrl::StripTrailingSlash),
            draft.value("model").toString().trimmed(), draft.value("dictionary").toString(),
            draft.value("automaticSubtitles").toBool()};
        return commit(connection, LearningSettings::parse(draft));
    } catch (const std::exception &error) {
        setMessage(QString::fromUtf8(error.what()));
        return false;
    }
}
QVariantList AppSettings::wordProviders() const {
    return choices(wordIds, {"Contextual AI (configured model)", "Off"});
}
QVariantList AppSettings::primaryProviders() const {
    return choices(primaryIds, {"Configured AI", "GPT-6 Luna"});
}
QVariantList AppSettings::credentialServices() const {
    return choices({"ai", "luna", "subtitles", "subdl"}, {"Configured AI", "GPT-6 Luna", "OpenSubtitles", "SubDL"});
}

QUrl AppSettings::buildDictionaryUrl(const QString &pattern, const QString &term) {
    if (pattern.count("%s") != 1 || term.trimmed().isEmpty() || pattern.size() > 2048 || term.size() > 1000)
        return {};

    auto encoded = pattern.toUtf8();
    encoded.replace("%s", QUrl::toPercentEncoding(term.trimmed()));
    const auto url = QUrl::fromEncoded(encoded, QUrl::StrictMode);
    if (url.scheme() != "https" || url.host().isEmpty() || !url.userInfo().isEmpty())
        return {};

    // Placeholders belong in path/query/fragment, never in the destination host.
    const auto probe = QUrl(QString(pattern).replace(QString("%s"), QString("placeholder")));
    if (url.host() != probe.host())
        return {};

    return url;
}

QUrl AppSettings::dictionaryUrl(const QString &term) {
    const auto url = buildDictionaryUrl(connectionValues.dictionary, term);
    if (url.isEmpty())
        setMessage("The dictionary URL or lookup term is invalid.");
    return url;
}

QString AppSettings::credentialService(const QString &service) const {
    if (service == "ai")
        return connectionValues.endpoint;
    if (service == "luna")
        return "https://api.openai.com/v1";
    if (service == "subdl")
        return "https://api.subdl.com";
    if (service == "subtitles")
        return QString("https://api.opensubtitles.com/api/v1");
    return {};
}

void AppSettings::saveServiceKey(const QString &service, const QString &key) {
    const QString endpoint = credentialService(service);
    if (endpoint.isEmpty() || !writer) {
        setMessage("Secure credential storage is unavailable.");
        return;
    }

    if (credentialPending)
        return;
    credentialPending = true;
    setMessage("Saving securely…");
    writer(endpoint, key.toUtf8(), [guard = QPointer<AppSettings>(this)](QString message) {
        if (guard) {
            guard->credentialPending = false;
            guard->setMessage(message);
        }
    });
}

void AppSettings::connectServiceKey(const QString &service) {
    const QString endpoint = credentialService(service);
    if (endpoint.isEmpty() || !authorizer) {
        setMessage("Secure credential access is unavailable.");
        return;
    }

    if (credentialPending)
        return;
    credentialPending = true;
    setMessage("Connecting to the system credential store…");
    authorizer(endpoint, service == "luna", [guard = QPointer<AppSettings>(this)](QString message) {
        if (guard) {
            guard->credentialPending = false;
            guard->setMessage(message);
        }
    });
}

bool AppSettings::hasAiCredential() const {
    if (learningValues.noKeyRequired) return true;
    if (!credentialReader) return false;
    auto key = credentialReader(connectionValues.endpoint);
    const bool present = !key.isEmpty();
    key.fill(0);
    return present;
}

bool AppSettings::usesAlternateNedenKey(const QString &endpoint) const {
    return store.snapshot().value("alternateAiKeys").toObject().value(endpoint).toBool();
}

bool AppSettings::hasNedenKey(const QString &endpoint) const {
    const auto address = QUrl(endpoint.trimmed()).toString(QUrl::StripTrailingSlash);
    return AiClient::allowedEndpoint(QUrl(address)) && ownCredentialExists &&
        (ownCredentialExists(address, false) || ownCredentialExists(address, true));
}

void AppSettings::removeNedenKey(const QString &endpoint) {
    const auto address = QUrl(endpoint.trimmed()).toString(QUrl::StripTrailingSlash);
    if (credentialPending || !hasNedenKey(address) || !ownCredentialRemover) return;
    credentialPending = true;
    setMessage("Removing the saved key…");
    ownCredentialRemover(address, usesAlternateNedenKey(address), [guard = QPointer<AppSettings>(this)](QString message) {
        if (!guard) return;
        guard->credentialPending = false;
        emit guard->changed();
        guard->setMessage(message);
    });
}

void AppSettings::testAiConnection(const QString &endpoint, const QString &model,
                                   const QString &key, bool noKeyRequired) {
    if (credentialPending) return;
    if (!store.readable()) {
        setMessage(store.error());
        return;
    }
    if (!noKeyRequired && !ownCredentialWriter && !writer) {
        setMessage("Secure credential storage is unavailable.");
        return;
    }
    const auto address = QUrl(endpoint.trimmed()).toString(QUrl::StripTrailingSlash);
    const auto selectedModel = model.trimmed();
    if (!AiClient::allowedEndpoint(QUrl(address)) || selectedModel.isEmpty() || selectedModel.size() > 200) {
        setMessage("Enter a valid API address and model under Advanced AI options.");
        return;
    }
    auto candidate = std::make_shared<QByteArray>(noKeyRequired ? QByteArray() : key.trimmed().toUtf8());
    if (!noKeyRequired && candidate->isEmpty()) {
        setMessage("Paste your provider’s API key to test it.");
        return;
    }
    credentialPending = true;
    setMessage("Testing the connection…");
    connectionProbe = std::make_unique<AiClient>([candidate](const QString &) { return *candidate; });
    ChatRequest request;
    request.endpoint = address;
    request.model = selectedModel;
    request.noKeyRequired = noKeyRequired;
    request.streamResponse = false;
    request.maxTokens = 8;
    request.timeoutMs = 15000;
    request.responseLimitBytes = 16384;
    request.messages = {QJsonObject{{"role", "user"}, {"content", "Reply OK."}}};
    try {
        auto *reply = connectionProbe->post(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, candidate, request] {
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto body = QJsonDocument::fromJson(reply->readAll()).object();
            const auto failure = reply->error();
            reply->deleteLater();
            auto *finishedProbe = connectionProbe.release();
            QTimer::singleShot(0, this, [probe = std::shared_ptr<AiClient>(finishedProbe)] { (void)probe; });
            const auto choices = body.value("choices").toArray();
            const auto completion = choices.isEmpty() ? QString() :
                choices.first().toObject().value("message").toObject().value("content").toString().trimmed();
            if (failure != QNetworkReply::NoError || status != 200 || completion.isEmpty()) {
                candidate->fill(0);
                credentialPending = false;
                if (status == 401) setMessage("The provider rejected the key you entered. Check it and try again.");
                else if (status == 200) setMessage("The provider did not return a usable answer.");
                else setMessage(networkFailureMessage(status, failure, "Connection test"));
                return;
            }
            const bool staged = !request.noKeyRequired && bool(ownCredentialWriter);
            const bool alternate = !usesAlternateNedenKey(request.endpoint);
            const auto finish = [guard = QPointer<AppSettings>(this), request, staged, alternate]
                (bool connected, const QString &message) {
                if (!guard) return;
                guard->credentialPending = false;
                if (!connected) {
                    guard->setMessage(message);
                    return;
                }
                auto connection = guard->connectionValues;
                connection.endpoint = request.endpoint;
                connection.model = request.model;
                auto learning = guard->learningValues;
                learning.noKeyRequired = request.noKeyRequired;
                auto fields = connectionFields(connection, learning);
                if (staged) {
                    // Publish the connection and its key slot together. A restart before
                    // this save still reads the old slot, even for the same endpoint.
                    auto keySlots = guard->store.snapshot().value("alternateAiKeys").toObject();
                    if (alternate)
                        keySlots.insert(request.endpoint, true);
                    else
                        keySlots.remove(request.endpoint);
                    fields.insert("alternateAiKeys", keySlots);
                }
                if (!guard->store.update(fields)) {
                    guard->setMessage(guard->store.error());
                    return;
                }
                guard->connectionValues = connection;
                guard->learningValues = learning;
                emit guard->changed();
                emit guard->aiConnectionVerified();
                guard->setMessage("Connected. Your AI settings are saved.");
            };
            const auto saved = [finish](QString message) {
                finish(message.startsWith("Key saved securely"), message);
            };
            if (request.noKeyRequired)
                finish(true, {});
            else if (staged)
                ownCredentialWriter(request.endpoint, alternate, std::move(*candidate), saved);
            else
                writer(request.endpoint, std::move(*candidate), saved);
        });
        connect(reply, &QNetworkReply::readyRead, this, [reply] {
            if (reply->bytesAvailable() > 16384) reply->abort();
        });
    } catch (const std::exception &error) {
        candidate->fill(0);
        connectionProbe.reset();
        credentialPending = false;
        setMessage(QString::fromUtf8(error.what()));
    }
}
