#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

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

const QRegularExpression nonLetters(R"([^\p{L}]+)");

QStringList contentWords(const QString &meaning) {
    static const QSet<QString> stopWords{"the", "a", "an", "of", "to", "in", "at", "on", "for", "and", "or"};
    auto words = meaning.toCaseFolded().split(nonLetters, Qt::SkipEmptyParts);
    words.removeIf([](const QString &word) { return stopWords.contains(word); });
    return words;
}

bool sameMeaning(const Part &first, const Part &second) {
    return first.meaning.toCaseFolded() == second.meaning.toCaseFolded();
}

bool suffixShape(const QString &folded) {
    static const QRegularExpression pattern = [] {
        auto shapes = QStringLiteral(R"(
            m n k z r t ş
            I A yI yA nI nA sI
            Im In Iz ImIz InIz mIz nIz yIm yIn yIz yInIz sIn sInIz sInlAr lAr lArI
            DA nDA DAn nDAn nIn lA ylA ki kü CA CI CIK lI sIz lIK DIr IK Iş yIş IcI yIcI ncI IncI
            lAş lAn Al Il It Ir Ar şAr
            mA mAz AmA yAmA Abil yAbil Iyor yor AcAK yAcAK mIş ymIş DI yDI sA ysA ken yken mAlI
            AyIm yAyIm AlIm yAlIm lIm Ip yIp ArAK yArAK IncA yIncA DIK An yAn mAK AsI yAsI
            mAdAn mAksIzIn DIKçA AlI yAlI mI
        )")
                          .simplified();
        shapes.replace(u'A', "[ae]")
            .replace(u'I', "[ıiuü]")
            .replace(u'D', "[dt]")
            .replace(u'C', "[cç]")
            .replace(u'K', "[kğ]")
            .replace(u' ', u'|');
        return QRegularExpression(QStringLiteral("\\A(?:") + shapes + ")\\z");
    }();
    return pattern.match(folded).hasMatch();
}

bool vowelSharesMeaning(const Part &first, const Part &second, bool turkic) {
    if (first.text.size() != 1 || !vowel(fold(first.text, turkic).front()))
        return false;
    const auto nextWords = contentWords(second.meaning);
    for (const auto &word : contentWords(first.meaning)) {
        if (nextWords.contains(word))
            return true;
    }
    return false;
}

QList<Part> joinGlossPieces(const QList<Part> &parts, bool turkic) {
    QList<Part> joined;
    for (const auto &part : parts) {
        if (!joined.isEmpty()) {
            auto &previous = joined.last();
            if (previous.kind == "stem" && part.kind == "stem" && sameMeaning(previous, part)) {
                previous.text += part.text;
                continue;
            }
            if (previous.kind == "suffix" && part.kind == "suffix" &&
                suffixShape(fold(previous.text + part.text, turkic)) &&
                (sameMeaning(previous, part) || vowelSharesMeaning(previous, part, turkic))) {
                previous.text += part.text;
                previous.meaning = part.meaning;
                continue;
            }
        }
        joined.append(part);
    }
    return joined;
}

bool fusedSuffix(const Part &part, const Part *next, bool turkic) {
    if (part.kind != "suffix")
        return false;
    const auto text = fold(part.text, turkic);
    if (suffixShape(text))
        return false;
    // A separate ğ link can finish a softened suffix without changing how it aligns.
    if (next && next->kind == "link" && next->text.front().toLower() == u'ğ' && suffixShape(text + u'ğ'))
        return false;
    for (qsizetype i = 1; i < text.size(); ++i) {
        if (suffixShape(text.left(i)) && suffixShape(text.mid(i)))
            return true;
    }
    return false;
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

bool matchesPart(const QString &text, const QString &form, QStringView next, bool stem) {
    if (text == form)
        return true;
    if (form.isEmpty())
        return false;
    while (!next.isEmpty() && apostrophe(next.front()))
        next = next.mid(1);
    const bool beforeVowel = !next.isEmpty() && vowel(next.front());
    if (beforeVowel && text.size() == form.size() && softened(text.back()) == form.back() &&
        text.chopped(1) == form.chopped(1))
        return true;
    if (!stem)
        return false;

    // The end of the stem is already fixed by the suffixes to its right.
    if (beforeVowel && text.size() >= 3 && vowel(text.at(text.size() - 2)) && text.back().isLetter() &&
        !vowel(text.back()) && text.chopped(2) + text.back() == form)
        return true;
    if ((text.back() == u'a' || text.back() == u'e') && !next.isEmpty() &&
        (next.startsWith(u"yor") || (highVowel(next.front()) && next.mid(1).startsWith(u"yor")))) {
        const auto base = text.chopped(1);
        return form == base || (highVowel(form.back()) && form.chopped(1) == base);
    }
    return false;
}
} // namespace

QString GlossParts::letterSpan(const QString &word) {
    static const QRegularExpression pattern(
        R"(\A[^\p{L}\p{M}]*([\p{L}\p{M}](?:[\p{L}\p{M}'’]*[\p{L}\p{M}])?)[^\p{L}\p{M}]*\z)");
    return pattern.match(word.normalized(QString::NormalizationForm_C)).captured(1);
}

QVariantList GlossParts::validated(const QString &word, const QJsonValue &value) {
    const auto parts = value.toArray();
    if (parts.size() < 2 || parts.size() > 12 || word.isEmpty() || word.size() > 100)
        return {};

    const auto spelling = letterSpan(word);
    if (spelling.isEmpty())
        return {};
    static const QRegularExpression invalidPart(R"([^\p{L}\p{M}'’])");
    QList<Part> parsed;
    QString evidence = spelling;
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
        if (text.isEmpty() || text.size() > 100 || invalidPart.match(text).hasMatch() || meaning.isEmpty() ||
            rawMeaning.size() > 48 || meaning.count(u' ') > 2)
            return {};
        for (const auto character : rawMeaning) {
            if (character.category() == QChar::Other_Control)
                return {};
        }

        if ((kind != "stem" && kind != "suffix" && kind != "link") ||
            (kind == "link" && (text.toUcs4().size() != 1 || !QChar::isLetter(text.toUcs4().first()))))
            return {};
        evidence += text;
        if (kind == "link" && !parsed.isEmpty() && text.front().toLower() == u'ğ') {
            auto &previous = parsed.last().text;
            const auto last = previous.back().toLower();
            if (last == u'k' || last == u'g') {
                previous[previous.size() - 1] = u'ğ';
                continue;
            }
        }
        parsed.append({text, meaning, kind});
    }
    const bool turkic = evidence.contains(u'İ') || evidence.contains(u'ı');
    static const QSet<QString> frozen{"vallahi",    "valla", "vallaha", "billahi", "hiçbir", "değil", "işte",
                                      "birdenbire", "neyse", "yanlış",  "ısmarla", "yoğun",  "diye"};
    if (frozen.contains(fold(QString(spelling).remove(nonLetters), turkic)))
        return {};

    parsed = joinGlossPieces(parsed, turkic);
    for (qsizetype i = 1; i < parsed.size(); ++i) {
        const auto &previous = parsed.at(i - 1);
        const auto &part = parsed.at(i);
        if (previous.kind != "link" && part.kind != "link" && sameMeaning(previous, part))
            return {};
    }
    for (qsizetype i = 0; i < parsed.size(); ++i) {
        const auto *next = i + 1 < parsed.size() ? &parsed.at(i + 1) : nullptr;
        if (fusedSuffix(parsed.at(i), next, turkic))
            return {};
    }
    if (parsed.size() < 2)
        return {};
    qsizetype stemCount = 0;
    while (stemCount < parsed.size() && parsed.at(stemCount).kind == "stem")
        ++stemCount;
    if (stemCount == 0) {
        auto particle = parsed.first().text;
        particle.remove(u'\'').remove(u'’');
        if (parsed.first().kind != "suffix" || particle.toUcs4().size() < 2)
            return {};
    }
    const auto lead = qMax(qsizetype(1), stemCount);
    bool hasEnding = false;
    for (qsizetype i = lead; i < parsed.size(); ++i) {
        const auto &kind = parsed.at(i).kind;
        if (kind != "suffix" && kind != "link")
            return {};
        hasEnding |= kind == "suffix";
    }
    if (!hasEnding)
        return {};

    // Match suffixes from the end so dropping a stem vowel cannot shift their boundaries.
    QStringList forms(parsed.size());
    QString next;
    auto end = spelling.size();
    const auto beforeOmittedApostrophe = [&](qsizetype position, const Part &part) {
        while (position > 0 && apostrophe(spelling.at(position - 1)) && !apostrophe(part.text.back()))
            --position;
        return position;
    };
    for (qsizetype i = parsed.size() - 1; i >= lead; --i) {
        const auto &part = parsed.at(i);
        const auto lettersEnd = beforeOmittedApostrophe(end, part);
        const auto start = lettersEnd - part.text.size();
        if (start < 0)
            return {};
        const auto text = fold(part.text, turkic);
        if (!matchesPart(text, fold(spelling.mid(start, lettersEnd - start), turkic), next, false))
            return {};
        forms[i] = spelling.mid(start, end - start);
        next = text;
        end = start;
    }

    qsizetype start = 0;
    for (qsizetype i = 0; i < lead - 1; ++i) {
        const auto &part = parsed.at(i);
        auto nextStart = start + part.text.size();
        if (nextStart >= end ||
            fold(spelling.mid(start, part.text.size()), turkic) != fold(part.text, turkic))
            return {};
        if (!apostrophe(parsed.at(i + 1).text.front())) {
            while (nextStart < end && apostrophe(spelling.at(nextStart)))
                ++nextStart;
        }
        forms[i] = spelling.mid(start, nextStart - start);
        start = nextStart;
    }
    const auto &head = parsed.at(lead - 1);
    const auto lettersEnd = beforeOmittedApostrophe(end, head);
    if (start >= lettersEnd)
        return {};
    const auto headText = fold(head.text, turkic);
    const auto headForm = fold(spelling.mid(start, lettersEnd - start), turkic);
    const auto rest = fold(spelling.mid(end), turkic);
    if (stemCount ? !matchesPart(headText, headForm, rest, true) : headText != headForm)
        return {};
    forms[lead - 1] = spelling.mid(start, end - start);

    for (qsizetype i = 1; i < forms.size(); ++i) {
        while (!forms[i].isEmpty() && apostrophe(forms[i].front())) {
            forms[i - 1] += forms[i].front();
            forms[i].remove(0, 1);
        }
    }
    QVariantList result;
    for (qsizetype i = 0; i < parsed.size(); ++i) {
        const auto &part = parsed.at(i);
        const auto &form = forms.at(i);
        const bool suffix = part.kind == "suffix";
        if (form.isEmpty() || listsSuffixVariants(part.meaning, part.text, suffix) ||
            (form != part.text && listsSuffixVariants(part.meaning, form, suffix)))
            return {};
        result.append(QVariantMap{{"text", form}, {"meaning", part.meaning}, {"kind", part.kind}});
    }
    return result;
}

QVariantList GlossParts::displayed(const QString &word, const QJsonValue &value) {
    QVariantList result;
    for (const auto &entry : validated(word, value)) {
        const auto part = entry.toMap();
        const auto text = part.value("text").toString();
        // Keep the existing display: ğ belongs to the preceding morpheme, not a buffer.
        if (!result.isEmpty() && part.value("kind") == "link" && text.front().toLower() == u'ğ') {
            auto previous = result.last().toMap();
            previous["text"] = previous.value("text").toString() + text;
            result.last() = previous;
        } else {
            result.append(entry);
        }
    }
    return result;
}
