pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Dialogs as QtDialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kcmutils as KCM
import org.kde.kitemmodels as KItemModels
import org.kde.newstuff as NewStuff
import org.kde.plasma.wallpapers.image as WP

ColumnLayout {
    id: root

    spacing: 0

    property bool fallbackEnabled: true
    property string image: ""
    property string defaultImage: ""
    property size screenSize: Qt.size(Screen.width, Screen.height)

    readonly property alias gridView: wallpapersGrid
    readonly property alias sortedModel: sortedWallpaperModel
    readonly property alias backend: imageBackend
    readonly property var rawModel: imageBackend.wallpaperModel

    signal imageSelected(string imageUrl)

    enabled: root.fallbackEnabled

    function commit() {
        // Only commit additions; never commitDeletion() so applying settings
        // cannot delete wallpaper files from the user's disk.
        if (rawModel) {
            rawModel.commitAddition()
        }
    }

    function selectWallpaper(key, selectors) {
        root.imageSelected(imageBackend.makeWallpaperUrl(key, selectors).toString())
    }

    function selectDefault() {
        root.imageSelected(root.defaultImage)
    }

    function resetCurrentIndex() {
        wallpapersGrid.view.currentIndex = sortedWallpaperModel.indexOf(root.image)
    }

    function ensureCurrentImageInModel() {
        if (!rawModel || imageBackend.loading || root.image.length === 0) {
            return
        }
        if (rawModel.indexOf(root.image) < 0) {
            imageBackend.addUsersWallpaper(root.image)
        }
    }

    function revealCurrentImage() {
        const row = sortedWallpaperModel.indexOf(root.image)
        if (row >= 0) {
            wallpapersGrid.view.positionViewAtIndex(row, GridView.Visible)
        }
    }

    function openChooserDialog() {
        const dialog = addFileDialogComponent.createObject(root)
        if (dialog) {
            dialog.open()
        }
    }

    function _handleAddAccepted(urls, folder) {
        let firstImage = ""
        for (const url of urls) {
            const added = imageBackend.addUsersWallpaper(url)
            const urlString = String(url)
            if (firstImage.length === 0
                    && (added.length > 0 || (rawModel && rawModel.indexOf(urlString) >= 0))) {
                firstImage = urlString
            }
        }
        imageBackend.lastFolder = folder
        if (firstImage.length > 0) {
            root.imageSelected(firstImage)
            Qt.callLater(root.revealCurrentImage)
        }
        return firstImage
    }

    onImageChanged: {
        ensureCurrentImageInModel()
        resetCurrentIndex()
    }

    Component.onCompleted: {
        ensureCurrentImageInModel()
        resetCurrentIndex()
    }

    WP.ImageBackend {
        id: imageBackend

        renderingMode: WP.ImageBackend.SingleImage
        targetSize: Qt.size(root.screenSize.width * Screen.devicePixelRatio,
                            root.screenSize.height * Screen.devicePixelRatio)
    }

    KItemModels.KSortFilterProxyModel {
        id: sortedWallpaperModel

        sortRole: Qt.DisplayRole
        sortCaseSensitivity: Qt.CaseInsensitive
        sortColumn: 0
        sourceModel: imageBackend.wallpaperModel

        function indexOf(image) {
            if (!sourceModel || image.length === 0) {
                return -1
            }
            const idx = root.rawModel.indexOf(image)
            if (idx < 0) {
                return -1
            }
            const sourceIndex = sourceModel.index(idx, 0)
            return mapFromSource(sourceIndex).row
        }

        function openContainingFolder(listIndex) {
            if (sourceModel && listIndex >= 0) {
                root.rawModel.openContainingFolder(mapToSource(index(listIndex, 0)).row)
            }
        }
    }

    Connections {
        target: imageBackend

        function onLoadingChanged(loading) {
            if (loading) {
                return
            }
            root.ensureCurrentImageInModel()
            root.resetCurrentIndex()
        }
    }

    Connections {
        target: sortedWallpaperModel

        function onRowsInserted() {
            root.resetCurrentIndex()
        }

        function onModelReset() {
            root.resetCurrentIndex()
        }
    }

    Component {
        id: addFileDialogComponent

        QtDialogs.FileDialog {
            currentFolder: imageBackend.lastFolder
            nameFilters: [imageBackend.nameFilters()]
            fileMode: QtDialogs.FileDialog.OpenFiles
            options: QtDialogs.FileDialog.ReadOnly
            title: i18ndc("plasma_wallpaper_org.kde.image", "@title:window", "Open Image")

            onAccepted: {
                root._handleAddAccepted(selectedFiles, currentFolder)
                destroy()
            }
            onRejected: destroy()
        }
    }

    Kirigami.Separator {
        Layout.fillWidth: true
    }

    Kirigami.InlineViewHeader {
        Layout.fillWidth: true
        text: i18nd("plasma_wallpaper_org.kde.image", "Images")
        enabled: root.enabled

        actions: [
            Kirigami.Action {
                icon.name: "list-add-symbolic"
                text: i18ndc("plasma_wallpaper_org.kde.image", "@action:button the thing being added is an image file", "Add…")
                Accessible.name: i18ndc("plasma_wallpaper_org.kde.image", "@action:button", "Add Wallpaper Image…")
                enabled: root.enabled
                displayHint: Kirigami.DisplayHint.KeepVisible
                onTriggered: root.openChooserDialog()
            },
            NewStuff.Action {
                configFile: Kirigami.Settings.isMobile ? "wallpaper-mobile.knsrc" : "wallpaper.knsrc"
                text: i18ndc("plasma_wallpaper_org.kde.image", "@action:button the new things being gotten are wallpapers", "Get New…")
                Accessible.name: i18ndc("plasma_wallpaper_org.kde.image", "@action:button", "Get New Wallpaper Images…")
                displayHint: Kirigami.DisplayHint.KeepVisible
                viewMode: NewStuff.Page.ViewMode.Preview
            },
            Kirigami.Action {
                icon.name: "edit-reset-symbolic"
                text: i18nd("kconfigwidgets6", "Default")
                tooltip: i18nd("plasma_wallpaper_org.waywallen.kde", "Plasma default wallpaper")
                Accessible.name: i18nd("plasma_wallpaper_org.waywallen.kde", "Plasma default wallpaper")
                enabled: root.enabled && root.image !== root.defaultImage
                displayHint: Kirigami.DisplayHint.KeepVisible
                onTriggered: root.selectDefault()
            }
        ]
    }

    DropArea {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: Kirigami.Units.gridUnit * 4

        onEntered: drag => {
            if (drag.hasUrls) {
                drag.accept()
            }
        }
        onDropped: drop => {
            if (root.enabled) {
                root._handleAddAccepted(drop.urls, imageBackend.lastFolder)
            }
        }

        Rectangle {
            anchors.fill: parent

            Kirigami.Theme.inherit: false
            Kirigami.Theme.colorSet: Kirigami.Theme.View
            color: Kirigami.Theme.backgroundColor

            KCM.GridView {
                id: wallpapersGrid

                anchors.fill: parent
                framedView: false
                opacity: imageBackend.loading ? 0 : 1
                Behavior on opacity {
                    OpacityAnimator {
                        duration: Kirigami.Units.longDuration
                        easing.type: Easing.InOutQuad
                    }
                }

                view.model: sortedWallpaperModel

                view.implicitCellWidth: {
                    const factor = root.screenSize.width / root.screenSize.height
                    const intendedLength = Kirigami.Units.gridUnit * (Kirigami.Settings.isMobile ? 10 : 6)
                    return factor * intendedLength + Kirigami.Units.smallSpacing * 2
                }
                view.implicitCellHeight: {
                    const intendedLength = Kirigami.Units.gridUnit * (Kirigami.Settings.isMobile ? 10 : 6)
                    return intendedLength + Kirigami.Units.smallSpacing * 2 + Kirigami.Units.gridUnit * 3
                }

                view.reuseItems: true

                view.delegate: FallbackThumbnailDelegate {
                    previewSize: {
                        const baseSize = Kirigami.Units.gridUnit * 22
                        const preferredSize = Qt.size(root.screenSize.width / 8, root.screenSize.height / 8)
                        const aspectRatio = root.screenSize.width / root.screenSize.height

                        if (aspectRatio >= 1.0) {
                            return preferredSize.width >= baseSize ? preferredSize : Qt.size(baseSize, baseSize / aspectRatio)
                        } else {
                            return preferredSize.height >= baseSize ? preferredSize : Qt.size(baseSize * aspectRatio, baseSize)
                        }
                    }
                    onChooseWallpaper: (key, selectors, row) => {
                        root.selectWallpaper(key, selectors)
                        wallpapersGrid.view.currentIndex = row
                    }
                    onOpenContainingFolderRequested: (row) => sortedWallpaperModel.openContainingFolder(row)
                }
            }
        }
    }
}
