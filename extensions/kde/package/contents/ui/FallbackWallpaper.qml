pragma ComponentBehavior: Bound

import QtQuick
import org.kde.plasma.wallpapers.image as Wallpaper

Item {
    id: root

    property string source: ""

    property bool _triedDefault: false
    property bool _defaultFailed: false
    readonly property var imageItem: imageLoader.item
    readonly property size imageTargetSize: Qt.size(
        Math.max(1, Math.round(root.width * Screen.devicePixelRatio)),
        Math.max(1, Math.round(root.height * Screen.devicePixelRatio)))
    readonly property url modelImage: _defaultFailed ? "" : mediaProxy.modelImage

    function evaluate() {
        if (_defaultFailed) {
            return;
        }
        if (mediaProxy.providerType === Wallpaper.Provider.Unknown) {
            recoverOrFail("unsupported or missing fallback image: " + root.source);
            return;
        }
        // Both Image.Error and TransientImage.Error are 3.
        if (root.imageItem && root.imageItem.status === 3) {
            recoverOrFail("failed to load fallback image: " + root.modelImage);
        }
    }

    function recoverOrFail(message) {
        if (!_triedDefault && root.source !== "") {
            _triedDefault = true;
            console.warn("Waywallen fallback:", message, "- using Plasma default wallpaper");
            mediaProxy.useSingleImageDefaults();
        } else {
            _defaultFailed = true;
            console.warn("Waywallen fallback:", message, "- using solid color");
        }
    }

    onSourceChanged: {
        _triedDefault = false;
        _defaultFailed = false;
        Qt.callLater(evaluate);
    }

    Component.onCompleted: Qt.callLater(evaluate)

    Rectangle {
        anchors.fill: parent
        color: "#202020"
    }

    Wallpaper.MediaProxy {
        id: mediaProxy

        source: root.source
        targetSize: root.imageTargetSize

        onProviderTypeChanged: Qt.callLater(root.evaluate)
        onModelImageChanged: Qt.callLater(root.evaluate)
    }

    Component {
        id: simpleImageComponent

        Image {
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: root.imageTargetSize
        }
    }

    Loader {
        id: imageLoader
        anchors.fill: parent
        asynchronous: false
        source: "FallbackTransientImage.qml"
        visible: !root._defaultFailed

        onStatusChanged: {
            // Plasma < 6.6 has no TransientImage; its package image provider
            // handles image://package URLs with a plain Image instead.
            if (status === Loader.Error) {
                source = "";
                sourceComponent = simpleImageComponent;
            }
        }
    }

    Binding {
        target: imageLoader.item
        property: "source"
        value: root.modelImage
        when: imageLoader.status === Loader.Ready && imageLoader.item !== null
        restoreMode: Binding.RestoreNone
    }

    Connections {
        target: imageLoader.item
        function onStatusChanged() {
            Qt.callLater(root.evaluate);
        }
    }
}
