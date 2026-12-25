#include "conversation.h"
#include "explanation_response.h"
#include "hosted_context.h"
#include "language_profile.h"
#include <QJsonDocument>
#include <stdexcept>

namespace {
QString historyAnswer(const QString &answer, const QString &profile) {
    const auto readable = ExplanationResponse::markdown(answer, false, profile).trimmed();
    return readable.isEmpty() ? answer : readable;
}
} // namespace

void Conversation::begin(const QJsonObject &context) {
    const auto selection = context.value("selection").toString();
    if (selection.trimmed().isEmpty() || selection.size() > 4000 ||
        QJsonDocument(context).toJson(QJsonDocument::Compact).size() > 32000) {
        throw std::runtime_error(
            "The selected phrase or its complete subtitle context exceeds the request limit.");
    }

    clear();
    frozenContext = context;
    history.append(ConversationTurn{});
    startLatest();
}

void Conversation::followUp(const QString &question) {

    // 1. Validate the explicit question before changing completed conversation history.
    const QString trimmed = question.trimmed();
    if (empty())
        throw std::runtime_error("Select a subtitle phrase before asking a follow-up.");
    if (active)
        throw std::runtime_error("Wait for the current answer or stop it first.");
    if (trimmed.isEmpty() || trimmed.size() > 2000)
        throw std::runtime_error("A question must contain 1–2,000 characters.");
    if (history.size() >= 20)
        throw std::runtime_error("This conversation has reached 20 turns. Select a phrase to start another.");

    // 2. Roll back the question if the full request would exceed its limit.
    ConversationTurn turn;
    turn.question = trimmed;
    history.append(turn);
    try {
        startLatest();
    } catch (...) {
        history.removeLast();
        throw;
    }
}

void Conversation::retry() {
    if (active || empty() || (latest().status != "failed" && latest().status != "incomplete")) {
        throw std::runtime_error("There is no interrupted or failed answer to retry.");
    }

    startLatest();
}

QJsonArray Conversation::messages() const {

    // 1. Keep the original subtitle and language context frozen across follow-ups.
    auto context = frozenContext;
    const auto selection = context.take("selection");
    const auto profile = context.value("languageProfile").toString();
    const QJsonObject task{{"selection", selection}, {"context", context}};
    QJsonArray messages{
        QJsonObject{
            {"role", "system"},
            {"content", LanguageProfile::prompt(history.size() > 1 ? "followup" : "explanation", profile)}},
        QJsonObject{{"role", "user"},
                    {"content", QString::fromUtf8(QJsonDocument(task).toJson(QJsonDocument::Compact))}}};

    // 2. Include only completed turns, then the current question; partial answers are never facts.
    for (int index = 0; index + 1 < history.size(); ++index) {
        const auto &turn = history[index];
        if (turn.status != "complete")
            continue;

        if (index > 0)
            messages.append(QJsonObject{{"role", "user"}, {"content", turn.question}});
        messages.append(QJsonObject{{"role", "assistant"}, {"content", historyAnswer(turn.answer, profile)}});
    }
    if (history.size() > 1)
        messages.append(QJsonObject{{"role", "user"}, {"content", latest().question}});
    return messages;
}

void Conversation::startLatest() {
    if (QJsonDocument(messages()).toJson(QJsonDocument::Compact).size() > 100000) {
        throw std::runtime_error(
            "The complete conversation exceeds the request limit. Nothing was truncated or sent.");
    }

    auto &turn = history.last();
    turn.answer.clear();
    turn.error.clear();
    turn.provider.clear();
    turn.fallback = false;
    turn.status = "streaming";
    active = true;
}

void Conversation::append(const QString &text) {
    if (!active)
        return;

    auto &turn = history.last();
    if ((turn.answer + text).toUtf8().size() > 64 * 1024) {
        throw std::runtime_error("The answer exceeded 64 KiB. The partial answer remains incomplete.");
    }
    turn.answer += text;
}

void Conversation::finish(const QString &status, const QString &error) {
    if (empty())
        return;

    auto &turn = history.last();
    turn.status = status;
    turn.error = error;
    active = false;
}

void Conversation::setProvider(const QString &name, bool fallback) {
    if (empty())
        return;

    history.last().provider = name;
    history.last().fallback = fallback;
}

QVariantList Conversation::turns() const {
    QVariantList result;
    for (const auto &turn : history) {
        result.append(QVariantMap{{"question", turn.question},
                                  {"answer", turn.answer},
                                  {"status", turn.status},
                                  {"error", turn.error},
                                  {"provider", turn.provider},
                                  {"fallback", turn.fallback}});
    }
    return result;
}

void Conversation::clear() {
    active = false;
    frozenContext = {};
    history.clear();
}

QJsonObject Conversation::hostedRequest() const {
    if (history.isEmpty())
        throw std::runtime_error("Select a subtitle first.");
    const auto context = hostedLanguageContext(frozenContext);
    QJsonObject request{{"operation", history.size() == 1 ? "explain" : "followup"}, {"context", context}};
    if (history.size() == 1)
        request.insert("explanationFormat", "aligned");
    if (history.size() > 1) {
        const auto profile = context.value("languageProfile").toString();
        QJsonArray completed;
        for (int index = 0; index + 1 < history.size(); ++index) {
            const auto &turn = history.at(index);
            if (turn.status == "complete")
                completed.append(QJsonObject{{"question", turn.question},
                                             {"answer", historyAnswer(turn.answer, profile)}});
        }
        if (completed.isEmpty() || completed.size() > 10)
            throw std::runtime_error("Start a new explanation. Hosted follow-ups need a completed answer and "
                                     "allow ten previous turns.");
        request.insert("history", completed);
        request.insert("question", latest().question);
    }
    return request;
}
