#include "QsgPresentationNode.hpp"

#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <cstdio>
#include <cstring>

// Exercise the real material against a held frame, including updates that
// change only shader uniforms and a return to the unfiltered texture.
class Sample final : public QQuickItem {
public:
    explicit Sample(QQuickWindow& window): QQuickItem(window.contentItem()) {
        setSize(QSizeF(96, 64));
        setFlag(ItemHasContents);
    }

    WallpaperColorTransform transform;

    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override {
        auto* node = static_cast<WallpaperImageNode*>(old);
        if (! node) {
            node = new WallpaperImageNode;
            QImage image(4, 1, QImage::Format_RGBA8888_Premultiplied);
            image.fill(Qt::red);
            image.setPixelColor(2, 0, QColor(64, 128, 192, 128));
            image.setPixelColor(3, 0, Qt::transparent);
            node->setTexture(window()->createTextureFromImage(image));
        }
        node->configure(QRectF(1, 0, 3, 1), boundingRect(), transform);
        return node;
    }
};

static bool near(const QColor& actual, QColor expected) {
    if (qAbs(actual.red() - expected.red()) <= 4 && qAbs(actual.green() - expected.green()) <= 4 &&
        qAbs(actual.blue() - expected.blue()) <= 4)
        return true;
    std::fprintf(
        stderr, "Expected %s, got %s\n", qPrintable(expected.name()), qPrintable(actual.name()));
    return false;
}

static constexpr std::array<float, 12> rotate { 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0 };
static constexpr std::array<float, 12> grey { 0, 0, 0, .5f, 0, 0, 0, .5f, 0, 0, 0, .5f };

static void collectImages(QSGNode* node, QVector<WallpaperImageNode*>& images) {
    if (auto* image = dynamic_cast<WallpaperImageNode*>(node)) images.append(image);
    for (auto* child = node->firstChild(); child; child = child->nextSibling())
        collectImages(child, images);
}

// The offscreen software backend can exercise the real transition nodes
// and their materials without a compositor or a GPU.
static bool checkSwitch(QQuickWindow& window) {
    auto fail = [](const char* message) {
        std::fprintf(stderr, "%s\n", message);
        return false;
    };
    using Controller = std::unique_ptr<waywallen_presentation_controller_t,
                                       decltype(&waywallen_presentation_controller_free)>;
    Controller owner(waywallen_presentation_controller_new(),
                     waywallen_presentation_controller_free);
    if (! owner) return fail("Could not allocate the presentation controller");
    auto*           controller = owner.get();
    WallpaperColors colors;
    auto            bind = [&](uint64_t generation, uint64_t token) {
        waywallen_presentation_controller_begin_incoming(
            controller, generation, token, 1, 2, 2, 0, true);
        waywallen_composition_config_t config {};
        config.generation = config.buffer_generation = generation;
        waywallen_presentation_controller_apply_config(controller, &config);
    };
    auto present = [&](uint64_t generation, bool transition) {
        uint64_t                         serial = 0;
        waywallen_presentation_content_t content {};
        if (! waywallen_presentation_controller_incoming_for(controller, generation, &content))
            return false;
        const auto expected = transition ? WAYWALLEN_PRESENTATION_PREPARE_TRANSITION
                                         : WAYWALLEN_PRESENTATION_PREPARE_DIRECT;
        if (waywallen_presentation_controller_prepare(controller, &content, true, true, &serial) !=
                expected ||
            ! waywallen_presentation_controller_promote(controller, serial))
            return false;
        colors.promote(transition);
        return waywallen_presentation_controller_accept(controller, serial, &content) !=
               WAYWALLEN_PRESENTATION_ACCEPT_REJECTED;
    };

    if (colors.update(controller, rotate.data()) || colors.current)
        return fail("A pre-bind transform must wait for a texture");
    bind(1, 10);
    if (! present(1, false) || colors.current != rotate)
        return fail("The first frame did not receive its transform");
    waywallen_presentation_controller_retire_incoming(controller, 1);
    if (colors.update(controller, grey.data()) || colors.current != rotate)
        return fail("An unbound transform recolored the retained texture");
    bind(2, 20);
    if (colors.update(controller, nullptr) || colors.current != rotate)
        return fail("An identity reset recolored the old texture before promotion");
    if (! present(2, true) || colors.outgoing != rotate || colors.current)
        return fail("The transition did not preserve the outgoing transform");

    QImage image(2, 2, QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::red);
    std::unique_ptr<TransitionNode> scene(TransitionNode::create(
        &window, 1, window.createTextureFromImage(image), window.createTextureFromImage(image)));
    if (! scene) return fail("No scene graph for the transition test");
    QVector<WallpaperImageNode*> images;
    collectImages(scene.get(), images);
    if (images.size() != 2) return fail("Expected two wallpaper image nodes");
    waywallen_presentation_content_t content {};
    content.width = content.height = 2;
    auto checkMaterials = [&](WaywallenDisplay::TransitionKind kind, bool oldPlain, bool newPlain) {
        scene->updateScene(kind, .5, 0, {}, QRectF(0, 0, 2, 2), content, content, 2, 2, colors);
        return (dynamic_cast<QSGTextureMaterial*>(images[0]->material()) != nullptr) == oldPlain &&
               (dynamic_cast<QSGTextureMaterial*>(images[1]->material()) != nullptr) == newPlain;
    };
    if (! checkMaterials(WaywallenDisplay::FadeTransition, false, true))
        return fail("The fade used the incoming material on the outgoing image");
    if (! colors.update(controller, grey.data()) || colors.outgoing != rotate ||
        colors.current != grey || ! checkMaterials(WaywallenDisplay::WipeTransition, false, false))
        return fail("A live edit during a transition must affect only the current image");

    waywallen_presentation_controller_retire_incoming(controller, 2);
    bind(3, 20);
    if (! present(3, false) || colors.current != grey || colors.outgoing)
        return fail("Same-content rebind lost colors without another transform event");
    if (! colors.update(controller, nullptr) || colors.current)
        return fail("A live reset must redraw a static wallpaper without another frame");
    waywallen_presentation_controller_retire_incoming(controller, 3);
    colors.update(controller, rotate.data());
    bind(4, 30);
    if (! present(4, true) || ! checkMaterials(WaywallenDisplay::GrowTransition, true, false))
        return fail("The grow transition recolored the identity outgoing image");

    waywallen_presentation_controller_set_transition_active(controller, true);
    waywallen_presentation_controller_retire_incoming(controller, 4);
    if (colors.update(controller, grey.data()) || colors.current != rotate || colors.outgoing)
        return fail("A queued replacement changed the transition already on screen");
    bind(5, 40);
    waywallen_presentation_controller_retire_incoming(controller, 5);
    waywallen_presentation_controller_set_transition_active(controller, false);
    if (present(5, true) || colors.current != rotate)
        return fail("An abandoned candidate applied its colors without a frame");

    waywallen_presentation_controller_reset(controller);
    colors = {};
    bind(1, 10);
    if (! present(1, false) || colors.current || colors.outgoing)
        return fail("Reconnect retained a transform from the old session");
    return true;
}

int main(int argc, char** argv) {
    const bool switches = argc == 2 && std::strcmp(argv[1], "--switches") == 0;
    if (! switches && qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        return 77;
    QGuiApplication app(argc, argv);
    QQuickWindow    window;
    window.resize(96, 64);
    window.setColor(Qt::black);
    if (switches) {
        window.show();
        app.processEvents();
        return checkSwitch(window) ? 0 : 5;
    }
    Sample sample(window);
    window.show();
    app.processEvents();
    const auto check = [&](WallpaperColorTransform transform, QColor left, QColor center) {
        sample.transform = transform;
        sample.update();
        const auto image = window.grabWindow();
        if (image.isNull()) return false;
        const int w = image.width(), y = image.height() / 2;
        return near(image.pixelColor(w / 6, y), left) && near(image.pixelColor(w / 2, y), center) &&
               near(image.pixelColor(5 * w / 6, y), Qt::black);
    };
    if (! check({}, Qt::red, QColor(32, 64, 96))) return 1;
    if (! check(rotate, Qt::green, QColor(96, 32, 64))) return 2;
    if (! check(grey, QColor(128, 128, 128), QColor(64, 64, 64))) return 3;
    if (! check({}, Qt::red, QColor(32, 64, 96))) return 4;
    return 0;
}
