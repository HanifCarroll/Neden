#pragma once
#include <QJsonArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace ExplanationResponse {
// Render complete fields from a streamed JSON answer. Older Markdown answers pass through.
QString markdown(const QString &response, bool includeReferences = true);
using GlossRows = QMap<QString, QVariantList>;
QJsonArray breakdownItems(const QString &response);
QVariantList breakdownEntries(const QString &response, const GlossRows &repaired = {});
QStringList rejectedGlossWords(const QString &response);
bool isComplete(const QString &response);
}
