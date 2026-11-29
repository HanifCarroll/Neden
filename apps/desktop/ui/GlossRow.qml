pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Neden

Flow {
    id: gloss
    required property var parts
    visible: parts.length > 0
    spacing: Theme.space1
    readonly property real cellPadding: parts.length > 6 ? Theme.space1 : Theme.space2

    Repeater {
        model: gloss.parts
        delegate: Item {
            id: part
            required property var modelData
            objectName: "glossPart"
            width: Math.min(gloss.width, Math.max(38, Math.min(128, Math.max(form.implicitWidth, meaning.implicitWidth) + gloss.cellPadding * 2)))
            height: labels.implicitHeight

            Rectangle {
                x: -gloss.spacing / 2
                height: part.height
                width: 1
                visible: part.x > 0
                color: Theme.border
            }
            Column {
                id: labels
                anchors.fill: parent
                anchors.leftMargin: gloss.cellPadding
                anchors.rightMargin: gloss.cellPadding
                spacing: Theme.space1
                Label {
                    id: form
                    objectName: "glossForm"
                    width: parent.width
                    text: part.modelData.text
                    textFormat: Text.PlainText
                    color: part.modelData.kind === "stem" ? Theme.accent : part.modelData.kind === "link" ? Theme.muted : Theme.ink
                    font.pixelSize: Theme.body
                    font.bold: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
                Label {
                    id: meaning
                    objectName: "glossMeaning"
                    width: parent.width
                    text: part.modelData.meaning
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.pixelSize: Theme.caption
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
