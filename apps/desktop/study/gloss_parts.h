#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QVariantList validated(const QString &word, const QJsonValue &value);

inline const auto prompt = QStringLiteral(
    "\nInclude parts for suffixed words only: 2–12 [text, meaning, kind] triples, one stem followed by "
    "one part per suffix or buffer consonant. Never merge suffixes. Joined in order, the parts must spell "
    "the word exactly, letter for letter. Copy each part's letters from the word itself, never from the "
    "dictionary form, even when a sound changes: kitabı starts with kitab (not kitap), gidiyor with gid "
    "(not git), şehri with şehr (not şehir), başlıyor splits as başl + ıyor, and yapacağım has acağ "
    "(not acak). Keep a name's apostrophe on the stem: İstanbul' + da. "
    "Label each part's own meaning in 1–3 words in explanationLanguage. "
    "Never list suffix variants in a meaning. Kinds: stem, suffix, link. Use link only for one meaningless buffer consonant (Turkish y, n, s, or ş; "
    "label it 'link' in English). Possessive and case vowels are suffixes. "
    "\nTurkish parts examples:\nokumadıysam: [[\"oku\",\"read\",\"stem\"],[\"ma\",\"not\",\"suffix\"],"
    "[\"dı\",\"past\",\"suffix\"],[\"y\",\"link\",\"link\"],[\"sa\",\"if\",\"suffix\"],[\"m\",\"I\","
    "\"suffix\"]]. "
    "\nKitaplarını: "
    "[[\"Kitap\",\"book\",\"stem\"],[\"lar\",\"plural\",\"suffix\"],[\"ı\",\"their\",\"suffix\"],"
    "[\"n\",\"link\",\"link\"],[\"ı\",\"object\",\"suffix\"]].");
} // namespace GlossParts
