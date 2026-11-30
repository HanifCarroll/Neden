#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace {
struct Part {
    QString text;
    QString meaning;
    QString kind;
};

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

bool vowel(QChar letter) {
    return QStringView(u"aeıioöuüâîû").contains(letter);
}

bool highVowel(QChar letter) {
    return QStringView(u"ıiuü").contains(letter);
}

QChar softened(QChar letter) {
    switch (letter.unicode()) {
    case u'k':
    case u'g':
        return u'ğ';
    case u'p':
        return u'b';
    case u't':
        return u'd';
    case u'ç':
        return u'c';
    default:
        return {};
    }
}

bool matchesPart(const QString &text, const QString &form, const QString &next, bool stem) {
    if (text == form)
        return true;
    if (form.isEmpty())
        return false;
    if (!next.isEmpty() && vowel(next.front()) && text.size() == form.size() &&
        softened(text.back()) == form.back() && text.chopped(1) == form.chopped(1))
        return true;
    if (!stem)
        return false;

    // The end of the stem is already fixed by the suffixes to its right.
    if (text.size() >= 3 && vowel(text.at(text.size() - 2)) && text.back().isLetter() &&
        !vowel(text.back()) && text.chopped(2) + text.back() == form)
        return true;
    if ((text.back() == u'a' || text.back() == u'e') && !next.isEmpty() &&
        (next.startsWith("yor") ||
         (highVowel(next.front()) && QStringView(next).mid(1).startsWith(u"yor")))) {
        const auto base = text.chopped(1);
        return form == base || (highVowel(form.back()) && form.chopped(1) == base);
    }
    return false;
}
} // namespace

QVariantList GlossParts::validated(const QString &word, const QJsonValue &value) {
    const auto parts = value.toArray();
    if (parts.size() < 2 || parts.size() > 12 || word.isEmpty() || word.size() > 100)
        return {};

    const auto spelling = word.normalized(QString::NormalizationForm_C);
    QList<Part> parsed;
    QString evidence = spelling;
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
        if (text.size() == 1 && apostrophe(text.front()))
            continue;
        if (text.isEmpty() || text.size() > 100 || meaning.isEmpty() || rawMeaning.size() > 48 ||
            meaning.count(u' ') > 2 ||
            (parsed.isEmpty() ? kind != "stem" : kind != "suffix" && kind != "link"))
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
            (kind == "link" && (text.toUcs4().size() != 1 || !QChar::isLetter(text.toUcs4().first()))))
            return {};
        hasSuffix |= kind == "suffix";
        evidence += text;
        if (kind == "link" && text.front().toLower() == u'ğ') {
            auto &previous = parsed.last().text;
            const auto last = previous.back().toLower();
            if (last == u'k' || last == u'g') {
                previous[previous.size() - 1] = u'ğ';
                continue;
            }
        }
        parsed.append({text, meaning, kind});
    }
    if (!hasSuffix)
        return {};

    // Match suffixes from the end so dropping a vowel cannot shift a boundary.
    const bool turkic = evidence.contains(u'İ') || evidence.contains(u'ı');
    QStringList forms;
    QString next;
    auto end = spelling.size();
    for (qsizetype i = parsed.size() - 1; i >= 0; --i) {
        const auto &part = parsed.at(i);
        auto lettersEnd = end;
        if (!next.isEmpty() && lettersEnd > 0 && apostrophe(spelling.at(lettersEnd - 1)) &&
            !apostrophe(part.text.back()))
            --lettersEnd; // An omitted apostrophe stays with the part on its left.
        const auto start = i == 0 ? 0 : lettersEnd - part.text.size();
        if (start >= lettersEnd || start < 0)
            return {};
        const auto text = fold(part.text, turkic);
        if (!matchesPart(text, fold(spelling.mid(start, lettersEnd - start), turkic), next, i == 0))
            return {};
        forms.prepend(spelling.mid(start, end - start));
        next = text;
        end = start;
    }

    QVariantList result;
    for (qsizetype i = 0; i < parsed.size(); ++i) {
        const auto &part = parsed.at(i);
        const auto &form = forms.at(i);
        if (form != part.text && listsSuffixVariants(part.meaning, form, part.kind == "suffix"))
            return {};
        // Softened k belongs to the morpheme the model split it from.
        if (part.kind == "link" && part.text.front().toLower() == u'ğ') {
            auto previous = result.last().toMap();
            previous["text"] = previous.value("text").toString() + form;
            result.last() = previous;
        } else {
            result.append(QVariantMap{{"text", form}, {"meaning", part.meaning}, {"kind", part.kind}});
        }
    }
    return result;
}
