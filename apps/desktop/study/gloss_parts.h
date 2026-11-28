#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QVariantList validated(const QString &word, const QJsonValue &value);

inline const auto prompt = QStringLiteral(
    "\nInclude parts for suffixed words only: 2–12 [text, meaning, kind] triples, one stem followed by "
    "one part per suffix or buffer consonant. Never merge suffixes. Joined in order, the parts must spell "
    "the word exactly, letter for letter. Label each part's own meaning in 1–3 words in explanationLanguage. "
    "Kinds: stem, suffix, link. Use link only for one meaningless buffer consonant (Turkish y, n, s, or ş; "
    "label it 'link' in English). Possessive and case vowels are suffixes. Keep softened k in its suffix "
    "(dık → dığ, ecek → eceğ); ğ is never a link. "
    "\nTurkish parts examples:\nokumadıysam: [[\"oku\",\"read\",\"stem\"],[\"ma\",\"not\",\"suffix\"],"
    "[\"dı\",\"past\",\"suffix\"],[\"y\",\"link\",\"link\"],[\"sa\",\"if\",\"suffix\"],[\"m\",\"I\","
    "\"suffix\"]]. "
    "\nKitaplarını: "
    "[[\"Kitap\",\"book\",\"stem\"],[\"lar\",\"plural\",\"suffix\"],[\"ı\",\"their\",\"suffix\"],"
    "[\"n\",\"link\",\"link\"],[\"ı\",\"object\",\"suffix\"]].");
} // namespace GlossParts
