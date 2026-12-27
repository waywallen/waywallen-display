pragma ComponentBehavior: Bound

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.kcmutils as KCM

KCM.GridDelegate {
    id: wallpaperDelegate

    required property var model
    required property int index

    readonly property string key: model.source
    readonly property list<string> selectors: model.selectors
    readonly property int row: index
    property alias previewSize: previewImage.sourceSize

    signal chooseWallpaper(string key, var selectors, int row)
    signal openContainingFolderRequested(int row)

    text: model.display
    subtitle: model.author
    toolTip: model.display
    thumbnailAvailable: true

    hoverEnabled: true

    actions: [
        Kirigami.Action {
            icon.name: "document-open-folder"
            tooltip: i18nd("plasma_wallpaper_org.kde.image", "Open Containing Folder")
            onTriggered: wallpaperDelegate.openContainingFolderRequested(wallpaperDelegate.row)
        }
    ]

    thumbnail: Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor

        Kirigami.Icon {
            anchors.centerIn: parent
            width: Kirigami.Units.iconSizes.large
            height: width
            source: "view-preview"
            visible: previewImage.status !== Image.Ready
        }

        Image {
            id: previewImage

            anchors.fill: parent
            asynchronous: true
            retainWhileLoading: true
            cache: false
            fillMode: Image.PreserveAspectCrop
            source: model.preview
            sourceSize: Qt.size(320, 180)
        }
    }

    onClicked: wallpaperDelegate.chooseWallpaper(wallpaperDelegate.key, wallpaperDelegate.selectors, wallpaperDelegate.row)
}
