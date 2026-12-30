#include "WallpaperImageNode.hpp"

#include <QSGMaterialShader>
#include <cstring>

class WallpaperImageNode::ColorMaterial::Shader final : public QSGMaterialShader {
public:
    Shader() {
        setShaderFileName(VertexStage, QStringLiteral(":/waywallen/display/wallpaper.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/waywallen/display/wallpaper.frag.qsb"));
    }

    bool updateUniformData(RenderState& state, QSGMaterial* material, QSGMaterial*) override {
        auto*       data    = state.uniformData()->data();
        const auto& rows    = static_cast<ColorMaterial*>(material)->rows;
        const float opacity = state.opacity();
        // std140: mat4, three vec4 rows, float.
        std::memcpy(data, state.combinedMatrix().constData(), 64);
        std::memcpy(data + 64, rows.data(), 48);
        std::memcpy(data + 112, &opacity, sizeof(opacity));
        return true;
    }

    void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                            QSGMaterial* material, QSGMaterial*) override {
        if (binding != 1) return;
        *texture = static_cast<ColorMaterial*>(material)->texture;
        (*texture)->setFiltering(QSGTexture::Linear);
        (*texture)->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    }
};

QSGMaterialType* WallpaperImageNode::ColorMaterial::type() const {
    static QSGMaterialType type;
    return &type;
}

QSGMaterialShader*
WallpaperImageNode::ColorMaterial::createShader(QSGRendererInterface::RenderMode) const {
    return new Shader;
}

WallpaperImageNode::WallpaperImageNode()
    : m_geometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4) {
    m_plain.setFiltering(QSGTexture::Linear);
    m_adjusted.setFlag(QSGMaterial::Blending);
    setGeometry(&m_geometry);
    setMaterial(&m_plain);
}

void WallpaperImageNode::setTexture(QSGTexture* texture) {
    m_texture.reset(texture);
    m_plain.setTexture(texture);
    m_adjusted.texture = texture;
    m_source           = {};
    markDirty(DirtyMaterial);
}

void WallpaperImageNode::configure(const QRectF& source, const QRectF& destination,
                                   const WallpaperColorTransform& transform) {
    if (source != m_source || destination != m_destination) {
        m_source      = source;
        m_destination = destination;
        QSGGeometry::updateTexturedRectGeometry(
            &m_geometry, destination, m_texture->convertToNormalizedSourceRect(source));
        markDirty(DirtyGeometry);
    }
    if (transform) {
        if (material() != &m_adjusted || m_adjusted.rows != *transform) {
            m_adjusted.rows = *transform;
            setMaterial(&m_adjusted);
            markDirty(DirtyMaterial);
        }
    } else if (material() != &m_plain) {
        setMaterial(&m_plain);
        markDirty(DirtyMaterial);
    }
}
