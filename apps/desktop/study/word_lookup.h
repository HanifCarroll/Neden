#pragma once
#include "ai_client.h"
#include "word_batch.h"
#include <QCache>
#include <QSet>
#include <QTimer>
#include <QNetworkReply>
#include <QPointer>
#include <QVariantMap>
#include <QVariantList>
#include <QJsonObject>
#include <QtQml/qqmlregistration.h>
#include <functional>

class WordLookup : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Word lookup is supplied by study services")
    Q_PROPERTY(QString detailsState READ detailsState NOTIFY changed)
    Q_PROPERTY(QString detailsMessage READ detailsMessage NOTIFY changed)
    Q_PROPERTY(QString word READ word NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QStringList meanings READ meanings NOTIFY changed)
    Q_PROPERTY(QString lemma READ lemma NOTIFY changed)
    Q_PROPERTY(QString reading READ reading NOTIFY changed)
    Q_PROPERTY(QString partOfSpeech READ partOfSpeech NOTIFY changed)
    Q_PROPERTY(QVariantList parts READ parts NOTIFY changed)
    Q_PROPERTY(QString contextNote READ contextNote NOTIFY changed)
    Q_PROPERTY(QString formNote READ formNote NOTIFY changed)
    Q_PROPERTY(QVariantList otherSenses READ otherSenses NOTIFY changed)
    Q_PROPERTY(QVariantList otherUses READ otherUses NOTIFY changed)
public:
    using CredentialReader = std::function<QByteArray(const QString &)>;
    WordLookup(CredentialReader credentialReader, QObject *parent = nullptr);
    QString word() const { return selectedWord; }
    QString state() const { return requestState; }
    QString message() const { return statusText; }
    QStringList meanings() const { return definitions; }
    QString lemma() const { return baseWord; }
    QString reading() const { return pronunciationReading; }
    QString partOfSpeech() const { return grammaticalCategory; }
    QVariantList parts() const { return glossParts; }
    QString contextNote() const { return usageNote; }
    QString formNote() const { return wordFormNote; }
    QVariantList otherSenses() const { return alternativeSenses; }
    QVariantList otherUses() const { return relatedUses; }
    void lookupContext(const QString &word, const QJsonObject &context, const QString &endpoint,
                       const QString &model, bool noKeyRequired = false, int requestDelayMs = 0);
    void cancel();
    Q_INVOKABLE void loadDetails();
    QString detailsState() const { return detailState; }
    QString detailsMessage() const { return detailMessage; }
    static QString wordAt(const QString &text, int offset);
    static QMap<QString, QString> glossWordsInCue(const QString &cue);
    QVariantList cachedGloss(const QString &word, const QJsonObject &context, const QString &endpoint,
                             const QString &model, bool noKeyRequired) const;
    Q_INVOKABLE QVariantMap wordRangeAt(const QString &text, int offset) const;
    static QVariantMap parseContextMeaning(const QByteArray &body);
    void setHostedAccount(HostedAccount *account);
signals:
    void changed();
    void cardReady(QString word, QVariantMap card);
    void detailsOpened();
    void detailsReady(QVariantMap card);

private:
    struct CachedLine {
        QMap<QString, QVariantMap> cards;
        QSet<QString> detailedWords;
        QMap<QString, bool> rejectedPartsRetried;
        bool batchFinished = false;
        bool hasCard(const QString &word) const { return cards.value(word).contains("parts"); }
        bool needsParts(const QString &word) const { return cards.contains(word) && !hasCard(word); }
        bool needsRepair(const QString &word) const {
            return !hasCard(word) && !rejectedPartsRetried.value(word) &&
                   (batchFinished || cards.contains(word));
        }
    };
    QString contextCacheKey(const QJsonObject &context, const QString &endpoint,
                            const QString &model, bool noKeyRequired) const;
    void observe(QNetworkReply *reply);
    void consumeBatch(bool singleWord, bool repairing);
    void showSelectedCard(bool allowFallback = false);
    void finishSelection();
    void abortDetails();
    void abortBatch();
    void clearCard();
    QCache<QString, CachedLine> cache{64};
    QString cacheKey, providerEndpoint, providerModel;
    QJsonObject selectedContext;
    bool providerNeedsNoKey = false;
    QString detailState = "idle", detailMessage;
    QTimer requestStartTimer{this};
    QPointer<QNetworkReply> batchReply;
    WordBatch batch;
    QString batchError, batchWord;

    QMetaObject::Connection accountConnection;
    bool accountConnected = false;
    AiClient aiClient;
    QPointer<QNetworkReply> reply;
    QString selectedWord;
    QString requestState = "idle";
    QString statusText;
    QStringList definitions;
    QString baseWord;
    QString grammaticalCategory;
    QVariantList glossParts;
    QString pronunciationReading;
    QString usageNote;
    QString wordFormNote;
    QVariantList alternativeSenses;
    QVariantList relatedUses;
};
