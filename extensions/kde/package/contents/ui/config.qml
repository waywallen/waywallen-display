import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: root

    spacing: 0

    property bool advancedExpanded: false

    property var configDialog
    property var wallpaperConfiguration: typeof wallpaper !== "undefined" ? wallpaper.configuration : null
    property var parentLayout: typeof appearanceRoot !== "undefined" ? appearanceRoot.parentLayout : null
    readonly property alias fallbackPicker: fallbackImagePicker

    property string cfg_DisplayName
    property string cfg_DisplayNameDefault
    property bool   cfg_ShowDiagnostics
    property bool   cfg_ShowDiagnosticsDefault
    property bool   cfg_MouseForward
    property bool   cfg_MouseForwardDefault
    property bool   cfg_AccentColorFromWallpaper
    property bool   cfg_AccentColorFromWallpaperDefault
    property bool   cfg_FallbackEnabled
    property bool   cfg_FallbackEnabledDefault
    property string cfg_FallbackImage
    property string cfg_FallbackImageDefault

    signal configurationChanged()

    function saveConfig() {
        root.fallbackPicker.commit();
    }

    property string _probeError: ""
    property string _libVersion: ""

    // Loading the packaged PluginInfo type verifies the selected display
    // module and exposes the libdisplay version.
    function _probeModule() {
        const c = Qt.createComponent("Plugin/PluginInfo.qml", Component.PreferSynchronous, root);
        if (!c) {
            root._probeError = i18nd("plasma_wallpaper_org.waywallen.kde",
                                     "Failed to create QML component for PluginInfo.qml");
            root._libVersion = "";
            return;
        }
        const finish = () => {
            if (c.status === Component.Error) {
                root._probeError = c.errorString();
                root._libVersion = "";
            } else if (c.status === Component.Ready) {
                root._probeError = "";
                const obj = c.createObject(root);
                if (obj) {
                    root._libVersion = obj.version || "";
                    obj.destroy();
                } else {
                    root._libVersion = "";
                }
            }
        };
        if (c.status === Component.Loading) {
            c.statusChanged.connect(finish);
        } else {
            finish();
        }
    }

    Component.onCompleted: root._probeModule()

    Kirigami.FormLayout {
        id: formLayoutTop

        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Layout.bottomMargin: root.advancedExpanded ? Kirigami.Units.smallSpacing : Kirigami.Units.largeSpacing
        twinFormLayouts: root.parentLayout ? [root.parentLayout] : []

        QQC2.TextField {
            id: displayNameField
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Display name:")
            placeholderText: i18nd("plasma_wallpaper_org.waywallen.kde", "Auto-generated per screen")
            text: cfg_DisplayName
            onTextChanged: cfg_DisplayName = text
        }

        QQC2.CheckBox {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Show fallback wallpaper when disconnected")
            checked: cfg_FallbackEnabled
            onToggled: cfg_FallbackEnabled = checked
        }

        QQC2.ToolButton {
            id: advancedToggle

            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Advanced settings")
            icon.name: root.advancedExpanded ? "arrow-down-symbolic" : "arrow-right-symbolic"
            onClicked: root.advancedExpanded = !root.advancedExpanded
        }
    }

    Kirigami.FormLayout {
        id: advancedFormLayout

        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Layout.bottomMargin: Kirigami.Units.largeSpacing
        visible: root.advancedExpanded
        twinFormLayouts: root.parentLayout ? [formLayoutTop, root.parentLayout] : [formLayoutTop]

        QQC2.CheckBox {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Show diagnostics overlay")
            checked: cfg_ShowDiagnostics
            onToggled: cfg_ShowDiagnostics = checked
        }

        QQC2.CheckBox {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Forward mouse events to wallpaper")
            checked: cfg_MouseForward
            onToggled: cfg_MouseForward = checked
        }

        QQC2.CheckBox {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Accent color from wallpaper")
            checked: cfg_AccentColorFromWallpaper
            onToggled: cfg_AccentColorFromWallpaper = checked
        }

        QQC2.Label {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Project:")
            text: "<a href=\"https://github.com/waywallen/waywallen\">github.com/waywallen/waywallen</a>"
            textFormat: Text.RichText
            onLinkActivated: (link) => Qt.openUrlExternally(link)
        }

        QQC2.Label {
            Kirigami.FormData.label: i18nd("plasma_wallpaper_org.waywallen.kde", "Version:")
            visible: root._libVersion.length > 0
            text: root._libVersion
        }
    }

    FallbackImagePicker {
        id: fallbackImagePicker

        Layout.fillWidth: true
        Layout.fillHeight: true
        fallbackEnabled: cfg_FallbackEnabled
        image: cfg_FallbackImage
        defaultImage: cfg_FallbackImageDefault
        onImageSelected: (imageUrl) => cfg_FallbackImage = imageUrl
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: true
        type: Kirigami.MessageType.Information
        text: i18nd("plasma_wallpaper_org.waywallen.kde",
                    "After upgrading the plugin, restart plasmashell to pick up the new QML module:<br/><code>systemctl --user restart plasma-plasmashell.service</code>")
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        Layout.topMargin: Kirigami.Units.smallSpacing
        visible: Qt.platform.pluginName === "xcb"
        type: Kirigami.MessageType.Information
        text: i18nd("plasma_wallpaper_org.waywallen.kde",
                    "On X11 sessions (e.g. Steam Deck), plasmashell needs the EGL XCB backend to import the wallpaper's DMA-BUFs. Create <code>~/.config/systemd/user/plasma-plasmashell.service.d/override.conf</code> with:<br/><pre>[Service]\nEnvironment=QT_XCB_GL_INTEGRATION=xcb_egl</pre>then run <code>systemctl --user daemon-reload</code> and restart plasmashell.")
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        Layout.topMargin: Kirigami.Units.smallSpacing
        visible: root._probeError.length > 0
        type: Kirigami.MessageType.Error
        text: i18nd("plasma_wallpaper_org.waywallen.kde",
                    "<b>Failed to load the display module.</b><br/>Please report at <a href=\"https://github.com/waywallen/waywallen-display/issues\">github.com/waywallen/waywallen-display/issues</a>")
        onLinkActivated: (link) => Qt.openUrlExternally(link)
    }

    QQC2.TextArea {
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        Layout.topMargin: Kirigami.Units.smallSpacing
        Layout.bottomMargin: Kirigami.Units.largeSpacing
        visible: root._probeError.length > 0
        readOnly: true
        wrapMode: TextEdit.Wrap
        textFormat: TextEdit.PlainText
        font.family: "monospace"
        font.pixelSize: Kirigami.Theme.smallFont.pixelSize
        selectByMouse: true
        text: root._probeError
    }

}
