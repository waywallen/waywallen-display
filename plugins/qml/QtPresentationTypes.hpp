#pragma once

#include <waywallen_display_presentation.h>

#include <QColor>
#include <QMatrix4x4>
#include <QRectF>
#include <algorithm>
#include <array>
#include <optional>

using WallpaperColorTransform = std::optional<std::array<float, 12>>;

// A transform can arrive between Unbind and Bind. Keep it for the next
// frame without changing the retained texture or the outgoing transition.
struct WallpaperColors {
    WallpaperColorTransform current;
    WallpaperColorTransform outgoing;

    bool update(const waywallen_presentation_controller_t* controller, const float* matrix) {
        if (matrix) {
            auto& rows = m_latest.emplace();
            std::copy_n(matrix, rows.size(), rows.begin());
        } else {
            m_latest.reset();
        }

        // Only a live edit of the displayed binding can redraw a held frame.
        waywallen_presentation_content_t displayed {}, incoming {};
        if (! waywallen_presentation_controller_displayed(controller, &displayed) ||
            ! waywallen_presentation_controller_incoming_for(
                controller, displayed.buffer_generation, &incoming))
            return false;
        current = m_latest;
        return true;
    }

    void promote(bool transition) {
        outgoing = transition ? current : WallpaperColorTransform {};
        current  = m_latest;
    }

private:
    // Rebinding with the same transform does not require another event.
    WallpaperColorTransform m_latest;
};

inline QMatrix4x4 qtCompositionTransform(quint32 transform, const QSizeF& bounds) {
    QMatrix4x4 matrix;
    if (transform == 0) return matrix;
    const bool  swap      = (transform & 1u) != 0;
    const qreal preWidth  = swap ? bounds.height() : bounds.width();
    const qreal preHeight = swap ? bounds.width() : bounds.height();
    matrix.translate(float(bounds.width() / 2), float(bounds.height() / 2));
    if (transform >= 4) matrix.scale(-1.0f, 1.0f);
    matrix.rotate(float((transform & 3u) * 90u), 0.0f, 0.0f, 1.0f);
    matrix.translate(float(-preWidth / 2), float(-preHeight / 2));
    return matrix;
}

inline QRectF qtRect(const ww_rect_t& rect) {
    return { static_cast<qreal>(rect.x),
             static_cast<qreal>(rect.y),
             static_cast<qreal>(rect.w),
             static_cast<qreal>(rect.h) };
}

inline QColor qtColor(const waywallen_rgba_color_t& color) {
    return QColor::fromRgbF(static_cast<qreal>(color.r),
                            static_cast<qreal>(color.g),
                            static_cast<qreal>(color.b),
                            static_cast<qreal>(color.a));
}
