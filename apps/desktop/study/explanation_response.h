#pragma once
#include <QJsonArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace ExplanationResponse {
// Render complete fields from a streamed JSON answer. Older Markdown answers pass through.
QString markdown(const QString &response, bool includeReferences = true, const QString &profile = {});
using GlossRows = QMap<QString, QVariantList>;
QJsonArray breakdownItems(const QString &response);
QVariantList breakdownEntries(const QString &response, const GlossRows &repaired = {}, const QString &profile = {});
QStringList rejectedGlossWords(const QString &response, const QString &profile = {});
bool isComplete(const QString &response);
}
