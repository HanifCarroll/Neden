pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Neden

ColumnLayout {
    id: pane
    required property AppSettings settings
    required property HostedAccount account
    property bool configuringCloud: account.enabled
    readonly property bool savedEndpointSelected: endpointField.text === settings.endpoint
    function providerIndex(providerOptions, providerId) {
        for (let optionIndex = 0; optionIndex < providerOptions.length; ++optionIndex) {
            if (providerOptions[optionIndex].id === providerId)
                return optionIndex;
        }
        return 0;
    }
    function saveSettings() {
        return settings.applyDraft({
            endpoint: pane.settings.endpoint,
            model: pane.settings.model,
            dictionary: dictionaryField.text,
            automaticSubtitles: automaticField.checked && automaticField.enabled,
            sourceLanguage: sourceLanguage.currentValue,
            explanationLanguage: explanationLanguage.currentValue,
            includeSecondary: includeSecondary.checked,
            noKeyRequired: pane.settings.noKeyRequired,
            primaryProvider: primaryProvider.currentValue,
            fallbackEnabled: fallbackEnabled.checked,
            lookupHistoryEnabled: lookupHistoryEnabled.checked,
            wordProvider: wordProvider.currentValue
        });
    }
    readonly property var providers: [
        { name: "DeepSeek", endpoint: "https://api.deepseek.com", model: "deepseek-flash", url: "https://platform.deepseek.com/api_keys", cost: "DeepSeek bills per request. Add credit in your DeepSeek account." },
        { name: "OpenAI", endpoint: "https://api.openai.com/v1", model: "gpt-6-luna", url: "https://platform.openai.com/api-keys", cost: "OpenAI API usage is billed separately from ChatGPT." },
        { name: "OpenRouter", endpoint: "https://openrouter.ai/api/v1", model: "openrouter/free", url: "https://openrouter.ai/keys", cost: "OpenRouter offers free and paid models. Check the price of your selected model." },
        { name: "Ollama", endpoint: "http://localhost:11434/v1", model: "qwen3:4b", url: "https://ollama.com/", cost: "Runs on your computer. Install Ollama and run ollama pull qwen3:4b before testing." },
        { name: "Custom", endpoint: "", model: "", url: "", cost: "Enter your provider’s API address and model under Advanced AI options." }
    ]
    function currentProvider() {
        const configured = providers.findIndex(provider => provider.endpoint === settings.endpoint);
        return configured >= 0 ? configured : providers.length - 1;
    }
    spacing: Theme.space4
    Label {
        text: "Connect AI"
        color: Theme.ink
        font.pixelSize: Theme.title
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
    }
    ChoiceBox {
        objectName: "aiModeChoice"
        Layout.fillWidth: true
        model: ["Neden Cloud (recommended)", "Use my own API key"]
        currentIndex: pane.configuringCloud ? 0 : 1
        Accessible.name: "AI connection"
        onActivated: pane.configuringCloud = currentIndex === 0
    }
    HostedAccountSettings {
        Layout.fillWidth: true
        visible: pane.configuringCloud
        account: pane.account
    }
    ColumnLayout {
        objectName: "ownProviderSettings"
        visible: !pane.configuringCloud
        Layout.fillWidth: true
        spacing: Theme.space3
        Label {
            text: "AI provider"
            color: Theme.muted
        }
        ChoiceBox {
            id: providerChoice
            objectName: "guidedAiProviderChoice"
            model: pane.providers
            textRole: "name"
            currentIndex: pane.currentProvider()
            Layout.fillWidth: true
            onActivated: {
                const provider = pane.providers[currentIndex];
                newAiKey.clear();
                endpointField.text = provider.endpoint;
                modelField.text = provider.model;
                noKeyRequired.checked = provider.name === "Ollama";
                if (!provider.endpoint)
                    advancedAiSettings.expanded = true;
            }
        }
        Label {
            text: pane.providers[Math.max(0, providerChoice.currentIndex)].cost
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            color: Theme.muted
        }
        ActionButton {
            readonly property string providerUrl: pane.providers[Math.max(0, providerChoice.currentIndex)].url
            text: providerChoice.currentIndex === 3 ? "Get Ollama" : "Get an API key"
            visible: providerUrl.length > 0
            onClicked: Qt.openUrlExternally(providerUrl)
        }
        Label {
            visible: !noKeyRequired.checked
            text: "Create a key with your provider, paste it here, then test the connection."
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            color: Theme.muted
        }
        SearchField {
            id: newAiKey
            objectName: "guidedAiKey"
            visible: !noKeyRequired.checked
            maximumLength: 512
            echoMode: TextInput.Password
            placeholderText: "Provider API key"
            Accessible.name: "Provider API key"
            Layout.fillWidth: true
        }
        ActionButton {
            text: "Test & save"
            objectName: "testAiConnection"
            primary: true
            enabled: !pane.settings.testingConnection && pane.settings.validAiEndpoint(endpointField.text)
                && modelField.text.trim().length > 0 && (noKeyRequired.checked || newAiKey.text.length > 0)
            onClicked: {
                pane.settings.testAiConnection(endpointField.text, modelField.text, newAiKey.text, noKeyRequired.checked);
                newAiKey.clear();
            }
        }
        Label {
            objectName: "savedAiConnectionStatus"
            text: pane.settings.hasAiCredential && endpointField.text === pane.settings.endpoint
                && modelField.text === pane.settings.model && noKeyRequired.checked === pane.settings.noKeyRequired
                ? "AI connection saved" : ""
            visible: text.length > 0
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            color: Theme.muted
        }
        ActionButton {
            objectName: "removeSavedNedenKey"
            text: "Remove saved Neden key"
            visible: !pane.settings.testingConnection && pane.settings.hasNedenKey(endpointField.text)
            onClicked: pane.settings.removeNedenKey(endpointField.text)
        }
        ActionButton {
            text: "Use saved connection"
            visible: pane.account.enabled && pane.savedEndpointSelected && pane.settings.hasAiCredential
            onClicked: pane.account.enabled = false
        }
        SettingsDisclosure {
            id: advancedAiSettings
            objectName: "advancedAiSettings"
            title: "Advanced AI options"
            Layout.fillWidth: true
            Label {
                text: "API address"
                color: Theme.muted
            }
            SearchField {
                id: endpointField
                objectName: "aiEndpointField"
                onTextEdited: newAiKey.clear()
                text: pane.settings.endpoint
                Layout.fillWidth: true
                Accessible.name: "API address"
            }
            Label {
                text: "Model"
                color: Theme.muted
            }
            SearchField {
                id: modelField
                objectName: "aiModelField"
                text: pane.settings.model
                Layout.fillWidth: true
                Accessible.name: "AI model ID"
            }
            ActionButton {
                text: Qt.platform.os === "osx" ? "Allow access in Keychain" : "Unlock saved key"
                visible: pane.savedEndpointSelected && !noKeyRequired.checked && !pane.settings.hasAiCredential
                enabled: !pane.settings.testingConnection
                onClicked: pane.settings.connectServiceKey("ai")
            }
            Label {
                visible: pane.savedEndpointSelected && Qt.platform.os === "osx" && !noKeyRequired.checked && !pane.settings.hasAiCredential
                text: "If macOS asks about a saved Neden key, choose Always Allow to use it for future lookups."
                color: Theme.muted
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            CheckBox {
                id: noKeyRequired
                text: "This provider does not require an API key"
                checked: pane.settings.noKeyRequired
            }
            Label {
                text: "Primary explanation provider"
                color: Theme.muted
            }
            ChoiceBox {
                id: primaryProvider
                model: pane.settings.primaryProviders
                textRole: "name"
                valueRole: "id"
                currentIndex: pane.providerIndex(model, pane.settings.primaryProvider)
                Layout.fillWidth: true
                Accessible.name: "Primary explanation provider"
            }
            CheckBox {
                id: fallbackEnabled
                text: "Use the other provider after 5 seconds without an answer"
                checked: pane.settings.fallbackEnabled
            }
            Label {
                text: "Fallback is optional and may bill both attempts. It never switches after an answer starts. Each provider needs its own saved key."
                color: Theme.muted
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label {
                text: "Single-click word meanings"
                color: Theme.ink
                font.pixelSize: Theme.title
            }
            ChoiceBox {
                id: wordProvider
                objectName: "wordProviderChoice"
                model: pane.settings.wordProviders
                textRole: "name"
                valueRole: "id"
                currentIndex: pane.providerIndex(model, pane.settings.wordProvider)
                Layout.fillWidth: true
                Accessible.name: "Single-click word meanings"
            }
            Label {
                text: "GPT-6 Luna key"
                color: Theme.muted
            }
            ServiceCredentials {
                Layout.fillWidth: true
                settings: pane.settings
                service: "luna"
            }
            Label {
                text: "Dictionary URL · %s is the encoded selection"
                color: Theme.muted
            }
            SearchField {
                id: dictionaryField
                objectName: "dictionaryTemplate"
                text: pane.settings.dictionaryTemplate
                Layout.fillWidth: true
                Accessible.name: "Dictionary URL template"
            }
        }
    }
    SettingsDisclosure {
        objectName: "languageSettings"
        title: "Languages and context"
        Layout.fillWidth: true
        Label {
            text: "Subtitle language"
            color: Theme.muted
        }
        ChoiceBox {
            id: sourceLanguage
            objectName: "sourceLanguageChoice"
            model: pane.settings.sourceLanguages
            textRole: "name"
            valueRole: "id"
            currentIndex: pane.providerIndex(model, pane.settings.sourceLanguageCode)
            Layout.fillWidth: true
            Accessible.name: "Source language"
        }
        Label {
            text: "Explain in"
            color: Theme.muted
        }
        ChoiceBox {
            id: explanationLanguage
            objectName: "explanationLanguageChoice"
            model: pane.settings.explanationLanguages
            textRole: "name"
            valueRole: "id"
            currentIndex: pane.providerIndex(model, pane.settings.explanationLanguageCode)
            Layout.fillWidth: true
            Accessible.name: "Explanation language"
        }
        CheckBox {
            id: includeSecondary
            text: "Use overlapping secondary subtitles as context"
            checked: pane.settings.includeSecondary
        }
    }
    CheckBox {
        id: lookupHistoryEnabled
        objectName: "lookupHistoryEnabledCheck"
        text: "Keep a local lookup history (for spaced-repetition tools)"
        checked: pane.settings.learningSettings.lookupHistoryEnabled === true
        Layout.fillWidth: true
    }
    Label {
        text: "Saved only on this device. Includes subtitle text, answers, and local media paths."
        color: Theme.muted
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    SettingsDisclosure {
        objectName: "subtitleDownloadSettings"
        title: "Subtitle downloads"
        Layout.fillWidth: true
        CheckBox {
            id: automaticField
            checked: pane.settings.automaticSubtitles
            objectName: "automaticSubtitlesCheck"
            enabled: pane.settings.subtitleCodeForLanguage(sourceLanguage.currentValue || "").length > 0
            text: "Find subtitles automatically when opening a video"
        }
        Label {
            visible: !automaticField.enabled
            text: "Choose a supported subtitle language in Languages and context to enable automatic downloads."
            color: Theme.muted
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Label {
            text: "Automatic fingerprint matching uses OpenSubtitles. Search also offers Subvault without a key, and SubDL with your free account key. Each source has its own limits."
            color: Theme.muted
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        ServiceCredentials {
            Layout.fillWidth: true
            settings: pane.settings
            service: "subtitles"
        }
        Label { text: "SubDL"; color: Theme.ink }
        ServiceCredentials {
            Layout.fillWidth: true
            settings: pane.settings
            service: "subdl"
        }
    }
    ActionButton {
        text: "Save settings"
        enabled: !pane.settings.testingConnection
        objectName: "saveSettingsButton"
        onClicked: pane.saveSettings()
    }
}
