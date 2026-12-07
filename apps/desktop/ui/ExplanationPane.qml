pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Neden

Item {
    id: pane
    property var seekKeyHandler: null
    required property LearningSession session
    readonly property ExplanationSession explanation: session.study.explanation
    readonly property bool busy: explanation.state === "loading" || explanation.state === "streaming"
    readonly property bool editing: question.activeFocus
    property bool showFullCue: false
    property string saveFeedback: ""
    property bool cardSaved: false
    signal flashcardsRequested
    signal connectAiRequested
    readonly property real followUpLineHeight: Math.max(Theme.controlHeight, Math.ceil(questionMetrics.height) + 16)
    FontMetrics {
        id: questionMetrics
        font: question.font
    }

    function focusQuestion() {
        question.forceActiveFocus();
    }
    function sendQuestion() {
        if (!busy && question.text.trim().length && question.text.length <= 2000 && session.followUp(question.text)) {
            question.text = "";
            question.forceActiveFocus();
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space4
        spacing: Theme.space3
        Item {
            id: sourceCard
            objectName: "explanationSourceCard"
            Layout.fillWidth: true
            Layout.fillHeight: false
            implicitHeight: sourceContents.implicitHeight + Theme.space3
            ColumnLayout {
                id: sourceContents
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                spacing: Theme.space1
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: false
                    spacing: Theme.space2
                    Label {
                        objectName: "explanationSubject"
                        text: pane.explanation.subject || "Select a word or phrase in the subtitles."
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        wrapMode: Text.WordWrap
                        textFormat: Text.PlainText
                        color: pane.explanation.subject.length ? Theme.ink : Theme.muted
                        font.pixelSize: Theme.quotation
                        font.weight: Font.DemiBold
                        lineHeight: 1.4
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space1
                    visible: pane.explanation.subject.length > 0
                    ActionButton {
                        text: pane.session.replaying ? "Stop replay" : "Replay line"
                        flat: true
                        implicitHeight: 30
                        font.pixelSize: Theme.caption
                        onClicked: pane.session.replayExplainedCue()
                    }
                    ActionButton {
                        objectName: "fullSubtitleButton"
                        text: "Full subtitle line"
                        visible: pane.explanation.sourceCue.trim() !== pane.explanation.subject.trim()
                        flat: true
                        implicitHeight: 30
                        font.pixelSize: Theme.caption
                        onClicked: pane.showFullCue = !pane.showFullCue
                    }
                    ActionButton {
                        objectName: "saveFlashcardButton"
                        text: "Save flashcard"
                        flat: true
                        implicitHeight: 30
                        font.pixelSize: Theme.caption
                        enabled: pane.explanation.state === "complete"
                        onClicked: pane.session.saveCard()
                    }
                    ActionButton {
                        objectName: "viewFlashcardsButton"
                        text: "View flashcards"
                        flat: true
                        implicitHeight: 30
                        font.pixelSize: Theme.caption
                        visible: pane.cardSaved
                        onClicked: pane.flashcardsRequested()
                    }
                }
                Label {
                    objectName: "flashcardSaveFeedback"
                    visible: pane.saveFeedback.length > 0
                    text: pane.saveFeedback
                    textFormat: Text.PlainText
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Label {
                    visible: pane.showFullCue && pane.explanation.sourceCue.trim() !== pane.explanation.subject.trim()
                    text: pane.explanation.sourceCue
                    textFormat: Text.PlainText
                    color: Theme.muted
                    wrapMode: Text.WordWrap
                    font.pixelSize: Theme.body
                    Layout.fillWidth: true
                }
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.border
            }
        }
        ActionButton {
            objectName: "connectAiFromExplanation"
            text: pane.session.study.account.enabled &&
                pane.explanation.message.includes("allowance has been used") ? "Upgrade" : "Connect AI…"
            visible: pane.explanation.state === "failed"
            onClicked: {
                if (text === "Upgrade") pane.session.study.account.manageAccount();
                else pane.connectAiRequested();
            }
        }
        ListView {
            id: conversation
            objectName: "conversationList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: Theme.space4
            model: pane.explanation.turns.length
            function anchorLatestReply() {
                forceLayout();
                if (count > 0)
                    positionViewAtIndex(count - 1, ListView.Beginning);
                else
                    positionViewAtBeginning();
            }
            onCountChanged: Qt.callLater(anchorLatestReply)
            Component.onCompleted: Qt.callLater(anchorLatestReply)
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: turn
                required property int index
                readonly property var modelData: pane.explanation.turns[index]
                readonly property var breakdown: modelData.breakdown
                width: conversation.width
                // Reserve space below a new question so it can start at the top before
                // any answer arrives. Streaming expands downward without moving the viewport.
                height: Math.max(turnContents.implicitHeight, index === conversation.count - 1 ? conversation.height : 0)
                ColumnLayout {
                    id: turnContents
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    spacing: Theme.space2
                    Label {
                        objectName: "conversationQuestion"
                        visible: turn.modelData.question.length > 0
                        text: turn.modelData.question
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                        color: Theme.accent
                        font.weight: Font.DemiBold
                        Layout.fillWidth: true
                    }
                    ExplanationText {
                        seekKeyHandler: pane.seekKeyHandler
                        objectName: "explanationAnswerText"
                        Layout.preferredHeight: contentHeight
                        Layout.minimumHeight: contentHeight
                        Layout.fillWidth: true
                        markdown: turn.modelData.answer
                        omitBreakdownEntries: turn.breakdown.length > 0
                        scrolling: conversation.moving
                    }
                    Column {
                        id: breakdownList
                        visible: turn.breakdown.length > 0
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.space2
                        spacing: Theme.space2
                        Repeater {
                            model: turn.breakdown
                            delegate: RowLayout {
                                id: entry
                                required property var modelData
                                width: breakdownList.width
                                spacing: Theme.space1
                                Label {
                                    text: "•"
                                    color: Theme.ink
                                    font.pixelSize: Theme.quotation
                                    Layout.alignment: Qt.AlignTop
                                    Accessible.ignored: true
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: Theme.space1
                                    Label {
                                        text: entry.modelData.heading
                                        textFormat: Text.StyledText
                                        color: Theme.ink
                                        font.pixelSize: Theme.quotation
                                        wrapMode: Text.Wrap
                                        Layout.fillWidth: true
                                    }
                                    GlossRow {
                                        objectName: "breakdownGloss-" + entry.modelData.word
                                        parts: entry.modelData.parts
                                        Layout.fillWidth: true
                                    }
                                    Label {
                                        visible: text.length > 0
                                        text: entry.modelData.note
                                        textFormat: Text.PlainText
                                        color: Theme.muted
                                        font.pixelSize: Theme.caption
                                        wrapMode: Text.Wrap
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                        }
                    }
                    Label {
                        visible: turn.modelData.status === "failed" || turn.modelData.status === "incomplete"
                        text: turn.modelData.status === "incomplete" ? "Incomplete answer" : "Couldn’t get an answer"
                        textFormat: Text.PlainText
                        color: Theme.error
                        Layout.fillWidth: true
                    }
                }
            }
        }
        Label {
            visible: pane.explanation.state === "failed" || pane.explanation.state === "incomplete" || pane.busy
            text: pane.busy ? (pane.explanation.state === "loading" ? "Connecting…" : "Writing…") : pane.explanation.message
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: pane.explanation.state === "failed" ? Theme.error : Theme.muted
        }
        RowLayout {
            Layout.fillHeight: false
            ActionButton {
                objectName: "explainButton"
                text: pane.explanation.state === "idle" ? "Explain" : "Try again"
                visible: pane.explanation.state === "idle" || pane.explanation.state === "failed" || pane.explanation.state === "incomplete"
                enabled: !pane.busy && (pane.session.selection.length > 0 || pane.session.subtitle.length > 0 || pane.explanation.subject.length > 0)
                onClicked: {
                    if (pane.explanation.state === "idle")
                        pane.session.explainSelection();
                    else
                        pane.explanation.retryExplanation();
                }
            }
            ActionButton {
                text: "Stop"
                visible: pane.busy
                onClicked: pane.explanation.stop()
            }
        }
        Label {
            visible: question.text.length > 2000
            text: "Keep the question within 2,000 characters."
            color: Theme.error
            Layout.fillWidth: true
        }
        RowLayout {
            objectName: "followUpComposer"
            Layout.fillHeight: false
            visible: pane.explanation.turns.length > 0
            Layout.fillWidth: true
            ScrollView {
                Layout.fillWidth: true
                objectName: "followUpScrollView"
                Layout.preferredHeight: Math.max(pane.followUpLineHeight, Math.min(question.contentHeight + question.topPadding + question.bottomPadding, Math.ceil(questionMetrics.height) * 2 + 16))
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    id: question
                    objectName: "followUpInput"
                    placeholderText: "Ask a follow-up…"
                    padding: 8
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    font.pixelSize: Theme.body
                    color: Theme.ink
                    placeholderTextColor: Theme.muted
                    Accessible.name: "Follow-up question"
                    function isDeleteToLineStart(event) {
                        // Qt maps the macOS Command key to ControlModifier.
                        return Qt.platform.os === "osx" && event.key === Qt.Key_Backspace && event.modifiers === Qt.ControlModifier;
                    }
                    Keys.onShortcutOverride: event => {
                        if (question.isDeleteToLineStart(event))
                            event.accepted = true;
                    }
                    Keys.onPressed: event => {
                        if (!question.isDeleteToLineStart(event))
                            return;
                        event.accepted = true;
                        if (question.selectionStart !== question.selectionEnd) {
                            question.remove(question.selectionStart, question.selectionEnd);
                            return;
                        }
                        const cursor = question.cursorRectangle;
                        const lineStart = question.positionAt(0, cursor.y + cursor.height / 2);
                        if (lineStart < question.cursorPosition)
                            question.remove(lineStart, question.cursorPosition);
                    }
                    background: Rectangle {
                        color: Theme.background
                        border.color: question.activeFocus ? Theme.accent : Theme.border
                        radius: Theme.controlRadius
                    }
                    Keys.onReturnPressed: event => {
                        if (!(event.modifiers & Qt.ShiftModifier)) {
                            pane.sendQuestion();
                            event.accepted = true;
                        } else
                            event.accepted = false;
                    }
                    Keys.onEnterPressed: event => {
                        if (!(event.modifiers & Qt.ShiftModifier)) {
                            pane.sendQuestion();
                            event.accepted = true;
                        } else
                            event.accepted = false;
                    }
                }
            }
            ActionButton {
                objectName: "sendFollowUpButton"
                text: "Send"
                Layout.minimumHeight: pane.followUpLineHeight
                Layout.maximumHeight: pane.followUpLineHeight
                Layout.preferredHeight: pane.followUpLineHeight
                Layout.alignment: Qt.AlignBottom
                enabled: !pane.busy && question.text.trim().length > 0 && question.text.length <= 2000
                onClicked: pane.sendQuestion()
            }
        }
    }
    Connections {
        target: pane.session
        function onFlashcardSaveFinished(success: bool, message: string) {
            pane.cardSaved = success;
            pane.saveFeedback = message;
        }
    }
    Connections {
        target: pane.explanation
        function onReplyStarted() {
            pane.saveFeedback = "";
            pane.cardSaved = false;
            Qt.callLater(conversation.anchorLatestReply);
        }
        function onChanged() {
            if (pane.explanation.state === "idle") {
                pane.saveFeedback = "";
                pane.cardSaved = false;
            }
        }
    }
}
