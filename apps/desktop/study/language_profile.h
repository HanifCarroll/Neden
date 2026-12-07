#pragma once
#include "language_profile_data.h"
#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace LanguageProfile {
inline const QJsonObject &data() {
    static const auto profiles = QJsonDocument::fromJson(nedenProfileData).object();
    return profiles;
}

inline QString resolve(const QString &language) {
    const auto tag = language.trimmed().toLower().replace('_', '-');
    const auto code = tag.section('-', 0, 0);
    const auto &profiles = data();
    if (code != "prompts" && profiles.contains(code)) return code;
    for (auto profile = profiles.begin(); profile != profiles.end(); ++profile) {
        const auto aliases = profile.value().toObject().value("aliases").toArray();
        if (aliases.contains(tag) || aliases.contains(code))
            return profile.key();
    }
    return QStringLiteral("generic");
}

inline QJsonObject profile(const QString &id) {
    return data().value(id.isEmpty() ? QStringLiteral("tr") : resolve(id)).toObject();
}

inline QString prompt(const QString &name, const QString &id = {}) {
    const auto selected = profile(id);
    auto result = data().value("prompts").toObject().value(name).toString();
    const auto kinds = selected.value("kinds").toArray();
    QStringList allowed;
    for (const auto &kind : kinds) allowed.append(kind.toString());
    auto parts = QString();
    if (name != "word") {
        parts = allowed.isEmpty() ? QStringLiteral("\nUse parts: [] on every entry.")
            : QStringLiteral("\nUse parts: [] where there is no useful split. Otherwise return 2–12 [text, meaning, kind] triples, with exact source letters in order and one short meaning per part. Allowed kinds: ")
                + allowed.join(", ") + ".";
        if (const auto reading = selected.value("reading").toString(); !reading.isEmpty())
            parts += " " + reading;
    }
    if (const auto guide = selected.value("guide").toString(); !guide.isEmpty())
        parts += "\n" + guide;
    result.replace("{{example}}", selected.value(name + "Example").toString(name == "explanation" ? "." : ""));
    return result.replace("{{parts}}", selected.value(name + "Parts").toString(parts));
}

inline QString reading(const QString &id, const QJsonValue &value) {
    if (profile(id).value("reading").toString().isEmpty()) return {};
    const auto text = value.toString().simplified();
    return text.size() <= 100 ? text : QString();
}

inline QVariantList displayed(const QString &id, const QString &word, const QJsonValue &value) {
    if (id.isEmpty() || id == "tr") return GlossParts::displayed(word, value);
    const auto kinds = profile(id).value("kinds").toArray();
    const auto source = value.toArray();
    if (source.size() < 2 || source.size() > 12 || kinds.isEmpty()) return {};
    QString combined;
    QVariantList result;
    for (const auto &entry : source) {
        const auto part = entry.toArray();
        if (part.size() != 3 || !kinds.contains(part[2])) return {};
        const auto text = part[0].toString();
        const auto meaning = part[1].toString().simplified();
        if (text.isEmpty() || meaning.isEmpty() || meaning.size() > 60) return {};
        combined += text;
        result.append(QVariantMap{{"text", text}, {"meaning", meaning}, {"kind", part[2].toString()}});
    }
    return combined == word ? result : QVariantList{};
}
}
