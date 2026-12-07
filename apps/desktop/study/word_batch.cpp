#include "word_batch.h"
#include "ai_client.h"
#include "language_profile.h"
#include "hosted_context.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <stdexcept>

QString WordBatch::prompt(const QString &profile) {
    return LanguageProfile::prompt("wordLine", profile);
}

ChatRequest WordBatch::request(const QStringList &words, const QJsonObject &context, const QString &endpoint,
                               const QString &model, bool noKeyRequired) {
    const auto word = words.first();
    const auto wordList = QJsonArray::fromStringList(words);
    auto data = context;
    data.insert("word", word);
    data.insert("words", wordList);
    ChatRequest request;
    request.endpoint = endpoint;
    request.model = model;
    request.messages = {
        QJsonObject{{"role", "system"}, {"content", prompt(context.value("languageProfile").toString())}},
        QJsonObject{{"role", "user"},
                    {"content", QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact))}}};
    request.hostedBody = {{"operation", "word"},
                          {"word", word},
                          {"wordFormat", "line"},
                          {"words", wordList},
                          {"context", hostedLanguageContext(context)}};
    request.requireJsonResponse = true;
    request.noKeyRequired = noKeyRequired;
    request.maxTokens = 6000;
    request.responseLimitBytes = 256000;
    return request;
}

void WordBatch::reset(const QStringList &words, const QString &profile) {
    *this = WordBatch();
    expectedWords = words;
    languageProfile = profile;
}
void WordBatch::append(const QByteArray &bytes) {
    receivedBytes += bytes.size();
    if (receivedBytes > 256000) throw std::runtime_error("The word response exceeded its size limit.");
    pending += bytes;
    while (pending.contains('\n')) {
        const auto end = pending.indexOf('\n');
        const auto line = pending.left(end).trimmed();
        pending.remove(0, end + 1);
        if (!line.startsWith("data:")) continue;
        const auto data = line.mid(5).trimmed();
        if (data == "[DONE]") { ended = true; continue; }
        const auto document = QJsonDocument::fromJson(data);
        if (!document.isObject() || document.object().contains("error"))
            throw std::runtime_error("The word response was interrupted. Try again.");
        const auto choices = document.object().value("choices").toArray();
        if (choices.isEmpty()) continue; // Usage-only frame.
        if (ended || choices.size() != 1) throw std::runtime_error("Invalid word response stream.");
        const auto choice = choices.first().toObject();
        const auto reason = choice.value("finish_reason").toString();
        if (!reason.isEmpty() && reason != "stop")
            throw std::runtime_error("The word response ended early. Try again.");
        if (reason == "stop") stopped = true;
        content += choice.value("delta").toObject().value("content").toString();
        if (content.size() > 64000) throw std::runtime_error("The word response exceeded its size limit.");
    }
}
QMap<QString, WordBatch::Entry> WordBatch::entries() const {
    QMap<QString, Entry> result;
    // The fixed array envelope lets us publish a finished card before the rest
    // of the JSON document arrives, including across UTF-8 and escape boundaries.
    static const QRegularExpression envelope(QStringLiteral("^\\s*\\{\\s*\"entries\"\\s*:\\s*\\["));
    const auto match = envelope.match(content);
    if (!match.hasMatch()) return result;
    qsizetype position = match.capturedEnd();
    while (position < content.size()) {
        while (position < content.size() && content.at(position).isSpace()) ++position;
        if (position >= content.size() || content.at(position) != '{') break;
        const auto start = position;
        bool quoted = false, escaped = false;
        int depth = 0;
        for (; position < content.size(); ++position) {
            const auto character = content.at(position);
            if (quoted) {
                if (escaped) escaped = false;
                else if (character == '\\') escaped = true;
                else if (character == '"') quoted = false;
            } else if (character == '"') quoted = true;
            else if (character == '{') ++depth;
            else if (character == '}' && --depth == 0) { ++position; break; }
        }
        if (depth != 0 || quoted) break;
        const auto entry = QJsonDocument::fromJson(content.mid(start, position - start).toUtf8()).object();
        const auto word = entry.value("word").toString();
        const auto meaning = entry.value("meaning").toString().trimmed();
        const auto part = entry.value("partOfSpeech").toString().trimmed();
        if (!expectedWords.contains(word) || result.contains(word) || meaning.isEmpty() || meaning.size() > 100 ||
            !entry.value("partOfSpeech").isString() || part.size() > 40)
            throw std::runtime_error("The word list contained an invalid entry. Try again.");
        Entry answer{{{"meaning", meaning}, {"partOfSpeech", part}}};
        const auto reading = LanguageProfile::reading(languageProfile, entry.value("reading"));
        if (!reading.isEmpty()) answer.card.insert("reading", reading);
        const auto rawParts = entry.value("parts");
        if (!languageProfile.isEmpty() && LanguageProfile::profile(languageProfile).value("kinds").toArray().isEmpty()) {
            answer.card.insert("parts", QVariantList{});
        } else if (!rawParts.isUndefined()) {
            const auto parts = LanguageProfile::displayed(languageProfile, word, rawParts);
            answer.rejectedParts = !rawParts.toArray().isEmpty() && parts.isEmpty();
            if (!answer.rejectedParts)
                answer.card.insert("parts", parts);
        }
        result.insert(word, answer);
        while (position < content.size() && content.at(position).isSpace()) ++position;
        if (position >= content.size() || content.at(position++) != ',') break;
    }
    return result;
}
bool WordBatch::complete() const {
    return ended && stopped && QJsonDocument::fromJson(content.toUtf8()).isObject() &&
        entries().size() == expectedWords.size();
}
