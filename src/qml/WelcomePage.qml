import QtQuick
import QtQuick.Controls.Fusion
import QtQuick.Layouts

Pane {
    padding: 0

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.preferredWidth: 340
            Layout.fillWidth: false
            Layout.fillHeight: true
            Layout.margins: 12
            spacing: 6

            Button {
                text: "Open"
                Layout.fillWidth: true
                onClicked: welcome.openFolderRequested()
            }

            Button {
                text: "New Project"
                enabled: false
                Layout.fillWidth: true
            }

            TextField {
                placeholderText: "Search projects"
                Layout.fillWidth: true
                Layout.topMargin: 12
                onTextChanged: recentProjects.setFilterFixedString(text)
            }

            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: recentProjects

                delegate: ItemDelegate {
                    required property string name
                    required property string path
                    required property string displayPath

                    width: ListView.view.width
                    onClicked: welcome.projectSelected(path)

                    contentItem: Column {
                        Label { text: name; font.bold: true }
                        Label { text: displayPath; opacity: 0.6; font.pointSize: 8 }
                    }
                }
            }
        }

        Label {
            text: appTitle
            font.pointSize: 20
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }
}