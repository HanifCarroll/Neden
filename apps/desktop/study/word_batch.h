#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QStringList>
#include <QVariantMap>

struct ChatRequest;

// Decodes bounded SSE and exposes only complete, validated word entries.
class WordBatch {
public:
    struct Entry {
        QVariantMap card;
        bool rejectedParts = false;
    };
    static QString prompt(const QString &profile = {});
    static ChatRequest request(const QStringList &words, const QJsonObject &context, const QString &endpoint,
                               const QString &model, bool noKeyRequired);
    void reset(const QStringList &words, const QString &profile = {});
    void append(const QByteArray &bytes);
    QMap<QString, Entry> entries() const;
    bool complete() const;
private:
    QStringList expectedWords;
    QByteArray pending;
    QString content, languageProfile;
    qsizetype receivedBytes = 0;
    bool ended = false;
    bool stopped = false;
};
