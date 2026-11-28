#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QVariantList validated(const QString &word, const QJsonValue &value);

inline const auto prompt = QStringLiteral(
    "\nOmit parts for unsuffixed words. Otherwise give 2–12 [text, meaning, kind] triples in order: "
    "one stem, then one part per suffix or buffer consonant. Never merge suffixes. Copy exact letters "
    "without added hyphens or vowel-harmony variants. Label each part's own meaning in 1–3 words in "
    "explanationLanguage. Kinds: stem, suffix, link. Use link only for a single meaningless buffer "
    "consonant (Turkish y, n, s, or ş; label it 'link' in English). Possessive and case vowels are suffixes. "
    "\nTurkish parts examples:\nokumadıysam: [[\"oku\",\"read\",\"stem\"],[\"ma\",\"not\",\"suffix\"],"
    "[\"dı\",\"past\",\"suffix\"],[\"y\",\"link\",\"link\"],[\"sa\",\"if\",\"suffix\"],[\"m\",\"I\","
    "\"suffix\"]]. "
    "\nKitaplarını: "
    "[[\"Kitap\",\"book\",\"stem\"],[\"lar\",\"plural\",\"suffix\"],[\"ı\",\"their\",\"suffix\"],"
    "[\"n\",\"link\",\"link\"],[\"ı\",\"object\",\"suffix\"]].");
} // namespace GlossParts
