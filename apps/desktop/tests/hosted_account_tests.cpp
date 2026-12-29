#include "hosted_account.h"
#include "ai_client.h"
#include "conversation.h"
#include <QTest>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QFile>
#include <QTimer>
#include <memory>

class HostedAccountTests : public QObject {
    Q_OBJECT
private slots:
    void authorizationAndRequestIsolation() {
        QTcpServer api;
        QVERIFY(api.listen(QHostAddress::LocalHost, 0));
        const QUrl origin(QString("http://127.0.0.1:%1").arg(api.serverPort()));
        HostedAccount account(nullptr, origin, origin);
        QByteArray saved;
        account.setCredentialStore([&](auto done) { done(saved, {}); },
                                   [&](QByteArray token, auto done) { saved = token; done({}); });
        QByteArray exchangedVerifier, studyBody, studyAuthorization;
        int tokenRequests = 0;
        QObject::connect(&api, &QTcpServer::newConnection, &api, [&] {
            auto *socket = api.nextPendingConnection();
            auto received = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, received] {
                *received += socket->readAll();
                int split = received->indexOf("\r\n\r\n");
                if (split < 0) return;
                int length = 0;
                const auto headers = received->left(split).split('\n');
                for (const auto &line : headers)
                    if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (received->size() < split + 4 + length) return;
                const auto path = headers.first().split(' ').value(1);
                const auto body = received->mid(split + 4, length);
                QByteArray response = "{}";
                if (path == "/api/auth/oauth2/token") {
                    ++tokenRequests;
                    const QUrlQuery parameters(QString::fromUtf8(body));
                    if (parameters.queryItemValue("grant_type") == "authorization_code")
                        exchangedVerifier = parameters.queryItemValue("code_verifier").toUtf8();
                    else QCOMPARE(parameters.queryItemValue("refresh_token"), QString("refresh-test"));
                    response = R"({"access_token":"access-test","refresh_token":"refresh-test","expires_in":600,"token_type":"Bearer"})";
                } else if (path == "/v1/study") {
                    studyBody = body;
                    for (const auto &line : headers)
                        if (line.toLower().startsWith("authorization:")) studyAuthorization = line.mid(14).trimmed();
                    response = R"({"choices":[]})";
                }
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                              QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
        });
        QSignalSpy browser(&account, &HostedAccount::browserRequested);
        account.signIn();
        QCOMPARE(browser.size(), 1);
        const QUrlQuery authorization(browser.first().first().toUrl());
        QCOMPARE(authorization.queryItemValue("code_challenge_method"), QString("S256"));
        QVERIFY(authorization.queryItemValue("state").size() >= 40);
        QUrl callback(authorization.queryItemValue("redirect_uri"));
        QNetworkAccessManager client;
        const auto attempt = [&](QString state) {
            QUrlQuery query;
            query.addQueryItem("state", state);
            query.addQueryItem("code", "code-test");
            query.addQueryItem("iss", QString::fromLatin1(QUrl::toPercentEncoding(origin.toString() + "/api/auth")));
            callback.setQuery(query);
            return client.get(QNetworkRequest(callback));
        };
        auto *invalid = attempt("incorrect-state");
        QSignalSpy rejected(invalid, &QNetworkReply::finished);
        QVERIFY(rejected.wait());
        QCOMPARE(invalid->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 400);
        QCOMPARE(tokenRequests, 0);
        QVERIFY(account.busy());
        auto *valid = attempt(authorization.queryItemValue("state"));
        QSignalSpy accepted(valid, &QNetworkReply::finished);
        QVERIFY(accepted.wait());
        QTRY_VERIFY(account.connected());
        QCOMPARE(saved, QByteArray("refresh-test"));
        QCOMPARE(QCryptographicHash::hash(exchangedVerifier, QCryptographicHash::Sha256)
                     .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals),
                 authorization.queryItemValue("code_challenge").toUtf8());
        AiClient ai([](const QString &) { return QByteArray("private-byok-key"); });
        ai.setHostedAccount(&account);
        ChatRequest request;
        request.endpoint = "https://never-contact.example.com";
        request.hostedBody = {{"operation", "word"}, {"word", "test"}};
        auto *reply = ai.post(request);
        QCOMPARE(reply->request().attribute(QNetworkRequest::Http2AllowedAttribute).toBool(), false);
        QSignalSpy finished(reply, &QNetworkReply::finished);
        QVERIFY(finished.wait());
        reply->deleteLater();
        AiClient byok([](const QString &) { return QByteArray("synthetic-key"); });
        ChatRequest byokRequest;
        byokRequest.endpoint = origin.toString();
        byokRequest.model = "mock";
        byokRequest.messages = QJsonArray{QJsonObject{{"role", "user"}, {"content", "hi"}}};
        auto *byokReply = byok.post(byokRequest);
        QCOMPARE(byokReply->request().attribute(QNetworkRequest::Http2AllowedAttribute).toBool(), false);
        byokReply->abort();
        byokReply->deleteLater();
        QCOMPARE(studyAuthorization, QByteArray("Bearer access-test"));
        QVERIFY(!studyBody.contains("private-byok-key"));
        account.connectSaved();
        QTRY_COMPARE(tokenRequests, 2);
        QTRY_VERIFY(!account.busy());
        account.signOut();
        QVERIFY(!account.connected());
        QVERIFY(!account.enabled());
        QVERIFY(saved.isEmpty());
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, account.postStudy(request.hostedBody));
    }
    void resetConnectionsPreservesInFlightHostedRequestsAndAvoidsIdleReuse() {
        QTcpServer api;
        QVERIFY(api.listen(QHostAddress::LocalHost, 0));
        const QUrl origin(QString("http://127.0.0.1:%1").arg(api.serverPort()));
        HostedAccount account(nullptr, origin, origin);
        account.setCredentialStore([](auto done) { done({}, {}); }, [](QByteArray, auto done) { done({}); });
        int tcpConnections = 0;
        int studyRequests = 0;
        QObject::connect(&api, &QTcpServer::newConnection, &api, [&] {
            ++tcpConnections;
            auto *socket = api.nextPendingConnection();
            auto received = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, received] {
                *received += socket->readAll();
                while (true) {
                    const int split = received->indexOf("\r\n\r\n");
                    if (split < 0) return;
                    int length = 0;
                    const auto headers = received->left(split).split('\n');
                    for (const auto &line : headers)
                        if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                    if (received->size() < split + 4 + length) return;
                    const auto path = headers.first().split(' ').value(1);
                    received->remove(0, split + 4 + length);
                    if (path == "/api/auth/oauth2/token") {
                        const QByteArray response = R"({"access_token":"access-test","refresh_token":"refresh-test","expires_in":600,"token_type":"Bearer"})";
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                                      QByteArray::number(response.size()) + "\r\n\r\n" + response);
                        socket->disconnectFromHost();
                    } else if (path == "/v1/account") {
                        QTimer::singleShot(250, socket, [socket] {
                            if (socket->state() != QAbstractSocket::ConnectedState) return;
                            const QByteArray response = R"({"remaining":10})";
                            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                                          QByteArray::number(response.size()) + "\r\n\r\n" + response);
                            socket->disconnectFromHost();
                        });
                    } else if (path == "/v1/study") {
                        const int reqId = ++studyRequests;
                        if (reqId == 1) {
                            QTimer::singleShot(250, socket, [socket] {
                                if (socket->state() != QAbstractSocket::ConnectedState) return;
                                const QByteArray response = R"({"choices":[]})";
                                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                                              QByteArray::number(response.size()) + "\r\n\r\n" + response);
                                socket->disconnectFromHost();
                            });
                        } else if (reqId == 2) {
                            // Hold request 2 open so it can be aborted while request 1 and account refresh run.
                        } else {
                            const QByteArray response = R"({"choices":[]})";
                            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: keep-alive\r\nContent-Length: " +
                                          QByteArray::number(response.size()) + "\r\n\r\n" + response);
                        }
                    }
                }
            });
        });
        account.restoreToken("refresh-test");
        QTRY_VERIFY(account.connected());
        QCoreApplication::processEvents();
        const QJsonObject body{{"operation", "word"}, {"word", "test"}};
        auto *delayed = account.postStudy(body);
        auto *stalled = account.postStudy(body);
        QSignalSpy delayedDone(delayed, &QNetworkReply::finished);
        account.refreshAccount();
        QTRY_COMPARE(studyRequests, 2);
        stalled->abort();
        stalled->deleteLater();
        account.resetConnections();
        QVERIFY(delayedDone.wait(2000));
        QCOMPARE(delayed->error(), QNetworkReply::NoError);
        QCOMPARE(delayed->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        delayed->deleteLater();
        QTRY_COMPARE(account.allowance().value("remaining").toInt(), 10);
        QCoreApplication::processEvents();
        // Idle connection reset must avoid reusing a kept-alive socket.
        auto *keepAlive1 = account.postStudy(body);
        QSignalSpy ka1Done(keepAlive1, &QNetworkReply::finished);
        QVERIFY(ka1Done.wait(2000));
        keepAlive1->deleteLater();
        QCoreApplication::processEvents();
        const int connectionsBeforeReset = tcpConnections;
        account.resetConnections();
        auto *keepAlive2 = account.postStudy(body);
        QSignalSpy ka2Done(keepAlive2, &QNetworkReply::finished);
        QVERIFY(ka2Done.wait(2000));
        keepAlive2->deleteLater();
        QVERIFY(tcpConnections > connectionsBeforeReset);
    }
    void onlyLanguageEvidenceLeavesDesktop() {
        const QJsonObject context{{"selection", "hello"}, {"sourceCue", "hello there"},
                                  {"mediaPath", "/private/file.mkv"}, {"sourceLanguage", "English"},
                                  {"explanationLanguage", "Turkish"}};
        QVERIFY(!HostedAccount::languageContext(context).contains("mediaPath"));
        Conversation conversation;
        conversation.begin(context);
        QVERIFY(!conversation.hostedRequest().value("context").toObject().contains("mediaPath"));
        conversation.append("first answer");
        conversation.finish("complete");
        conversation.followUp("why?");
        const auto request = conversation.hostedRequest();
        QCOMPARE(request.value("operation").toString(), QString("followup"));
        QCOMPARE(request.value("history").toArray().size(), 1);
        QCOMPARE(request.value("question").toString(), QString("why?"));
    }
};
QTEST_GUILESS_MAIN(HostedAccountTests)
#include "hosted_account_tests.moc"
