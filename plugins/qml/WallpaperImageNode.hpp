#pragma once

#include "QtPresentationTypes.hpp"

#include <QSGGeometryNode>
#include <QSGTextureMaterial>
#include <array>
#include <memory>

// Use the original texture directly for both materials. Switching colors
// must not recreate the native image or require an offscreen render pass.
class WallpaperImageNode final : public QSGGeometryNode {
public:
    WallpaperImageNode();
    void setTexture(QSGTexture* texture);
    void configure(const QRectF& source, const QRectF& destination,
                   const WallpaperColorTransform& transform);

private:
    class ColorMaterial final : public QSGMaterial {
    public:
        QSGMaterialType*   type() const override;
        QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override;

        QSGTexture*           texture { nullptr };
        std::array<float, 12> rows {};
        class Shader;
    };

    std::unique_ptr<QSGTexture> m_texture;
    QSGGeometry                 m_geometry;
    QSGTextureMaterial          m_plain;
    ColorMaterial               m_adjusted;
    QRectF                      m_source;
    QRectF                      m_destination;
};
