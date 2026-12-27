import QtQuick
import QtTest

TestCase {
    id: testRoot

    name: "KdeFallbackWallpaper"
    when: windowShown

    width: 1280
    height: 720

    property Component fallbackComponent

    function initTestCase() {
        fallbackComponent = Qt.createComponent(
            "../../extensions/kde/package/contents/ui/FallbackWallpaper.qml",
            Component.PreferSynchronous);
        compare(fallbackComponent.status, Component.Ready, fallbackComponent.errorString());
    }

    function createFallback(source) {
        const item = createTemporaryObject(fallbackComponent, testRoot, {
            width: 1280,
            height: 720,
            source: String(source)
        });
        verify(item !== null);
        return item;
    }

    function imageLoader(item) {
        for (const child of item.children) {
            if ("sourceComponent" in child && "item" in child && "status" in child) {
                return child;
            }
        }
        return null;
    }

    // Both Image.Ready and TransientImage.Status.Ready are 1.
    function verifyReadyImage(item) {
        const loader = imageLoader(item);
        verify(loader !== null);
        tryVerify(function() {
            return loader.status === Loader.Ready
                    && loader.item !== null
                    && loader.item.status === 1;
        }, 5000);
    }

    function test_defaultSourceLoadsPlasmaDefault() {
        const item = createFallback("");
        tryVerify(function() { return item.modelImage.toString().length > 0; });
        compare(item._triedDefault, false);
        compare(item._defaultFailed, false);
        verifyReadyImage(item);
        const inner = imageLoader(item).item;
        compare(inner.source.toString(), item.modelImage.toString());
    }

    function test_customImageLoads() {
        const source = Qt.resolvedUrl("data/fallback-sample.svg");
        const item = createFallback(source);
        tryVerify(function() { return item.modelImage.toString() === String(source); });
        compare(item._triedDefault, false);
        compare(item._defaultFailed, false);
        verifyReadyImage(item);
    }

    function test_missingImageFallsBackToDefault() {
        const item = createFallback(Qt.resolvedUrl("data/does-not-exist.png"));
        tryVerify(function() { return item._triedDefault; });
        compare(item._defaultFailed, false);
        tryVerify(function() {
            const url = item.modelImage.toString();
            return url.length > 0 && url.indexOf("does-not-exist.png") === -1;
        });
        verifyReadyImage(item);
    }

    function test_corruptImageFallsBackToDefault() {
        const item = createFallback(Qt.resolvedUrl("data/fallback-corrupt.svg"));
        tryVerify(function() { return item._triedDefault; });
        compare(item._defaultFailed, false);
        tryVerify(function() {
            const url = item.modelImage.toString();
            return url.length > 0 && url.indexOf("fallback-corrupt.svg") === -1;
        });
        verifyReadyImage(item);
    }

    function test_sourceChangeResetsRecoveryState() {
        const item = createFallback(Qt.resolvedUrl("data/does-not-exist.png"));
        tryVerify(function() { return item._triedDefault; });

        const validSource = Qt.resolvedUrl("data/fallback-sample.svg");
        item.source = validSource;
        compare(item._triedDefault, false);
        compare(item._defaultFailed, false);
        tryVerify(function() { return item.modelImage.toString() === String(validSource); });
        verifyReadyImage(item);
    }

    function test_unrecoverableFailureHidesImage() {
        const item = createFallback("");
        item.recoverOrFail("test default failure");
        compare(item._triedDefault, false);
        compare(item._defaultFailed, true);
        compare(item.modelImage.toString(), "");
        compare(imageLoader(item).visible, false);
    }
}
