#include "lookup_history.h"
#include "app_settings.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QUuid>

#include "study_interaction.h"
#include <QTcpServer>
#include <QTcpSocket>

class HistoryPlayback : public PlaybackEngine {
public:
    void open(const QString &, bool) override {}
    void seek(double seconds) override { positionSeconds = seconds; }
    void setPaused(bool paused) override { isPaused = paused; }
    void configure(Option, const QVariant &) override {}
    void addSubtitle(const QString &, bool) override {}
    void rate(double) override {}
    void volume(double) override {}
};
class HistoryServer : public QTcpServer {
public:
    QList<QByteArray> responses;
    QByteArray lastRequestBody;
    int requests = 0;
    int holdRequest = 0;
    qsizetype firstResponsePrefix = 0;
    enum class Ending { Normal, LeaveOpen, Truncate };
    Ending firstResponseEnding = Ending::Normal;
    HistoryServer() {
        if (!listen(QHostAddress::LocalHost))
            qFatal("Cannot start lookup history fixture");
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                auto request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                const auto boundary = request.indexOf("\r\n\r\n");
                if (boundary < 0 || socket->property("sent").toBool())
                    return;
                qsizetype length = 0;
                for (const auto &line : request.left(boundary).split('\n')) {
                    if (line.toLower().startsWith("content-length:"))
                        length = line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
                }
                if (request.size() < boundary + 4 + length)
                    return;
                lastRequestBody = request.mid(boundary + 4, length);
                socket->setProperty("sent", true);
                if (++requests == holdRequest) {
                    held = socket;
                    return;
                }
                respond(socket);
            });
        });
    }
    QString origin() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }
    void release() {
        QVERIFY(held);
        respond(held);
        held.clear();
    }
    void finishFirstResponse() {
        QVERIFY(firstSocket);
        firstSocket->write(firstTail);
        firstSocket->disconnectFromHost();
        firstSocket.clear();
    }
    QJsonObject lastPayload() const {
        const auto messages = QJsonDocument::fromJson(lastRequestBody).object().value("messages").toArray();
        return QJsonDocument::fromJson(messages.at(1).toObject().value("content").toString().toUtf8())
            .object();
    }
    static QByteArray stream(const QString &text, bool finished = true) {
        return "data: " +
               QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{
                                                         {"delta", QJsonObject{{"content", text}}},
                                                         {"finish_reason", finished ? "stop" : ""}}}}})
                   .toJson(QJsonDocument::Compact) +
               (finished ? "\n\ndata: [DONE]\n\n" : "\n\n");
    }

private:
    void respond(QTcpSocket *socket) {
        const auto body = responses.isEmpty() ? QByteArray("{}") : responses.takeFirst();
        const auto ending = requests == 1 ? firstResponseEnding : Ending::Normal;
        const auto length = body.size() + (ending != Ending::Normal);
        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(length) + "\r\n\r\n");
        if (requests == 1 && firstResponsePrefix > 0) {
            firstSocket = socket;
            firstTail = body.mid(firstResponsePrefix);
            socket->write(body.left(firstResponsePrefix));
            return;
        }
        socket->write(body);
        if (ending != Ending::LeaveOpen)
            socket->disconnectFromHost();
    }
    QPointer<QTcpSocket> held, firstSocket;
    QByteArray firstTail;
};

class LookupHistoryTests : public QObject {
    Q_OBJECT
private slots:
    void translationOnlyCompletionDoesNotLogRawJsonAsBreakdown() {
        QTemporaryDir directory;
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configureLearning({{"lookupHistoryEnabled", true}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        timeline.replacePrimary({{0, 4000, "Bir ışık", {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.explainCue(); // Missing credentials prevent a real provider request.
        // Exercise the completion boundary independently of today's strict provider parser.
        study.explanation()->responseCompleted("{\"translation\":\"A light.\"}");
        study.history()->flush();
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        const auto result = QJsonDocument::fromJson(file.readLine()).object().value("result").toObject();
        QCOMPARE(result.value("translation").toString(), QString("A light."));
        QCOMPARE(result.value("breakdown").toString(), QString());
    }
    void cancelledWordGestureAndSecondarySelectionKeepRawPrimaryText() {
        QTemporaryDir directory;
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configureLearning(
            {{"lookupHistoryEnabled", true}, {"sourceLanguage", "tr"}, {"explanationLanguage", "en"}}));
        HistoryPlayback playback;
        playback.seek(1.5);
        SubtitleTimeline timeline;
        timeline.replacePrimary({{1000, 4000, "[Baba] Bir ışık\nÇığ", {}}});
        QFile secondary(directory.filePath("secondary.srt"));
        QVERIFY(secondary.open(QIODevice::WriteOnly));
        secondary.write("1\n00:00:01,200 --> 00:00:03,900\nA light\n");
        secondary.close();
        timeline.load(QUrl::fromLocalFile(secondary.fileName()), SubtitleRole::Secondary);
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.lookupWordAt("A light", 3, true, 1000);
        interaction.closeWordCard(false);
        study.history()->flush();
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto event = QJsonDocument::fromJson(file.readLine()).object();
        QVERIFY(file.atEnd());
        QCOMPARE(event.value("selection").toString(), QString("light"));
        QCOMPARE(event.value("cueText").toString(), QString("[Baba] Bir ışık\nÇığ"));
        QCOMPARE(event.value("secondaryText").toString(), QString("[Baba] Bir ışık\nÇığ"));
        QCOMPARE(event.value("track").toString(), QString("secondary"));
        QCOMPARE(event.value("sourceLanguage").toString(), QString("auto"));
        QCOMPARE(event.value("cueStartSec").toDouble(), 1.2);
        QCOMPARE(event.value("cueEndSec").toDouble(), 3.9);
        QVERIFY(!event.contains("result"));
    }
    void structuredLineResultsContainTranslationAndMarkdownBreakdown() {
        QTemporaryDir directory;
        HistoryServer server;
        const QJsonObject entry{{"word", "gazetedir"},
                                {"text", "it is a newspaper"},
                                {"parts", QJsonArray{QJsonArray{"gazete", "newspaper", "stem"},
                                                     QJsonArray{"dir", "is", "suffix"}}}};
        const QJsonObject response{
            {"translation", "It is a newspaper."},
            {"breakdown", QJsonArray{entry}},
            {"alignment",
             QJsonArray{QJsonObject{{"text", "newspaper"}, {"source", QJsonArray{"gazetedir"}}}}}};
        server.responses = {
            HistoryServer::stream(QString::fromUtf8(QJsonDocument(response).toJson(QJsonDocument::Compact)))};
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(
            study.settings()->configureLearning({{"lookupHistoryEnabled", true}, {"noKeyRequired", true}, {"sourceLanguage", "Turkish"}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        timeline.replacePrimary({{0, 4000, "O yeni gazetedir.", {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.select("gazetedir");
        interaction.commitSelection();
        QTRY_COMPARE(study.explanation()->state(), QString("complete"));
        study.history()->flush();
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto gesture = QJsonDocument::fromJson(file.readLine()).object();
        const auto event = QJsonDocument::fromJson(file.readLine()).object();
        QVERIFY(file.atEnd());
        QCOMPARE(event.value("id"), gesture.value("id"));
        QCOMPARE(event.value("kind").toString(), QString("line"));
        QCOMPARE(event.value("selection").toString(), QString("gazetedir"));
        const auto result = event.value("result").toObject();
        QCOMPARE(result.value("translation").toString(), QString("It is a newspaper."));
        QVERIFY(result.value("breakdown").toString().contains("**gazetedir**"));
        QVERIFY(result.value("breakdown").toString().contains("gazete (newspaper); dir (is)"));
        QVERIFY(!result.value("breakdown").toString().contains("It is a newspaper."));
        QVERIFY(!study.explanation()->context().contains("historyCueText"));
    }
    void studyGesturesLogAllKindsWithFrozenContextAndCachedWords() {
        QTemporaryDir directory;
        HistoryServer server;
        const QJsonArray words{
            QJsonObject{
                {"word", "Bir"}, {"partOfSpeech", "determiner"}, {"meaning", "a"}, {"parts", QJsonArray{}}},
            QJsonObject{
                {"word", "ışık"}, {"partOfSpeech", "noun"}, {"meaning", "light"}, {"parts", QJsonArray{}}}};
        const QJsonObject details{
            {"meaning", "light"}, {"lemma", "ışık"}, {"explanation", "A light."}, {"formNote", ""}};
        server.responses = {
            HistoryServer::stream(QString::fromUtf8(
                QJsonDocument(QJsonObject{{"entries", words}}).toJson(QJsonDocument::Compact))),
            QJsonDocument(
                QJsonObject{
                    {"choices",
                     QJsonArray{QJsonObject{
                         {"finish_reason", "stop"},
                         {"message", QJsonObject{{"content", QString::fromUtf8(QJsonDocument(details).toJson(
                                                                 QJsonDocument::Compact))}}}}}}})
                .toJson(QJsonDocument::Compact),
            HistoryServer::stream("A light."), HistoryServer::stream("Because it is a noun.")};
        {
            StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
            QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
            QVERIFY(study.settings()->configureLearning({{"lookupHistoryEnabled", true},
                                                         {"sourceLanguage", "tr"},
                                                         {"explanationLanguage", "en"},
                                                         {"noKeyRequired", true},
                                                         {"includeSecondary", false}}));
            HistoryPlayback playback;
            playback.seek(1.25);
            SubtitleTimeline timeline;
            timeline.replacePrimary({{1000, 4000, "Bir ışık", {}}});
            QFile secondary(directory.filePath("secondary.srt"));
            QVERIFY(secondary.open(QIODevice::WriteOnly));
            secondary.write("1\n00:00:01,000 --> 00:00:04,000\nA light\n");
            secondary.close();
            timeline.load(QUrl::fromLocalFile(secondary.fileName()), SubtitleRole::Secondary);
            StudyInteraction interaction(playback, timeline);
            interaction.setServices(&study);
            const auto media = directory.filePath("fixture.webm");
            interaction.setMedia(media);
            interaction.lookupWordAt("Bir ışık", 1);
            interaction.lookupWordAt("Bir ışık",
                                     5); // Shares the first batch, but each gesture gets a result.
            QTRY_COMPARE(study.words()->state(), QString("complete"));
            QCOMPARE(study.words()->word(), QString("ışık"));
            interaction.lookupWordAt("Bir ışık", 1); // Cache hit, no additional network request.
            QCOMPARE(study.words()->state(), QString("complete"));
            interaction.lookupWordAt("Bir ışık", 5);
            study.words()->loadDetails();
            QTRY_COMPARE(study.words()->detailsState(), QString("complete"));
            study.words()->loadDetails(); // Opening cached Details is also a gesture.
            interaction.explainCue();
            QTRY_COMPARE(study.explanation()->state(), QString("complete"));
            playback.seek(9);
            interaction.setMedia(directory.filePath("another.webm"));
            QVERIFY(interaction.followUp("Why?"));
            QTRY_COMPARE(study.explanation()->state(), QString("complete"));
            QVERIFY(interaction.saveCard().success);
            QCOMPARE(server.requests, 4);
        } // Shutdown drains the disk queue.
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY2(file.open(QIODevice::ReadOnly), "Study gestures must produce the opt-in JSONL file");
        QMap<QString, QJsonObject> merged;
        QMap<QString, int> writes;
        while (!file.atEnd()) {
            const auto event = QJsonDocument::fromJson(file.readLine()).object();
            QVERIFY(!event.isEmpty());
            const auto id = event.value("id").toString();
            merged[id] = event;
            ++writes[id];
        }
        QCOMPARE(merged.size(), 9); // Four word clicks, two Details, a line, a follow-up and a save.
        QMap<QString, int> kinds;
        for (auto event = merged.begin(); event != merged.end(); ++event) {
            const auto record = event.value();
            const auto kind = record.value("kind").toString();
            ++kinds[kind];
            QCOMPARE(record.value("media").toString(), directory.filePath("fixture.webm"));
            QCOMPARE(record.value("positionSec").toDouble(), 1.25);
            QCOMPARE(record.value("cueText").toString(), QString("Bir ışık"));
            QCOMPARE(record.value("secondaryText").toString(), QString("A light"));
            QVERIFY(record.contains("result"));
            QCOMPARE(writes[event.key()], 2);
            const auto result = record.value("result").toObject();
            if (kind == "word") {
                QCOMPARE(result.value("word"), record.value("selection"));
                QVERIFY(!result.contains("parts")); // An explicitly empty array does not belong in Tekrar.
                QCOMPARE(result.value("meaning").toString(),
                         record.value("selection") == "Bir" ? QString("a") : QString("light"));
            } else if (kind == "followup") {
                QCOMPARE(result.value("question").toString(), QString("Why?"));
                QCOMPARE(result.value("answer").toString(), QString("Because it is a noun."));
            }
        }
        QCOMPARE(kinds.value("word"), 4);
        QCOMPARE(kinds.value("details"), 2);
        QCOMPARE(kinds.value("line"), 1);
        QCOMPARE(kinds.value("followup"), 1);
        QCOMPARE(kinds.value("save"), 1);
    }
    void wordHistoryRecordsSurfaceSpellingForAlignedParts() {
        QTemporaryDir directory;
        HistoryServer server;
        server.responses = {HistoryServer::stream(R"({"entries":[
            {"word":"gidiyoruz","partOfSpeech":"verb","meaning":"we are leaving",
             "parts":[["git","go","stem"],["iyor","progressive","suffix"],["uz","we","suffix"]]}]})")};
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(
            study.settings()->configureLearning({{"lookupHistoryEnabled", true}, {"noKeyRequired", true}, {"sourceLanguage", "Turkish"}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        timeline.replacePrimary({{0, 4000, "gidiyoruz", {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.lookupWordAt("gidiyoruz", 2);
        QTRY_COMPARE(study.words()->state(), QString("complete"));
        study.history()->flush();
        QFile history(directory.filePath("lookups.jsonl"));
        QVERIFY(history.open(QIODevice::ReadOnly));
        const auto gesture = QJsonDocument::fromJson(history.readLine()).object();
        const auto completion = QJsonDocument::fromJson(history.readLine()).object();
        QCOMPARE(completion.value("id"), gesture.value("id"));
        const QJsonArray parts{QJsonObject{{"text", "gid"}, {"meaning", "go"}, {"kind", "stem"}},
                               QJsonObject{{"text", "iyor"}, {"meaning", "progressive"}, {"kind", "suffix"}},
                               QJsonObject{{"text", "uz"}, {"meaning", "we"}, {"kind", "suffix"}}};
        QCOMPARE(completion.value("result").toObject().value("parts").toArray(), parts);
    }

    void incompleteWordRepairKeepsTheKnownMeaning_data() {
        QTest::addColumn<bool>("switchWords");
        QTest::newRow("failed repair") << false;
        QTest::newRow("switch during repair") << true;
    }
    void incompleteWordRepairKeepsTheKnownMeaning() {
        QFETCH(bool, switchWords);
        QTemporaryDir directory;
        HistoryServer server;
        server.responses = {HistoryServer::stream(R"({"entries":[
            {"word":"O","partOfSpeech":"pronoun","meaning":"it","parts":[]},
            {"word":"gazetedir","partOfSpeech":"noun","meaning":"it is a newspaper"}]})")};
        if (switchWords)
            server.holdRequest = 2;
        else
            server.responses.append("data: {\"error\":{}}\n\n");
        server.responses.append(HistoryServer::stream(R"({"entries":[
            {"word":"gazetedir","partOfSpeech":"noun","meaning":"it is a newspaper",
             "parts":[["gazete","newspaper","stem"],["dir","is","suffix"]]}]})"));
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(study.settings()->configureLearning({{"lookupHistoryEnabled", true}, {"noKeyRequired", true}, {"sourceLanguage", "Turkish"}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        const QString cue = "O gazetedir.";
        timeline.replacePrimary({{0, 4000, cue, {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.lookupWordAt(cue, 0);
        QTRY_COMPARE(study.words()->state(), QString("complete"));
        interaction.lookupWordAt(cue, 3);
        QTRY_COMPARE(server.requests, 2);
        if (switchWords) {
            QCOMPARE(study.words()->state(), QString("loading"));
            interaction.lookupWordAt(cue, 0);
            QCOMPARE(study.words()->state(), QString("complete"));
        } else {
            QTRY_COMPARE_WITH_TIMEOUT(study.words()->state(), QString("complete"), 1500);
            QCOMPARE(study.words()->meanings(), QStringList{"it is a newspaper"});
            QVERIFY(study.words()->parts().isEmpty());
        }

        study.history()->flush();
        QFile history(directory.filePath("lookups.jsonl"));
        QVERIFY(history.open(QIODevice::ReadOnly));
        QJsonObject result;
        while (!history.atEnd()) {
            const auto event = QJsonDocument::fromJson(history.readLine()).object();
            if (event.value("selection") == "gazetedir" && event.contains("result"))
                result = event.value("result").toObject();
        }
        QCOMPARE(result.value("meaning").toString(), QString("it is a newspaper"));
        QVERIFY(!result.contains("parts"));
        interaction.lookupWordAt(cue, 3);
        QTRY_COMPARE_WITH_TIMEOUT(server.requests, 3, 1500);
        const auto request = QJsonDocument::fromJson(server.lastRequestBody).object();
        const auto content = request.value("messages").toArray().last().toObject().value("content").toString();
        const auto payload = QJsonDocument::fromJson(content.toUtf8()).object();
        QCOMPARE(payload.value("words").toArray(), QJsonArray{"gazetedir"});
        QTRY_COMPARE(study.words()->state(), QString("complete"));
        QCOMPARE(study.words()->meanings(), QStringList{"it is a newspaper"});
        QCOMPARE(study.words()->parts().size(), 2);
        interaction.lookupWordAt(cue, 0); // The provider's explicit empty array is still a cache hit.
        QCOMPARE(study.words()->state(), QString("complete"));
        QVERIFY(study.words()->parts().isEmpty());
        interaction.lookupWordAt(cue, 3);
        QCOMPARE(study.words()->parts().size(), 2);
        QCOMPARE(server.requests, 3);
    }

    void rejectedWordGlossRetriesOnce_data() {
        QTest::addColumn<bool>("singleton");
        QTest::addColumn<bool>("acceptRepair");
        QTest::newRow("valid repair") << false << true;
        QTest::newRow("rejected repair") << false << false;
        QTest::newRow("singleton still gets a repair") << true << true;
    }

    void rejectedWordGlossRetriesOnce() {
        QFETCH(bool, singleton);
        QFETCH(bool, acceptRepair);
        QTemporaryDir directory;
        HistoryServer server;
        const QString rejected = R"({"word":"Kafanı","partOfSpeech":"noun","meaning":"your head",
            "parts":[["Kafa","head","stem"],["n","your","suffix"],["ı","object","suffix"],["n","your","suffix"],["ı","object","suffix"]]})";
        const QString valid = R"({"word":"Kafanı","partOfSpeech":"verb","meaning":"retry meaning",
            "parts":[["Kafa","head","stem"],["n","your","suffix"],["ı","object","suffix"]]})";
        const QString other =
            singleton ? QString() : R"(,{"word":"al","meaning":"take","partOfSpeech":"verb","parts":[]})";
        server.responses = {
            HistoryServer::stream("{\"entries\":[" + rejected + other + "]}"),
            HistoryServer::stream("{\"entries\":[" + (acceptRepair ? valid : rejected) + "]}")};
        server.holdRequest = 2;
        WordLookup lookup([](const QString &) { return QByteArray(); });
        const QJsonObject context{{"clickedSubtitle", singleton ? "Kafanı" : "Kafanı al."}};
        if (!singleton) {
            lookup.lookupContext("al", context, server.origin(), "fixture", true);
            QTRY_COMPARE(lookup.state(), QString("complete"));
            QCOMPARE(server.requests, 1); // Explicit [] is final.
        }
        lookup.lookupContext("Kafanı", context, server.origin(), "fixture", true);
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(server.lastPayload().value("words").toArray(), QJsonArray{"Kafanı"});
        QCOMPARE(lookup.meanings(), QStringList{"your head"});
        QVERIFY(lookup.parts().isEmpty());
        QSignalSpy ready(&lookup, &WordLookup::cardReady);
        server.release();
        QTRY_VERIFY(ready.count() > 0);
        QCOMPARE(lookup.state(), QString("complete"));
        QCOMPARE(lookup.parts().size(), acceptRepair ? 3 : 0);
        lookup.cancel();
        lookup.lookupContext("Kafanı", context, server.origin(), "fixture", true);
        QTest::qWait(100);
        QCOMPARE(server.requests, 2);
        QCOMPARE(lookup.meanings(), QStringList{"your head"});
        QCOMPARE(lookup.partOfSpeech(), QString("noun"));
        QCOMPARE(lookup.parts().size(), acceptRepair ? 3 : 0);
    }

    void rejectedWordRepairPreservesDetailsAndLookupRecord() {
        QTemporaryDir directory;
        HistoryServer server;
        const auto first = HistoryServer::stream(
            "{\"entries\":[{\"word\":\"Kafanı\",\"partOfSpeech\":\"noun\","
            "\"meaning\":\"your "
            "head\",\"parts\":[[\"Kafa\",\"head\",\"stem\"],[\"nı\",\"object\",\"suffix\"],"
            "[\"nı\",\"object\",\"suffix\"]]}",
            false);
        const auto tail = HistoryServer::stream(
            ",{\"word\":\"kaldır\",\"partOfSpeech\":\"verb\",\"meaning\":\"raise\",\"parts\":[]}]}");
        server.firstResponsePrefix = first.size();
        server.holdRequest = 2; // Details stays pending while the batch ends and the repair runs.
        const auto repair = HistoryServer::stream(R"({"entries":[{"word":"Kafanı","meaning":"retry meaning",
            "partOfSpeech":"verb","parts":[["Kafa","head","stem"],["n","your","suffix"],["ı","object","suffix"]]}]})");
        const QString details = R"({"lemma":"kafa","partOfSpeech":"noun","meaning":"another meaning",
            "explanation":"The listener is the possessor."})";
        const QJsonArray choices{
            QJsonObject{{"finish_reason", "stop"}, {"message", QJsonObject{{"content", details}}}}};
        server.responses = {first + tail, repair, QJsonDocument(QJsonObject{{"choices", choices}}).toJson()};
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(
            study.settings()->configureLearning({{"lookupHistoryEnabled", true}, {"noKeyRequired", true}, {"sourceLanguage", "Turkish"}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        const QString cue = "Kafanı kaldır.";
        timeline.replacePrimary({{0, 4000, cue, {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        interaction.lookupWordAt(cue, 2);
        auto *lookup = study.words();
        QTRY_COMPARE(lookup->meanings(), QStringList{"your head"});
        QVERIFY(lookup->parts().isEmpty());
        lookup->loadDetails();
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(lookup->detailsState(), QString("loading"));
        server.finishFirstResponse();
        QTRY_COMPARE(server.requests, 3);
        QCOMPARE(server.lastPayload().value("words").toArray(), QJsonArray{"Kafanı"});
        QTRY_COMPARE(lookup->parts().size(), 3);
        QCOMPARE(lookup->detailsState(), QString("loading"));
        server.release();
        QTRY_COMPARE(lookup->detailsState(), QString("complete"));
        QCOMPARE(lookup->contextNote(), QString("The listener is the possessor."));
        QCOMPARE(lookup->word(), QString("Kafanı"));
        QCOMPARE(lookup->meanings(), QStringList{"your head"});
        QCOMPARE(lookup->partOfSpeech(), QString("noun"));
        QCOMPARE(lookup->parts().size(), 3);
        study.history()->flush();
        QFile history(directory.filePath("lookups.jsonl"));
        QVERIFY(history.open(QIODevice::ReadOnly));
        QJsonObject result;
        while (!history.atEnd()) {
            const auto record = QJsonDocument::fromJson(history.readLine()).object();
            if (record.value("kind") == "word" && record.contains("result"))
                result = record.value("result").toObject();
        }
        QCOMPARE(result.value("meaning").toString(), QString("your head"));
        QCOMPARE(result.value("partOfSpeech").toString(), QString("noun"));
        QCOMPARE(result.value("parts").toArray().size(), 3);
    }

    void explanationRepairsRejectedGlosses_data() {
        QTest::addColumn<QString>("mode");
        for (const auto *mode : {"repair", "cached", "failed", "rejected", "empty and missing"})
            QTest::newRow(mode) << QString(mode);
    }

    void explanationRepairsRejectedGlosses() {
        QFETCH(QString, mode);
        QTemporaryDir directory;
        HistoryServer server;
        const QString cue = "Kafanı kaldır lütfen.";
        const auto bad = QJsonArray{QJsonArray{"Kafa", "head", "stem"}, QJsonArray{"nı", "object", "suffix"},
                                    QJsonArray{"nı", "object", "suffix"}};
        const auto head = QJsonArray{QJsonArray{"Kafa", "head", "stem"}, QJsonArray{"n", "your", "suffix"},
                                     QJsonArray{"ı", "object", "suffix"}};
        const auto verb = QJsonArray{QJsonArray{"kal", "stay", "stem"}, QJsonArray{"dır", "cause", "suffix"}};
        const bool cacheOnly = mode == "cached";
        const bool empty = mode == "empty and missing";
        const auto entry = [](const QString &word, const QJsonArray &parts) {
            return QJsonObject{{"word", word}, {"partOfSpeech", "noun"}, {"meaning", word}, {"parts", parts}};
        };
        const auto write = [](const QJsonObject &object) {
            return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
        };
        if (cacheOnly) {
            server.responses.append(HistoryServer::stream(
                write({{"entries",
                        QJsonArray{entry("Kafanı", head), entry("kaldır", verb), entry("lütfen", {})}}})));
        }
        const auto original = write(
            {{"translation", "Please raise your head."},
             {"breakdown",
              QJsonArray{
                  QJsonObject{
                      {"word", "-Kafanı,"}, {"text", "your head"}, {"parts", empty ? QJsonArray{} : bad}},
                  QJsonObject{{"word", "kaldır"}, {"text", "raise"}, {"parts", empty ? QJsonArray{} : bad}},
                  QJsonObject{{"word", "lütfen"}, {"text", "please"}},
                  QJsonObject{{"word", "yokmuş"}, {"text", "not in cue"}, {"parts", bad}}}},
             {"alignment", QJsonArray{QJsonObject{{"text", "head"}, {"source", QJsonArray{"-Kafanı,"}}}}}});
        server.responses.append(HistoryServer::stream(original));
        if (!cacheOnly && !empty) {
            server.holdRequest = 2;
            if (mode == "failed")
                server.responses.append("data: {\"error\":{}}\n\n");
            else
                server.responses.append(HistoryServer::stream(
                    write({{"entries", QJsonArray{entry("Kafanı", mode == "repair" ? head : bad),
                                                  entry("kaldır", mode == "repair" ? verb : bad)}}})));
        }
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(
            study.settings()->configureLearning({{"noKeyRequired", true}, {"sourceLanguage", "Turkish"}, {"lookupHistoryEnabled", true}}));
        HistoryPlayback playback;
        SubtitleTimeline timeline;
        timeline.replacePrimary({{0, 4000, cue, {}}});
        StudyInteraction interaction(playback, timeline);
        interaction.setServices(&study);
        interaction.setMedia(directory.filePath("fixture.webm"));
        if (cacheOnly) {
            interaction.lookupWordAt(cue, 2);
            QTRY_COMPARE(study.words()->parts().size(), 3);
        }
        auto *explanation = study.explanation();
        interaction.explainCue();
        QTRY_COMPARE(explanation->state(), QString("complete"));
        const auto row = [&](qsizetype index) {
            const auto entries = explanation->turns().first().toMap().value("breakdown").toList();
            return entries.value(index).toMap().value("parts").toList();
        };
        const auto message = explanation->message();
        if (!cacheOnly && !empty) {
            QTRY_COMPARE(server.requests, 2);
            const auto payload = server.lastPayload();
            QCOMPARE(payload.value("clickedSubtitle").toString(), cue);
            QCOMPARE(payload.value("sourceCue").toString(), cue);
            QCOMPARE(payload.value("selection").toString(), QString("Kafanı"));
            QCOMPARE(payload.value("words").toArray(), (QJsonArray{"Kafanı", "kaldır"}));
            QVERIFY(row(0).isEmpty());
            QVERIFY(explanation->answer().contains("Please raise your head."));
            server.release();
        }
        if (cacheOnly || mode == "repair") {
            QTRY_COMPARE(row(0).size(), 3);
            QTRY_COMPARE(row(1).size(), 2);
            QCOMPARE(row(0).first().toMap().value("text").toString(), QString("Kafa"));
        } else {
            QTest::qWait(100);
            QVERIFY(row(0).isEmpty());
            QVERIFY(row(1).isEmpty());
        }
        QVERIFY(row(2).isEmpty());
        QCOMPARE(explanation->state(), QString("complete"));
        QCOMPARE(explanation->message(), message);
        QCOMPARE(explanation->turns().first().toMap().value("answer").toString(), original);
        QVERIFY(!explanation->answer().contains("Kafa (head)"));
        QCOMPARE(server.requests, empty ? 1 : 2);
        study.history()->flush();
        QFile history(directory.filePath("lookups.jsonl"));
        QVERIFY(history.open(QIODevice::ReadOnly));
        QVERIFY(!history.readAll().contains("Kafa (head)"));
        if (mode == "repair") {
            server.responses.append(HistoryServer::stream("Look at the final suffix."));
            QVERIFY(interaction.followUp("Which part?"));
            QTRY_COMPARE(explanation->state(), QString("complete"));
            QCOMPARE(row(0).size(), 3); // Revisiting the earlier turn does not send another repair.
            QCOMPARE(server.requests, 3);
        }
    }

    void onlyNaturallyEndedIncompleteExplanationsRepairGlosses_data() {
        QTest::addColumn<bool>("stop");
        QTest::addColumn<bool>("fail");
        QTest::newRow("ended with broken JSON") << false << false;
        QTest::newRow("stopped after content arrived") << true << false;
        QTest::newRow("network error after content arrived") << false << true;
    }

    void onlyNaturallyEndedIncompleteExplanationsRepairGlosses() {
        QFETCH(bool, stop);
        QFETCH(bool, fail);
        QTemporaryDir directory;
        HistoryServer server;
        if (stop || fail)
            server.firstResponseEnding =
                stop ? HistoryServer::Ending::LeaveOpen : HistoryServer::Ending::Truncate;
        const QString cue = "Kafanı kaldır.";
        const QString reply =
            "{\"translation\":\"Raise your head.\",\"breakdown\":["
            "{\"word\":\"Kafanı\",\"text\":\"your head\",\"note\":\"The head belongs to the listener.\","
            "\"parts\":[[\"Kafa\",\"head\",\"stem\"],[\"nı\",\"object\",\"suffix\"],[\"nı\",\"object\","
            "\"suffix\"]]}],"
            "\"alignment\":[}";
        server.responses = {HistoryServer::stream(reply), HistoryServer::stream(R"({"entries":[
            {"word":"Kafanı","meaning":"your head","partOfSpeech":"noun",
             "parts":[["Kafa","head","stem"],["n","your","suffix"],["ı","object","suffix"]]}]})")};
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(study.settings()->configureLearning({{"noKeyRequired", true}}));
        if (!stop && !fail)
            server.holdRequest = 2;
        auto *explanation = study.explanation();
        QSignalSpy completed(explanation, &ExplanationSession::responseCompleted);
        explanation->explainContext({{"selection", cue}, {"clickedSubtitle", cue}, {"sourceCue", cue}});
        if (stop) {
            QTRY_COMPARE(explanation->state(), QString("streaming"));
            explanation->stop();
        }
        QTRY_COMPARE(explanation->state(), QString("incomplete"));
        QVERIFY(explanation->answer().contains("Raise your head."));
        const auto parts = [&] {
            const auto entries = explanation->turns().first().toMap().value("breakdown").toList();
            return entries.first().toMap().value("parts").toList();
        };
        QVERIFY(parts().isEmpty());
        const auto message = explanation->message();
        if (!stop && !fail) {
            QTRY_COMPARE_WITH_TIMEOUT(server.requests, 2, 1000);
            QCOMPARE(server.lastPayload().value("words").toArray(), QJsonArray{"Kafanı"});
            server.release();
            QTRY_COMPARE(parts().size(), 3);
        }
        QTest::qWait(100);
        QCOMPARE(server.requests, stop || fail ? 1 : 2);
        QCOMPARE(explanation->state(), QString("incomplete"));
        QCOMPARE(explanation->message(), message);
        QCOMPARE(completed.count(), 0);
    }

    void lunaAnswersNeverRepairThroughTheConfiguredProvider_data() {
        QTest::addColumn<bool>("fallback");
        QTest::newRow("Luna primary") << false;
        QTest::newRow("Luna fallback") << true;
    }

    void lunaAnswersNeverRepairThroughTheConfiguredProvider() {
        QFETCH(bool, fallback);
        QTemporaryDir directory;
        HistoryServer configured, luna;
        if (fallback)
            configured.holdRequest = 1;
        const QString cue = "Kafanı kaldır.";
        luna.responses = {HistoryServer::stream(R"({"translation":"Raise your head.","breakdown":[
            {"word":"Kafanı","text":"your head","parts":[["Kafa","head","stem"],["nı","object","suffix"],["nı","object","suffix"]]}
        ],"alignment":[{"text":"head","source":["Kafanı"]}]})")};
        const auto credentials = [](const QString &) { return QByteArray("fixture-key"); };
        StudyServices study(directory.path(), credentials);
        QVERIFY(study.settings()->configure(configured.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(study.settings()->configureLearning({{"primaryProvider", fallback ? "configured" : "luna"},
                                                     {"fallbackEnabled", fallback},
                                                     {"noKeyRequired", true}}));
        ExplanationSession explanation(*study.settings(), credentials, nullptr, luna.origin());
        explanation.setWordLookup(*study.words());
        explanation.explainContext({{"selection", cue}, {"clickedSubtitle", cue}, {"sourceCue", cue}});
        QTRY_COMPARE_WITH_TIMEOUT(explanation.state(), QString("complete"), 8000);
        QVERIFY(explanation.answer().contains("Raise your head."));
        QCOMPARE(luna.requests, 1);
        QTest::qWait(100);
        QCOMPARE(configured.requests, fallback ? 1 : 0);
    }

    void explanationRepairCapsItsSingleRequest() {
        QTemporaryDir directory;
        HistoryServer server;
        QStringList words;
        QJsonArray breakdown;
        for (auto suffix : QStringLiteral("abcdefghijklm")) {
            const auto word = QStringLiteral("kitabı") + suffix;
            words.append(word);
            breakdown.append(QJsonObject{{"word", word},
                                         {"text", "the book"},
                                         {"parts", QJsonArray{QJsonArray{"kitap", "book", "stem"},
                                                              QJsonArray{"ı", "object", "suffix"}}}});
        }
        const QJsonObject answer{
            {"translation", "The books."},
            {"breakdown", breakdown},
            {"alignment", QJsonArray{QJsonObject{{"text", "books"}, {"source", QJsonArray{words.first()}}}}}};
        server.responses = {HistoryServer::stream(QString::fromUtf8(QJsonDocument(answer).toJson())),
                            HistoryServer::stream(R"({"entries":[]})")};
        StudyServices study(directory.path(), [](const QString &) { return QByteArray(); });
        QVERIFY(study.settings()->configure(server.origin(), "fixture", "https://example.org/%s", false));
        QVERIFY(study.settings()->configureLearning({{"noKeyRequired", true}}));
        const auto cue = words.join(u' ');
        auto *explanation = study.explanation();
        explanation->explainContext({{"selection", cue}, {"clickedSubtitle", cue}, {"sourceCue", cue}});
        QTRY_COMPARE(explanation->state(), QString("complete"));
        QTRY_COMPARE(server.requests, 2);
        QCOMPARE(server.lastPayload().value("words").toArray(), QJsonArray::fromStringList(words.first(12)));
        QTest::qWait(100);
        QCOMPARE(server.requests, 2);
    }

    void allKindsTruncateLineBreakdownAndOmitUnavailableContext() {
        QTemporaryDir directory;
        ProfileStore profile(directory.path());
        AppSettings settings(profile);
        QVERIFY(settings.configureLearning({{"lookupHistoryEnabled", true}}));
        LookupHistory history(directory.path(), settings);
        StudyTarget target;
        target.mediaPath = directory.filePath("episode.webm");
        target.selection = "ışık";
        target.historyCueText = "Çığ öş üİ";
        target.role = SubtitleRole::Secondary;
        target.sourceLanguage = "auto";
        target.explanationLanguage = "en";
        const QMap<QString, QJsonObject> results{
            {"word", {{"word", "ışık"}, {"meaning", "light"}}},
            {"details", {{"formNote", "ışık + ı"}, {"otherSenses", QJsonArray{}}}},
            {"line",
             {{"translation", "light"},
              {"breakdown", QString(3999, QChar(u'ş')) + QString::fromUtf8("🌟") + "tail"}}},
            {"followup", {{"question", "Neden?"}, {"answer", "Çünkü."}}},
            {"save", {{"success", true}}}};
        for (auto item = results.begin(); item != results.end(); ++item) {
            const auto event = history.begin(item.key(), target);
            history.complete(event, item.value());
        }
        history.flush();
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        int count = 0;
        QSet<QString> kinds;
        while (!file.atEnd()) {
            const auto event = QJsonDocument::fromJson(file.readLine()).object();
            QVERIFY(!event.isEmpty());
            QVERIFY(!event.contains("cueStartSec"));
            QVERIFY(!event.contains("cueEndSec"));
            QVERIFY(!event.contains("secondaryText"));
            QVERIFY(!event.contains("offset"));
            QCOMPARE(event.value("track").toString(), QString("secondary"));
            kinds.insert(event.value("kind").toString());
            if (event.value("kind") == "line" && event.contains("result")) {
                const auto result = event.value("result").toObject();
                QCOMPARE(result.value("translation").toString(), QString("light"));
                QCOMPARE(result.value("breakdown").toString(), QString(3999, QChar(u'ş')));
            }
            ++count;
        }
        QCOMPARE(count, 10);
        QCOMPARE(kinds.size(), 5);
    }
    void disabledOrRevokedConsentWritesNothingAndFailuresAreSilent() {
        QTemporaryDir directory;
        ProfileStore profile(directory.path());
        AppSettings settings(profile);
        LookupHistory history(directory.filePath("absent"), settings);
        StudyTarget target;
        target.mediaPath = directory.filePath("episode.webm");
        QVERIFY(history.begin("word", target).isEmpty());
        history.complete({}, {{"meaning", "light"}});
        history.flush();
        QVERIFY(!QFile::exists(directory.filePath("absent")));
        QVERIFY(settings.configureLearning({{"lookupHistoryEnabled", true}}));
        const auto event = history.begin("word", target);
        history.flush();
        const auto path = directory.filePath("absent/lookups.jsonl");
        const auto before = QFileInfo(path).size();
        QVERIFY(settings.configureLearning({{"lookupHistoryEnabled", false}}));
        history.complete(event, {{"meaning", "must not be recorded"}});
        history.flush();
        QCOMPARE(QFileInfo(path).size(), before);
        QFile obstruction(directory.filePath("not-a-directory"));
        QVERIFY(obstruction.open(QIODevice::WriteOnly));
        obstruction.close();
        QVERIFY(settings.configureLearning({{"lookupHistoryEnabled", true}}));
        LookupHistory failing(obstruction.fileName(), settings);
        QVERIFY(!failing.begin("word", target).isEmpty());
        failing.flush();
        QVERIFY(!QFile::exists(obstruction.fileName() + "/lookups.jsonl"));
    }
    void wordGestureAndResultKeepTheirIdentityAndUnicode() {
        QTemporaryDir directory;
        ProfileStore profile(directory.path());
        AppSettings settings(profile);
        QVERIFY(settings.configureLearning({{"lookupHistoryEnabled", true}}));
        LookupHistory history(directory.path(), settings);
        StudyTarget target;
        target.mediaPath = directory.filePath("ç ğ ı ö ş ü İ.webm");
        target.selection = "gidiyorsun";
        target.sourceCue = "[Baba] Nereye gidiyorsun? ç ğ ı ö ş ü İ\nİkinci satır";
        target.historyCueText = target.sourceCue;
        target.historySecondaryText = "Where are you going?";
        target.sourceLanguage = "Turkish";
        target.explanationLanguage = "English";
        target.cueIndex = 4;
        target.positionMs = 2871300;
        target.startMs = 2869100;
        target.endMs = 2872400;
        const auto event = history.begin("word", target, 14);
        history.complete(event,
                         {{"word", "gidiyorsun"}, {"partOfSpeech", "verb"}, {"meaning", "you are going"}});
        history.flush();
        QFile file(directory.filePath("lookups.jsonl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto firstLine = file.readLine();
        const auto first = QJsonDocument::fromJson(firstLine).object();
        const auto second = QJsonDocument::fromJson(file.readLine()).object();
        QVERIFY(file.atEnd());
        QVERIFY(firstLine.contains(QString("ç ğ ı ö ş ü İ").toUtf8()));
        QVERIFY(!first.contains("result"));
        QCOMPARE(first.value("v").toInt(), 1);
        QVERIFY(!QUuid(first.value("id").toString()).isNull());
        const auto timestamp = first.value("at").toString();
        QVERIFY(timestamp.endsWith("Z"));
        QCOMPARE(timestamp.size(), 24);
        QVERIFY(QDateTime::fromString(timestamp, Qt::ISODateWithMs).isValid());
        QCOMPARE(first.value("media").toString(), target.mediaPath);
        QCOMPARE(first.value("positionSec").toDouble(), 2871.3);
        QCOMPARE(first.value("cueStartSec").toDouble(), 2869.1);
        QCOMPARE(first.value("cueEndSec").toDouble(), 2872.4);
        QCOMPARE(first.value("cueText").toString(), target.sourceCue);
        QCOMPARE(first.value("secondaryText").toString(), target.historySecondaryText);
        QCOMPARE(first.value("track").toString(), QString("primary"));
        QCOMPARE(first.value("selection").toString(), target.selection);
        QCOMPARE(first.value("offset").toInt(), 14);
        QCOMPARE(first.value("sourceLanguage").toString(), QString("tr"));
        QCOMPARE(first.value("explanationLanguage").toString(), QString("en"));
        auto merged = second;
        QCOMPARE(merged.take("result").toObject().value("meaning").toString(), QString("you are going"));
        QCOMPARE(merged, first);
        qInfo().noquote() << "Sample JSONL:"
                          << QString::fromUtf8(QJsonDocument(second).toJson(QJsonDocument::Compact));
    }
};
QTEST_GUILESS_MAIN(LookupHistoryTests)
#include "lookup_history_tests.moc"
