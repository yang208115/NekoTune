#include "dev/qml_hot_reloader.h"
#include "i18n.h"
#include "platform/playback_window_controller.h"
#include "platform/system_tray_controller.h"
#include "wallpaper/wallpaper_manager.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QSet>
#include <QWindow>

namespace {
constexpr int kMaxWatchedPaths = 2048;
constexpr int kDebounceMs = 250;

bool isIgnoredWatchEntry(const QString &path, const QString &fileName) {
    if (fileName.startsWith(QLatin1Char('.')))
        return true;
    if (path.contains(QStringLiteral("/.")))
        return true;
    return fileName.endsWith(QStringLiteral(".tmp")) ||
           fileName.endsWith(QStringLiteral(".swp")) ||
           fileName.endsWith(QStringLiteral(".swo")) ||
           fileName.endsWith(QLatin1Char('~')) ||
           fileName.endsWith(QLatin1Char('#'));
}

bool isWatchedQmlFile(const QString &fileName) {
    return fileName.endsWith(QStringLiteral(".qml")) ||
           fileName.endsWith(QStringLiteral(".js")) ||
           fileName == QStringLiteral("qmldir");
}

QWindow *firstWindow(const QQmlApplicationEngine *engine) {
    if (!engine || engine->rootObjects().isEmpty())
        return nullptr;
    return qobject_cast<QWindow *>(engine->rootObjects().first());
}

void restorePropertyIfValid(QObject *from, QObject *to, const char *name) {
    if (!from || !to)
        return;
    const QVariant value = from->property(name);
    if (value.isValid())
        to->setProperty(name, value);
}

class ReloadGuard final {
  public:
    explicit ReloadGuard(bool &flag, QmlHotReloader *owner) : m_flag(flag), m_owner(owner) {
        m_flag = true;
        emit m_owner->reloadingChanged();
    }
    ~ReloadGuard() {
        m_flag = false;
        emit m_owner->reloadingChanged();
    }

  private:
    bool &m_flag;
    QmlHotReloader *m_owner;
};
} // namespace

QmlHotReloader::QmlHotReloader(QObject *parent) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(kDebounceMs);
    connect(&m_debounce, &QTimer::timeout, this, &QmlHotReloader::onDebounceTimeout);
}

QmlHotReloader::~QmlHotReloader() {
    stopWatching();
}

QString QmlHotReloader::resolveDevDirectory(bool flagEnabled, const QString &explicitDir,
                                            QString *error) {
    if (error)
        error->clear();

    QString candidate = explicitDir.trimmed();
    bool requested = !candidate.isEmpty();

    if (!requested) {
        const QString envDir = qEnvironmentVariable("NEKOTUNE_QML_DEV_DIR").trimmed();
        if (!envDir.isEmpty()) {
            candidate = envDir;
            requested = true;
        }
    }

    if (!requested && (flagEnabled || qEnvironmentVariable("NEKOTUNE_QML_DEV") == QLatin1String("1"))) {
#ifdef NEKOTUNE_QML_SOURCE_DIR
        candidate = QStringLiteral(NEKOTUNE_QML_SOURCE_DIR);
#endif
        requested = true;
    }

    if (!requested)
        return {};

    if (candidate.isEmpty()) {
        if (error)
            *error = QStringLiteral("QML dev mode requested, but no source directory is configured. Pass --qml-dev-dir <path>.");
        return {};
    }

    const QString cleaned = QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());
    const QString mainQml = QDir(cleaned).filePath(QStringLiteral("qml/Main.qml"));
    if (!QFileInfo::exists(mainQml)) {
        if (error) {
            *error = QStringLiteral("Invalid QML dev directory '%1': missing %2")
                         .arg(cleaned, mainQml);
        }
        return {};
    }
    return cleaned;
}

void QmlHotReloader::setDevDirectory(const QString &directory) {
    const QString trimmed = directory.trimmed();
    m_devDir = trimmed.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
}

QUrl QmlHotReloader::qmlBaseUrl() const {
    if (enabled())
        return QUrl::fromLocalFile(QDir(m_devDir).filePath(QStringLiteral("qml")) + QLatin1Char('/'));
    return QUrl(QStringLiteral("qrc:/qml/"));
}

QUrl QmlHotReloader::mainQmlUrl() const {
    return qmlBaseUrl().resolved(QUrl(QStringLiteral("Main.qml")));
}

QUrl QmlHotReloader::recoveryQmlUrl() const {
    return qmlBaseUrl().resolved(QUrl(QStringLiteral("ExtensionsWindow.qml")));
}

void QmlHotReloader::setMainEngineConfigurer(EngineConfigurer configurer) {
    m_mainConfigurer = std::move(configurer);
}

void QmlHotReloader::setRecoveryEngineConfigurer(EngineConfigurer configurer) {
    m_recoveryConfigurer = std::move(configurer);
}

void QmlHotReloader::setI18n(I18n *i18n) {
    m_i18n = i18n;
}

void QmlHotReloader::setDesktopIntegration(SystemTrayController *tray) {
    m_tray = tray;
}

void QmlHotReloader::setPlaybackWindows(PlaybackWindowController *playbackWindows) {
    m_playbackWindows = playbackWindows;
}

void QmlHotReloader::setWallpaperManager(WallpaperManager *wallpaper) {
    m_wallpaper = wallpaper;
}

bool QmlHotReloader::start() {
    auto engine = std::make_unique<QQmlApplicationEngine>();
    engine->rootContext()->setContextProperty(QStringLiteral("qmlHotReloader"), this);
    if (m_mainConfigurer)
        m_mainConfigurer(*engine);
    engine->load(mainQmlUrl());
    if (!firstWindow(engine.get()))
        return false;
    m_mainEngine = std::move(engine);

    if (m_recoveryConfigurer) {
        auto recovery = std::make_unique<QQmlApplicationEngine>();
        recovery->rootContext()->setContextProperty(QStringLiteral("qmlHotReloader"), this);
        m_recoveryConfigurer(*recovery);
        recovery->load(recoveryQmlUrl());
        m_recoveryEngine = std::move(recovery);
    }

    if (enabled())
        setupWatcher();
    return true;
}

void QmlHotReloader::stopWatching() {
    m_debounce.stop();
    m_watcher.reset();
}

QWindow *QmlHotReloader::mainWindow() const {
    return firstWindow(m_mainEngine.get());
}

QWindow *QmlHotReloader::recoveryWindow() const {
    return firstWindow(m_recoveryEngine.get());
}

void QmlHotReloader::clearError() {
    setLastError(QString());
}

void QmlHotReloader::setLastError(const QString &error) {
    if (m_lastError == error)
        return;
    m_lastError = error;
    emit lastErrorChanged();
}

bool QmlHotReloader::reloadNow() {
    if (!enabled() || m_reloading)
        return false;

    ReloadGuard guard(m_reloading, this);
    QElapsedTimer elapsed;
    elapsed.start();

    if (m_i18n)
        m_i18n->reloadCatalogs();

    auto candidateEngine = std::make_unique<QQmlApplicationEngine>();
    candidateEngine->rootContext()->setContextProperty(QStringLiteral("qmlHotReloader"), this);
    if (m_mainConfigurer)
        m_mainConfigurer(*candidateEngine);

    QStringList warnings;
    connect(candidateEngine.get(), &QQmlEngine::warnings, this,
            [&warnings](const QList<QQmlError> &errors) {
                for (const auto &err : errors)
                    warnings.append(err.toString());
            });

    candidateEngine->load(mainQmlUrl());
    QWindow *newWindow = firstWindow(candidateEngine.get());
    if (!newWindow) {
        const QString errorText = warnings.isEmpty()
            ? QStringLiteral("Failed to load %1").arg(mainQmlUrl().toString())
            : warnings.join(QLatin1Char('\n'));
        setLastError(errorText);
        qWarning().noquote() << "[QML Hot Reload] Reload failed, keeping current UI:\n" << errorText;
        emit reloadFailed(errorText);
        candidateEngine.reset();
        return false;
    }

    setLastError(QString());

    QWindow *oldWindow = mainWindow();
    const QRect geometry = oldWindow ? oldWindow->geometry() : QRect();
    const Qt::WindowStates windowStates = oldWindow ? oldWindow->windowStates() : Qt::WindowNoState;
    const bool wasVisible = oldWindow && oldWindow->isVisible();

    const QVariant savedCurrentPlaylist = oldWindow ? oldWindow->property("currentPlaylist") : QVariant();
    const QVariant savedSettingsSection = oldWindow ? oldWindow->property("settingsSection") : QVariant();
    const QVariant savedAudioEngineModule = oldWindow ? oldWindow->property("audioEngineModule") : QVariant();
    const QVariant savedViewMode = oldWindow ? oldWindow->property("viewMode") : QVariant();
    const QVariant savedNowPlayingOpen = oldWindow ? oldWindow->property("nowPlayingOpen") : QVariant();
    const QVariant savedQueueOpen = oldWindow ? oldWindow->property("queueOpen") : QVariant();

    PlaybackWindowController::ReloadState playbackState;
    if (m_playbackWindows)
        playbackState = m_playbackWindows->detachForReload();
    if (m_wallpaper)
        m_wallpaper->detachEngine();

    newWindow->setProperty("appearanceStartupPending", false);
    if (savedCurrentPlaylist.isValid())
        newWindow->setProperty("currentPlaylist", savedCurrentPlaylist);
    if (savedSettingsSection.isValid())
        newWindow->setProperty("settingsSection", savedSettingsSection);
    if (savedAudioEngineModule.isValid())
        newWindow->setProperty("audioEngineModule", savedAudioEngineModule);
    if (savedViewMode.isValid())
        newWindow->setProperty("viewMode", savedViewMode);
    if (savedNowPlayingOpen.isValid())
        newWindow->setProperty("nowPlayingOpen", savedNowPlayingOpen);
    if (savedQueueOpen.isValid())
        newWindow->setProperty("queueOpen", savedQueueOpen);

    if (geometry.isValid() && !geometry.isEmpty())
        newWindow->setGeometry(geometry);

    if (m_tray)
        m_tray->reattachWindow(newWindow);

    if (wasVisible && !playbackState.miniMode) {
        if (windowStates.testFlag(Qt::WindowFullScreen))
            newWindow->showFullScreen();
        else if (windowStates.testFlag(Qt::WindowMaximized))
            newWindow->showMaximized();
        else
            newWindow->showNormal();
        newWindow->raise();
        newWindow->requestActivate();
    }

    if (oldWindow)
        oldWindow->hide();

    m_mainEngine = std::move(candidateEngine);

    if (m_playbackWindows)
        m_playbackWindows->reattachEngine(m_mainEngine.get(), newWindow, playbackState);
    if (m_wallpaper)
        m_wallpaper->reattachEngine(m_mainEngine.get());

    reloadRecoveryEngine();

    ++m_reloadCount;
    qInfo() << "[QML Hot Reload] Reloaded in" << elapsed.elapsed() << "ms";
    emit mainWindowChanged(newWindow);
    emit reloaded();
    return true;
}

void QmlHotReloader::reloadRecoveryEngine() {
    if (!m_recoveryConfigurer)
        return;

    auto candidate = std::make_unique<QQmlApplicationEngine>();
    candidate->rootContext()->setContextProperty(QStringLiteral("qmlHotReloader"), this);
    m_recoveryConfigurer(*candidate);

    QStringList warnings;
    connect(candidate.get(), &QQmlEngine::warnings, this,
            [&warnings](const QList<QQmlError> &errors) {
                for (const auto &err : errors)
                    warnings.append(err.toString());
            });

    candidate->load(recoveryQmlUrl());
    QWindow *newRecovery = firstWindow(candidate.get());
    if (!newRecovery) {
        qWarning().noquote() << "[QML Hot Reload] Failed to reload ExtensionsWindow.qml:"
                             << warnings.join(QLatin1Char('\n'));
        return;
    }

    QWindow *oldRecovery = recoveryWindow();
    const bool wasVisible = oldRecovery && oldRecovery->isVisible();
    const QRect geometry = oldRecovery ? oldRecovery->geometry() : QRect();
    restorePropertyIfValid(oldRecovery, newRecovery, "appearance");

    if (geometry.isValid() && !geometry.isEmpty())
        newRecovery->setGeometry(geometry);
    if (wasVisible) {
        newRecovery->show();
        newRecovery->raise();
    }
    if (oldRecovery)
        oldRecovery->hide();

    m_recoveryEngine = std::move(candidate);
}

void QmlHotReloader::setupWatcher() {
    m_watcher = std::make_unique<QFileSystemWatcher>();
    connect(m_watcher.get(), &QFileSystemWatcher::directoryChanged,
            this, &QmlHotReloader::onFileSystemEvent);
    connect(m_watcher.get(), &QFileSystemWatcher::fileChanged,
            this, &QmlHotReloader::onFileSystemEvent);

    const auto scanned = scanDevDirectory();
    m_qmlSnapshot = scanned.qmlFiles;
    m_i18nSnapshot = scanned.i18nFiles;
    if (!scanned.watchPaths.isEmpty())
        m_watcher->addPaths(scanned.watchPaths);
}

void QmlHotReloader::syncWatchedPaths() {
    if (!m_watcher)
        return;
    const auto scanned = scanDevDirectory();
    const QSet<QString> desired(scanned.watchPaths.cbegin(), scanned.watchPaths.cend());

    const QStringList existing = m_watcher->directories() + m_watcher->files();
    QStringList toRemove;
    for (const auto &path : existing) {
        if (!desired.contains(path))
            toRemove.append(path);
    }
    if (!toRemove.isEmpty())
        m_watcher->removePaths(toRemove);

    const QSet<QString> current(existing.cbegin(), existing.cend());
    QStringList toAdd;
    for (const auto &path : scanned.watchPaths) {
        if (!current.contains(path))
            toAdd.append(path);
    }
    if (!toAdd.isEmpty())
        m_watcher->addPaths(toAdd);
}

void QmlHotReloader::onFileSystemEvent() {
    syncWatchedPaths();
    m_debounce.start();
}

void QmlHotReloader::onDebounceTimeout() {
    if (!enabled() || m_reloading)
        return;

    const auto scanned = scanDevDirectory();
    const bool qmlChanged = scanned.qmlFiles != m_qmlSnapshot;
    const bool i18nChanged = scanned.i18nFiles != m_i18nSnapshot;
    m_qmlSnapshot = scanned.qmlFiles;
    m_i18nSnapshot = scanned.i18nFiles;

    if (!qmlChanged && !i18nChanged)
        return;

    if (!qmlChanged && i18nChanged) {
        if (m_i18n && m_i18n->reloadCatalogs())
            qInfo() << "[QML Hot Reload] Reloaded i18n catalogs";
        return;
    }

    reloadNow();
}

QmlHotReloader::ScannedFiles QmlHotReloader::scanDevDirectory() const {
    ScannedFiles result;
    if (!enabled())
        return result;

    const QDir rootDir(m_devDir);
    const QString qmlDir = rootDir.filePath(QStringLiteral("qml"));
    if (QFileInfo::exists(qmlDir)) {
        result.watchPaths.append(qmlDir);
        QDirIterator it(qmlDir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        while (it.hasNext() && result.watchPaths.size() < kMaxWatchedPaths) {
            it.next();
            const QFileInfo info = it.fileInfo();
            const QString filePath = info.filePath();
            const QString fileName = info.fileName();
            if (isIgnoredWatchEntry(filePath, fileName))
                continue;
            if (info.isDir()) {
                result.watchPaths.append(filePath);
            } else if (info.isFile() && isWatchedQmlFile(fileName)) {
                result.watchPaths.append(filePath);
                result.qmlFiles.insert(filePath,
                                       {info.lastModified().toMSecsSinceEpoch(), info.size()});
            }
        }
    }

    const QString i18nDir = rootDir.filePath(QStringLiteral("i18n"));
    if (QFileInfo::exists(i18nDir)) {
        if (result.watchPaths.size() < kMaxWatchedPaths)
            result.watchPaths.append(i18nDir);
        QDirIterator it(i18nDir, QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        while (it.hasNext() && result.watchPaths.size() < kMaxWatchedPaths) {
            it.next();
            const QFileInfo info = it.fileInfo();
            const QString filePath = info.filePath();
            const QString fileName = info.fileName();
            if (isIgnoredWatchEntry(filePath, fileName))
                continue;
            if (fileName.endsWith(QStringLiteral(".json"))) {
                result.watchPaths.append(filePath);
                result.i18nFiles.insert(filePath,
                                        {info.lastModified().toMSecsSinceEpoch(), info.size()});
            }
        }
    }

    return result;
}
