#pragma once

#include <QHash>
#include <QObject>
#include <QPair>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <memory>

class QFileSystemWatcher;
class QQmlApplicationEngine;
class QWindow;
class I18n;
class PlaybackWindowController;
class SystemTrayController;
class WallpaperManager;

// Hosts main and recovery QQmlApplicationEngines and supports disk-backed
// hot reload of QML and i18n catalogs during development without losing
// backend connection, controller state, or playback.
class QmlHotReloader final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled CONSTANT)
    Q_PROPERTY(bool reloading READ reloading NOTIFY reloadingChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(int reloadCount READ reloadCount NOTIFY reloaded)
    Q_PROPERTY(QString devDirectory READ devDirectory CONSTANT)

  public:
    using EngineConfigurer = std::function<void(QQmlApplicationEngine &)>;

    explicit QmlHotReloader(QObject *parent = nullptr);
    ~QmlHotReloader() override;

    static QString resolveDevDirectory(bool flagEnabled, const QString &explicitDir,
                                       QString *error = nullptr);

    void setDevDirectory(const QString &directory);
    QString devDirectory() const { return m_devDir; }
    bool enabled() const { return !m_devDir.isEmpty(); }
    bool reloading() const { return m_reloading; }
    QString lastError() const { return m_lastError; }
    int reloadCount() const { return m_reloadCount; }

    QUrl qmlBaseUrl() const;
    QUrl mainQmlUrl() const;
    QUrl recoveryQmlUrl() const;

    void setMainEngineConfigurer(EngineConfigurer configurer);
    void setRecoveryEngineConfigurer(EngineConfigurer configurer);
    void setI18n(I18n *i18n);
    void setDesktopIntegration(SystemTrayController *tray);
    void setPlaybackWindows(PlaybackWindowController *playbackWindows);
    void setWallpaperManager(WallpaperManager *wallpaper);

    bool start();
    void stopWatching();

    Q_INVOKABLE bool reloadNow();
    Q_INVOKABLE void clearError();

    QQmlApplicationEngine *mainEngine() const { return m_mainEngine.get(); }
    QQmlApplicationEngine *recoveryEngine() const { return m_recoveryEngine.get(); }
    QWindow *mainWindow() const;
    QWindow *recoveryWindow() const;

  signals:
    void reloadingChanged();
    void lastErrorChanged();
    void reloaded();
    void reloadFailed(const QString &error);
    void mainWindowChanged(QWindow *window);

  private:
    using FileSnapshot = QHash<QString, QPair<qint64, qint64>>;

    struct ScannedFiles {
        QStringList watchPaths;
        FileSnapshot qmlFiles;
        FileSnapshot i18nFiles;
    };

    void setupWatcher();
    void syncWatchedPaths();
    void onFileSystemEvent();
    void onDebounceTimeout();
    ScannedFiles scanDevDirectory() const;
    void reloadRecoveryEngine();
    void setLastError(const QString &error);

    QString m_devDir;
    EngineConfigurer m_mainConfigurer;
    EngineConfigurer m_recoveryConfigurer;
    I18n *m_i18n = nullptr;
    SystemTrayController *m_tray = nullptr;
    PlaybackWindowController *m_playbackWindows = nullptr;
    WallpaperManager *m_wallpaper = nullptr;

    std::unique_ptr<QQmlApplicationEngine> m_mainEngine;
    std::unique_ptr<QQmlApplicationEngine> m_recoveryEngine;
    std::unique_ptr<QFileSystemWatcher> m_watcher;
    QTimer m_debounce;
    FileSnapshot m_qmlSnapshot;
    FileSnapshot m_i18nSnapshot;

    bool m_reloading = false;
    int m_reloadCount = 0;
    QString m_lastError;
};
