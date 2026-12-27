import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as QtDialogs
import QtTest
import org.kde.kirigami as Kirigami

TestCase {
    id: appearanceRoot

    name: "KdeWallpaperConfig"
    visible: true
    width: 1000
    height: 900

    property alias parentLayout: parentForm
    property var configComponent
    property var wallpaper

    function i18nd(domain, message) {
        return message;
    }

    function i18ndc(domain, context, message) {
        return message;
    }

    Kirigami.FormLayout {
        id: parentForm
    }

    SignalSpy {
        id: changedSpy
        signalName: "configurationChanged"
    }

    function initTestCase() {
        configComponent = Qt.createComponent(
            "../../extensions/kde/package/contents/ui/config.qml", Component.PreferSynchronous);
        compare(configComponent.status, Component.Ready, configComponent.errorString());
    }

    function cleanup() {
        changedSpy.target = null;
        changedSpy.clear();
        wallpaper = undefined;
    }

    function form(page) {
        for (const child of page.children) {
            if (child instanceof Kirigami.FormLayout) return child;
        }
        fail("Wallpaper configuration form was not created");
    }

    function defaultProperties() {
        return {
            parentLayout: null,
            width: 1000,
            height: 900,
            cfg_DisplayName: "",
            cfg_DisplayNameDefault: "",
            cfg_ShowDiagnostics: false,
            cfg_ShowDiagnosticsDefault: false,
            cfg_MouseForward: true,
            cfg_MouseForwardDefault: true,
            cfg_AccentColorFromWallpaper: false,
            cfg_AccentColorFromWallpaperDefault: false,
            cfg_FallbackEnabled: true,
            cfg_FallbackEnabledDefault: true,
            cfg_FallbackImage: "",
            cfg_FallbackImageDefault: ""
        };
    }

    function findCheckbox(item, label) {
        if (item instanceof QQC2.CheckBox
                && (item.text === label || item.Kirigami.FormData.label === label)) return item;
        for (const child of item.children) {
            const found = findCheckbox(child, label);
            if (found) return found;
        }
        return null;
    }

    function findDialogComponent(item) {
        for (const obj of item.data) {
            if (obj instanceof Component && obj.status === Component.Ready) {
                const probe = obj.createObject(null);
                const isFileDialog = probe && "nameFilters" in probe && "selectedFile" in probe;
                if (probe) probe.destroy();
                if (isFileDialog) return obj;
            }
        }
        return null;
    }

    function findViewHeader(item) {
        for (const child of item.children) {
            if (child instanceof Kirigami.InlineViewHeader) return child;
            const found = findViewHeader(child);
            if (found) return found;
        }
        return null;
    }

    function findButton(item, label) {
        if (item instanceof QQC2.ToolButton
                && (item.text === label || item.Kirigami.FormData.label === label)) return item;
        for (const child of item.children) {
            const found = findButton(child, label);
            if (found) return found;
        }
        return null;
    }

    function enclosingForm(item) {
        let p = item.parent;
        while (p) {
            if (p instanceof Kirigami.FormLayout) return p;
            p = p.parent;
        }
        return null;
    }

    function test_advancedSettingsCollapsible() {
        const page = createTemporaryObject(configComponent, appearanceRoot, defaultProperties());
        verify(page !== null);
        compare(page.advancedExpanded, false);

        const advancedCb = findCheckbox(page, "Show diagnostics overlay");
        verify(advancedCb !== null);
        const advForm = enclosingForm(advancedCb);
        verify(advForm !== null);
        compare(advForm.visible, false);
        compare(advancedCb.checked, false);

        const fallbackCb = findCheckbox(page, "Show fallback wallpaper when disconnected");
        const fbForm = enclosingForm(fallbackCb);
        verify(fbForm !== null);
        compare(fbForm.visible, true);
        verify(fbForm !== advForm);

        const toggle = findButton(page, "Advanced settings");
        verify(toggle !== null);
        compare(toggle.text, "");
        compare(toggle.Kirigami.FormData.label, "Advanced settings");
        compare(toggle.icon.name, "arrow-right-symbolic");

        compare(page.fallbackPicker.visible, true);
        wait(150);
        verify(Math.abs(toggle.x - fallbackCb.x) < 2);
        const collapsedHeight = page.fallbackPicker.height;
        verify(collapsedHeight > 0);

        mouseClick(toggle, toggle.width / 2, toggle.height / 2);
        tryCompare(page, "advancedExpanded", true);
        tryCompare(advForm, "visible", true);
        compare(toggle.icon.name, "arrow-down-symbolic");
        tryVerify(function() { return page.fallbackPicker.height < collapsedHeight; }, 2000);

        mouseClick(advancedCb, advancedCb.width / 2, advancedCb.height / 2);
        tryCompare(advancedCb, "checked", true);
        tryCompare(page, "cfg_ShowDiagnostics", true);

        mouseClick(toggle, toggle.width / 2, toggle.height / 2);
        tryCompare(page, "advancedExpanded", false);
        tryCompare(advForm, "visible", false);
        tryVerify(function() { return Math.abs(page.fallbackPicker.height - collapsedHeight) < 1; }, 2000);
    }

    function test_hostProperties() {
        const configuration = {
            DisplayName: "Test display",
            DisplayNameDefault: "",
            ShowDiagnostics: true,
            ShowDiagnosticsDefault: false,
            MouseForward: false,
            MouseForwardDefault: true,
            AccentColorFromWallpaper: true,
            AccentColorFromWallpaperDefault: false,
            FallbackEnabled: false,
            FallbackEnabledDefault: true,
            FallbackImage: Qt.resolvedUrl("data/fallback-sample.svg").toString(),
            FallbackImageDefault: ""
        };
        const properties = {
            configDialog: appearanceRoot,
            wallpaperConfiguration: configuration
        };
        const temporary = createTemporaryObject(configComponent, appearanceRoot, properties);
        verify(temporary !== null);
        compare(temporary.configDialog, appearanceRoot);
        compare(temporary.wallpaperConfiguration, configuration);
        for (const key of Object.keys(configuration)) {
            verify(("cfg_" + key) in temporary);
            properties["cfg_" + key] = configuration[key];
        }

        const page = createTemporaryObject(configComponent, appearanceRoot, properties);
        verify(page !== null);
        compare(page.configDialog, appearanceRoot);
        compare(page.wallpaperConfiguration, configuration);
        for (const key of Object.keys(configuration)) {
            compare(page["cfg_" + key], configuration[key]);
        }
        compare(form(page).twinFormLayouts.length, 1);
        compare(form(page).twinFormLayouts[0], parentForm);
        compare(page.fallbackPicker.image, configuration.FallbackImage);
        compare(page.fallbackPicker.fallbackEnabled, false);

        page.cfg_MouseForwardChanged.connect(function() {
            configuration.MouseForward = page.cfg_MouseForward;
        });
        page.cfg_MouseForward = true;
        compare(configuration.MouseForward, true);

        changedSpy.target = page;
        verify(changedSpy.valid);
        page.configurationChanged();
        compare(changedSpy.count, 1);
    }

    function test_fallbackCheckboxPlacementAndToggle() {
        const page = createTemporaryObject(configComponent, appearanceRoot, defaultProperties());
        verify(page !== null);

        const cb = findCheckbox(page, "Show fallback wallpaper when disconnected");
        verify(cb !== null);
        compare(cb.text, "");
        compare(cb.Kirigami.FormData.label, "Show fallback wallpaper when disconnected");
        compare(cb.checked, true);

        const picker = page.fallbackPicker;
        compare(picker.fallbackEnabled, true);
        compare(picker.enabled, true);

        const enabledSpy = Qt.createQmlObject(
            'import QtTest; SignalSpy { signalName: "cfg_FallbackEnabledChanged" }', appearanceRoot);
        enabledSpy.target = page;
        wait(150);

        mouseClick(cb, cb.width / 2, cb.height / 2);
        compare(cb.checked, false);
        compare(page.cfg_FallbackEnabled, false);
        compare(picker.fallbackEnabled, false);
        compare(picker.enabled, false);
        compare(enabledSpy.count, 1);

        mouseClick(cb, cb.width / 2, cb.height / 2);
        compare(cb.checked, true);
        compare(page.cfg_FallbackEnabled, true);
        compare(picker.fallbackEnabled, true);
        compare(picker.enabled, true);
        compare(enabledSpy.count, 2);
    }

    function test_fallbackGridSelectionAndDefault() {
        const props = defaultProperties();
        props.cfg_FallbackImage = "";
        const page = createTemporaryObject(configComponent, appearanceRoot, props);
        verify(page !== null);

        const picker = page.fallbackPicker;
        tryVerify(function() { return !picker.backend.loading; }, 15000);
        tryVerify(function() { return picker.gridView.view.count > 0; }, 5000);
        picker.gridView.view.forceLayout();
        tryVerify(function() { return picker.gridView.view.itemAtIndex(0) !== null; }, 5000);

        compare(page.cfg_FallbackImage, "");
        compare(picker.sortedModel.indexOf(""), -1);
        compare(picker.gridView.view.currentIndex, -1);

        const item0 = picker.gridView.view.itemAtIndex(0);
        verify(item0.text.length > 0);
        verify(item0.key.length > 0);
        const expectedUrl = picker.backend.makeWallpaperUrl(item0.key, item0.selectors).toString();

        const imageSpy = Qt.createQmlObject(
            'import QtTest; SignalSpy { signalName: "cfg_FallbackImageChanged" }', appearanceRoot);
        imageSpy.target = page;

        mouseClick(item0, item0.width / 2, item0.height / 2);
        compare(page.cfg_FallbackImage, expectedUrl);
        compare(picker.image, expectedUrl);
        verify(imageSpy.count >= 1);

        const row = picker.sortedModel.indexOf(expectedUrl);
        verify(row >= 0);
        tryVerify(function() { return picker.gridView.view.currentIndex === row; }, 5000);

        picker.selectDefault();
        compare(page.cfg_FallbackImage, page.cfg_FallbackImageDefault);
        compare(page.cfg_FallbackImage, "");
        compare(picker.gridView.view.currentIndex, -1);
    }

    function test_fallbackAddFilesAndDialog() {
        const props = defaultProperties();
        const page = createTemporaryObject(configComponent, appearanceRoot, props);
        verify(page !== null);

        const picker = page.fallbackPicker;
        tryVerify(function() { return !picker.backend.loading; }, 15000);

        const fdComp = findDialogComponent(picker);
        verify(fdComp !== null);
        const dlg = fdComp.createObject(picker);
        verify(dlg !== null);
        compare(dlg.fileMode, QtDialogs.FileDialog.OpenFiles);
        verify(dlg.nameFilters.length >= 1);
        dlg.destroy();

        const sampleUrl = Qt.resolvedUrl("data/fallback-sample.svg").toString();
        compare(picker.rawModel.indexOf(sampleUrl), -1);

        const firstAdded = picker._handleAddAccepted([sampleUrl], Qt.url("file:///tmp"));
        compare(firstAdded, sampleUrl);
        compare(page.cfg_FallbackImage, sampleUrl);
        tryVerify(function() { return picker.rawModel.indexOf(sampleUrl) >= 0; }, 5000);
        const row = picker.sortedModel.indexOf(sampleUrl);
        verify(row >= 0);
        tryVerify(function() { return picker.gridView.view.currentIndex === row; }, 5000);

        picker.selectDefault();
        compare(page.cfg_FallbackImage, "");

        const header = findViewHeader(picker);
        verify(header !== null);
        compare(header.actions.length, 3);
        compare(header.actions[0].text, "Add…");
        compare(header.actions[1].text, "Get New…");
        compare(header.actions[2].text, "Default");
        compare(header.actions[2].tooltip, "Plasma default wallpaper");
        compare(header.actions[2].enabled, false);

        const addedAgain = picker._handleAddAccepted([sampleUrl], Qt.url("file:///tmp"));
        verify(addedAgain.length > 0);
        compare(page.cfg_FallbackImage, sampleUrl);
        tryVerify(function() { return header.actions[2].enabled; }, 5000);
        header.actions[2].trigger();
        compare(page.cfg_FallbackImage, "");
        compare(header.actions[2].enabled, false);
    }

    function test_saveConfigWithNoPendingAdditions() {
        const page = createTemporaryObject(configComponent, appearanceRoot, defaultProperties());
        verify(page !== null);
        verify(typeof page.saveConfig === "function");
        page.saveConfig();
        compare(page.cfg_FallbackImage, "");
    }

    function test_withoutHostConfiguration() {
        const page = createTemporaryObject(configComponent, appearanceRoot, {
            parentLayout: null
        });
        verify(page !== null);
        compare(page.wallpaperConfiguration, null);
        compare(form(page).twinFormLayouts.length, 0);
    }

    function test_wallpaperConfigurationFallback() {
        wallpaper = { configuration: { MouseForward: true } };
        const page = createTemporaryObject(configComponent, appearanceRoot);
        verify(page !== null);
        compare(page.wallpaperConfiguration, wallpaper.configuration);
    }
}
