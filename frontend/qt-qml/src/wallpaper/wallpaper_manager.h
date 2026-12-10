#pragma once

#include "wallpaper/wallpaper_platform.h"
#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <QWindow>
#include <map>
#include <memory>

class QQmlEngine;
class QScreen;
class IpcClient;
class AppControllers;
class WallpaperManager;
class WallpaperBlurCache;
class WallpaperBlurController;
class FlyingLyricsController;

// C++ values are converted in the consuming engine. Do not share JavaScript
// objects or QML var bindings between the host and isolated theme engines.
class WallpaperContext final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap song READ song NOTIFY songChanged)
    Q_PROPERTY(QVariantMap lyrics READ lyrics NOTIFY lyricsChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double playbackRate READ playbackRate NOTIFY playbackRateChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY playbackStateChanged)
    Q_PROPERTY(bool hasSong READ hasSong NOTIFY playbackStateChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playbackStateChanged)
    Q_PROPERTY(bool updating READ updating NOTIFY playbackStateChanged)
    Q_PROPERTY(QVariantMap preferences READ preferences NOTIFY preferencesChanged)
    Q_PROPERTY(QObject *screen READ screen NOTIFY screenChanged)
    Q_PROPERTY(QString blurredCoverUrl READ blurredCoverUrl NOTIFY blurChanged)
    Q_PROPERTY(QColor dominantColor READ dominantColor NOTIFY blurChanged)
    Q_PROPERTY(bool blurReady READ blurReady NOTIFY blurChanged)
    Q_PROPERTY(QObject *flyingLyrics READ flyingLyrics CONSTANT)
  public:
    WallpaperContext(WallpaperManager *manager, AppControllers *app, IpcClient *client);
    void setWindow(QWindow *window);
    QVariantMap song() const;
    QVariantMap lyrics() const;
    double position() const;
    double duration() const;
    double playbackRate() const;
    bool connected() const;
    bool hasSong() const;
    bool playing() const;
    bool updating() const;
    QVariantMap preferences() const;
    QObject *screen() const;
    QString blurredCoverUrl() const;
    QColor dominantColor() const;
    bool blurReady() const;
    QObject *flyingLyrics() const;
  signals:
    void songChanged();
    void lyricsChanged();
    void positionChanged();
    void durationChanged();
    void playbackRateChanged();
    void playbackStateChanged();
    void preferencesChanged();
    void screenChanged();
    void blurChanged();
  private:
    WallpaperManager *m_manager;
    AppControllers *m_app;
    IpcClient *m_client;
    QPointer<QWindow> m_window;
    FlyingLyricsController *m_flyingLyrics = nullptr;
};

// Owns presentation only. Never sends player commands or owns playback state.
// Construct after the QML engine; shutdown destroys all windows synchronously.
class WallpaperManager final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool requestedEnabled READ requestedEnabled NOTIFY changed)
    Q_PROPERTY(bool supported READ supported NOTIFY changed)
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY changed)
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY outputsChanged)
    Q_PROPERTY(int runningCount READ runningCount NOTIFY changed)
    Q_PROPERTY(bool dataReady READ dataReady NOTIFY dataReadyChanged)
    Q_PROPERTY(bool linuxOverlay READ linuxOverlay CONSTANT)
    Q_PROPERTY(bool transparentOverlaySupported READ transparentOverlaySupported CONSTANT)
    Q_PROPERTY(QVariantMap audioAnalysis READ audioAnalysis CONSTANT)
    Q_PROPERTY(QObject *blurController READ blurController CONSTANT)
    Q_PROPERTY(QString blurredCoverUrl READ blurredCoverUrl NOTIFY blurChanged)
    Q_PROPERTY(QColor dominantColor READ dominantColor NOTIFY blurChanged)
    Q_PROPERTY(bool blurReady READ blurReady NOTIFY blurChanged)
  public:
    explicit WallpaperManager(QObject *parent = nullptr, std::unique_ptr<WallpaperPlatform> platform = {});
    ~WallpaperManager() override;
    void setQmlBaseUrl(const QUrl &baseUrl);
    void initialize(QQmlEngine *engine, IpcClient *client);
    void detachEngine();
    void reattachEngine(QQmlEngine *engine);
    bool requestedEnabled() const { return m_requested; }
    bool supported() const { return m_reason.isEmpty(); }
    QString unavailableReason() const { return m_reason; }
    QString error() const { return m_error; }
    QVariantMap settings() const { return m_settings; }
    QVariantList outputs() const;
    int runningCount() const;
    bool dataReady() const { return m_dataReady; }
    bool linuxOverlay() const;
    bool transparentOverlaySupported() const;
    QVariantMap audioAnalysis() const;
    QObject *blurController() const;
    QString blurredCoverUrl() const;
    QColor dominantColor() const;
    bool blurReady() const;
    Q_INVOKABLE void requestCoverBlur(const QString &songId, const QString &coverUrl);
    Q_INVOKABLE void clearCoverBlur();
    Q_INVOKABLE bool setOption(const QString &key, const QVariant &value);
    // Validates every key first and saves them together; one invalid value rejects the whole call.
    Q_INVOKABLE bool setOptions(const QVariantMap &values);
    Q_INVOKABLE void retry();
    void shutdown();
  signals:
    void changed();
    void outputsChanged();
    void dataReadyChanged();
    void blurChanged();

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    struct Output {
        QPointer<QScreen> screen;
        QPointer<QWindow> window;
        QString state = "idle";
        QString error;
        qint64 deadline = 0, nextAttempt = 0, recoveryDeadline = 0;
        int attempts = 0;
    };
    QPointer<QQmlEngine> m_engine;
    QUrl m_qmlBaseUrl{QStringLiteral("qrc:/qml/")};
    std::unique_ptr<WallpaperPlatform> m_platform;
    std::shared_ptr<WallpaperBlurCache> m_blurCache;
    WallpaperBlurController *m_blurController = nullptr;
    std::map<QScreen *, Output> m_outputs;
    QVariantMap m_settings;
    QTimer m_health;
    QElapsedTimer m_clock;
    QString m_reason, m_error;
    bool m_requested = false, m_stopping = false, m_dataReady = false, m_clientConnected = false;
    void addScreen(QScreen *screen);
    bool selected(QScreen *screen) const;
    static QString screenId(QScreen *screen);
    void reconcile();
    void start(Output &output);
    void destroy(Output &output);
    void fail(Output &output, const QString &error);
    void checkOutputs();
    void updateTimer();
};
