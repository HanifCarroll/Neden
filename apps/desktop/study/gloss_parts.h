#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QVariantList validated(const QString &word, const QJsonValue &value);

inline const auto prompt = QStringLiteral(
    " For any stem with suffixes, add parts as [text, meaning, kind] triples in spelling order (maximum 12). "
    "Use the exact consecutive letters of the word, without hyphens or vowel-harmony variants. Give each "
    "part "
    "a 1–3 word label in explanationLanguage. Use stem first, suffix for an ending, and link for a "
    "meaningless "
    "buffer letter (label it 'link' in English, or its equivalent). Omit parts for words without suffixes. "
    "Turkish gazetedir: [[\"gazete\",\"newspaper\",\"stem\"],[\"dir\",\"is\",\"suffix\"]].");
} // namespace GlossParts
