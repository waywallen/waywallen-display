#pragma once

#include "WindowPattern.hpp"
#include "WallpaperImageNode.hpp"

#include <waywallen_display.h>

#include <QColor>
#include <QElapsedTimer>
#include <QMutex>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QRectF>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>
#include <QVector>
#include <qqml.h>
#include <cstdint>
#include <memory>

class RenderSessionResources;
class QScreen;

class WaywallenDisplay : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString socketPath READ socketPath WRITE setSocketPath NOTIFY socketPathChanged)
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY displayNameChanged)
    Q_PROPERTY(QString screenDisplayName READ screenDisplayName NOTIFY screenDisplayNameChanged)
    Q_PROPERTY(QString instanceId READ instanceId WRITE setInstanceId NOTIFY instanceIdChanged)
    Q_PROPERTY(
        DisplayRole displayRole READ displayRole WRITE setDisplayRole NOTIFY displayRoleChanged)
    Q_PROPERTY(int displayWidth READ displayWidth WRITE setDisplayWidth NOTIFY displayWidthChanged)
    Q_PROPERTY(
        int displayHeight READ displayHeight WRITE setDisplayHeight NOTIFY displayHeightChanged)
    Q_PROPERTY(qreal effectiveDevicePixelRatio READ effectiveDevicePixelRatio NOTIFY
                   effectiveDevicePixelRatioChanged)
    Q_PROPERTY(int framesReceived READ framesReceived NOTIFY framesReceivedChanged)
    Q_PROPERTY(qulonglong contentRevision READ contentRevision NOTIFY contentRevisionChanged)
    Q_PROPERTY(qulonglong displayId READ displayId NOTIFY displayIdChanged)
    Q_PROPERTY(ConnState connState READ connState NOTIFY connStateChanged)
    Q_PROPERTY(StreamState streamState READ streamState NOTIFY streamStateChanged)
    Q_PROPERTY(DisconnectReason lastDisconnectReason READ lastDisconnectReason NOTIFY
                   lastDisconnectChanged)
    Q_PROPERTY(
        QString lastDisconnectMessage READ lastDisconnectMessage NOTIFY lastDisconnectChanged)
    // Read-only: the renderer publishes the clear color via the
    // daemon's composition config; consumers do NOT override it.
    Q_PROPERTY(QColor clearColor READ clearColor NOTIFY clearColorChanged)
    Q_PROPERTY(
        bool autoReconnect READ autoReconnect WRITE setAutoReconnect NOTIFY autoReconnectChanged)
    Q_PROPERTY(bool mouseForwardEnabled READ mouseForwardEnabled WRITE setMouseForwardEnabled NOTIFY
                   mouseForwardEnabledChanged)
    // Bitmask of WAYWALLEN_WIN_HAS_* describing the windows that
    // currently cover this display. Pushed to the daemon as a
    // `window_state` request; the daemon owns the autopause policy.
    Q_PROPERTY(quint32 windowStateFlags READ windowStateFlags WRITE setWindowStateFlags NOTIFY
                   windowStateFlagsChanged)
    Q_PROPERTY(quint32 windowObservationCapabilities MEMBER m_windowObservationCapabilities)
    Q_PROPERTY(QStringList excludedApplicationIds READ excludedApplicationIds NOTIFY
                   windowObservationChanged)
    Q_PROPERTY(
        QStringList excludedWindowTitles READ excludedWindowTitles NOTIFY windowObservationChanged)
    Q_PROPERTY(qulonglong windowObservationGeneration READ windowObservationGeneration NOTIFY
                   windowObservationChanged)
    // Deprecated compatibility property; new clients use the independent groups.
    Q_PROPERTY(quint32 presentationCapabilities READ presentationCapabilities WRITE
                   setPresentationCapabilities NOTIFY presentationCapabilitiesChanged)
    Q_PROPERTY(quint32 pauseEffectCapabilities READ pauseEffectCapabilities WRITE
                   setPauseEffectCapabilities NOTIFY pauseEffectCapabilitiesChanged)
    Q_PROPERTY(quint32 transitionCapabilities READ transitionCapabilities WRITE
                   setTransitionCapabilities NOTIFY transitionCapabilitiesChanged)
    Q_PROPERTY(PauseEffectKind pauseEffectKind READ pauseEffectKind NOTIFY presentationChanged)
    Q_PROPERTY(int blurRadius READ blurRadius NOTIFY presentationChanged)
    Q_PROPERTY(bool pauseEffectActive READ pauseEffectActive NOTIFY presentationChanged)
    Q_PROPERTY(qulonglong presentationConfigGeneration READ presentationConfigGeneration NOTIFY
                   presentationChanged)
    Q_PROPERTY(qulonglong presentationStateGeneration READ presentationStateGeneration NOTIFY
                   presentationChanged)

public:
    enum DisplayRole
    {
        DesktopRole    = WAYWALLEN_DISPLAY_ROLE_DESKTOP,
        LockScreenRole = WAYWALLEN_DISPLAY_ROLE_LOCK_SCREEN,
    };
    Q_ENUM(DisplayRole)

    DisplayRole        displayRole() const { return m_displayRole; }
    void               setDisplayRole(DisplayRole role);
    Q_INVOKABLE bool   excludesWindow(const QString& applicationId, const QString& title) const;
    const QStringList& excludedApplicationIds() const { return m_excludedApplicationIds; }
    const QStringList& excludedWindowTitles() const { return m_excludedWindowTitles; }
    qulonglong         windowObservationGeneration() const { return m_windowObservationGeneration; }
    enum ConnState
    {
        Disconnected = 0,
        Connecting,
        Handshaking,
        Connected,
        Error,
    };
    Q_ENUM(ConnState)

    enum PauseEffectKind
    {
        NonePauseEffect = WAYWALLEN_PAUSE_EFFECT_KIND_NONE,
        BlurPauseEffect = WAYWALLEN_PAUSE_EFFECT_KIND_BLUR,
    };
    Q_ENUM(PauseEffectKind)

    enum StreamState
    {
        Inactive = 0,
        Active,
    };
    Q_ENUM(StreamState)

    // Numeric values mirror waywallen_disconnect_reason_t in
    // include/waywallen_display.h — keep in sync.
    enum DisconnectReason
    {
        None               = 0,
        VersionUnsupported = 1,
        ProtocolMismatch   = 2,
        DaemonError        = 3,
        HandshakeFailed    = 4,
        SocketIo           = 5,
        ProtocolError      = 6,
        DaemonGone         = 7,
    };
    Q_ENUM(DisconnectReason)

    enum PauseEffectCapability
    {
        PauseEffectBlurCapability = WAYWALLEN_PAUSE_EFFECT_CAP_BLUR,
    };
    Q_ENUM(PauseEffectCapability)

    enum TransitionCapability
    {
        TransitionFadeCapability = WAYWALLEN_TRANSITION_CAP_FADE,
        TransitionWipeCapability = WAYWALLEN_TRANSITION_CAP_WIPE,
        TransitionGrowCapability = WAYWALLEN_TRANSITION_CAP_GROW,
    };
    Q_ENUM(TransitionCapability)

    // Deprecated legacy bit layout.
    enum PresentationCapability
    {
        PauseBlurCapability      = 1u << 0,
        FadeTransitionCapability = 1u << 1,
        WipeTransitionCapability = 1u << 2,
        GrowTransitionCapability = 1u << 3,
    };
    Q_ENUM(PresentationCapability)

    enum TransitionKind
    {
        NoTransition   = WAYWALLEN_TRANSITION_KIND_NONE,
        FadeTransition = WAYWALLEN_TRANSITION_KIND_FADE,
        WipeTransition = WAYWALLEN_TRANSITION_KIND_WIPE,
        GrowTransition = WAYWALLEN_TRANSITION_KIND_GROW,
    };
    Q_ENUM(TransitionKind)

    explicit WaywallenDisplay(QQuickItem* parent = nullptr);
    ~WaywallenDisplay() override;

    QString socketPath() const { return m_socketPath; }
    void    setSocketPath(const QString& path);

    QString displayName() const { return m_displayName; }
    QString screenDisplayName() const;
    void    setDisplayName(const QString& name);

    QString instanceId() const { return effectiveInstanceId(); }
    void    setInstanceId(const QString& id);

    int  displayWidth() const { return m_displayWidth; }
    void setDisplayWidth(int w);

    int  displayHeight() const { return m_displayHeight; }
    void setDisplayHeight(int h);

    qreal effectiveDevicePixelRatio() const;

    int        framesReceived() const { return m_framesReceived; }
    qulonglong contentRevision() const { return m_contentRevision; }

    qulonglong displayId() const { return m_displayId; }

    ConnState   connState() const { return m_connState; }
    StreamState streamState() const { return m_streamState; }

    DisconnectReason lastDisconnectReason() const { return m_lastReason; }
    QString          lastDisconnectMessage() const { return m_lastMessage; }

    QColor clearColor() const { return m_clearColor; }

    bool autoReconnect() const { return m_autoReconnect; }
    void setAutoReconnect(bool enabled);

    bool mouseForwardEnabled() const { return m_mouseForwardEnabled; }
    void setMouseForwardEnabled(bool enabled);

    quint32 windowStateFlags() const { return m_windowStateFlags; }
    void    setWindowStateFlags(quint32 flags);

    quint32 presentationCapabilities() const {
        return m_pauseEffectCapabilities | (m_transitionCapabilities << 1);
    }
    void    setPresentationCapabilities(quint32 capabilities);
    quint32 pauseEffectCapabilities() const { return m_pauseEffectCapabilities; }
    void    setPauseEffectCapabilities(quint32 capabilities);
    quint32 transitionCapabilities() const { return m_transitionCapabilities; }
    void    setTransitionCapabilities(quint32 capabilities);

    PauseEffectKind pauseEffectKind() const { return m_pauseEffectKind; }
    int             blurRadius() const { return m_blurRadius; }
    bool            pauseEffectActive() const { return m_pauseEffectActive; }
    qulonglong      presentationConfigGeneration() const { return m_presentationConfigGeneration; }
    qulonglong      presentationStateGeneration() const { return m_presentationStateGeneration; }

    // Attempt to connect now. No-op when already Connected. Triggered
    // automatically by the DBus NameOwnerChanged / Daemon Ready signals
    // (see setupDBusWatcher) and by the internal backoff timer (see
    // scheduleReconnectBackoff); also exposed for tests and manual cues.
    Q_INVOKABLE void requestReconnect();

    bool eventFilter(QObject* obj, QEvent* event) override;

signals:
    void socketPathChanged();
    void displayNameChanged();
    void screenDisplayNameChanged();
    void instanceIdChanged();
    void displayRoleChanged();
    void displayWidthChanged();
    void displayHeightChanged();
    void effectiveDevicePixelRatioChanged();
    void framesReceivedChanged();
    void contentRevisionChanged();
    void displayIdChanged();
    void connStateChanged();
    void streamStateChanged();
    void lastDisconnectChanged();
    void clearColorChanged();
    void autoReconnectChanged();
    void mouseForwardEnabledChanged();
    void windowStateFlagsChanged();
    void windowObservationChanged();
    void presentationCapabilitiesChanged();
    void pauseEffectCapabilitiesChanged();
    void transitionCapabilitiesChanged();
    void presentationChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;
    void     itemChange(ItemChange change, const ItemChangeData& data) override;
    void     componentComplete() override;
    void     releaseResources() override;

private slots:
    void onSocketReadable();
    void onSocketWritable();
    void onHandshakeIO();
    void onWindowReady();
    void onScreenChanged(QScreen* screen);
    void onTrackedScreenDestroyed();
    void reconnectForScreenIdentity();
    void onDaemonNameOwnerChanged(const QString& name, const QString& oldOwner,
                                  const QString& newOwner);
    void onDaemonReadySignal();
    void onReconnectTimer();
    void onAfterFrameEnd();
    void advanceTransition();
    void pushSizeUpdate();

private:
    using ConfigSnapshot  = waywallen_composition_config_t;
    using ContentSnapshot = waywallen_presentation_content_t;

    void                                    tryConnect();
    void                                    cleanup();
    std::shared_ptr<RenderSessionResources> takeRenderSessionResources();
    std::shared_ptr<RenderSessionResources> renderSessionResources() const;
    waywallen_display_t*                    displayHandle() const;
    void                                    setupDBusWatcher();
    void                                    flushPendingRelease();
    void                                    handleDisconnect(int errCode, const char* msg);
    // Backoff fallback for missed NameOwnerChanged / Ready signals
    // (e.g. daemon already up before setupDBusWatcher subscribed).
    void     scheduleReconnectBackoff();
    void     applyPresentationSnapshot(const waywallen_presentation_snapshot_t& presentation);
    void     applyPresentationState(const waywallen_presentation_state_t& state);
    void     resetPresentation();
    void     setConnState(ConnState s);
    void     setStreamState(StreamState s);
    QScreen* trackedScreen() const;
    bool     hasTrackedScreenProperty() const;
    QString  screenIdentityKey() const;
    QString  effectiveInstanceId() const;
    uint32_t screenRefreshMhz() const;
    void     reportFrameArmed(uint64_t generation, uint64_t seq);
    void     signalFrameRelease(int fd, uint64_t generation, uint64_t seq, const char* context);
    /* Probe wants_writable and toggle m_notifierWrite::setEnabled.
     * Call after any post-handshake send that may have left bytes
     * queued in the lib's outbox (update_size, pointer events). */
    void armWriteNotifier();

    bool bindEglBackend();
    bool bindVulkanBackend();
    void ensureGlTextures();
    enum class EglBlitResult
    {
        Failed,
        FailedAfterGpuWork,
        CurrentUpdated,
        CandidateReady,
    };
    /* Blit an imported GL texture into the current shadow or a separate
     * replacement. Render thread only. */
    EglBlitResult blitEglShadow(int slot, int width, int height, bool forceReplace,
                                bool reuseCandidate);
    void          releaseEglFrame(int releaseSyncobjFd, bool afterGpuWork, uint64_t generation,
                                  uint64_t seq);
    /* Render-thread job: drains m_pendingEgl, ensures GL textures,
     * runs blitEglShadow. Scheduled from c_on_frame_ready via
     * scheduleRenderJob(BeforeSynchronizingStage). */
    void renderThreadBlitEgl();
    void armPresentationSubmission(qulonglong serial, bool transition);
    void cancelTransition(bool settleCurrent);
    bool transitionConfigured() const;
    void publishPresentationCommit(const ContentSnapshot& content, bool contentChanged);
    void setPresentedClearColor(const QColor& color);

    // C callback trampolines.
    static WaywallenDisplay* callbackItem(void* ud);
    static void              c_on_binding_ready(void* ud, const waywallen_binding_t* binding);
    static void              c_on_textures_releasing(void* ud, const waywallen_textures_t* t);
    static void c_on_composition_config(void* ud, const waywallen_composition_config_t* config);
    static void c_on_frame_ready(void* ud, const waywallen_frame_t* f);
    static void c_on_presentation_snapshot(void*                                    ud,
                                           const waywallen_presentation_snapshot_t* presentation);
    static void c_on_presentation_state(void* ud, const waywallen_presentation_state_t* state);
    static void c_on_disconnected(void* ud, int err, const char* msg);

    // Properties.
    QString          m_socketPath;
    QString          m_displayName { QStringLiteral("qml-display") };
    QString          m_instanceId;
    QString          m_connectedInstanceId;
    QString          m_connectedDisplayName;
    DisplayRole      m_displayRole = DesktopRole;
    int              m_displayWidth { 1920 };
    int              m_displayHeight { 1080 };
    int              m_framesReceived { 0 };
    qulonglong       m_contentRevision { 0 };
    qulonglong       m_displayId { 0 };
    ConnState        m_connState { Disconnected };
    StreamState      m_streamState { Inactive };
    DisconnectReason m_lastReason { None };
    QString          m_lastMessage;
    QColor           m_clearColor { Qt::black };
    bool             m_autoReconnect { true };
    bool             m_mouseForwardEnabled { true };
    bool             m_filterInstalled { false };
    // Latest QML-supplied flags. Echoed to the daemon when the
    // connection is up; held until then so the post-handshake state
    // matches whatever the WindowModel last computed (replayed from
    // setConnState(Connected)).
    quint32                m_windowStateFlags { 0 };
    quint32                m_windowObservationCapabilities { 0 };
    qulonglong             m_windowObservationGeneration { 0 };
    QStringList            m_excludedApplicationIds;
    QStringList            m_excludedWindowTitles;
    QVector<WindowPattern> m_excludedApplicationPatterns;
    QVector<WindowPattern> m_excludedTitlePatterns;
    bool                   m_windowStateFlagsDirty { false };
    quint32                m_pauseEffectCapabilities { 0 };
    quint32                m_transitionCapabilities { 0 };
    PauseEffectKind        m_pauseEffectKind { NonePauseEffect };
    int                    m_blurRadius { 30 };
    bool                   m_pauseEffectActive { false };
    qulonglong             m_presentationConfigGeneration { 0 };
    qulonglong             m_presentationStateGeneration { 0 };
    TransitionKind         m_transitionKind { NoTransition };
    int                    m_transitionDurationMs { 400 };
    quint32                m_transitionAngle { 0 };
    QPointF                m_transitionOrigin { 0.5, 0.5 };

    mutable QMutex                          m_resourcesMutex;
    std::shared_ptr<RenderSessionResources> m_renderResources;
    QPointer<QQuickWindow>                  m_window;
    QVector<QMetaObject::Connection>        m_windowConnections;
    QMetaObject::Connection                 m_sessionInvalidationConnection;
    QMetaObject::Connection                 m_frameEndConnection;
    quint64                                 m_windowGeneration { 0 };
    // Notifiers are only accessed on the GUI thread, including invalidation cleanup.
    QPointer<QSocketNotifier> m_notifier;
    QPointer<QSocketNotifier> m_notifierWrite;

    // Coalesces display mode changes into one metrics snapshot.
    QTimer   m_updateSizeTimer;
    int      m_lastPushedWidth { -1 };
    int      m_lastPushedHeight { -1 };
    uint32_t m_lastPushedRefreshMhz { 0 };

    // Backoff fallback for reconnect (see scheduleReconnectBackoff).
    QTimer                  m_reconnectTimer;
    int                     m_reconnectDelayMs { 2000 };
    QTimer                  m_screenIdentityTimer;
    QPointer<QScreen>       m_observedScreen;
    QMetaObject::Connection m_screenRefreshConnection;
    QMetaObject::Connection m_screenDpiConnection;
    QMetaObject::Connection m_screenDestroyedConnection;
    QMetaObject::Connection m_screenToFollowConnection;

    // Backend detected from Qt's scene graph.
    enum ActiveBackend
    {
        BackendNone,
        BackendEGL,
        BackendVulkan
    };
    ActiveBackend m_activeBackend { BackendNone };

    waywallen_presentation_controller_t* m_presentationState { nullptr };
    qulonglong                           m_candidatePrepareSerial { 0 };
    qulonglong                           m_promotionSerial { 0 };
    bool                                 m_promotionUsesTransition { false };
    qulonglong                           m_frameSubmissionSerial { 0 };
    bool                                 m_frameSubmissionUsesTransition { false };
    WallpaperColors                      m_colors;
    ContentSnapshot                      m_outgoingContent;
    bool                                 m_transitionActive { false };
    qulonglong                           m_activeTransitionSerial { 0 };
    qreal                                m_transitionProgress { 1.0 };
    TransitionKind                       m_activeTransitionKind { NoTransition };
    int                                  m_activeTransitionDurationMs { 0 };
    quint32                              m_activeTransitionAngle { 0 };
    QPointF                              m_activeTransitionOrigin { 0.5, 0.5 };
    QElapsedTimer                        m_transitionClock;
    QTimer                               m_transitionTimer;
    qulonglong                           m_renderFrameSerial { 0 };
    qulonglong                           m_presentedLastFrameSerial { 0 };
    int                                  m_presentedLastFrameSlot { -1 };
    qulonglong                           m_transitionLastFrameSerial { 0 };
    int                                  m_transitionLastFrameSlot { -1 };
    int                                  m_retirementPumpBudget { 0 };

    // EGL texture state (GL textures created lazily on render thread).
    bool          m_eglImagesValid { false };
    bool          m_glTexturesCreated { false };
    QVector<uint> m_glTextures;
    uint32_t      m_textureCount { 0 };

    // Host-owned shadow GL texture for the EGL path. Mirrors the
    // Vulkan blitter's shadow image: each frame we blit imported
    // → shadow, and Qt samples the shadow. Decouples the visible
    // texture from pool transitions so that on `unbind` the prior
    // frame stays on screen until the next pool's first frame
    // arrives — same continuity the Vulkan path gets for free.
    // Most-recent unblitted EGL frame, populated on the GUI thread by
    // c_on_frame_ready and consumed on the render thread by
    // renderThreadBlitEgl. Mutex-protected by m_pendingMutex.
    struct PendingEglFrame {
        int      acquireSyncFd { -1 };
        bool     valid { false };
        int      slot { -1 };
        int      releaseSyncobjFd { -1 };
        uint64_t buffer_generation { 0 };
        uint64_t seq { 0 };
    };
    PendingEglFrame m_pendingEgl;
    ContentSnapshot m_preparedEglContent;

    // Shared between EGL m_pendingEgl and Vulkan m_pendingVk.
    QMutex m_pendingMutex;

    // Vulkan texture state.
    bool           m_vkImagesValid { false };
    QVector<void*> m_vkImages;

#ifdef WW_HAVE_VULKAN
    // Cached on bindVulkanBackend.
    void*    m_vkInstance { nullptr };
    void*    m_vkPhys { nullptr };
    void*    m_vkDevice { nullptr };
    void*    m_vkQueue { nullptr };
    uint32_t m_vkQfi { 0 };
    void* (*m_vkGipa)(void*, const char*) { nullptr };

    // Most-recent unblitted frame, populated on the main thread by
    // c_on_frame_ready and consumed on the render thread by
    // updatePaintNode. Older pending frames are released immediately
    // because they were never submitted to GPU work.
    struct PendingVkFrame {
        bool     valid { false };
        int      slot { -1 };
        void*    acquireSem { nullptr }; // VkSemaphore (lib-imported sync_fd)
        int      releaseSyncobjFd { -1 };
        uint64_t buffer_generation { 0 };
        uint64_t seq { 0 };
    };
    PendingVkFrame  m_pendingVk;
    ContentSnapshot m_preparedVkContent;
#endif
};
