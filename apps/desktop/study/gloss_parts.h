#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QString letterSpan(const QString &word);
QVariantList validated(const QString &word, const QJsonValue &value);
QVariantList displayed(const QString &word, const QJsonValue &value);

inline const auto spellingPrompt = QStringLiteral(
    "Copy each part's letters from the word itself, never from the dictionary form, even when a sound "
    "changes: kitabı starts with kitab (not kitap), gidiyor with gid (not git), şehri with şehr (not "
    "şehir), başlıyor splits as başl + ıyor, and yapacağım has acağ (not acak). Keep a name's apostrophe "
    "on the stem: İstanbul' + da. A word counts as suffixed whenever any ending is attached, including "
    "pronouns, place words and very common words: benim is ben + im, bizim is biz + im, burada is bura + "
    "da, önde is ön + de, olur is ol + ur, demek is de + mek. Short verbs and derived words count too: "
    "geldi is gel + di, aldım is al + dı + m, evli is ev + li, balıkçı is balık + çı. Write each suffix "
    "once; the parts together have exactly the word's letters, no more. After a vowel, your is only n, a "
    "suffix, not a link: kafan is kafa + n (your), kafanı is kafa + n (your) + ı (object). Each meaning "
    "gives one sense in plain words: no slash, no second option, and no English suffix such as -ing or "
    "-less.");

inline const auto prompt =
    QStringLiteral(
        "\nGive every breakdown entry parts. For a word without suffixes, parts is []. For a suffixed word, "
        "parts is 2–12 [text, meaning, kind] triples, one stem followed by one part per suffix or buffer "
        "consonant. Never merge suffixes. Joined in order, the parts must spell the word exactly, letter "
        "for letter. ") +
    spellingPrompt +
    QStringLiteral(
        " Label each part's own meaning in 1–3 words in explanationLanguage. "
        "Never list suffix variants in a meaning. Kinds: stem, suffix, link. Use link only for one "
        "meaningless buffer consonant (Turkish y, n, s, or ş; "
        "label it 'link' in English). Possessive and case vowels are suffixes. "
        "\nTurkish parts examples:\nokumadıysam: [[\"oku\",\"read\",\"stem\"],[\"ma\",\"not\",\"suffix\"],"
        "[\"dı\",\"past\",\"suffix\"],[\"y\",\"link\",\"link\"],[\"sa\",\"if\",\"suffix\"],[\"m\",\"I\","
        "\"suffix\"]]. "
        "\nKitaplarını: "
        "[[\"Kitap\",\"book\",\"stem\"],[\"lar\",\"plural\",\"suffix\"],[\"ı\",\"their\",\"suffix\"],"
        "[\"n\",\"link\",\"link\"],[\"ı\",\"object\",\"suffix\"]].");
} // namespace GlossParts
