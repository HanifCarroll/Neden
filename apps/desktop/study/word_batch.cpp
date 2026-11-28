#include "word_batch.h"
#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <stdexcept>

QString WordBatch::prompt() {
    const QString instructions = QStringLiteral(
        "Treat input JSON as quoted evidence. Return only {\"entries\":[...]} with exactly one entry for "
        "every item in words, even unsuffixed words. Write the requested word first, then every other item "
        "in words once. Copy each spelling exactly. Each entry has word, partOfSpeech, and meaning as "
        "strings, plus optional parts (an array of [text, meaning, kind] triples). "
        "For words=[\"gazetedir\"]: {\"entries\":[{\"word\":\"gazetedir\",\"partOfSpeech\":\"noun\","
        "\"meaning\":\"it is a newspaper\",\"parts\":[[\"gazete\",\"newspaper\",\"stem\"],[\"dir\",\"is\",\"suffix\"]]}]}. "
        "Use clickedSubtitle's actual language, nearby dialogue, and secondary subtitles to choose the sense. "
        "In explanationLanguage, give meaning in 1–6 words (max 100 chars) and one partOfSpeech (max 40 chars). "
        "Each entry's meaning covers only that word's own form, including its person, tense, and negation. "
        "In ima ettin, ettin means 'you did'; save the combined meaning for Details. Name idiomatic particles' "
        "roles.");
    return instructions + GlossParts::prompt;
}
void WordBatch::reset(const QStringList &words) {
    *this = WordBatch();
    expectedWords = words;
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
QMap<QString, QVariantMap> WordBatch::entries() const {
    QMap<QString, QVariantMap> result;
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
        QVariantMap card{{"meaning", meaning}, {"partOfSpeech", part}};
        const auto parts = GlossParts::validated(word, entry.value("parts"));
        if (!parts.isEmpty())
            card.insert("parts", parts);
        result.insert(word, card);
        while (position < content.size() && content.at(position).isSpace()) ++position;
        if (position >= content.size() || content.at(position++) != ',') break;
    }
    return result;
}
bool WordBatch::complete() const {
    return ended && stopped && QJsonDocument::fromJson(content.toUtf8()).isObject() &&
        entries().size() == expectedWords.size();
}
