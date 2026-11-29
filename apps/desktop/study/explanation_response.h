#pragma once
#include <QString>
#include <QVariantList>

namespace ExplanationResponse {
// Render complete fields from a streamed JSON answer. Older Markdown answers pass through.
QString markdown(const QString &response, bool includeReferences = true);
QVariantList breakdownEntries(const QString &response);
bool isComplete(const QString &response);
}
