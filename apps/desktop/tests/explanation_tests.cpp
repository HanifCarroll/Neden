#include "explanation_format.h"
#include "explanation_response.h"
#include "gloss_parts.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextDocument>
#include <QtTest>

class ExplanationTests : public QObject {
    Q_OBJECT

    static void loadGlossParts(const QString &path, qsizetype expectedCount) {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QJsonValue>("parts");
        QTest::addColumn<QJsonValue>("expected");
        QFile fixture(path);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QJsonParseError error;
        const auto rows = QJsonDocument::fromJson(fixture.readAll(), &error).array();
        QCOMPARE(error.error, QJsonParseError::NoError);
        QCOMPARE(rows.size(), expectedCount);
        for (qsizetype index = 0; index < rows.size(); ++index) {
            const auto row = rows.at(index).toObject();
            const auto word = row.value("word").toString();
            const auto label = QString("%1-%2").arg(index + 1).arg(word).toUtf8();
            const auto expected = row.value("expected");
            QVERIFY(expected.isArray() || expected.isNull());
            QTest::newRow(label.constData()) << word << row.value("parts") << expected;
        }
    }

    static QJsonArray glossTriples(const QVariantList &parts) {
        QJsonArray triples;
        for (const auto &part : parts) {
            const auto fields = part.toMap();
            triples.append(QJsonArray{fields.value("text").toString(), fields.value("meaning").toString(),
                                      fields.value("kind").toString()});
        }
        return triples;
    }

    static void compareGlossParts(const QVariantList &result, const QJsonValue &expected) {
        QCOMPARE(glossTriples(result), expected.toArray());
    }

    static void replayBreakdown(const char *inputKey, const char *outputKey, bool stream) {
        const auto inputPath = qEnvironmentVariable(inputKey);
        const auto outputPath = qEnvironmentVariable(outputKey);
        if (inputPath.isEmpty() || outputPath.isEmpty())
            QSKIP("Opt-in replay of local Breakdown replies.");
        QFile input(inputPath);
        QSaveFile output(outputPath);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QVERIFY(output.open(QIODevice::WriteOnly));
        QVERIFY(output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        while (!input.atEnd()) {
            const auto record = QJsonDocument::fromJson(input.readLine()).object();
            QVERIFY(record.contains("id") && record.value("raw").isString());
            const auto raw = record.value("raw").toString();
            QJsonObject result{{"id", record.value("id")}};
            if (stream) {
                QJsonArray prefixes;
                for (qsizetype length = 1; length <= raw.size(); ++length) {
                    QJsonArray words;
                    for (const auto &entry : ExplanationResponse::breakdownItems(raw.left(length)))
                        words.append(entry.toObject().value("word").toString());
                    prefixes.append(words);
                }
                result.insert("prefixes", prefixes);
            } else {
                result.insert("breakdown", ExplanationResponse::breakdownItems(raw));
            }
            const auto line = QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n';
            QCOMPARE(output.write(line), line.size());
        }
        QVERIFY(input.error() == QFileDevice::NoError);
        QVERIFY(output.commit());
    }

private slots:
    void replayFullBreakdowns() {
        replayBreakdown("NEDEN_BREAKDOWN_REPLAY_IN", "NEDEN_BREAKDOWN_REPLAY_OUT", false);
    }
    void replayStreamingBreakdowns() {
        replayBreakdown("NEDEN_BREAKDOWN_STREAM_IN", "NEDEN_BREAKDOWN_STREAM_OUT", true);
    }
    void replayGlossParts() {
        const auto inputPath = qEnvironmentVariable("NEDEN_GLOSS_REPLAY_IN");
        const auto outputPath = qEnvironmentVariable("NEDEN_GLOSS_REPLAY_OUT");
        if (inputPath.isEmpty() || outputPath.isEmpty())
            QSKIP("Opt-in replay of local suffix glosses.");
        QFile input(inputPath);
        QSaveFile output(outputPath);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QVERIFY(output.open(QIODevice::WriteOnly));
        QVERIFY(output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        while (!input.atEnd()) {
            const auto record = QJsonDocument::fromJson(input.readLine()).object();
            QVERIFY(record.contains("id") && record.value("word").isString());
            const auto rows =
                glossTriples(GlossParts::displayed(record.value("word").toString(), record.value("parts")));
            const QJsonObject result{{"id", record.value("id")},
                                     {"rows", rows.isEmpty() ? QJsonValue{} : QJsonValue(rows)}};
            const auto line = QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n';
            QCOMPARE(output.write(line), line.size());
        }
        QVERIFY(input.error() == QFileDevice::NoError);
        QVERIFY(output.commit());
    }
    void deepSeekGlossParts_data() {
        loadGlossParts(QFINDTESTDATA("fixtures/deepseek-gloss-parts.json"), 288);
    }
    void deepSeekGlossParts() {
        QFETCH(QString, word);
        QFETCH(QJsonValue, parts);
        QFETCH(QJsonValue, expected);
        compareGlossParts(GlossParts::displayed(word, parts), expected);
    }
    void deepSeekRound2GlossParts_data() { loadGlossParts(QFINDTESTDATA("fixtures/parity-r2.json"), 1217); }
    void deepSeekRound2GlossParts() {
        QFETCH(QString, word);
        QFETCH(QJsonValue, parts);
        QFETCH(QJsonValue, expected);
        compareGlossParts(GlossParts::validated(word, parts), expected);
    }

    void suffixShapes_data() {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QByteArray>("parts");
        QTest::addColumn<QByteArray>("expected");
        const auto row = [](const char *label, const char *word, const char *parts,
                            const char *expected = "[]") {
            QTest::newRow(label) << QString::fromUtf8(word) << QByteArray(parts) << QByteArray(expected);
        };
        row("frozen interjection", "Vallahi", R"([["Vallah","by God","stem"],["i","emphasis","suffix"]])");
        row("frozen compound", "Hiçbir", R"([["Hiç","none","stem"],["bir","one","suffix"]])");
        row("frozen negative", "değil", R"([["değ","not","stem"],["il","ending","suffix"]])");
        row("frozen işte", "işte", R"([["iş","work","stem"],["te","at","suffix"]])");
        row("frozen birdenbire", "birdenbire",
            R"([["birden","suddenly","stem"],["bir","one","suffix"],["e","to","suffix"]])");
        row("frozen neyse", "Neyse", R"([["Ne","what","stem"],["yse","anyway","suffix"]])");
        row("frozen yanlış", "yanlış", R"([["yan","side","stem"],["lış","wrong","suffix"]])");
        row("frozen ısmarla", "ısmarla", R"([["ısmar","order","stem"],["la","with","suffix"]])");
        row("frozen yoğun", "yoğun", R"([["yoğ","dense","stem"],["un","your","suffix"]])");
        row("frozen diye", "diye", R"([["di","say","stem"],["ye","by","suffix"]])");
        const auto isten = R"([["iş","work","stem"],["ten","from","suffix"]])";
        row("suffixed iş still gets a row", "işten", isten, isten);
        const auto yanlislik = R"([["yanlış","wrong","stem"],["lık","ness","suffix"]])";
        row("suffixed yanlış still gets a row", "yanlışlık", yanlislik, yanlislik);
        row("join stems and keep the first meaning", "Anneannemi",
            R"([["Anne","grandmother","stem"],["anne","Grandmother","stem"],["m","my","suffix"],["i","object","suffix"]])",
            R"([["Anneanne","grandmother","stem"],["m","my","suffix"],["i","object","suffix"]])");
        row("join one shape and keep the second meaning", "kızım",
            R"([["kız","girl","stem"],["ı","my own","suffix"],["m"," MY  OWN ","suffix"]])",
            R"([["kız","girl","stem"],["ım","MY OWN","suffix"]])");
        row("join vowel with shared meaning", "umudumuzu",
            R"([["umut","hope","stem"],["u","my/our","suffix"],["muz","our","suffix"],["u","object","suffix"]])",
            R"([["umud","hope","stem"],["umuz","our","suffix"],["u","object","suffix"]])");
        row("joined suffix can join again", "kitabımız",
            R"([["kitap","book","stem"],["ı","our","suffix"],["m","our","suffix"],["ız","our","suffix"]])",
            R"([["kitab","book","stem"],["ımız","our","suffix"]])");
        row("stop word does not join", "kızım",
            R"([["kız","girl","stem"],["ı","for me","suffix"],["m","for us","suffix"]])",
            R"([["kız","girl","stem"],["ı","for me","suffix"],["m","for us","suffix"]])");
        row("two past endings with one meaning", "gelmişti",
            R"([["gel","come","stem"],["miş","past","suffix"],["ti","past","suffix"]])");
        row("aorist and while", "çıkarken",
            R"([["çık","go out","stem"],["ar","while","suffix"],["ken","while","suffix"]])");
        row("progressive and high vowel", "dinliyorum",
            R"([["dinle","listen","stem"],["iyor","progressive","suffix"],["u","progressive","suffix"],["m","I","suffix"]])");
        row("stem and suffix with one meaning", "seviyor",
            R"([["sev","love","stem"],["i","love","suffix"],["yor","progressive","suffix"]])");
        row("fused conditional and person", "bitirirsek",
            R"([["bitir","finish","stem"],["ir","aorist","suffix"],["sek","if we","suffix"]])");
        row("fused person and negation", "gelmem", R"([["gel","come","stem"],["mem","I not","suffix"]])");
        row("fused negation and present", "konuşmuyor",
            R"json([["konuş","speak","stem"],["muyor","not (present)","suffix"]])json");
        row("fused suffix with a one-word gloss", "dönecek",
            R"([["dön","return","stem"],["e","will","suffix"],["cek","future","suffix"]])");
        row("future suffix joins before the fused check", "dönecek",
            R"([["dön","return","stem"],["e","future","suffix"],["cek","future","suffix"]])",
            R"([["dön","return","stem"],["ecek","future","suffix"]])");
        row("fused past and person glossed as person", "düşünmemiştim",
            R"([["düşün","think","stem"],["me","not","suffix"],["miş","past","suffix"],["tim","I","suffix"]])");
        row("fused conditional and person glossed as conditional", "yitirmezsek",
            R"([["yitir","lose","stem"],["me","not","suffix"],["z","we","suffix"],["sek","if","suffix"]])");
        const auto withSoftLink =
            R"([ ["gel","come","stem"],["ece","future","suffix"],["ğ","link","link"],["i","its","suffix"] ])";
        row("separate soft link completes a suffix shape", "geleceği", withSoftLink, withSoftLink);
        const auto withLink =
            R"([["kız","girl","stem"],["ı","my","suffix"],["n","buffer","link"],["ı","my","suffix"]])";
        row("link is a boundary", "kızını", withLink, withLink);
        row("replacement link still softens the suffix", "geleceğim",
            R"([["gel","come","stem"],["ecek","future","suffix"],["ğ","link","link"],["im","I","suffix"]])",
            R"([["gel","come","stem"],["eceğ","future","suffix"],["im","I","suffix"]])");
    }

    void suffixShapes() {
        QFETCH(QString, word);
        QFETCH(QByteArray, parts);
        QFETCH(QByteArray, expected);
        compareGlossParts(GlossParts::validated(word, QJsonDocument::fromJson(parts).array()),
                          QJsonDocument::fromJson(expected).array());
    }

    void invalidGlossParts_data() {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QByteArray>("parts");
        const auto reject = [](const char *label, const char *word, const char *parts) {
            QTest::newRow(label) << QString::fromUtf8(word) << QByteArray(parts);
        };
        reject("unrelated stem mismatch", "kitazı", R"([["kitap","book","stem"],["ı","object","suffix"]])");
        reject("stem softened before consonant", "kitablar",
               R"([["kitap","book","stem"],["lar","plural","suffix"]])");
        reject("suffix softened before consonant", "yapacağlar",
               R"([["yap","do","stem"],["acak","future","suffix"],["lar","plural","suffix"]])");
        reject("misplaced suffixes", "kitaplarım",
               R"([["kitap","book","stem"],["ım","my","suffix"],["lar","plural","suffix"]])");
        reject("variant list on softened suffix", "yapacağım",
               R"([["yap","do","stem"],["acak","acağ/ecek","suffix"],["ım","I","suffix"]])");
        reject("stem after a suffix", "kitaplık",
               R"([["kitap","book","stem"],["lı","with","suffix"],["k","make","stem"]])");
        reject("compound softening outside the last stem", "kitabevi",
               R"([["kitap","book","stem"],["ev","house","stem"],["i","its","suffix"]])");
        reject("vowel drop before consonant", "oğllar",
               R"([["oğul","son","stem"],["lar","plural","suffix"]])");
        reject("particle too short", "mı", R"([["m","question","suffix"],["ı","object","suffix"]])");
        reject("particle without a second suffix", "miy",
               R"([["mi","question","suffix"],["y","link","link"]])");
        reject("interior punctuation", "oku-ma", R"([["oku","read","stem"],["ma","not","suffix"]])");
        reject("literal punctuation in part", "okuma-", R"([["oku","read","stem"],["ma-","not","suffix"]])");
        reject("no suffix", "anlay", R"([["anla","understand","stem"],["y","link","link"]])");
        reject("multi-letter link", "kitabınla",
               R"([["kitap","book","stem"],["ın","link","link"],["la","with","suffix"]])");
        reject("non-letter link", "oku!ma",
               R"([["oku","read","stem"],["!","link","link"],["ma","not","suffix"]])");
        reject("empty meaning", "kitabı", R"([["kitap","book","stem"],["ı","  ","suffix"]])");
        reject("four-word meaning", "kitabı",
               R"([["kitap","a very thick book","stem"],["ı","object","suffix"]])");
        reject("control in meaning", "kitabı", R"([["kitap","a\tbook","stem"],["ı","object","suffix"]])");
        reject("control in part", "kitabı", R"([["kitap\t","book","stem"],["ı","object","suffix"]])");
        reject("space in part", "kitabı", R"([["kitap ","book","stem"],["ı","object","suffix"]])");
        QTest::newRow("word too long") << QString(100, 'a') + "s"
                                       << QByteArray("[[\"") + QByteArray(100, 'a') +
                                              "\",\"stem\",\"stem\"],[\"s\",\"plural\",\"suffix\"]]";
    }

    void invalidGlossParts() {
        QFETCH(QString, word);
        QFETCH(QByteArray, parts);
        const auto document = QJsonDocument::fromJson(parts);
        QVERIFY(document.isArray());
        QVERIFY(GlossParts::validated(word, document.array()).isEmpty());
    }

    void brokenBreakdownKeepsWholeEntries_data() {
        QTest::addColumn<QString>("broken");
        QTest::newRow("missing quote")
            << QString("{\"word\":\"hadi\",\"text\":\"go on\",\"parts\":[],\"note\":\"like 'come on'.}");
        QTest::newRow("stray bracket")
            << QString("{\"word\":\"hadi\",\"text\":\"go on\",\"parts\":[],\"note\":\"a firm threat.\"]}");
        QTest::newRow("broken entry with nested part objects")
            << QString("{\"word\":\"hadi\",\"text\":\"go on\",\"note\":\"unfinished.,\"parts\":["
                       "{\"word\":\"ha\",\"text\":\"go\",\"kind\":\"stem\"},"
                       "{\"word\":\"di\",\"text\":\"on\",\"kind\":\"suffix\"}]}");
    }

    void brokenBreakdownKeepsWholeEntries() {
        QFETCH(QString, broken);
        const QString before = R"({"translation":"We are in the garden.","breakdown":[
            {"word":"evde","text":"at home","parts":[["ev","home","stem"],["de","at","suffix"]]})";
        const QString after = R"(,{ "word" : "bahçede","text":"in the garden",
                                  "parts":[["bahçe","garden","stem"],["de","in","suffix"]]}
            ],"alignment":[{"text":"garden","source":["bahçede"]}]})";
        const auto reply = before + ',' + broken + after;
        const auto expected = ExplanationResponse::breakdownEntries(before + after);
        QCOMPARE(expected.size(), 2);
        QCOMPARE(ExplanationResponse::breakdownEntries(reply), expected);
        const auto markdown = ExplanationResponse::markdown(reply, false);
        QVERIFY(markdown.contains("We are in the garden."));
        QVERIFY(markdown.contains("bahçe (garden); de (in)"));
        QVERIFY(!markdown.contains("**hadi**"));
        QVERIFY(!ExplanationResponse::isComplete(reply));
    }

    void breakdownBeforeLaterDamageOrRestartStaysUnchanged() {
        const QString first = R"({"translationHeading":"Translation","translation":"At home.","breakdown":[
            {"word":"evde","text":"at home","parts":[["ev","home","stem"],["de","at","suffix"]]}],
            "alignment":[{"text":"home","source":["evde"]}]})";
        const QString second = R"({"translationHeading":"Translation","translation":"In the garden.",
            "breakdown":[{"word":"bahçede","text":"in the garden","note":"Location."}]})";
        const auto expected = ExplanationResponse::breakdownEntries(first);
        QCOMPARE(expected.size(), 1);
        for (const auto &reply : {first.chopped(1) + ",\"invalid\":]}", first + '\n' + second}) {
            QCOMPARE(ExplanationResponse::breakdownEntries(reply), expected);
            QCOMPARE(ExplanationResponse::markdown(reply), ExplanationResponse::markdown(first));
            QVERIFY(!ExplanationResponse::isComplete(reply));
        }
    }

    void brokenBreakdownDoesNotRecoverFromLaterFields() {
        const QString prefix = "{\"translation\":\"At home.\",\"breakdown\":["
                               "{\"word\":\"evde\",\"text\":\"at home\",\"note\":\"Location.\"}";
        const QString broken = ",{\"word\":\"hadi\",\"text\":\"go on\",\"note\":\"like 'come on'.}]}";
        const auto expected = ExplanationResponse::breakdownEntries(prefix + "]}");
        QCOMPARE(expected.size(), 1);
        for (const auto *boundary : {"alignment", "translationHeading"}) {
            const auto reply = prefix + broken + "\n{\"" + boundary +
                               "\" : [{\"word\":\"bahçede\","
                               "\"text\":\"in the garden\",\"note\":\"Location.\"}]}";
            QCOMPARE(ExplanationResponse::breakdownEntries(reply), expected);
        }
    }

    void breakdownStreamingOnlyShowsWholeEntries() {
        const QString opening = "{\"translation\":\"At home, in the garden.\",\"breakdown\":[";
        const QString first = "{\"word\":\"evde\",\"text\":\"at home\","
                              "\"note\":\"Quotes \\\"and brackets ] }\\\".\"}";
        const QString separator = ", \n";
        const QString second = "{ \"word\" : \"bahçede\",\"text\":\"in the garden\","
                               "\"parts\":[[\"bahçe\",\"garden\",\"stem\"],[\"de\",\"in\",\"suffix\"]]}";
        const auto reply = opening + first + separator + second +
                           "],\"alignment\":[{\"text\":\"home\",\"source\":[\"evde\"]}]}";
        const auto whole = ExplanationResponse::breakdownEntries(reply);
        QCOMPARE(whole.size(), 2);
        for (qsizetype cut = 0; cut <= reply.size(); ++cut) {
            const auto count = (cut >= opening.size() + first.size()) +
                               (cut >= opening.size() + first.size() + separator.size() + second.size());
            QCOMPARE(ExplanationResponse::breakdownEntries(reply.left(cut)), whole.mid(0, count));
        }
    }

    void streamingPartObjectsNeverBecomeEntries() {
        const QString opening = "{\"breakdown\":[";
        const QString first = "{\"word\":\"evde\",\"text\":\"at home\"}";
        const QString second = "{\"word\":\"bahçede\",\"text\":\"in the garden\",\"parts\":["
                               "{\"word\":\"bahçe\",\"text\":\"garden\",\"kind\":\"stem\"},"
                               "{\"word\":\"de\",\"text\":\"in\",\"kind\":\"suffix\"}]}";
        const auto reply = opening + first + ',' + second + "],\"translation\":\"In the garden.\"}";
        const auto whole = ExplanationResponse::breakdownItems(reply);
        QCOMPARE(whole.size(), 2);
        for (qsizetype cut = 1; cut <= reply.size(); ++cut) {
            QJsonArray main;
            if (cut >= opening.size() + first.size())
                main.append(whole.at(0));
            if (cut >= opening.size() + first.size() + 1 + second.size())
                main.append(whole.at(1));
            QCOMPARE(ExplanationResponse::breakdownItems(reply.left(cut)), main);
        }
    }

    void closedBreakdownRecoversMissingCommasAndLaterFields() {
        const QString opening = "{\"breakdown\":[";
        const QString first = R"({"word":"evde","text":"at home"})";
        const QString second = R"({"text":"in the garden","word":"bahçede"})";
        const QString third = R"({"parts":[],"word":"biraz","text":"a little"})";
        const QString ending = "],\"translation\":\"In the garden.\","
                               "\"alignment\":[{\"text\":\"garden\",\"source\":[\"bahçede\"]}]}";
        const auto valid = opening + first + ',' + second + ',' + third + ending;
        const auto damaged = opening + first + second + '\n' + third + ending;
        QCOMPARE(ExplanationResponse::breakdownItems(damaged), ExplanationResponse::breakdownItems(valid));
        QCOMPARE(ExplanationResponse::markdown(damaged), ExplanationResponse::markdown(valid));
        QVERIFY(ExplanationResponse::markdown(damaged).contains("neden-breakdown:"));
        QVERIFY(!ExplanationResponse::isComplete(damaged));
    }

    void brokenBreakdownRecoversEntriesWithDifferentFirstKeys() {
        const QString reply = "{\"breakdown\":[{\"word\":\"hadi\",\"text\":\"go on\",\"note\":\"unfinished.},"
                              "{\"note\":\"At home.\",\"word\":\"evde\",\"text\":\"at home\"},"
                              "{\"parts\":[],\"word\":\"bahçede\",\"text\":\"in the garden\"},"
                              "{\"text\":\"a little\",\"word\":\"biraz\"},"
                              "{\"word\":\"not an entry\",\"text\":\" \"}],\"alignment\":[]}";
        QStringList words;
        for (const auto &entry : ExplanationResponse::breakdownItems(reply))
            words.append(entry.toObject().value("word").toString());
        QCOMPARE(words, (QStringList{"evde", "bahçede", "biraz"}));
    }

    void structuredAnswersStreamWithoutShowingJsonAndPreserveText() {
        const QString json =
            "{\"translationHeading\":\"Translation\",\"breakdownHeading\":\"Breakdown\",\"translation\":\"Good luck! Good lu"
            "ck!\",\"breakdown\":[{\"word\":\"Bonne\",\"text\":\"good; feminine adjective.\"},{\"word\":\"chance\",\"text\":\"luck."
            " Together: good luck.\"}],\"alignment\":[{\"text\":\"Good\",\"source\":[\"Bonne\",\"chance\"]},{\"text\":\"luck\",\"so"
            "urce\":[\"chance\"]},{\"text\":\"Good\",\"source\":[\"Bonne\"]},{\"text\":\"luck\",\"source\":[\"chance\"]}]}";
        for (qsizetype size = 1; size <= json.size(); ++size) {
            const auto partial = json.left(size);
            const auto markdown = ExplanationResponse::markdown(partial);
            QVERIFY(!markdown.contains("translationHeading"));
            QVERIFY(!markdown.contains("\"source\""));
            QCOMPARE(ExplanationResponse::isComplete(partial), size == json.size());
        }
        const auto readable = ExplanationResponse::markdown(json, false);
        QTextDocument saved;
        saved.setMarkdown(readable);
        QVERIFY(saved.toPlainText().contains("Good luck! Good luck!"));
        QVERIFY(!readable.contains("neden-breakdown:"));
        const auto html = ExplanationFormat::render(json);
        QVERIFY(html.contains("href="));
        QVERIFY(ExplanationFormat::breakdown(json, "neden-breakdown:Bonne,chance").contains("feminine"));
        QTextDocument document;
        document.setHtml(html);
        QVERIFY(document.toPlainText().contains("Good luck! Good luck!"));
    }
    void savedExplanationsKeepSuffixMeaningsAndUsageNotes() {
        const QString json = R"({"translation":"It is a newspaper.","breakdown":[
            {"word":"gazetedir","text":"it is a newspaper","parts":[["gazete","newspaper","stem"],["dir","is","suffix"]],"note":"The speaker sounds certain."},
            {"word":"Ben","text":"I"},
            {"word":"okumadıysam","text":"if I didn\u0027t read it","parts":[["oku","read","stem"],["du","past","suffix"]]}
        ],"alignment":[{"text":"newspaper","source":["gazetedir"]}]})";
        QVERIFY(ExplanationResponse::isComplete(json));
        const auto markdown = ExplanationResponse::markdown(json, false);
        QVERIFY(markdown.contains("gazete (newspaper); dir (is)"));
        QVERIFY(markdown.contains("The speaker sounds certain."));
        QVERIFY(markdown.contains("- **Ben** — I\n"));
        QVERIFY(markdown.contains("- **okumadıysam** — if I didn't read it\n"));
        QVERIFY(!markdown.contains("du (past)"));
        QVERIFY(!markdown.contains("neden-breakdown:"));
        QVERIFY(
            ExplanationFormat::breakdown(json, "neden-breakdown:gazetedir").contains("it is a newspaper"));
    }

    void structuredBreakdownRowsDoNotRemoveDashTranslation() {
        const QString json = R"({"translation":"- Did you read it? - No.","breakdown":[
            {"word":"okudun","text":"you read it","parts":[["oku","read","stem"],["du","past","suffix"],["n","you","suffix"]]}
        ],"alignment":[{"text":"read","source":["okudun"]}]})";
        QVERIFY(!ExplanationFormat::breakdownEntries(json).isEmpty());
        const auto html = ExplanationFormat::render(json, Qt::blue, true);
        QTextDocument document;
        document.setHtml(html);
        const auto visible = document.toPlainText();
        QVERIFY(visible.contains("Did you read it? - No."));
        QVERIFY(visible.contains("Breakdown"));
        QVERIFY(!visible.contains("okudun"));
        QVERIFY(html.contains("href=\"neden-breakdown:okudun\""));
    }

    void breakdownKeepsSoftenedKWithItsSuffix() {
        const QString json = R"({"breakdown":[{"word":"söylediğinde","text":"when you said it",
            "parts":[["söyle","say","stem"],{"text":"di","meaning":"relative","kind":"suffix"},
            {"text":"ğ","meaning":"link","kind":"link"},["in","your","suffix"],["de","when","suffix"]]}]})";
        const auto entries = ExplanationResponse::breakdownEntries(json);
        QCOMPARE(entries.size(), 1);
        const auto parts = entries.first().toMap().value("parts").toList();
        QCOMPARE(parts.size(), 4);
        const QVariantMap suffix{{"text", "diğ"}, {"meaning", "relative"}, {"kind", "suffix"}};
        QCOMPARE(parts.at(1).toMap(), suffix);
    }

    void structuredTextEscapesMarkupAndKeepsInvalidMappingsReadable() {
        const QString json =
            "{\"translation\":\"A [word] <image>\",\"breakdown\":[{\"word\":\"mot\",\"text\":\"A \\\"word\\\" with a brace } and ["
            "brackets].\"}],\"alignment\":[{\"text\":\"missing\",\"source\":[\"mot\"]},{\"text\":\"word\",\"source\":[\"nonexistent"
            "\"]}]}";
        QTextDocument document;
        const auto html = ExplanationFormat::render(json);
        document.setHtml(html);
        QVERIFY(document.toPlainText().contains("A [word] <image>"));
        QVERIFY(document.toPlainText().contains("brace }"));
        QVERIFY(!html.contains("href="));
        QVERIFY(!ExplanationResponse::isComplete("{\"translation\":\"x\"}"));
    }
    void translationReferencesResolveSourceEntries() {
        const QString markdown = "### Traduction\n[Good](neden-breakdown:Bonne,chance) [luck](neden-breakdown:Bonne,chance)!\n\n"
            "### Détail\n- **Bonne** — good; feminine adjective.\n- **chance** — luck. Together: good luck.\n";
        const auto entry = ExplanationFormat::breakdown(markdown, "neden-breakdown:Bonne,chance");
        QVERIFY(entry.startsWith("Bonne"));
        QVERIFY(entry.contains("chance"));
        QVERIFY(ExplanationFormat::render(markdown).contains("href=\"neden-breakdown:Bonne,chance\""));
        QVERIFY(ExplanationFormat::breakdown(markdown, "neden-breakdown:Bonne").isEmpty());
    }
    void invalidAndExternalReferencesRemainPlainText() {
        for (const auto &reference : {"neden-breakdown:0", "neden-breakdown:9", "neden-breakdown:1,9",
             "neden-breakdown:-1", "neden-breakdown:1?x=2", "https://example.org", "javascript:alert(1)"}) {
            const QString markdown = QString("### Translation\n[word](%1)\n### Breakdown\n- **word** — meaning.").arg(reference);
            QVERIFY(ExplanationFormat::breakdown(markdown, reference).isEmpty());
            QVERIFY(!ExplanationFormat::render(markdown).contains("href="));
        }
        const QString outside = "### Translation\nPlain\n### Breakdown\n- [**word**](neden-breakdown:word) — meaning.";
        QVERIFY(!ExplanationFormat::render(outside).contains("href="));
        QVERIFY(ExplanationFormat::breakdown(outside, "neden-breakdown:word").isEmpty());
    }
    void mappingsHandleStreamingRepeatedWordsAndOtherScripts() {
        const QString first = "### 翻訳\n[こんにちは](neden-breakdown:مرحبا)\n### 解説\n- **أهلا** — first greeting.\n";
        QVERIFY(!ExplanationFormat::render(first).contains("href="));
        const QString complete = first + "- **مرحبا** — repeated greeting.\n";
        QCOMPARE(ExplanationFormat::breakdown(complete, "neden-breakdown:مرحبا"), QString("مرحبا — repeated greeting."));
        QVERIFY(ExplanationFormat::render(complete).contains("href="));
        const QString nested = "### Translation\n[here](neden-breakdown:two)\n### Breakdown\n- **one** — first\n    - example\n- **two** — second\n";
        QVERIFY(ExplanationFormat::breakdown(nested, "neden-breakdown:two").startsWith("two"));
    }
    void formattingAndUntrustedResources() {
        const auto html = ExplanationFormat::render(
            "### Natural meaning\n\n**İstanbul** and *ışık*.\n\n- çığ\n- 日本語\n\n"
            "[label](javascript:alert) ![image label](https://example.invalid/track.png)\n\n"
            "<img src=\"file:///private/secret\"> <script>unsafe</script>");
        QVERIFY(!html.contains("<img"));
        QVERIFY(!html.contains("href="));
        QVERIFY(!html.contains("<script>"));
        QVERIFY(!html.contains("src=\"file:///private/secret\""));
        QTextDocument document;
        document.setHtml(html);
        const auto text = document.toPlainText();
        QVERIFY(text.contains("Natural meaning"));
        QVERIFY(text.contains("İstanbul"));
        QVERIFY(text.contains("ışık"));
        QVERIFY(text.contains("日本語"));
        QVERIFY(text.contains("image label"));
        QVERIFY(!text.contains("###"));
        QVERIFY(!text.contains("**"));
    }
    void partialStreamRemainsReadable() {
        for (const auto &input :
             {QString("### Breakdown\n\n- **ış"), QString("### Breakdown\n\n- **ışık**: light")}) {
            QTextDocument document;
            document.setHtml(ExplanationFormat::render(input));
            QVERIFY(document.toPlainText().contains("ış"));
        }
    }
};
QTEST_MAIN(ExplanationTests)
#include "explanation_tests.moc"
