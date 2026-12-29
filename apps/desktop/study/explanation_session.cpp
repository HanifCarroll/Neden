#include "explanation_session.h"
#include "gloss_parts.h"
#include "network_error.h"
#include "word_lookup.h"
#include <QJsonDocument>
#include <QTimer>
#include <stdexcept>
namespace {
constexpr qsizetype maximumResponse = 8 * 1024 * 1024;
}
ExplanationSession::ExplanationSession(AppSettings &preferences, AiClient::CredentialReader credentialReader,
                                       QObject *parent, QString alternateApiEndpoint)
    : QObject(parent), settings(preferences), aiClient(std::move(credentialReader)),
      alternateEndpoint(std::move(alternateApiEndpoint)) {
    if (!AiClient::allowedEndpoint(QUrl(alternateEndpoint)))
        throw std::invalid_argument("Invalid alternate API endpoint.");
    connect(&settings, &AppSettings::changed, this, &ExplanationSession::stop);
}

void ExplanationSession::explain(const QString &selection, const QString &context) {
    explainContext(QJsonObject{{"selection", selection},
                               {"sourceCue", context},
                               {"sourceLanguage", settings.sourceLanguage()},
                               {"explanationLanguage", settings.explanationLanguage()}});
}

void ExplanationSession::explainTarget(const StudyTarget &target) {
    begin(target, target.json());
}
void ExplanationSession::explainContext(const QJsonObject &context) {
    begin(StudyTarget::fromJson(context), context);
}
void ExplanationSession::begin(const StudyTarget &target, const QJsonObject &context) {
    stop();
    try {
        conversation.begin(context);
        repairedGlosses.clear();
        activeTarget = target;
        subjectText = target.selection;
        subjectContext = target.sourceCue;
        launchConversation();
    } catch (const std::exception &error) {
        requestState = "failed";
        setMessage(QString::fromUtf8(error.what()));
    }
}

bool ExplanationSession::followUp(const QString &question) {
    try {
        conversation.followUp(question);
        launchConversation();
        return true;
    } catch (const std::exception &error) {
        setMessage(QString::fromUtf8(error.what()));
        return false;
    }
}

void ExplanationSession::launchConversation(bool fallback) {

    // 1. Build the entire frozen context and completed conversation; never truncate it.
    answerText.clear();
    requestState = "loading";
    if (!fallback)
        emit replyStarted();
    const quint64 requestGenerationAtStart = ++requestGeneration;
    fallbackWaiting = !aiClient.usesHostedAccount() && !fallback && settings.learningJson().value("fallbackEnabled").toBool();
    if (fallbackWaiting) {
        QTimer::singleShot(5000, this, [this, requestGenerationAtStart] {
            if (requestGenerationAtStart != requestGeneration || !fallbackWaiting ||
                !answerText.trimmed().isEmpty())
                return;

            // Only an explicitly enabled fallback can replace an unanswered attempt.
            if (aiReply) {
                auto *previous = aiReply.data();
                aiReply = nullptr;
                previous->disconnect(this);
                previous->abort();
                previous->deleteLater();
            }
            aiClient.resetConnections();
            launchConversation(true);
        });
    }
    try {
        const bool useLunaFirst = settings.learningJson().value("primaryProvider").toString() == "luna";
        const bool luna = fallback ? !useLunaFirst : useLunaFirst;
        const bool hosted = aiClient.usesHostedAccount();
        const QString endpoint = luna ? alternateEndpoint : settings.endpoint();
        const QString model = luna ? "gpt-6-luna" : settings.model();
        const bool noKeyRequired = !luna && settings.learning().noKeyRequired;
        ChatRequest request;
        request.endpoint = endpoint;
        request.model = model;
        request.messages = conversation.messages();
        request.requireJsonResponse = conversation.turns().size() == 1;
        if (request.requireJsonResponse) request.maxTokens = 2500;
        if (hosted)
            request.hostedBody = conversation.hostedRequest();
        request.noKeyRequired = noKeyRequired;
        conversation.setProvider(hosted ? "Neden Cloud" : model, fallback);

        // 2. Bind chunks, completion and cancellation to this exact network reply.
        pendingEvents.clear();
        stream = {};
        requestState = "loading";
        statusText = "Requesting explanation…";
        auto *reply = aiClient.post(request, luna ? lunaCredentialReader : AiClient::CredentialReader{});
        aiReply = reply;
        connect(reply, &QNetworkReply::readyRead, this, &ExplanationSession::consumeEvents);
        const auto finish = [this, reply, hosted, luna, endpoint, model, noKeyRequired] {
            if (aiReply != reply) {
                reply->deleteLater();
                return;
            }

            consumeEvents();
            if (aiReply != reply)
                return;
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool responseEndedNormally = reply->error() == QNetworkReply::NoError && code == 200;
            if (!responseEndedNormally) {
                if (code == 0)
                    aiClient.resetConnections();
                requestState = answerText.isEmpty() ? "failed" : "incomplete";
                statusText = hostedFailureMessage(
                    reply, pendingEvents, networkFailureMessage(code, reply->error(), "Explanation failed"));
            } else if (!stream.complete() || answerText.isEmpty() ||
                       (conversation.turns().size() == 1 && !ExplanationResponse::isComplete(answerText))) {
                requestState = "incomplete";
                statusText = "The response ended before a complete answer arrived.";
            } else {
                requestState = "complete";
                statusText = "Explanation complete. Review it before saving a flashcard.";
            }
            if (fallbackWaiting && answerText.trimmed().isEmpty() && requestState != "complete") {
                requestState = "loading";
                statusText = "The primary attempt ended without an answer. Waiting for the enabled "
                             "5-second fallback…";
            } else {
                fallbackWaiting = false;
                conversation.finish(requestState, requestState == "complete" ? QString() : statusText);
            }
            aiReply = nullptr;
            reply->deleteLater();
            const bool sameProvider =
                hosted == aiClient.usesHostedAccount() &&
                (hosted || (!luna && endpoint == settings.endpoint() && model == settings.model() &&
                            noKeyRequired == settings.learning().noKeyRequired));
            if (responseEndedNormally && (requestState == "complete" || requestState == "incomplete") &&
                sameProvider && conversation.latest().question.isEmpty())
                repairBreakdown();
            if (requestState == "complete")
                emit responseCompleted(answerText);
            emit changed();
        };
        connect(reply, &QNetworkReply::finished, this, finish);
        if (firstDataTimeout > 0) {
            QTimer::singleShot(firstDataTimeout, reply, [this, reply, requestGenerationAtStart] {
                if (aiReply != reply || requestGeneration != requestGenerationAtStart ||
                    !answerText.trimmed().isEmpty() || fallbackWaiting)
                    return;
                ++requestGeneration;
                aiReply = nullptr;
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
                aiClient.resetConnections();
                pendingEvents.clear();
                requestState = "failed";
                statusText = "The AI provider did not respond in time. Choose Try again.";
                conversation.finish(requestState, statusText);
                emit changed();
            });
        }
        QTimer::singleShot(120000, reply, [this, reply] {
            if (aiReply == reply) {
                stop();
                aiClient.resetConnections();
                setMessage("Request timed out; any partial answer is incomplete.");
            }
        });
        emit changed();
    } catch (const std::exception &error) {
        if (fallbackWaiting) {
            requestState = "loading";
            setMessage("The primary connection is unavailable. Waiting for the enabled 5-second fallback…");
        } else {
            requestState = "failed";
            conversation.finish("failed");
            setMessage(QString::fromUtf8(error.what()));
        }
    }
}

void ExplanationSession::consumeEvents() {
    if (!aiReply)
        return;

    const auto *replyAtStart = aiReply.data();
    const auto generationAtStart = requestGeneration;
    const auto bytes = aiReply->readAll();
    if (aiReply->property("nedenHosted").toBool() &&
        aiReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400) {
        if (bytes.size() > maximumResponse - pendingEvents.size()) {
            stop();
            setMessage("The response exceeded the size limit; the answer is incomplete.");
        } else {
            pendingEvents += bytes; // Keep the bounded hosted error for the completion handler.
        }
        return;
    }

    // Complete lines are decoded identically regardless of the network's byte boundaries.
    for (const auto &text : stream.append(bytes)) {
        try {
            conversation.append(text);
        } catch (const std::exception &error) {
            stop();
            setMessage(QString::fromUtf8(error.what()));
            return;
        }
        answerText += text;
        if (!answerText.trimmed().isEmpty())
            fallbackWaiting = false;
        requestState = "streaming";
        emit changed();
        // A direct signal handler may stop or replace this request while deltas remain decoded.
        if (aiReply != replyAtStart || requestGeneration != generationAtStart)
            return;
    }
    if (!stream.error().isEmpty()) {
        stop();
        setMessage(stream.error());
    }
}

QVariantList ExplanationSession::turns() const {
    auto turns = conversation.turns();
    for (qsizetype index = 0; index < turns.size(); ++index) {
        auto turn = turns.at(index).toMap();
        const auto answer = turn.value("answer").toString();
        turn.insert("breakdown", index == 0 ? ExplanationResponse::breakdownEntries(answer, repairedGlosses, activeTarget ? activeTarget->languageProfile : QString())
                                            : ExplanationResponse::breakdownEntries(answer));
        turns[index] = turn;
    }
    return turns;
}

void ExplanationSession::repairBreakdown() {
    if (!activeTarget || !wordLookup)
        return;
    const auto rejected = ExplanationResponse::rejectedGlossWords(answerText, activeTarget ? activeTarget->languageProfile : QString());
    const auto &cue = activeTarget->sourceCue;
    if (rejected.isEmpty() || cue.isEmpty() || cue.size() > 4000)
        return;
    const auto cueWords = WordLookup::glossWordsInCue(cue);
    auto context = activeTarget->json();
    if (QJsonDocument(context).toJson().size() > 32000)
        return;
    const auto endpoint = settings.endpoint();
    const auto model = settings.model();
    const bool noKeyRequired = settings.learning().noKeyRequired;
    QStringList words;
    for (const auto &spelling : rejected) {
        const auto word = cueWords.value(spelling);
        if (word.isEmpty())
            continue;
        const auto parts = wordLookup->cachedGloss(word, context, endpoint, model, noKeyRequired);
        if (!parts.isEmpty())
            repairedGlosses.insert(spelling, parts);
        else if (words.size() < 12)
            words.append(word);
    }
    if (words.isEmpty())
        return;

    try {
        context.insert("selection", words.first());
        glossBatch.reset(words, context.value("languageProfile").toString());
        auto *reply = aiClient.post(WordBatch::request(words, context, endpoint, model, noKeyRequired));
        glossReply = reply;
        connect(reply, &QNetworkReply::readyRead, this, &ExplanationSession::consumeGlossRepair);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (glossReply != reply)
                return;
            consumeGlossRepair();
            if (reply->error() != QNetworkReply::NoError &&
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 0)
                aiClient.resetConnections();
            if (glossReply == reply)
                stopGlossRepair();
        });
    } catch (const std::exception &) {
        glossBatch = {};
    }
}

void ExplanationSession::consumeGlossRepair() {
    if (!glossReply || glossReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        return;
    bool added = false;
    try {
        glossBatch.append(glossReply->readAll());
        const auto entries = glossBatch.entries();
        for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
            const auto parts = entry->card.value("parts").toList();
            const auto spelling = GlossParts::letterSpan(entry.key());
            if (!parts.isEmpty() && !repairedGlosses.contains(spelling)) {
                repairedGlosses.insert(spelling, parts);
                added = true;
            }
        }
    } catch (const std::exception &) {
        stopGlossRepair();
    }
    // Only the presentation changes; history and flashcards keep the original reply.
    if (added)
        emit changed();
}

void ExplanationSession::stopGlossRepair() {
    if (auto *reply = glossReply.data()) {
        glossReply = nullptr;
        reply->disconnect(this);
        if (!reply->isFinished())
            reply->abort();
        reply->deleteLater();
    }
    glossBatch = {};
}

void ExplanationSession::stop() {
    stopGlossRepair();
    if (!aiReply && !fallbackWaiting)
        return;

    ++requestGeneration;
    fallbackWaiting = false;
    if (aiReply) {
        auto *reply = aiReply.data();
        aiReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (answerText.trimmed().isEmpty())
        aiClient.resetConnections();
    pendingEvents.clear();
    requestState = answerText.isEmpty() ? "failed" : "incomplete";
    conversation.finish(requestState, "Stopped");
    statusText = "Stopped. The partial answer has not been marked complete.";
    emit changed();
}

void ExplanationSession::retryExplanation() {
    if (requestState != "failed" && requestState != "incomplete")
        return;

    try {
        conversation.retry();
        launchConversation();
    } catch (const std::exception &error) {
        setMessage(QString::fromUtf8(error.what()));
    }
}

void ExplanationSession::invalidateContext() {
    stop();
    answerText.clear();
    subjectText.clear();
    subjectContext.clear();
    conversation.clear();
    repairedGlosses.clear();
    activeTarget.reset();
    requestState = "idle";
    emit changed();
}
