#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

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

bool listsSuffixVariants(const QString &meaning, QString spelling, bool suffix) {
    // Two marked forms are enough even when punctuation breaks the list grammar below.
    static const QRegularExpression markedForm(
        R"((?<![\p{L}\p{M}])(?:\p{Pd}\p{L}[\p{L}\p{M}]*\p{Pd}?|\p{L}[\p{L}\p{M}]*\p{Pd})(?![\p{L}\p{M}]))");
    auto markedForms = markedForm.globalMatch(meaning);
    if (markedForms.hasNext()) {
        markedForms.next();
        if (markedForms.hasNext()) return true;
    }

    static const auto formPattern = QStringLiteral(R"((?:\(\s*)?\p{Pd}?\p{L}[\p{L}\p{M}]*\p{Pd}?(?:\s*\))?)");
    static const QRegularExpression separator(R"(\s*/\s*|\s*,\s*(?:or\s+)?|\s+or\s+)",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression list(formPattern + "(?:(?:" + separator.pattern() + ")" + formPattern + ")+",
                                         QRegularExpression::CaseInsensitiveOption);
    if (apostrophe(spelling.front())) spelling.remove(0, 1);
    if (!spelling.isEmpty() && apostrophe(spelling.back())) spelling.chop(1);
    const bool turkic = spelling.contains(u'ı') || spelling.contains(u'İ');
    auto matches = list.globalMatch(meaning);
    while (matches.hasNext()) {
        for (auto form : matches.next().captured().split(separator)) {
            form = form.remove(u'(').remove(u')').trimmed().normalized(QString::NormalizationForm_C);
            if (form.isEmpty()) continue;
            // shortcut: bare lists without the displayed suffix are ambiguous; use language-aware parsing if needed.
            if (form.front().category() == QChar::Punctuation_Dash ||
                form.back().category() == QChar::Punctuation_Dash ||
                (suffix && fold(form, turkic) == fold(spelling, turkic)))
                return true;
        }
    }
    return false;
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
        const auto text = part.at(0).toString().normalized(QString::NormalizationForm_C);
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

        if (listsSuffixVariants(meaning, text, kind == "suffix") ||
            (text.size() == 1 && apostrophe(text.front())) || offset + text.size() > spelling.size() ||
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
