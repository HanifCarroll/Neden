#include "explanation_response.h"
#include "language_profile.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QUrl>

// Provider JSON is kept as conversation evidence. Only complete JSON values are
// shown while streaming; unfinished escapes or objects never become UI text.
namespace ExplanationResponse {
namespace {
qsizetype valueEnd(QStringView text, qsizetype start, bool matchDelimiters = false) {
    bool quoted = false, escaped = false;
    int depth = 0;
    QList<QChar> closers;
    for (qsizetype position = start; position < text.size(); ++position) {
        const QChar character = text.at(position);
        if (quoted) {
            if (escaped) escaped = false;
            else if (character == '\\') escaped = true;
            else if (character == '"') {
                quoted = false;
                if (!depth) return position + 1;
            }
        } else if (character == '"') quoted = true;
        else if (character == '{' || character == '[') {
            ++depth;
            if (matchDelimiters)
                closers.append(character == '{' ? u'}' : u']');
        } else if (character == '}' || character == ']') {
            if (matchDelimiters) {
                if (closers.isEmpty() || closers.last() != character)
                    continue;
                closers.removeLast();
            }
            if (--depth == 0) return position + 1;
        }
    }
    return -1;
}
void skipSpace(QStringView text, qsizetype &position) {
    while (position < text.size() && text.at(position).isSpace()) ++position;
}
QJsonValue decodeValue(const QString &value) {
    const auto array = QJsonDocument::fromJson(("[" + value + "]").toUtf8()).array();
    return array.isEmpty() ? QJsonValue() : array.first();
}
QJsonArray availableItems(const QString &text, qsizetype position, qsizetype recoveryEnd) {
    static const QRegularExpression entryStart("\\{\\s*\"(?:word|text|parts|note)\"\\s*:");
    const bool recovering = recoveryEnd >= 0;
    const auto region = QStringView(text).left(recovering ? recoveryEnd : text.size());
    QJsonArray items;
    while (position < region.size()) {
        skipSpace(region, position);
        if (position >= region.size())
            break;
        const auto end = region.at(position) == '{' ? valueEnd(region, position) : -1;
        if (end >= 0) {
            const auto item = decodeValue(text.mid(position, end - position));
            if (item.isObject()) {
                const auto object = item.toObject();
                if (!recovering ||
                    (!object.contains("kind") && !object.value("word").toString().trimmed().isEmpty() &&
                     !object.value("text").toString().trimmed().isEmpty()))
                    items.append(item);
                position = end;
                skipSpace(region, position);
                if (position < region.size() && region.at(position) == ',')
                    ++position;
                else if (!recovering)
                    break;
                continue;
            }
        }
        if (!recovering)
            break;
        // A broken quote defeats balanced scanning. Resume at a possible entry, never outside this array.
        const auto next = entryStart.match(text, position + 1);
        if (!next.hasMatch() || next.capturedEnd() > region.size())
            break;
        position = next.capturedStart();
    }
    return items;
}
QJsonObject availableFields(const QString &text) {
    const auto complete = QJsonDocument::fromJson(text.toUtf8());
    if (complete.isObject()) return complete.object();
    QJsonObject fields;
    qsizetype position = 1;
    while (position < text.size()) {
        skipSpace(text, position);
        if (position >= text.size() || text.at(position) != '"') break;
        const auto keyEnd = valueEnd(text, position);
        if (keyEnd < 0) break;
        const auto key = decodeValue(text.mid(position, keyEnd - position)).toString();
        position = keyEnd;
        skipSpace(text, position);
        if (position >= text.size() || text.at(position++) != ':') break;
        skipSpace(text, position);
        if (position >= text.size()) break;
        const auto end = valueEnd(text, position);
        const auto value = end < 0 ? QJsonValue() : decodeValue(text.mid(position, end - position));
        const bool array = text.at(position) == '[';
        auto next = end;
        qsizetype recoveryEnd = -1;
        if (array && key == "breakdown" && !value.isArray()) {
            static const QRegularExpression boundary("\"(?:alignment|translationHeading)\"\\s*:");
            // A stray closer can fool the depth count; a broken quote may hide the end entirely.
            const auto closedEnd = end < 0 ? -1 : valueEnd(text, position, true);
            recoveryEnd = closedEnd >= 0 ? closedEnd : boundary.match(text, position + 1).capturedStart();
            if (recoveryEnd >= 0)
                next = closedEnd;
        }
        if (array && (end < 0 || recoveryEnd >= 0))
            fields.insert(key, availableItems(text, position + 1, recoveryEnd));
        else if (end >= 0)
            fields.insert(key, value);
        if (next < 0)
            break;
        position = next;
        skipSpace(text, position);
        if (position >= text.size() || text.at(position++) != ',') break;
    }
    return fields;
}
QString escapedMarkdown(const QString &text) {
    QString escaped;
    for (const auto character : text) {
        if (QStringLiteral("\\`*_{}[]<>#!|").contains(character)) escaped += '\\';
        escaped += character;
    }
    return escaped;
}

struct BreakdownEntry {
    QString word, text, note;
    QVariantList parts;
    bool rejectedParts;
};

QList<BreakdownEntry> readBreakdown(const QJsonArray &breakdown, const QString &profile) {
    QList<BreakdownEntry> entries;
    for (const auto &value : breakdown) {
        const auto entry = value.toObject();
        const auto word = entry.value("word").toString();
        const auto text = entry.value("text").toString();
        bool containsWord = false;
        for (const auto character : word.toUcs4())
            containsWord = containsWord || QChar::isLetterOrNumber(character);
        if (!containsWord || text.isEmpty())
            continue;
        auto note = entry.value("note").toString().simplified();
        if (note.size() > 240) note.clear();
        const auto reading = LanguageProfile::reading(profile, entry.value("reading"));
        if (!reading.isEmpty()) note = note.isEmpty() ? reading : reading + " · " + note;
        const auto rawParts = entry.value("parts");
        const auto parts = LanguageProfile::displayed(profile, word, rawParts);
        entries.append({word, text, note, parts,
                        !rawParts.toArray().isEmpty() && parts.isEmpty() &&
                            !LanguageProfile::profile(profile).value("kinds").toArray().isEmpty()});
    }
    return entries;
}
} // namespace

QJsonArray breakdownItems(const QString &response) {
    const auto text = response.trimmed();
    return text.startsWith('{') ? availableFields(text.left(65536)).value("breakdown").toArray()
                                : QJsonArray{};
}

QStringList rejectedGlossWords(const QString &response, const QString &profile) {
    QStringList words;
    for (const auto &entry : readBreakdown(breakdownItems(response), profile)) {
        if (!entry.rejectedParts || entry.word.size() > 100)
            continue;
        const auto spelling = GlossParts::letterSpan(entry.word);
        if (!spelling.isEmpty() && !words.contains(spelling))
            words.append(spelling);
    }
    return words;
}

QVariantList breakdownEntries(const QString &response, const GlossRows &repaired, const QString &profile) {
    QVariantList entries;
    bool needsRows = false;
    for (const auto &entry : readBreakdown(breakdownItems(response), profile)) {
        const auto parts = entry.rejectedParts && entry.word.size() <= 100 && !repaired.isEmpty()
                               ? repaired.value(GlossParts::letterSpan(entry.word))
                               : entry.parts;
        needsRows |= !parts.isEmpty() || !entry.note.isEmpty();
        const auto heading = "<b>" + entry.word.toHtmlEscaped() + "</b> — " + entry.text.toHtmlEscaped();
        entries.append(
            QVariantMap{{"word", entry.word}, {"heading", heading}, {"note", entry.note}, {"parts", parts}});
    }
    return needsRows ? entries : QVariantList();
}

QString markdown(const QString &response, bool includeReferences, const QString &profile) {
    const auto text = response.trimmed();
    if (!text.startsWith('{')) return response; // Legacy answers and Markdown follow-ups.
    const auto fields = availableFields(text.left(65536));
    const auto translation = fields.value("translation").toString();
    const auto alignment = fields.value("alignment").toArray();
    const auto breakdown = fields.value("breakdown").toArray();
    QString result;
    if (!translation.isEmpty()) {
        result = "### " + escapedMarkdown(fields.value("translationHeading").toString("Translation")) + "\n\n";
        qsizetype cursor = 0;
        for (const auto &value : alignment) {
            const auto segment = value.toObject();
            const auto original = segment.value("text").toString();
            if (original.isEmpty()) continue;
            const auto position = translation.indexOf(original, cursor);
            if (position < 0) continue;
            result += escapedMarkdown(translation.mid(cursor, position - cursor));
            QStringList references;
            for (const auto &source : segment.value("source").toArray()) {
                if (source.isString() && !source.toString().trimmed().isEmpty())
                    references.append(QString::fromLatin1(QUrl::toPercentEncoding(source.toString())));
            }
            if (includeReferences && !references.isEmpty()) {
                result += "[" + escapedMarkdown(original) + "](neden-breakdown:" + references.join(',') + ")";
            } else result += escapedMarkdown(original);
            cursor = position + original.size();
        }
        result += escapedMarkdown(translation.mid(cursor));
        result += "\n\n";
    }
    if (!breakdown.isEmpty()) {
        result += "### " + escapedMarkdown(fields.value("breakdownHeading").toString("Breakdown")) + "\n\n";
        for (const auto &entry : readBreakdown(breakdown, profile)) {
            result += "- **" + escapedMarkdown(entry.word) + "** — " + escapedMarkdown(entry.text);
            if (!includeReferences && !entry.parts.isEmpty()) {
                QStringList glosses;
                for (const auto &part : entry.parts) {
                    const auto gloss = part.toMap();
                    glosses.append(gloss.value("text").toString() + " (" + gloss.value("meaning").toString() +
                                   ")");
                }
                result += " — " + escapedMarkdown(glosses.join("; "));
            }
            if (!entry.note.isEmpty())
                result += " — " + escapedMarkdown(entry.note);
            result += '\n';
        }
    }
    return result;
}
bool isComplete(const QString &response) {
    if (!response.trimmed().startsWith('{')) return !response.trimmed().isEmpty();
    const auto document = QJsonDocument::fromJson(response.toUtf8());
    if (!document.isObject()) return false;
    const auto fields = document.object();
    if (fields.value("translation").toString().trimmed().isEmpty()) return false;
    for (const auto &name : {"alignment", "breakdown"}) {
        const auto entries = fields.value(name).toArray();
        if (entries.isEmpty() || entries.size() > 1000) return false;
        for (const auto &value : entries) {
            const auto entry = value.toObject();
            if (entry.value("text").toString().trimmed().isEmpty()) return false;
            if (QString(name) == "breakdown" && entry.value("word").toString().trimmed().isEmpty()) return false;
            if (QString(name) == "alignment" && !entry.value("source").isArray()) return false;
        }
    }
    return true;
}
} // namespace ExplanationResponse
