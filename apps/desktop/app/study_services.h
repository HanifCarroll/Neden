#pragma once
#include "profile_store.h"
#include "app_settings.h"
#include "flashcard_deck.h"
#include "explanation_session.h"
#include "subtitle_service.h"
#include "subtitle_tools.h"
#include "word_lookup.h"
#include "hosted_account.h"
#include "lookup_history.h"
class StudyServices : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Study modules are supplied by the application")
    Q_PROPERTY(HostedAccount *account READ account CONSTANT)
    Q_PROPERTY(AppSettings *settings READ settings CONSTANT)
    Q_PROPERTY(ExplanationSession *explanation READ explanation CONSTANT)
    Q_PROPERTY(SubtitleService *subtitles READ subtitles CONSTANT)
    Q_PROPERTY(SubtitleTools *subtitleTools READ subtitleTools CONSTANT)
    Q_PROPERTY(FlashcardDeck *deck READ deck CONSTANT)
    Q_PROPERTY(WordLookup *words READ words CONSTANT)
public:
    using CredentialReader = AiClient::CredentialReader;
    StudyServices(QString directory, CredentialReader reader, QObject *parent = nullptr,
                  QString subtitleApi = "https://api.opensubtitles.com/api/v1",
                  QString alternateApi = "https://api.openai.com/v1")
        : QObject(parent), profile(directory), preferences(profile, this), flashcards(profile, this),
          explanations(preferences, reader, this, alternateApi),
          subtitleAcquisition(directory, preferences, reader, this, subtitleApi), wordLookup(reader, this),
          trackTools(directory, preferences, reader, this), lookupHistory(directory, preferences) {
        preferences.setCredentialReader(reader);
        connect(&preferences, &AppSettings::aiConnectionVerified, &hostedAccount,
                [this] { hostedAccount.setEnabled(false); });
        connect(&preferences, &AppSettings::changed, &wordLookup, &WordLookup::cancel);
        explanations.setHostedAccount(&hostedAccount);
        explanations.setWordLookup(wordLookup);
        wordLookup.setHostedAccount(&hostedAccount);
        trackTools.setHostedAccount(&hostedAccount);
        connect(&hostedAccount, &HostedAccount::changed, this, [this] {
            if (previousHostedMode == hostedAccount.enabled()) return;
            previousHostedMode = hostedAccount.enabled();
            explanations.stop();
            wordLookup.cancel();
            trackTools.invalidate();
        });
    }
    HostedAccount *account() { return &hostedAccount; }
    AppSettings *settings() { return &preferences; }
    const AppSettings *settings() const { return &preferences; }
    ExplanationSession *explanation() { return &explanations; }
    SubtitleService *subtitles() { return &subtitleAcquisition; }
    FlashcardDeck *deck() { return &flashcards; }
    SubtitleTools *subtitleTools() { return &trackTools; }
    WordLookup *words() { return &wordLookup; }
    LookupHistory *history() { return &lookupHistory; }

private:
    HostedAccount hostedAccount;
    bool previousHostedMode = false;
    ProfileStore profile;
    AppSettings preferences;
    FlashcardDeck flashcards;
    ExplanationSession explanations;
    SubtitleService subtitleAcquisition;
    WordLookup wordLookup;
    SubtitleTools trackTools;
    LookupHistory lookupHistory;
};
