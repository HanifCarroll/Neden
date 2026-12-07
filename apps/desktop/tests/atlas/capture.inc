void NativeUiChecks::captureAtlas() {
    if (!qEnvironmentVariableIsSet("NEDEN_ATLAS_STATES"))
        QSKIP("Run atlas/capture.sh to capture the Atlas states.");
    QVERIFY(qEnvironmentVariableIsSet("NEDEN_CHECK_HEADLESS"));
    struct SoftwareVideo final : QQuickPaintedItem {
        mpv_render_context *context = nullptr;
        MpvPlayback *player;
        VideoRenderLifetime::Token token = 0;
        QImage frame{640, 360, QImage::Format_RGB32};
        int renderResult = -1;

        SoftwareVideo(QQuickItem *surface, MpvPlayback *playback)
            : QQuickPaintedItem(surface), player(playback) {
            setSize(surface->size());
            connect(surface, &QQuickItem::widthChanged, this,
                    [this, surface] { setWidth(surface->width()); });
            connect(surface, &QQuickItem::heightChanged, this,
                    [this, surface] { setHeight(surface->height()); });
        }
        bool attach() {
            // The production VideoSurface needs OpenGL; use the same libmpv player with its software
            // renderer.
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
                {MPV_RENDER_PARAM_INVALID, nullptr}};
            if (mpv_render_context_create(&context, player->handle(), params) < 0)
                return false;
            mpv_render_context_set_update_callback(
                context,
                [](void *item) {
                    auto *video = static_cast<SoftwareVideo *>(item);
                    QMetaObject::invokeMethod(video, [video] { video->update(); }, Qt::QueuedConnection);
                },
                this);
            token = player->attachVideoRenderer();
            return true;
        }
        ~SoftwareVideo() override {
            if (!context)
                return;
            player->detachVideoRenderer(token);
            mpv_render_context_set_update_callback(context, nullptr, nullptr);
            mpv_render_context_free(context);
        }
        void paint(QPainter *painter) override {
            if (!context || player->sourceOutputSize().isEmpty())
                return;
            int size[] = {frame.width(), frame.height()};
            size_t stride = frame.bytesPerLine();
            char format[] = "bgr0";
            int block = 0;
            mpv_render_param params[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                         {MPV_RENDER_PARAM_SW_FORMAT, format},
                                         {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                         {MPV_RENDER_PARAM_SW_POINTER, frame.bits()},
                                         {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                                         {MPV_RENDER_PARAM_INVALID, nullptr}};
            mpv_render_context_update(context);
            renderResult = mpv_render_context_render(context, params);
            if (renderResult < 0)
                return;
            const QSizeF picture = QSizeF(frame.size()).scaled(sizeForPainting(), Qt::KeepAspectRatio);
            painter->drawImage(
                QRectF(QPointF((width() - picture.width()) / 2, (height() - picture.height()) / 2), picture),
                frame);
        }
        QSizeF sizeForPainting() const { return {width(), height()}; }
    };

    const QDir output(qEnvironmentVariable("NEDEN_CHECK_ARTIFACTS"));
    const QDir fixtures(qEnvironmentVariable("NEDEN_ATLAS_MEDIA"));
    QVERIFY(output.exists());
    QVERIFY(fixtures.exists());
    const QSize viewport(1280, 756);
    QCOMPARE(window->size(), viewport);
    StudyResponseServer server;
    QVERIFY2(server.listen(QHostAddress::LocalHost), qPrintable(server.errorString()));
    QFile ready(output.filePath("setup-ready"));
    QVERIFY(ready.open(QIODevice::WriteOnly));
    ready.close();
    const auto item = [this](const char *name) { return visualItem(window->contentItem(), name); };
    const auto object = [this](const char *name) { return window->findChild<QObject *>(name); };
    const auto ids = qEnvironmentVariable("NEDEN_ATLAS_STATES").split(',');
    QSet<QString> remaining(ids.begin(), ids.end());
    const auto saveShot = [&](const QString &id, int wait) {
        if (wait)
            QTest::qWait(wait);
        const QImage image = window->grabWindow();
        QCOMPARE(image.size(), viewport);
        QCOMPARE(image.devicePixelRatio(), qreal(1));
        QSaveFile shot(output.filePath(id + ".png"));
        QVERIFY2(shot.open(QIODevice::WriteOnly) && image.save(&shot, "PNG") && shot.commit(), qPrintable(id));
        qInfo("Captured %s", qPrintable(id));
    };
    // Walk the real journey for setup, but stop once the last requested shot is saved.
    const auto snap = [&](const QString &id, int wait = 120) {
        if (QTest::currentTestFailed())
            return true;
        if (remaining.remove(id))
            saveShot(id, wait);
        return remaining.isEmpty() || QTest::currentTestFailed();
    };
    const auto openSettingsPage = [&](int page) {
        QVERIFY(QMetaObject::invokeMethod(window, "openSettings", Q_ARG(QVariant, QVariant(page))));
        QTRY_VERIFY(object("settingsDialog")->property("opened").toBool());
    };
    const auto closeDialog = [&](const char *name) {
        auto *dialog = object(name);
        QVERIFY2(dialog, name);
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
    };
    const auto menu = [&] { return object("playerMenuBar"); };
    const auto attachVideo = [&]() { return new SoftwareVideo(item("videoSurface"), playback.get()); };
    const auto moveAway = [&] { QTest::mouseMove(window, QPoint(35, 230)); };
    const auto closeSidebar = [&] {
        click("closeSidebarButton");
        QTRY_COMPARE(item("learningInspector")->property("revealProgress").toDouble(), 0.0);
        moveAway();
    };
    const auto showRecentList = [&] {
        QVERIFY(QMetaObject::invokeMethod(menu(), "recentVideosRequested"));
        QTRY_VERIFY(window->property("showRecent").toBool());
    };
    const auto preparePicker = [&](const char *name) {
        auto *picker = object(name);
        QVERIFY2(picker, name);
        QVERIFY(picker->setProperty("options", 0x8)); // Qt FileDialog.DontUseNativeDialog
        QVERIFY(picker->setProperty("popupType", 0)); // Qt 6.10+ Popup.Item stays in the main grab.
        QVERIFY(picker->setProperty("currentFolder", QUrl::fromLocalFile(fixtures.absolutePath())));
    };
    const auto acceptPicker = [&](const char *name, const char *file) {
        auto *picker = object(name);
        QVERIFY(picker->setProperty("selectedFile", QUrl::fromLocalFile(fixtures.filePath(file))));
        QVERIFY(QMetaObject::invokeMethod(picker, "accepted"));
        closeDialog(name);
    };
    const auto video = fixtures.filePath("Fixture lesson.mp4");
    const auto historyFile = profile.filePath("lookups.jsonl");

    QCOMPARE(recent->count(), 0);
    QVERIFY(!session->hasMedia());
    if (snap("first-launch"))
        return;
    QVERIFY(QMetaObject::invokeMethod(menu(), "gettingStartedRequested"));
    QTRY_VERIFY(object("gettingStartedDialog")->property("opened").toBool());
    if (snap("getting-started"))
        return;
    closeDialog("gettingStartedDialog");
    preparePicker("videoPicker");
    click("openVideoButton");
    QTRY_VERIFY(object("videoPicker")->property("visible").toBool());
    if (snap("open-video"))
        return;
    auto *picture = attachVideo();
    QVERIFY(picture->attach());
    acceptPicker("videoPicker", "Unreadable.mp4");
    QTRY_VERIFY(session->status().startsWith("Playback failed:"));
    if (snap("media-error"))
        return;
    QTest::keyClick(window, Qt::Key_Escape);
    showRecentList();
    chooseFile("videoPicker", video, "openVideoButton");
    QTRY_VERIFY(session->duration() > 25);
    QTRY_VERIFY(!session->paused());
    QTRY_COMPARE(picture->renderResult, 0);
    const auto videoShot = window->grabWindow();
    QVERIFY(qGray(videoShot.pixel(500, 240)) > 235); // The fixture really rendered, not just a black stage.
    QVERIFY(session->subtitle().isEmpty());
    auto *sidebar = item("learningInspector");
    QVERIFY(sidebar);
    QTRY_COMPARE(sidebar->property("revealProgress").toDouble(), 1.0);
    QCOMPARE(item("transcriptList")->property("count").toInt(), 0);
    if (snap("sidebar-empty"))
        return;
    closeSidebar();
    if (snap("playing-no-subtitles"))
        return;

    QVERIFY(QMetaObject::invokeMethod(window, "openStudy", Q_ARG(QVariant, 2)));
    QTRY_VERIFY(object("studyDrawer")->property("opened").toBool());
    QTRY_VERIFY(item("subtitleSearchButton")->isVisible());
    if (snap("find-subtitles"))
        return;
    closeDialog("studyDrawer");
    preparePicker("primaryPicker");
    QVERIFY(QMetaObject::invokeMethod(menu(), "primarySubtitlesRequested"));
    QTRY_VERIFY(object("primaryPicker")->property("visible").toBool());
    if (snap("open-primary-subtitles"))
        return;
    acceptPicker("primaryPicker", "Turkish.srt");
    QTRY_VERIFY(!session->subtitle().isEmpty());
    moveAway();
    if (snap("playing-primary-subtitles"))
        return;
    preparePicker("secondaryPicker");
    QVERIFY(QMetaObject::invokeMethod(menu(), "secondarySubtitlesRequested"));
    QTRY_VERIFY(object("secondaryPicker")->property("visible").toBool());
    if (snap("open-secondary-subtitles"))
        return;
    acceptPicker("secondaryPicker", "English.srt");
    session->seek(4);
    const QString cue = "Ben televizyona dalmışım ya.";
    QTRY_COMPARE(session->subtitle(), cue);
    QTRY_COMPARE(session->translation(), QString("I got absorbed in the TV."));
    QTRY_VERIFY(!session->paused());
    moveAway();
    if (snap("playing-subtitles"))
        return;
    click("playPauseButton");
    QVERIFY(session->paused());
    moveAway();
    if (snap("paused-subtitles"))
        return;

    auto *subtitle = item("primarySubtitleText");
    auto *explain = item("primarySubtitleTextExplainButton");
    const auto word = [&] { return wordPoint(subtitle, cue.indexOf("dalmışım") + 2); };
    study->account()->setEnabled(false);
    configureStudyResponses(server);
    if (remaining.contains("word-reading")) {
        const auto path = fixtures.filePath("reading.ja.srt");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QString japanese = QStringLiteral("学校");
        file.write("1\n00:00:00,000 --> 00:00:13,000\n" + japanese.toUtf8() + "\n");
        file.close();
        const auto savedSettings = study->settings()->learningSettings();
        auto automatic = savedSettings;
        automatic.insert("sourceLanguage", "auto");
        QVERIFY(study->settings()->configureLearning(automatic));
        session->openSubtitles(QUrl::fromLocalFile(path));
        QTRY_COMPARE(session->subtitle(), japanese);
        server.wordOverrides.insert(japanese, QJsonObject{{"meaning", "school"}, {"partOfSpeech", "noun"},
                                                         {"reading", "がっこう"}, {"parts", QJsonArray{}}});
        session->lookupWordAt(japanese, 1);
        QTRY_COMPARE(study->words()->state(), QString("complete"));
        QVERIFY(item("wordGrammar")->property("text").toString().contains(QStringLiteral("がっこう")));
        click("wordDetailsButton");
        QTRY_COMPARE(study->words()->detailsState(), QString("complete"));
        QVERIFY(item("wordGrammar")->property("text").toString().contains(QStringLiteral("がっこう")));
        if (snap("word-reading"))
            return;
        click("closeWordCardButton");
        session->lookupWordAt(japanese, 1);
        QTRY_VERIFY(item("wordGrammar")->property("text").toString().contains(QStringLiteral("がっこう")));
        click("closeWordCardButton");
        QVERIFY(study->settings()->configureLearning(savedSettings));
        session->openSubtitles(QUrl::fromLocalFile(fixtures.filePath("Turkish.srt")));
        QTRY_COMPARE(session->subtitle(), cue);
    }
    const auto wordRequestsBeforeHover = server.requests;
    const auto verbParts =
        QJsonArray{QJsonArray{"dal", "get absorbed", "stem"}, QJsonArray{"mış", "inferred past", "suffix"},
                   QJsonArray{"ı", "I", "suffix"}, QJsonArray{"m", "I", "suffix"}};
    server.wordOverrides.insert(
        "dalmışım",
        QJsonObject{{"meaning", "I became absorbed"}, {"partOfSpeech", "verb"}, {"parts", verbParts}});
    auto rejectedVerbParts = verbParts;
    rejectedVerbParts.append(QJsonArray{"ım", "I", "suffix"});
    server.explanationResponse = QString::fromUtf8(
        QJsonDocument(
            QJsonObject{{"translationHeading", "Natural meaning"},
                        {"breakdownHeading", "Breakdown"},
                        {"translation", "I got absorbed in the TV."},
                        {"breakdown",
                         QJsonArray{QJsonObject{{"word", "Ben"}, {"text", "I"}},
                                    QJsonObject{{"word", "televizyona"}, {"text", "in the TV"}},
                                    QJsonObject{{"word", "dalmışım"},
                                                {"text", "I got engrossed"},
                                                {"parts", rejectedVerbParts},
                                                {"note", "The speaker only realized it afterward."}},
                                    QJsonObject{{"word", "ya"}, {"text", "adds conversational emphasis"}}}},
                        {"alignment",
                         QJsonArray{QJsonObject{{"text", "absorbed"}, {"source", QJsonArray{"dalmışım"}}}}}})
            .toJson(QJsonDocument::Compact));
    QTest::mouseMove(window, word());
    QTRY_VERIFY(visualItem(subtitle, "subtitleWordHover") && explain->isVisible());
    QCOMPARE(server.requests, wordRequestsBeforeHover);
    if (snap("word-hover"))
        return;
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, word());
    QTRY_COMPARE_WITH_TIMEOUT(study->words()->state(), QString("loading"), 150);
    if (snap("word-lookup-loading", 0))
        return;
    QTRY_COMPARE(study->words()->state(), QString("complete"));
    QCOMPARE(study->words()->word(), QString("dalmışım"));
    QTRY_VERIFY(item("wordGloss") && shownGlossParts(item("wordGloss")).size() == 3);
    if (snap("word-lookup"))
        return;
    click("wordDetailsButton");
    QTRY_VERIFY(item("wordOtherSenses")->isVisible());
    if (snap("word-details"))
        return;
    click("closeWordCardButton");
    QTest::mouseMove(window, word());
    QTRY_VERIFY(explain->isVisible());
    const auto wordRequestsBeforeExplanation = server.wordRequests;
    click("primarySubtitleTextExplainButton");
    QTRY_COMPARE(study->explanation()->state(), QString("complete"));
    QTRY_COMPARE(sidebar->property("revealProgress").toDouble(), 1.0);
    QCOMPARE(study->explanation()->subject(), cue);
    QTRY_VERIFY(item("breakdownGloss-dalmışım") &&
                shownGlossParts(item("breakdownGloss-dalmışım")).size() == 3);
    QCOMPARE(server.wordRequests, wordRequestsBeforeExplanation);
    if (snap("explain-line"))
        return;
    server.explanationResponse = "**-mış** presents the realization as indirect. Here, the speaker notices "
                                 "that they got caught up in watching TV.";
    QVERIFY(item("followUpInput")->setProperty("text", QString("What does -mış imply here?")));
    click("sendFollowUpButton");
    QTRY_COMPARE(study->explanation()->state(), QString("complete"));
    QTRY_COMPARE(item("conversationList")->property("count").toInt(), 2);
    if (snap("explain-follow-up"))
        return;
    click("saveFlashcardButton");
    QTRY_VERIFY(item("viewFlashcardsButton")->isVisible());
    if (snap("flashcard-saved"))
        return;
    click("viewFlashcardsButton");
    QTRY_VERIFY(object("studyDrawer")->property("opened").toBool());
    if (snap("flashcard-collection"))
        return;
    closeDialog("studyDrawer");
    QVERIFY(!QFile::exists(historyFile));

    click("transcriptTab");
    QTRY_VERIFY(item("transcriptList")->property("count").toInt() > 1);
    if (snap("sidebar-transcript"))
        return;
    click("transcriptSearchButton");
    auto *search = item("transcriptSearchField");
    QVERIFY(search && search->isVisible());
    QVERIFY(search->setProperty("text", QString("televizyona")));
    QTRY_COMPARE(item("transcriptList")->property("count").toInt(), 1);
    if (snap("sidebar-search"))
        return;
    QVERIFY(search->setProperty("text", QString("not in these subtitles")));
    QTRY_COMPARE(item("transcriptList")->property("count").toInt(), 0);
    if (snap("sidebar-no-matches"))
        return;
    closeSidebar();

    const auto localEndpoint = study->settings()->endpoint();
    QVERIFY(
        study->settings()->configure("https://example.invalid/v1", "mock", "https://example.org/%s", false));
    QTest::mouseMove(window, word());
    QTRY_VERIFY(visualItem(subtitle, "subtitleWordHover"));
    session->lookupWordAt(cue, cue.indexOf("dalmışım"));
    QTRY_COMPARE(study->words()->state(), QString("failed"));
    if (snap("word-lookup-error"))
        return;
    click("closeWordCardButton");
    QTest::mouseMove(window, word());
    QTRY_VERIFY(explain->isVisible());
    click("primarySubtitleTextExplainButton");
    QTRY_COMPARE(study->explanation()->state(), QString("failed"));
    QTRY_COMPARE(sidebar->property("revealProgress").toDouble(), 1.0);
    if (snap("explain-line-error"))
        return;
    closeSidebar();
    QVERIFY(study->settings()->configure(localEndpoint, "mock", "https://example.org/%s", false));

    openSettingsPage(0);
    QTRY_VERIFY(item("primarySizeSlider")->isVisible());
    if (snap("settings-subtitles"))
        return;
    openSettingsPage(1);
    QVERIFY(!fullscreen->nativeMode());
    if (snap("settings-playback"))
        return;
    openSettingsPage(3);
    if (snap("settings-shortcuts"))
        return;
    openSettingsPage(2);
    auto *mode = item("aiModeChoice");
    QVERIFY(mode);
    QVERIFY(mode->setProperty("currentIndex", 0));
    QVERIFY(QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 0)));
    QVERIFY(!study->account()->connected());
    if (snap("settings-cloud-signed-out"))
        return;
    if (remaining.contains("settings-cloud-trial") || remaining.contains("settings-cloud-upgrade")) {
        auto *account = study->account();
        account->accessToken = "synthetic-setup-preview";
        account->expiresAt = QDateTime::currentSecsSinceEpoch() + 300;
        const auto previousMessage = account->message();
        account->setMessage("Connected to Neden Cloud.");
        const auto restore = qScopeGuard([&] {
            account->accessToken.clear();
            account->expiresAt = 0;
            account->accountSummary.clear();
            account->setMessage(previousMessage);
            emit account->changed();
        });
        account->accountSummary = {
            {"plan", "trial"}, {"canSubscribe", true},
            {"words", QVariantMap{{"used", 11}, {"limit", 200}}},
            {"explanations", QVariantMap{{"used", 2}, {"limit", 30}}},
        };
        emit account->changed();
        QTRY_COMPARE(item("cloudUpgradeButton")->property("text").toString(), QString("Account & billing"));
        QVERIFY(!account->enabled());
        auto *activateCloud = item("activateCloudConnection");
        QTRY_VERIFY(activateCloud && activateCloud->isVisible());
        QVERIFY(QMetaObject::invokeMethod(activateCloud, "clicked"));
        QVERIFY(account->enabled());
        account->setEnabled(false);
        if (snap("settings-cloud-trial"))
            return;
        account->accountSummary.insert("words", QVariantMap{{"used", 200}, {"limit", 200}});
        emit account->changed();
        QTRY_COMPARE(item("cloudUpgradeButton")->property("text").toString(), QString("Upgrade"));
        if (snap("settings-cloud-upgrade"))
            return;
    }
    QVERIFY(mode->setProperty("currentIndex", 1));
    QVERIFY(QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 1)));
    QVERIFY(!study->account()->enabled());
    QVERIFY(item("guidedAiProviderChoice")->isVisible());
    QVERIFY(item("testAiConnection")->isVisible());
    QVERIFY(!item("advancedAiSettings")->property("expanded").toBool());
    if (remaining.contains("settings-ai-provider")) {
        auto *providerChoice = item("guidedAiProviderChoice");
        QVERIFY(providerChoice->setProperty("currentIndex", 0));
        QVERIFY(QMetaObject::invokeMethod(providerChoice, "activated", Q_ARG(int, 0)));
        if (snap("settings-ai-provider"))
            return;
        QVERIFY(item("aiEndpointField")->setProperty("text", study->settings()->endpoint()));
        QVERIFY(item("aiModelField")->setProperty("text", study->settings()->model()));
    }
    if (remaining.contains("settings-ai-key-saved")) {
        auto *settings = study->settings();
        auto *providerChoice = item("guidedAiProviderChoice");
        QVERIFY(providerChoice->setProperty("currentIndex", 4));
        QVERIFY(QMetaObject::invokeMethod(providerChoice, "activated", Q_ARG(int, 4)));
        QTRY_VERIFY(item("aiEndpointField")->property("text").toString().isEmpty());
        QVERIFY(item("aiModelField")->property("text").toString().isEmpty());
        QVERIFY(!item("testAiConnection")->isEnabled());
        QVERIFY(item("aiEndpointField")->setProperty("text", settings->endpoint()));
        QVERIFY(item("aiModelField")->setProperty("text", settings->model()));
        QVERIFY(item("advancedAiSettings")->setProperty("expanded", false));
        settings->setNedenCredentialAccess({}, [localEndpoint](const QString &endpoint, bool) {
            return endpoint == localEndpoint;
        }, {});
        const auto restore = qScopeGuard([settings] {
            settings->setNedenCredentialAccess({}, {}, {});
            emit settings->messageChanged();
        });
        emit settings->messageChanged();
        QTRY_VERIFY(item("savedAiConnectionStatus")->isVisible());
        QTRY_VERIFY(item("removeSavedNedenKey")->isVisible());
        if (snap("settings-ai-key-saved"))
            return;
    }
    auto *logging = item("lookupHistoryEnabledCheck");
    QVERIFY(logging && logging->isVisible());
    auto *settingsScroll = logging->parentItem();
    while (settingsScroll && settingsScroll->metaObject()->indexOfProperty("contentY") < 0)
        settingsScroll = settingsScroll->parentItem();
    QVERIFY(settingsScroll);
    QTest::qWait(120); // The provider switch relayouts the scroll contents on the next frame.
    const qreal bottom = settingsScroll->property("originY").toReal() +
                         settingsScroll->property("contentHeight").toReal() - settingsScroll->height();
    QVERIFY(settingsScroll->setProperty("contentY", bottom));
    QVERIFY(logging->mapToScene(QPointF(0, logging->height() / 2)).y() <
            settingsScroll->mapToScene(QPointF(0, settingsScroll->height())).y());
    QVERIFY(!logging->property("checked").toBool());
    if (snap("lookup-logging-off"))
        return;
    click("lookupHistoryEnabledCheck");
    QVERIFY(logging->property("checked").toBool());
    click("saveSettingsButton");
    QTRY_VERIFY(study->settings()->learning().lookupHistoryEnabled);
    if (snap("lookup-logging-on"))
        return;
    closeDialog("settingsDialog");
    QVERIFY(!QFile::exists(historyFile));
    session->seek(12);
    QTRY_VERIFY(std::abs(session->position() - 12) < 0.2);
    QTRY_COMPARE(session->subtitle(), cue);
    moveAway();
    QTest::mouseMove(window, word());
    QTRY_VERIFY(visualItem(subtitle, "subtitleWordHover"));
    session->lookupWordAt(cue, cue.indexOf("dalmışım"));
    QTRY_COMPARE(study->words()->state(), QString("complete"));
    const auto loggedResult = [&] {
        QFile log(historyFile);
        if (!log.open(QIODevice::ReadOnly))
            return false;
        for (const auto &line : log.readAll().split('\n')) {
            const auto row = QJsonDocument::fromJson(line).object();
            if (row.value("kind") == "word" && row.value("selection") == "dalmışım" &&
                row.value("result").isObject())
                return true;
        }
        return false;
    };
    QTRY_VERIFY(loggedResult());
    if (snap("lookup-logged"))
        return;
    click("closeWordCardButton");

    const auto checkpoint = session->position();
    session->checkpoint();
    destroyWindow();
    createWindow();
    QCOMPARE(recent->count(), 1);
    QVERIFY(!session->hasMedia());
    QTRY_VERIFY(item("resumeVideoButton") &&
                item("resumeVideoButton")->property("resumePosition").toDouble() >= 11);
    if (snap("recent-videos"))
        return;
    picture = attachVideo();
    QVERIFY(picture->attach());
    click("resumeVideoButton");
    QTRY_VERIFY(std::abs(session->position() - checkpoint) < 0.9);
    QTRY_VERIFY(!session->paused());
    QTRY_COMPARE(session->subtitle(), cue);
    QTRY_COMPARE(session->translation(), QString("I got absorbed in the TV."));
    QVERIFY(!window->property("transcriptOpen").toBool());
    moveAway();
    if (snap("resumed-video"))
        return;
    session->setPaused(true);
    showRecentList();
    click("markFinishedButton");
    QTRY_COMPARE(item("recentVideosList")->property("count").toInt(), 0);
    if (snap("recent-caught-up"))
        return;
    click("historyTab");
    QTRY_COMPARE(item("recentVideosList")->property("count").toInt(), 1);
    QTRY_VERIFY(item("resumeVideoButton") && item("resumeVideoButton")->property("finished").toBool());
    moveAway();
    if (snap("recent-history"))
        return;
    destroyWindow();
    const auto moved = fixtures.filePath("Fixture lesson moved.mp4");
    QVERIFY(QFile::rename(video, moved));
    createWindow();
    click("historyTab");
    QTRY_VERIFY(item("resumeVideoButton") && !item("resumeVideoButton")->property("fileAvailable").toBool());
    snap("recent-unavailable");
    QVERIFY(QFile::rename(moved, video));
    QVERIFY(remaining.isEmpty());
}
