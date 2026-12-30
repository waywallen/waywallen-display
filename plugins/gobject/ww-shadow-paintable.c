#define _GNU_SOURCE
#include "ww-shadow-paintable.h"

#include "ww-display-private.h"

#include <graphene.h>
#include <gtk/gtk.h>

#include <errno.h>

#include <fcntl.h>
#include <math.h>
#include <string.h>
#include <unistd.h>

struct _WwShadowPaintable {
    GObject parent_instance;

    GdkTexture* tex;     /* current generation, owned ref */
    GdkDisplay* display; /* borrowed */

    gint     fd; /* owned shadow DMA-BUF fd, -1 if cleared */
    guint    n_planes;
    guint    width;
    guint    height;
    guint    fourcc;
    guint64  modifier;
    guint    strides[4];
    guint64  offsets[4];
    gboolean have_shadow;

    /* Composition is absent until the first binding arrives. */
    gboolean have_composition;
    float    src[4];    /* x, y, w, h in texture px */
    float    dst[4];    /* x, y, w, h in display surface px */
    guint    transform; /* wl_output.transform 0-7 */
    float    clear[4];  /* letterbox RGBA */

    gboolean          adjust_colors;
    graphene_matrix_t color_matrix;
    graphene_vec4_t   color_offset;
};

static void ww_shadow_paintable_iface_init(GdkPaintableInterface* iface);

G_DEFINE_TYPE_WITH_CODE(WwShadowPaintable, ww_shadow_paintable, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(GDK_TYPE_PAINTABLE, ww_shadow_paintable_iface_init))

/* GdkDmabufTextureBuilder doesn't close the fds it's handed; we pass
 * close_dup_fds as the build destroy notify so each frame's dups are
 * closed when the texture finalizes (else they leak). */
typedef struct {
    int   fds[4];
    guint n;
} WwDupFds;

static void close_dup_fds(gpointer data) {
    WwDupFds* d = data;
    for (guint i = 0; i < d->n; i++) {
        if (d->fds[i] >= 0) close(d->fds[i]);
    }
    g_free(d);
}

static GdkTexture* build_texture(WwShadowPaintable* self) {
    if (self->fd < 0) return NULL;
    if (! self->display) self->display = gdk_display_get_default();

    WwDupFds* dups = g_new0(WwDupFds, 1);
    dups->n        = self->n_planes;

    GdkDmabufTextureBuilder* b = gdk_dmabuf_texture_builder_new();
    gdk_dmabuf_texture_builder_set_display(b, self->display);
    gdk_dmabuf_texture_builder_set_width(b, self->width);
    gdk_dmabuf_texture_builder_set_height(b, self->height);
    gdk_dmabuf_texture_builder_set_fourcc(b, self->fourcc);
    gdk_dmabuf_texture_builder_set_modifier(b, self->modifier);
    gdk_dmabuf_texture_builder_set_n_planes(b, self->n_planes);
    for (guint p = 0; p < self->n_planes; p++) {
        int dup_fd = fcntl(self->fd, F_DUPFD_CLOEXEC, 0);
        if (dup_fd < 0) {
            g_warning("ww_shadow_paintable: dup fd failed: %s", g_strerror(errno));
            close_dup_fds(dups);
            g_object_unref(b);
            return NULL;
        }
        dups->fds[p] = dup_fd;
        gdk_dmabuf_texture_builder_set_fd(b, p, dup_fd);
        gdk_dmabuf_texture_builder_set_stride(b, p, self->strides[p]);
        gdk_dmabuf_texture_builder_set_offset(b, p, self->offsets[p]);
    }

    GError*     err = NULL;
    GdkTexture* tex = gdk_dmabuf_texture_builder_build(b, close_dup_fds, dups, &err);
    if (! tex) {
        g_warning("ww_shadow_paintable: dmabuf build failed: %s", err ? err->message : "?");
        g_clear_error(&err);
        close_dup_fds(dups);
    }
    g_object_unref(b);
    return tex;
}

void _ww_shadow_paintable_set_color_transform(WwShadowPaintable* self, const float* m) {
    self->adjust_colors = m != NULL;
    if (m) {
        /* GTK operates on straight RGB. Split the affine offset out of
         * the alpha column and transpose the three rows for Graphene. */
        const float values[16] = { m[0], m[4], m[8],  0, m[1], m[5], m[9], 0,
                                   m[2], m[6], m[10], 0, 0,    0,    0,    1 };
        graphene_matrix_init_from_float(&self->color_matrix, values);
        graphene_vec4_init(&self->color_offset, m[3], m[7], m[11], 0);
    }
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(self));
}

/* Transform only wallpaper pixels, before blending with the clear color or another binding. */
static void append_texture(WwShadowPaintable* self, GtkSnapshot* snapshot,
                           const graphene_rect_t* bounds) {
    if (self->adjust_colors)
        gtk_snapshot_push_color_matrix(snapshot, &self->color_matrix, &self->color_offset);
    gtk_snapshot_append_texture(snapshot, self->tex, bounds);
    if (self->adjust_colors) gtk_snapshot_pop(snapshot);
}

/* Draw source rect of self->tex into dest rect: scale the full texture
 * so src maps onto dst, clip to dst. */
static void draw_src_to_dst(WwShadowPaintable* self, GtkSnapshot* s, const float src[4],
                            const float dst[4]) {
    float sw = src[2] > 0 ? src[2] : (float)self->width;
    float sh = src[3] > 0 ? src[3] : (float)self->height;
    float kx = dst[2] / sw;
    float ky = dst[3] / sh;

    graphene_rect_t clip;
    graphene_rect_init(&clip, dst[0], dst[1], dst[2], dst[3]);
    gtk_snapshot_push_clip(s, &clip);
    gtk_snapshot_save(s);

    graphene_point_t off;
    graphene_point_init(&off, dst[0] - src[0] * kx, dst[1] - src[1] * ky);
    gtk_snapshot_translate(s, &off);
    gtk_snapshot_scale(s, kx, ky);

    graphene_rect_t full;
    graphene_rect_init(&full, 0.0f, 0.0f, (float)self->width, (float)self->height);
    append_texture(self, s, &full);

    gtk_snapshot_restore(s);
    gtk_snapshot_pop(s); /* clip */
}

static void snapshot_vfunc(GdkPaintable* paintable, GdkSnapshot* snapshot, double width,
                           double height) {
    WwShadowPaintable* self = WW_SHADOW_PAINTABLE(paintable);
    GtkSnapshot*       s    = GTK_SNAPSHOT(snapshot);
    if (! isfinite(width) || width <= 0.0) width = self->width ? (double)self->width : 0.0;
    if (! isfinite(height) || height <= 0.0) height = self->height ? (double)self->height : 0.0;
    if (width <= 0.0 || height <= 0.0) return;

    /* Clear-color base (default opaque black): pre-content + letterbox
     * background, else the GTK window background leaks through. */
    if (self->clear[3] > 0.0f) {
        GdkRGBA         bg = { self->clear[0], self->clear[1], self->clear[2], self->clear[3] };
        graphene_rect_t full;
        graphene_rect_init(&full, 0.0f, 0.0f, (float)width, (float)height);
        gtk_snapshot_append_color(s, &bg, &full);
    }

    if (! self->tex) return;

    if (! self->have_composition) {
        graphene_rect_t rect;
        graphene_rect_init(&rect, 0.0f, 0.0f, (float)width, (float)height);
        append_texture(self, s, &rect);
        return;
    }

    /* src in texture px, dst in widget (logical) px — the renderer already
     * divided the physical dest_rect by scale. dst is pre-rotation display
     * space; 90/270 swap W/H. */
    int      t    = (int)self->transform;
    gboolean swap = (t == 1 || t == 3 || t == 5 || t == 7);
    float    preW = swap ? (float)height : (float)width;
    float    preH = swap ? (float)width : (float)height;

    gtk_snapshot_save(s);

    graphene_point_t c;
    graphene_point_init(&c, (float)width / 2.0f, (float)height / 2.0f);
    gtk_snapshot_translate(s, &c);
    if (t >= 4) { /* flipped variants: mirror X before rotating */
        gtk_snapshot_scale(s, -1.0f, 1.0f);
        gtk_snapshot_rotate(s, (float)((t - 4) * 90));
    } else if (t != 0) {
        gtk_snapshot_rotate(s, (float)(t * 90));
    }
    graphene_point_init(&c, -preW / 2.0f, -preH / 2.0f);
    gtk_snapshot_translate(s, &c);

    draw_src_to_dst(self, s, self->src, self->dst);

    gtk_snapshot_restore(s);
}

static int intrinsic_width_vfunc(GdkPaintable* paintable) {
    return (int)WW_SHADOW_PAINTABLE(paintable)->width;
}

static int intrinsic_height_vfunc(GdkPaintable* paintable) {
    return (int)WW_SHADOW_PAINTABLE(paintable)->height;
}

static double intrinsic_aspect_vfunc(GdkPaintable* paintable) {
    WwShadowPaintable* self = WW_SHADOW_PAINTABLE(paintable);
    return self->height > 0 ? (double)self->width / (double)self->height : 0.0;
}

static void ww_shadow_paintable_iface_init(GdkPaintableInterface* iface) {
    iface->snapshot                   = snapshot_vfunc;
    iface->get_intrinsic_width        = intrinsic_width_vfunc;
    iface->get_intrinsic_height       = intrinsic_height_vfunc;
    iface->get_intrinsic_aspect_ratio = intrinsic_aspect_vfunc;
}

static void ww_shadow_paintable_init(WwShadowPaintable* self) {
    self->fd = -1;
    /* Default letterbox / pre-content background: opaque black. The
     * daemon overrides via composition config; this is what shows before any
     * content and behind a partial-coverage fill mode. */
    self->clear[3] = 1.0f;
}

static void ww_shadow_paintable_finalize(GObject* object) {
    WwShadowPaintable* self = WW_SHADOW_PAINTABLE(object);
    g_clear_object(&self->tex);
    if (self->fd >= 0) {
        close(self->fd);
        self->fd = -1;
    }
    G_OBJECT_CLASS(ww_shadow_paintable_parent_class)->finalize(object);
}

static void ww_shadow_paintable_class_init(WwShadowPaintableClass* klass) {
    G_OBJECT_CLASS(klass)->finalize = ww_shadow_paintable_finalize;
}

WwShadowPaintable* ww_shadow_paintable_new(void) {
    return g_object_new(WW_TYPE_SHADOW_PAINTABLE, NULL);
}

gboolean ww_shadow_paintable_set_shadow(WwShadowPaintable* self, gint fd, guint n_planes,
                                        guint width, guint height, guint fourcc, guint64 modifier,
                                        const guint* strides, const guint64* offsets) {
    g_return_val_if_fail(WW_IS_SHADOW_PAINTABLE(self), FALSE);
    g_return_val_if_fail(fd >= 0, FALSE);
    g_return_val_if_fail(n_planes > 0 && n_planes <= 4, FALSE);
    g_return_val_if_fail(strides && offsets, FALSE);

    if (self->fd >= 0) close(self->fd);
    self->fd       = fd;
    self->n_planes = n_planes;
    self->width    = width;
    self->height   = height;
    self->fourcc   = fourcc;
    self->modifier = modifier;
    memcpy(self->strides, strides, sizeof(guint) * n_planes);
    memcpy(self->offsets, offsets, sizeof(guint64) * n_planes);
    for (guint p = n_planes; p < 4; p++) {
        self->strides[p] = 0;
        self->offsets[p] = 0;
    }
    self->have_shadow = TRUE;

    GdkTexture* tex = build_texture(self);
    g_clear_object(&self->tex);
    self->tex = tex;

    gdk_paintable_invalidate_size(GDK_PAINTABLE(self));
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(self));
    return tex != NULL;
}

void ww_shadow_paintable_refresh(WwShadowPaintable* self) {
    g_return_if_fail(WW_IS_SHADOW_PAINTABLE(self));
    if (! self->have_shadow) return;
    /* Rebuild every frame: GSK keys its imported-VkImage cache on the
     * GdkTexture pointer and only syncs dma_resv at import time, so fresh
     * content needs a new texture identity. g_clear_object is synchronous,
     * so the old one finalizes now and GSK evicts its VkImage. */
    GdkTexture* tex = build_texture(self);
    if (! tex) return;
    g_clear_object(&self->tex);
    self->tex = tex;
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(self));
}

void ww_shadow_paintable_set_composition(WwShadowPaintable* self, double sx, double sy, double sw,
                                         double sh, double dx, double dy, double dw, double dh,
                                         guint transform, double cr, double cg, double cb,
                                         double ca) {
    g_return_if_fail(WW_IS_SHADOW_PAINTABLE(self));
    self->src[0]           = (float)sx;
    self->src[1]           = (float)sy;
    self->src[2]           = (float)sw;
    self->src[3]           = (float)sh;
    self->dst[0]           = (float)dx;
    self->dst[1]           = (float)dy;
    self->dst[2]           = (float)dw;
    self->dst[3]           = (float)dh;
    self->transform        = transform;
    self->clear[0]         = (float)cr;
    self->clear[1]         = (float)cg;
    self->clear[2]         = (float)cb;
    self->clear[3]         = (float)ca;
    self->have_composition = TRUE;
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(self));
}

void ww_shadow_paintable_clear(WwShadowPaintable* self) {
    g_return_if_fail(WW_IS_SHADOW_PAINTABLE(self));
    g_clear_object(&self->tex);
    if (self->fd >= 0) {
        close(self->fd);
        self->fd = -1;
    }
    self->adjust_colors    = FALSE;
    self->have_shadow      = FALSE;
    self->have_composition = FALSE;
    memset(self->src, 0, sizeof(self->src));
    memset(self->dst, 0, sizeof(self->dst));
    self->transform = 0;
    self->clear[0]  = 0.0f;
    self->clear[1]  = 0.0f;
    self->clear[2]  = 0.0f;
    self->clear[3]  = 1.0f;
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(self));
}
