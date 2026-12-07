#pragma once
#include <QJsonValue>
#include <QString>
#include <QVariantList>

namespace GlossParts {
QString letterSpan(const QString &word);
QVariantList validated(const QString &word, const QJsonValue &value);
QVariantList displayed(const QString &word, const QJsonValue &value);
} // namespace GlossParts
