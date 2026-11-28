#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonObject>

namespace {
bool apostrophe(QChar character) {
    return character == u'\'' || character == u'’';
}

QString fold(QString text, bool turkic) {
    if (turkic) {
        text.replace(u'I', u'ı');
        text.replace(u'İ', u'i');
    }
    return text.toCaseFolded();
}
} // namespace

QVariantList GlossParts::validated(const QString &word, const QJsonValue &value) {
    const auto parts = value.toArray();
    if (parts.size() < 2 || parts.size() > 12 || word.isEmpty() || word.size() > 100)
        return {};

    const auto spelling = word.normalized(QString::NormalizationForm_C);
    QVariantList result;
    QString joined, matched;
    qsizetype offset = 0;
    bool hasSuffix = false;
    for (const auto &item : parts) {
        auto part = item.toArray();
        if (item.isObject()) {
            const auto fields = item.toObject();
            part = {fields.value("text"), fields.value("meaning"), fields.value("kind")};
        }
        if (part.size() != 3)
            return {};
        auto text = part.at(0).toString().normalized(QString::NormalizationForm_C);
        const auto rawMeaning = part.at(1).toString();
        const auto meaning = rawMeaning.simplified();
        const auto kind = part.at(2).toString();
        if (text.isEmpty() || text.size() > 100 || meaning.isEmpty() || rawMeaning.size() > 48 ||
            meaning.count(u' ') > 2 || (offset == 0 ? kind != "stem" : kind != "suffix" && kind != "link"))
            return {};
        for (const auto character : text) {
            if (character.isSpace() || character.category() == QChar::Other_Control)
                return {};
        }
        for (const auto character : rawMeaning) {
            if (character.category() == QChar::Other_Control)
                return {};
        }

        // A word can contain a separator without the separator being a morpheme.
        const bool afterApostrophe =
            offset > 0 && offset < spelling.size() && apostrophe(spelling.at(offset));
        if (afterApostrophe)
            ++offset;
        if (apostrophe(text.front())) {
            if (!afterApostrophe)
                return {};
            text.remove(0, 1);
        }
        if (!text.isEmpty() && apostrophe(text.back())) {
            text.chop(1);
            const auto next = offset + text.size();
            if (next >= spelling.size() - 1 || !apostrophe(spelling.at(next)))
                return {};
        }
        if (text.isEmpty() || offset + text.size() > spelling.size() ||
            (kind == "link" && (text.toUcs4().size() != 1 || !QChar::isLetter(text.toUcs4().first()))))
            return {};
        const auto form = spelling.mid(offset, text.size());
        joined += text;
        matched += form;
        offset += text.size();
        hasSuffix |= kind == "suffix";
        // Softened k belongs to the morpheme the model split it from.
        if (kind == "link" && text.front().toLower() == u'ğ') {
            auto previous = result.last().toMap();
            previous["text"] = previous.value("text").toString() + form;
            result.last() = previous;
        } else {
            result.append(QVariantMap{{"text", form}, {"meaning", meaning}, {"kind", kind}});
        }
    }

    // Use Turkic case pairs when either spelling distinguishes dotted and dotless I.
    const auto evidence = joined + matched;
    const bool turkic = evidence.contains(u'İ') || evidence.contains(u'ı');
    if (!hasSuffix || offset != spelling.size() || fold(joined, turkic) != fold(matched, turkic))
        return {};
    return result;
}
