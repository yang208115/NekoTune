#include "app_paths.h"
#include "controllers/app_controllers.h"
#include "extensions/extension_view.h"
#include "i18n.h"
#include "wallpaper/flying_lyrics_controller.h"
#include "wallpaper/wallpaper_blur_provider.h"
#include "wallpaper/wallpaper_manager.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestPlatform final : public WallpaperPlatform {
  public:
    int prepares = 0;
    bool recover = false;
    bool supportsTransparency() const override { return true; }
    QString unavailable, failure;
    QString unavailableReason() const override { return unavailable; }
    QString prepare(QWindow *window, QScreen *screen) override {
        ++prepares;
        window->setScreen(screen);
        window->resize(1024, 720);
        return failure;
    }
    QString check(QWindow *, QScreen *) override { return failure; }
    bool needsHealthCheck() const override { return recover; }
    bool retryable() const override { return recover; }
};

class WallpaperTest final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> m_directory;
    std::unique_ptr<QLocalServer> m_server;
    QPointer<QLocalSocket> m_peer;
    std::unique_ptr<IpcClient> m_client;
    std::unique_ptr<AppControllers> m_controllers;
    std::unique_ptr<I18n> m_i18n;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<WallpaperManager> m_manager;
    TestPlatform *m_platform = nullptr;
    QStringList m_requests;
    void setup(bool real = false) {
        auto platform = std::make_unique<TestPlatform>();
        m_platform = platform.get();
        m_manager = real ? std::make_unique<WallpaperManager>()
                         : std::make_unique<WallpaperManager>(nullptr, std::move(platform));
        m_engine->rootContext()->setContextProperty("wallpaperManager", m_manager.get());
        m_manager->initialize(m_engine.get(), m_client.get());
    }
    QQuickWindow *window() { return m_manager->findChild<QQuickWindow *>("musicWallpaperWindow"); }
    void send(const QJsonObject &message) {
        QVERIFY(m_peer);
        m_peer->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        m_peer->flush();
    }
    QJsonObject snapshot(const QString &identity = "track-a") {
        return {
            {"event", "server.connected"},
            {"data",
             QJsonObject{
                 {"state", "playing"},
                 {"position", 1500},
                 {"duration", 20000},
                 {"playback_rate", 1.5},
                 {"song", QJsonObject{{"resource_key", identity},
                                      {"title", "月光电台 · Moonlight Radio"},
                                      {"artist", "NekoTune"},
                                      {"album", "夜樱"}}},
                 {"lyrics",
                  QJsonObject{
                      {"track_id", identity},
                      {"state", "ready"},
                      {"document",
                       QJsonObject{
                           {"lines", QJsonArray{QJsonObject{{"time_ms", 1000},
                                                            {"text", "月光洒落在你的耳边"},
                                                            {"words", QJsonArray{QJsonObject{
                                                                          {"time_ms", 1000},
                                                                          {"duration_ms", 3000},
                                                                          {"text", "月光洒落在你的耳边"}}}}},
                                                QJsonObject{{"time_ms", 6000},
                                                            {"text", "Let the music stay with you"}}}}}}}}}}};
    }
    void publishTheme(const QString &directory, const QString &source = "Wallpaper.qml",
                      int generation = 1, const QString &state = "running",
                      const QString &id = "test.wallpaper/default") {
        send({{"event", "appearance.changed"}, {"selections", QJsonObject{{"theme", id}}}});
        send({{"event", "extensions.changed"},
              {"extensions", QJsonArray{QJsonObject{
                  {"id", "test.wallpaper"}, {"type", "theme"}, {"state", state},
                  {"directory", directory}, {"generation", generation}, {"trusted", true}}}},
              {"themes", QJsonArray{QJsonObject{
                  {"id", id}, {"extensionId", "test.wallpaper"}, {"generation", generation},
                  {"available", state == "running"}, {"schemaVersion", 1},
                  {"variants", QJsonObject{{"light", QJsonObject{}}, {"dark", QJsonObject{}}}},
                  {"wallpaper", source}}}}});
    }
    ExtensionView *themeView() {
        return window() ? window()->findChild<ExtensionView *>("wallpaperThemeSlotTheme") : nullptr;
    }
  private slots:
    void init() {
        m_directory = std::make_unique<QTemporaryDir>();
        qputenv("NEKOTUNE_HOME", m_directory->filePath("home").toUtf8());
        qputenv("NEKOTUNE_SOCKET", m_directory->filePath("backend.sock").toUtf8());
        qputenv("NEKOTUNE_SAFE_MODE", "1");
        qputenv("NEKOTUNE_LANGUAGE", "en");
        QVERIFY(nekotune::AppPaths::prepare());
        m_server = std::make_unique<QLocalServer>();
        QVERIFY(m_server->listen(qEnvironmentVariable("NEKOTUNE_SOCKET")));
        connect(m_server.get(), &QLocalServer::newConnection, this, [this] {
            m_peer = m_server->nextPendingConnection();
            connect(m_peer, &QLocalSocket::readyRead, this, [this] {
                while (m_peer && m_peer->canReadLine()) {
                    auto message = QJsonDocument::fromJson(m_peer->readLine()).object();
                    m_requests.append(message.value("method").toString());
                    QJsonObject data;
                    if (message.value("method") == "extensions.list")
                        data = {{"runtime", QJsonObject{{"catalogueReady", true}, {"startupComplete", true}}}};
                    else if (message.value("method") == "appearance.get")
                        data = {{"selections", QJsonObject{}}};
                    if (message.value("method") == "extensions.call" && message.value("params").toObject().value("id") == "nekotune.spectrum")
                        data = {{"token", "visual-test"}, {"available", true}};
                    m_peer->write(QJsonDocument(QJsonObject{{"id", message.value("id")},
                                                            {"status", "ok"},
                                                            {"data", data}})
                                      .toJson(QJsonDocument::Compact) +
                                  '\n');
                }
            });
        });
        m_client = std::make_unique<IpcClient>();
        m_controllers = std::make_unique<AppControllers>(*m_client);
        m_i18n = std::make_unique<I18n>();
        m_engine = std::make_unique<QQmlEngine>();
        m_engine->rootContext()->setContextProperty("controllers", m_controllers.get());
        m_engine->rootContext()->setContextProperty("i18n", m_i18n.get());
        m_engine->rootContext()->setContextProperty("ipcClient", m_client.get());
        m_requests.clear();
        QTRY_VERIFY(m_peer && m_client->connected());
    }
    void cleanup() {
        m_manager.reset();
        m_engine.reset();
        m_controllers.reset();
        m_i18n.reset();
        m_client.reset();
        m_server.reset();
        m_peer.clear();
        m_directory.reset();
    }
    void runtimeToggleSharesControllersAndDoesNotSendCommands() {
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QTest::qWait(100);
        const auto requests = m_requests;
        for (int i = 0; i < 3; ++i) {
            QVERIFY(m_manager->setOption("enabled", true));
            QTRY_COMPARE(m_manager->runningCount(), 1);
            QPointer<QQuickWindow> first = window();
            QVERIFY(first);
            QCOMPARE(first->property("app").value<QObject *>(), m_controllers.get());
            QCOMPARE(first->property("transport").value<QObject *>(), m_client.get());
            QVERIFY(first->flags().testFlag(Qt::WindowTransparentForInput));
            QVERIFY(!first->transientParent());
            QVERIFY(m_manager->setOption("enabled", true));
            QCOMPARE(window(), first.data());
            QCOMPARE(m_manager->findChildren<QQuickWindow *>().size(), 1);
            QVERIFY(m_manager->setOption("enabled", false));
            QVERIFY(first.isNull());
            QCOMPARE(m_manager->runningCount(), 0);
            QCOMPARE(m_controllers->playback->state(), QString("playing"));
        }
        QCOMPARE(m_requests, requests);
        QCOMPARE(m_platform->prepares, 3);
        m_manager->shutdown();
        m_manager->shutdown();
        QVERIFY(!m_manager->setOption("enabled", true));
    }
    void backgroundDecodeTracksOutputAndReleasesArtwork() {
        setup();
        auto message = snapshot();
        auto data = message.value("data").toObject();
        auto song = data.value("song").toObject();
        song["cover_url"] = "qrc:/artwork/default-cover.png";
        data["song"] = song;
        message["data"] = data;
        send(message);
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOptions({{"enabled", true}, {"coverBackground", true}}));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QPointer<QQuickItem> image;
        QTRY_VERIFY(image = window()->findChild<QQuickItem *>("wallpaperBackgroundImage"));
        QTRY_COMPARE(image->property("status").toInt(), 1);
        const auto expectedSize = [&] {
            const auto scale = window()->screen()->devicePixelRatio();
            return QSize(qCeil(window()->width() * scale), qCeil(window()->height() * scale));
        };
        QCOMPARE(image->property("sourceSize").toSize(), expectedSize());
        QVERIFY(!image->property("cache").toBool());
        window()->resize(360, 240);
        QTRY_COMPARE(image->property("sourceSize").toSize(), expectedSize());
        QVERIFY(m_manager->setOption("coverBackground", false));
        QTRY_VERIFY(image.isNull());
    }
    void preferencesValidatePersistAndFailHonestly() {
        QVERIFY(nekotune::AppPaths::saveSetting("language", "en"));
        QVERIFY(nekotune::AppPaths::saveSetting("wallpaper", QJsonObject{{"target", "invalid"},
                                                                         {"style", "unknown"},
                                                                         {"updateHz", -1},
                                                                         {"intensity", 900},
                                                                         {"autoRestore", "yes"},
                                                                         {"spectrum", true}}));
        setup();
        QCOMPARE(m_manager->settings().value("target").toString(), QString("primary"));
        QCOMPARE(m_manager->settings().value("style").toString(), QString("classic"));
        QVERIFY(!m_manager->setOption("style", "unknown"));
        QVERIFY(!m_manager->setOption("style", true));
        QVERIFY(m_manager->setOption("style", "lyrics"));
        m_manager.reset();
        setup();
        QCOMPARE(m_manager->settings().value("style").toString(), QString("lyrics"));
        QCOMPARE(m_manager->settings().value("updateHz").toInt(), 30);
        QCOMPARE(m_manager->settings().value("intensity").toDouble(), .35);
        QVERIFY(!m_manager->setOption("updateHz", 45));
        QVERIFY(!m_manager->setOption("spectrum", true));
        QVERIFY(!m_manager->audioAnalysis().value("spectrumAvailable").toBool());
        QVERIFY(m_manager->setOption("updateHz", 60));
        QCOMPARE(nekotune::AppPaths::setting("language").toString(), QString("en"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QFile settings(nekotune::AppPaths::configFile("settings.json"));
        QVERIFY(settings.open(QIODevice::WriteOnly));
        settings.write("broken json");
        settings.close();
        QVERIFY(!m_manager->setOption("updateHz", 30));
        QVERIFY(!m_manager->setOption("style", "vinyl"));
        QCOMPARE(m_manager->settings().value("style").toString(), QString("lyrics"));
        QCOMPARE(m_manager->settings().value("updateHz").toInt(), 60);
        QCOMPARE(m_manager->error(), QString("wallpaper_save_failed"));
        QVERIFY(!m_manager->setOption("enabled", false));
        QVERIFY(!window());
        QVERIFY(!m_manager->requestedEnabled());
    }
    void setOptionsIsAtomic() {
        setup();
        QVERIFY(m_manager->setOptions({{"style", "theme"}, {"themeWallpaper", "pkg/wall"}}));
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
        QCOMPARE(m_manager->settings().value("themeWallpaper").toString(), QString("pkg/wall"));

        // One invalid value rejects the whole call and keeps the saved values.
        QVERIFY(!m_manager->setOptions({{"style", "lyrics"}, {"themeWallpaper", 1}}));
        QCOMPARE(m_manager->error(), QString("wallpaper_invalid_setting"));
        QVERIFY(!m_manager->setOptions({{"style", "lyrics"}, {"unknown", true}}));
        QVERIFY(!m_manager->setOptions({}));
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));

        m_manager.reset();
        setup();
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
        QCOMPARE(m_manager->settings().value("themeWallpaper").toString(), QString("pkg/wall"));
        QVERIFY(!m_manager->requestedEnabled());
    }
    void restoreIsSeparateFromSavedIntentAndSafeMode() {
        QVERIFY(nekotune::AppPaths::saveSetting("wallpaper",
                                                QJsonObject{{"enabled", true}, {"autoRestore", false}}));
        setup();
        QVERIFY(!m_manager->requestedEnabled());
        m_manager.reset();
        QVERIFY(nekotune::AppPaths::saveSetting("wallpaper",
                                                QJsonObject{{"enabled", true}, {"autoRestore", true}}));
        setup();
        QVERIFY(!m_manager->requestedEnabled()); // --safe-mode escape hatch
        m_manager.reset();
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QVERIFY(m_manager->requestedEnabled());
    }
    void missingOutputFailureAndRemovalReleaseWindows() {
        setup();
        QVERIFY(m_manager->setOption("target", "selected"));
        QVERIFY(m_manager->setOption("screenId", "disconnected-display"));
        QVERIFY(m_manager->setOption("enabled", true));
        QVERIFY(!window());
        QCOMPARE(m_manager->outputs().last().toMap().value("state").toString(), QString("unavailable"));
        m_platform->failure = "wallpaper_windows_embed";
        QVERIFY(m_manager->setOption("target", "primary"));
        QVERIFY(!window());
        QCOMPARE(m_manager->outputs().first().toMap().value("state").toString(), QString("failed"));
        m_platform->failure.clear();
        m_manager->retry();
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QPointer<QQuickWindow> first = window();
        emit qGuiApp->screenRemoved(QGuiApplication::primaryScreen());
        QVERIFY(first.isNull());
        m_manager->shutdown();
        QCoreApplication::processEvents(); // queued removal callbacks must be
                                           // harmless
        QVERIFY(!window());
    }
    void disconnectReconnectAndLateLyrics_data() {
        QTest::addColumn<QString>("style");
        for (const auto &style : {"classic", "vinyl", "lyrics"})
            QTest::newRow(style) << QString(style);
    }
    void disconnectReconnectAndLateLyrics() {
        QFETCH(QString, style);
        setup();
        QVERIFY(m_manager->setOption("style", style));
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        auto *lyrics = window()->findChild<QObject *>("wallpaperLyrics");
        QVERIFY(lyrics);
        QCOMPARE(lyrics->property("activeIndex").toInt(), 0);
        send({{"event", "player.position_changed"}, {"position", 7000}});
        QTRY_COMPARE(lyrics->property("activeIndex").toInt(), 1);
        QCOMPARE(m_controllers->playback->song().value("resource_key").toString(), QString("track-a"));
        send({{"event", "player.track_changed"},
              {"song", QJsonObject{{"resource_key", "track-b"}, {"title", "B"}}}});
        QTRY_COMPARE(lyrics->property("songIdentity").toString(), QString("track-b"));
        QCOMPARE(lyrics->property("activeIndex").toInt(), -1);
        send({{"event", "lyrics.changed"}, {"lyrics", snapshot().value("data").toObject().value("lyrics")}});
        QTest::qWait(30);
        QCOMPARE(lyrics->property("activeIndex").toInt(), -1);
        m_peer->disconnectFromServer();
        QTRY_VERIFY(!m_manager->dataReady());
        QVERIFY(!window()->property("playing").toBool());
        QTRY_VERIFY(m_client->connected());
        QVERIFY(!m_manager->dataReady());
        send(snapshot("track-b"));
        QTRY_VERIFY(m_manager->dataReady());
        QCOMPARE(lyrics->property("activeIndex").toInt(), 0);
        send({{"event", "player.state_changed"}, {"state", "paused"}});
        QTRY_VERIFY(!window()->property("playing").toBool());
        QCOMPARE(m_controllers->playback->playbackRate(), 1.5);
    }
    void lyricTransitionsRespectWallpaperSettings_data() {
        disconnectReconnectAndLateLyrics_data();
    }
    void lyricTransitionsRespectWallpaperSettings() {
        QFETCH(QString, style);
        setup();
        QVERIFY(m_manager->setOption("style", style));
        QVERIFY(m_manager->setOption("nextLine", true));
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        window()->resize(1465, 800);
        auto *lyrics = window()->findChild<QObject *>("wallpaperLyrics");
        auto *animation = window()->findChild<QObject *>("compactLineTransition");
        auto *outgoing = window()->findChild<QObject *>("compactOutgoingFrame");
        QVERIFY(lyrics && animation && outgoing);
        QTest::qWait(50);
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window()->grabWindow().save(directory + "/lyrics-before-" + style + ".png"));
        }
        send({{"event", "player.position_changed"}, {"position", 7000}});
        QTRY_VERIFY(animation->property("running").toBool());
        QVERIFY(outgoing->property("active").toBool());
        if (!directory.isEmpty()) {
            QTest::qWait(40);
            QVERIFY(window()->grabWindow().save(directory + "/lyrics-transition-" + style + ".png"));
        }
        QTRY_VERIFY(!animation->property("running").toBool());
        QVERIFY(!outgoing->property("active").toBool());
        if (!directory.isEmpty())
            QVERIFY(window()->grabWindow().save(directory + "/lyrics-after-" + style + ".png"));

        QVERIFY(m_manager->setOption("intensity", 0.0));
        send({{"event", "player.position_changed"}, {"position", 1500}});
        QTRY_COMPARE(lyrics->property("activeIndex").toInt(), 0);
        QVERIFY(!animation->property("running").toBool());
        QVERIFY(!outgoing->property("active").toBool());
        QVERIFY(m_manager->setOption("intensity", 0.5));
        send({{"event", "player.position_changed"}, {"position", 7000}});
        QTRY_VERIFY(animation->property("running").toBool());
        QVERIFY(m_manager->setOption("lyrics", false));
        QVERIFY(!animation->property("running").toBool());
        QVERIFY(!outgoing->property("active").toBool());
    }
    void actualUnsupportedQpaNeverCreatesWindow() {
        if (QGuiApplication::platformName() == "wayland" || QGuiApplication::platformName() == "windows")
            QSKIP("Unsupported-QPA test only");
        setup(true);
        QVERIFY(!m_manager->supported());
        QVERIFY(m_manager->setOption("enabled", true));
        QVERIFY(!window());
        QVERIFY(!m_manager->unavailableReason().isEmpty());
    }
    void recoveryIsCancelledByDisableAndShutdown() {
        setup();
        m_platform->recover = true;
        m_platform->failure = "wallpaper_windows_structure";
        QVERIFY(m_manager->setOption("enabled", true));
        QCOMPARE(m_manager->outputs().first().toMap().value("state").toString(), QString("retrying"));
        QVERIFY(m_manager->setOption("enabled", false));
        QTest::qWait(1200);
        QCOMPARE(m_platform->prepares, 1);
        QVERIFY(!window());
        QVERIFY(m_manager->setOption("enabled", true));
        m_platform->failure.clear();
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->runningCount(), 1, 4000);
        m_platform->failure = "wallpaper_surface_lost";
        QTRY_VERIFY(!window());
        const int attempts = m_platform->prepares;
        m_manager->shutdown();
        QTest::qWait(1200);
        QCOMPARE(m_platform->prepares, attempts);
        QVERIFY(!window());
    }
    void hiddenWindowStopsInterpolationAndClosesSafely_data() {
        disconnectReconnectAndLateLyrics_data();
    }
    void hiddenWindowStopsInterpolationAndClosesSafely() {
        QFETCH(QString, style);
        setup();
        QVERIFY(m_manager->setOption("style", style));
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        auto *lyrics = window()->findChild<QObject *>("wallpaperLyrics");
        auto *timer = window()->findChild<QObject *>("lyricsFrameTimer");
        QVERIFY(timer && lyrics);
        QCOMPARE(timer->property("interval").toInt(), 33);
        QVERIFY(m_manager->setOption("updateHz", 60));
        QCOMPARE(timer->property("interval").toInt(), 16);
        window()->hide();
        QVERIFY(!lyrics->property("running").toBool());
        QVERIFY(!timer->property("running").toBool());
        window()->show();
        QPointer<QQuickWindow> first = window();
        first->close();
        QTRY_VERIFY(first.isNull());
        QCOMPARE(m_manager->outputs().first().toMap().value("state").toString(), QString("failed"));
        m_manager->retry();
        QTRY_COMPARE(m_manager->runningCount(), 1);
        first = window();
        first->destroy();
        m_manager->shutdown();
        QVERIFY(first.isNull());
        QCoreApplication::processEvents();
        QVERIFY(!window());
    }
    void stylesReuseWindowAndReleaseInactiveLayouts() {
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QTest::qWait(100);
        const auto requests = m_requests;
        QPointer<QQuickWindow> first = window();
        const auto nativeId = first->winId();
        for (const auto &style : {"vinyl", "lyrics", "classic", "lyrics", "vinyl"}) {
            QPointer<QObject> previous = first->findChild<QObject *>("wallpaperLyrics");
            QVERIFY(previous);
            QVERIFY(m_manager->setOption("style", style));
            QTRY_VERIFY(previous.isNull());
            QCOMPARE(window(), first.data());
            QCOMPARE(window()->winId(), nativeId);
            QCOMPARE(m_manager->runningCount(), 1);
            QCOMPARE(m_platform->prepares, 1);
            QCOMPARE(window()->findChildren<QObject *>("wallpaperLyrics").size(), 1);
            auto *lyrics = window()->findChild<QObject *>("wallpaperLyrics");
            QCOMPARE(lyrics->property("activeIndex").toInt(), 0);
            QCOMPARE(lyrics->property("position").toDouble(), 1500.0);
            QCOMPARE(lyrics->property("playbackRate").toDouble(), 1.5);
            QCOMPARE(window()->property("app").value<QObject *>(), m_controllers.get());
            QVERIFY(m_manager->setOption("lyrics", false));
            QVERIFY(!lyrics->property("running").toBool());
            QVERIFY(!lyrics->findChild<QObject *>("lyricsFrameTimer")->property("running").toBool());
            QVERIFY(m_manager->setOption("lyrics", true));
        }
        QCOMPARE(m_requests, requests);
    }
    void themeWallpaperIsOptInAndReloadsWithoutRecreatingWindow() {
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QTRY_VERIFY(m_controllers->extensions->appearanceReady());
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        const auto folder = QFileInfo(example).absolutePath();
        publishTheme(folder);
        QTRY_VERIFY(m_controllers->theme->uiSlots().contains("wallpaper"));
        QVERIFY(!window());
        QVERIFY(!m_manager->requestedEnabled());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QVERIFY(themeView());
        QVERIFY(!themeView()->ready());
        QPointer<QQuickWindow> first = window();
        const auto nativeId = first->winId();
        QTest::qWait(100);
        const auto requests = m_requests;
        QVERIFY(m_manager->setOption("style", "theme"));
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("active"));
        QVERIFY(themeView()->ready());
        QPointer<QQuickItem> previous = themeView()->item();
        const auto context = themeView()->wallpaperContext;
        QVERIFY(context);
        QCOMPARE(context->property("song").toMap().value("resource_key").toString(), QString("track-a"));
        QCOMPARE(context->property("position").toDouble(), 1500.0);
        QCOMPARE(context->property("duration").toDouble(), 20000.0);
        QCOMPARE(context->property("playbackRate").toDouble(), 1.5);
        QVERIFY(context->property("connected").toBool());
        QVERIFY(context->property("screen").value<QObject *>());
        QVERIFY(!context->setProperty("position", 12345));
        QCOMPARE(context->property("position").toDouble(), 1500.0);
        m_controllers->theme->setMode("light");
        QTest::qWait(50);
        QCOMPARE(themeView()->item(), previous.data());
        for (int generation : {2, 3}) {
            publishTheme(folder, "Wallpaper.qml", generation);
            QTRY_VERIFY(previous.isNull());
            QTRY_VERIFY(themeView()->ready());
            previous = themeView()->item();
            QCOMPARE(window(), first.data());
            QCOMPARE(first->winId(), nativeId);
        }
        publishTheme(folder, "Wallpaper.qml", 4, "running", "test.wallpaper/other");
        QTRY_VERIFY(previous.isNull());
        QTRY_VERIFY(themeView()->ready());
        previous = themeView()->item();
        QVERIFY(m_manager->setOption("style", "vinyl"));
        QTRY_VERIFY(previous.isNull());
        QVERIFY(!themeView()->ready());
        QCOMPARE(first->property("themeStatus").toString(), QString());
        QCOMPARE(first->winId(), nativeId);
        QCOMPARE(m_platform->prepares, 1);
        QCOMPARE(m_requests, requests);
        QVERIFY(m_manager->setOption("style", "theme"));
        QTRY_VERIFY(themeView()->ready());
        previous = themeView()->item();
        QVERIFY(m_manager->setOption("enabled", false));
        QVERIFY(first.isNull());
        QVERIFY(previous.isNull());
    }
    void themeWallpaperFallbackReportsErrorsAndRecovers() {
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("style", "theme"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QPointer<QQuickWindow> first = window();
        const auto nativeId = first->winId();
        QCOMPARE(first->property("themeStatus").toString(), QString("missing"));
        QVERIFY(first->findChild<QObject *>("wallpaperLyrics"));
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QFile broken(folder.filePath("Broken.qml"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("import QtQuick\nQtObject {}\n");
        broken.close();
        QSignalSpy changes(m_manager.get(), &WallpaperManager::outputsChanged);
        publishTheme(folder.path(), "Broken.qml");
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("error"));
        QVERIFY(first->findChild<QObject *>("wallpaperLyrics"));
        auto output = m_manager->outputs().first().toMap();
        QCOMPARE(output.value("state").toString(), QString("running"));
        QCOMPARE(output.value("themeStatus").toString(), QString("error"));
        QVERIFY(!output.value("themeError").toString().isEmpty());
        QVERIFY(changes.count() > 0);
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        const auto directory = QFileInfo(example).absolutePath();
        publishTheme(directory, "Wallpaper.qml", 2);
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("active"));
        QPointer<QQuickItem> previous = themeView()->item();
        publishTheme(directory, "Wallpaper.qml", 3, "disabled");
        QTRY_VERIFY(previous.isNull());
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("missing"));
        QTRY_VERIFY(first->findChild<QObject *>("wallpaperLyrics"));
        publishTheme(directory, "Wallpaper.qml", 4);
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("active"));
        previous = themeView()->item();
        send({{"event", "extensions.changed"}});
        QTRY_VERIFY(previous.isNull());
        QTRY_COMPARE(first->property("themeStatus").toString(), QString("missing"));
        QCOMPARE(first->winId(), nativeId);
        QCOMPARE(m_platform->prepares, 1);
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
    }
    void themeWallpaperPreferenceRestoresAndSafeModeNeverLoadsCode() {
        QVERIFY(nekotune::AppPaths::saveSetting("wallpaper", QJsonObject{
            {"style", "theme"}, {"enabled", true}, {"autoRestore", true}}));
        setup();
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
        QVERIFY(!m_manager->requestedEnabled());
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        publishTheme(QFileInfo(example).absolutePath());
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QCOMPARE(window()->property("themeStatus").toString(), QString("safe-mode"));
        QVERIFY(!themeView()->ready());
        QVERIFY(window()->findChild<QObject *>("wallpaperLyrics"));
        m_manager.reset();
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        QTRY_COMPARE(m_manager->runningCount(), 1);
        publishTheme(QFileInfo(example).absolutePath(), "Wallpaper.qml", 2);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));
        QFile settings(nekotune::AppPaths::configFile("settings.json"));
        QVERIFY(settings.open(QIODevice::WriteOnly));
        settings.write("broken json");
        settings.close();
        QVERIFY(!m_manager->setOption("style", "classic"));
        QCOMPARE(m_manager->settings().value("style").toString(), QString("theme"));
        QCOMPARE(window()->property("themeStatus").toString(), QString("active"));
    }
    void themeWallpaperSourceCanDifferFromTheme() {
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QTRY_VERIFY(m_controllers->extensions->appearanceReady());
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        // The wallpaper package is available, but a built-in palette is the current theme.
        auto publish = [&](const QString &state, bool trusted) {
            send({{"event", "appearance.changed"}, {"selections", QJsonObject{{"theme", "builtin/ocean"}}}});
            send({{"event", "extensions.changed"},
                  {"extensions", QJsonArray{QJsonObject{
                      {"id", "test.wallpaper"}, {"type", "theme"}, {"state", state},
                      {"directory", QFileInfo(example).absolutePath()}, {"generation", 1}, {"trusted", trusted}}}},
                  {"themes", QJsonArray{QJsonObject{
                      {"id", "test.wallpaper/default"}, {"extensionId", "test.wallpaper"},
                      {"generation", 1}, {"available", state == "running"}, {"schemaVersion", 1},
                      {"variants", QJsonObject{{"light", QJsonObject{}}, {"dark", QJsonObject{}}}},
                      {"wallpaper", "Wallpaper.qml"}}}}});
        };
        publish("running", true);
        QTRY_VERIFY(m_controllers->theme->wallpaperSlots().contains("test.wallpaper/default"));
        QVERIFY(!m_controllers->theme->uiSlots().contains("wallpaper"));

        QVERIFY(m_manager->setOption("style", "theme"));
        QVERIFY(m_manager->setOption("themeWallpaper", "test.wallpaper/default"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));

        QCOMPARE(m_controllers->theme->activeId(), QString("builtin/ocean"));
        QPointer<QQuickWindow> first = window();
        QPointer<QQuickItem> item = themeView()->item();
        publish("disabled", true);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("source-missing"));
        QTRY_VERIFY(item.isNull());
        QVERIFY(window()->findChild<QObject *>("wallpaperLyrics"));
        QCOMPARE(m_manager->settings().value("themeWallpaper").toString(), QString("test.wallpaper/default"));
        publish("running", false);
        QTRY_VERIFY(!m_controllers->theme->items().last().toMap().value("trusted").toBool());
        QVERIFY(m_controllers->theme->wallpaperSlots().isEmpty());
        QVERIFY(!themeView()->ready());
        publish("running", true);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));
        QCOMPARE(window(), first.data());

        // Following and explicitly choosing the same source must keep its QML instance.
        publishTheme(QFileInfo(example).absolutePath());
        QTRY_VERIFY(m_controllers->theme->uiSlots().contains("wallpaper"));
        QCOMPARE(m_controllers->theme->uiSlots().value("wallpaper"),
                 m_controllers->theme->wallpaperSlots().value("test.wallpaper/default"));
        item = themeView()->item();
        QVERIFY(m_manager->setOption("themeWallpaper", ""));
        QTest::qWait(50);
        QVERIFY(item);
        QCOMPARE(themeView()->item(), item.data());
        QVERIFY(m_manager->setOption("themeWallpaper", "test.wallpaper/default"));
        QTest::qWait(50);
        QVERIFY(item);
        QCOMPARE(themeView()->item(), item.data());
        publish("running", true);
        QTRY_COMPARE(m_controllers->theme->activeId(), QString("builtin/ocean"));

        QVERIFY(m_manager->setOption("themeWallpaper", "test.wallpaper/missing"));
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("source-missing"));
        QVERIFY(m_manager->setOption("themeWallpaper", ""));
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("missing"));

        QVERIFY(!m_manager->setOption("themeWallpaper", 1));
        QVERIFY(!m_manager->setOption("themeWallpaper", QString(201, QLatin1Char('x'))));

        // The source is persisted, but safe mode never publishes or creates its QML.
        QVERIFY(m_manager->setOption("themeWallpaper", "test.wallpaper/default"));
        QVERIFY(m_manager->setOption("autoRestore", true));
        m_manager.reset();
        qputenv("NEKOTUNE_SAFE_MODE", "1");
        setup();
        QCOMPARE(m_manager->settings().value("themeWallpaper").toString(), QString("test.wallpaper/default"));
        QVERIFY(!m_manager->requestedEnabled());
        publish("running", true);
        QTRY_VERIFY(m_controllers->theme->wallpaperSlots().isEmpty());
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("safe-mode"));
        QVERIFY(!themeView()->ready());
        QVERIFY(window()->findChild<QObject *>("wallpaperLyrics"));
    }
    void themeWallpaperContextTracksPlaybackLyricsAndConnection() {
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QTRY_VERIFY(m_controllers->extensions->appearanceReady());
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        const auto directory = QFileInfo(example).absolutePath();
        publishTheme(directory);
        QVERIFY(m_manager->setOption("style", "theme"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));
        const auto context = themeView()->wallpaperContext;
        auto *item = themeView()->item();
        auto *lyrics = item->findChild<QObject *>("themeWallpaperLyrics");
        QVERIFY(lyrics);
        QTRY_COMPARE(lyrics->property("activeIndex").toInt(), 0);
        QVERIFY(item->property("motionAllowed").toBool());
        send({{"event", "player.seeked"}, {"position", 7000}, {"playback_rate", 2.0}});
        QTRY_COMPARE(lyrics->property("activeIndex").toInt(), 1);
        QCOMPARE(context->property("playbackRate").toDouble(), 2.0);
        QCOMPARE(lyrics->property("playbackRate").toDouble(), 2.0);
        send({{"event", "player.state_changed"}, {"state", "paused"}});
        QTRY_VERIFY(!context->property("playing").toBool());
        QVERIFY(!item->property("motionAllowed").toBool());
        send({{"event", "player.state_changed"}, {"state", "playing"}});
        QTRY_VERIFY(item->property("motionAllowed").toBool());
        QVERIFY(m_manager->setOption("intensity", 0.0));
        QVERIFY(!item->property("motionAllowed").toBool());
        QVERIFY(m_manager->setOption("intensity", 0.5));
        QVERIFY(m_manager->setOption("updateHz", 60));
        QCOMPARE(lyrics->property("updateInterval").toInt(), 16);
        QVERIFY(m_manager->setOption("nextLine", false));
        QVERIFY(!lyrics->property("showNext").toBool());
        QVERIFY(m_manager->setOption("lyrics", false));
        QVERIFY(!lyrics->property("running").toBool());
        QVERIFY(m_manager->setOption("lyrics", true));
        window()->hide();
        QVERIFY(!context->property("updating").toBool());
        QVERIFY(!item->property("motionAllowed").toBool());
        QVERIFY(!lyrics->property("running").toBool());
        window()->show();
        QTRY_VERIFY(context->property("updating").toBool());
        send({{"event", "player.track_changed"},
              {"song", QJsonObject{{"resource_key", "track-b"}, {"title", "B"}}}});
        QTRY_COMPARE(lyrics->property("songIdentity").toString(), QString("track-b"));
        QCOMPARE(lyrics->property("activeIndex").toInt(), -1);
        send({{"event", "lyrics.changed"}, {"lyrics", snapshot().value("data").toObject().value("lyrics")}});
        QTest::qWait(30);
        QCOMPARE(lyrics->property("activeIndex").toInt(), -1);
        QPointer<QQuickItem> previous = item;
        const auto nativeId = window()->winId();
        m_peer->disconnectFromServer();
        QTRY_VERIFY(!m_manager->dataReady());
        QVERIFY(!context->property("connected").toBool());
        QVERIFY(!context->property("updating").toBool());
        QTRY_VERIFY(previous.isNull());
        QTRY_VERIFY(m_client->connected());
        QVERIFY(!m_manager->dataReady());
        send(snapshot("track-b"));
        QTRY_VERIFY(m_manager->dataReady());
        QTRY_VERIFY(m_controllers->extensions->appearanceReady());
        publishTheme(directory, "Wallpaper.qml", 2);
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));
        lyrics = themeView()->item()->findChild<QObject *>("themeWallpaperLyrics");
        QVERIFY(lyrics);
        QCOMPARE(lyrics->property("activeIndex").toInt(), 0);
        QCOMPARE(window()->winId(), nativeId);
        QVERIFY(!m_requests.contains("player.status"));
    }
    void vinylAnimationPausesAndStopsWhenInactive() {
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("style", "vinyl"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        auto *record = window()->findChild<QObject *>("wallpaperRecord");
        auto *animation = window()->findChild<QObject *>("wallpaperRecordAnimation");
        QVERIFY(record && animation);
        QTRY_VERIFY(record->property("rotation").toDouble() > 0);
        send({{"event", "player.state_changed"}, {"state", "paused"}});
        QTRY_VERIFY(animation->property("paused").toBool());
        const auto angle = record->property("rotation");
        QTest::qWait(100);
        QCOMPARE(record->property("rotation"), angle);
        send({{"event", "player.state_changed"}, {"state", "playing"}});
        QTRY_VERIFY(!animation->property("paused").toBool());
        QTRY_VERIFY(record->property("rotation").toDouble() > angle.toDouble());
        QVERIFY(m_manager->setOption("intensity", 0.0));
        QVERIFY(!animation->property("running").toBool());
        QVERIFY(m_manager->setOption("intensity", 0.5));
        QTRY_VERIFY(animation->property("running").toBool());
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        // A theme cannot reduce motion on the user's behalf.
        send({{"event", "appearance.changed"}, {"selections", QJsonObject{{"theme", "test/still"}}}});
        send({
            {"event", "extensions.changed"},
            {"extensions", QJsonArray{QJsonObject{
                {"id", "test"}, {"state", "running"}}}},
            {"themes", QJsonArray{QJsonObject{
                {"id", "test/still"}, {"extensionId", "test"}, {"available", true},
                {"tokens", QJsonObject{{"reducedMotion", true}}}}}}});
        QTRY_COMPARE(m_controllers->theme->activeId(), QString("test/still"));
        QVERIFY(!m_controllers->theme->tokens().value("reducedMotion").toBool());
        QVERIFY(animation->property("running").toBool());
        // The user preference does.
        m_controllers->theme->setReducedMotion(true);
        QTRY_VERIFY(!animation->property("running").toBool());
        QVERIFY(!window()->findChild<QObject *>("lyricsFrameTimer")->property("running").toBool());
        m_controllers->theme->setReducedMotion(false);
        QTRY_VERIFY(animation->property("running").toBool());
        send({{"event", "extensions.changed"}});
        window()->hide();
        QVERIFY(!animation->property("running").toBool());
        window()->show();
        QTRY_VERIFY(animation->property("running").toBool());
        m_peer->disconnectFromServer();
        QTRY_VERIFY(!animation->property("running").toBool());
    }
    void newStylesFitLandscapeAndPortrait_data() {
        QTest::addColumn<QString>("style");
        QTest::addColumn<QSize>("size");
        for (const auto &style : {"vinyl", "lyrics", "flying"}) {
            QTest::newRow(qPrintable(QString(style) + "-landscape")) << QString(style) << QSize(800, 600);
            QTest::newRow(qPrintable(QString(style) + "-portrait")) << QString(style) << QSize(720, 1280);
        }
    }
    void newStylesFitLandscapeAndPortrait() {
        QFETCH(QString, style);
        QFETCH(QSize, size);
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("style", style));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);
        window()->resize(size);
        QTest::qWait(100); // Polish the actual layouts after changing orientation.
        for (const auto &name : {"wallpaperTitle", "wallpaperLyrics"}) {
            auto *item = window()->findChild<QQuickItem *>(name);
            QVERIFY(item && item->isVisible());
            const auto bounds = item->mapRectToScene(item->boundingRect());
            QVERIFY2(bounds.width() > 100 && bounds.height() > 0, name);
            QVERIFY2(bounds.left() >= 0 && bounds.top() >= 0 &&
                         bounds.right() <= size.width() && bounds.bottom() <= size.height(), name);
        }
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window()->grabWindow().save(directory + "/layout-" + QTest::currentDataTag() + ".png"));
        }
    }
    void externalWallpaper_data() {
        QTest::addColumn<QSize>("size");
        QTest::newRow("reference") << QSize(1296, 734);
        QTest::newRow("desktop") << QSize(1920, 1080);
        QTest::newRow("portrait") << QSize(720, 1280);
        QTest::newRow("small") << QSize(800, 600);
    }
    void externalWallpaper() {
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_WALLPAPER_THEME_DIR");
        if (directory.isEmpty()) QSKIP("Set NEKOTUNE_TEST_WALLPAPER_THEME_DIR to test an external theme");
        QFETCH(QSize, size);
        qunsetenv("NEKOTUNE_SAFE_MODE");
        const bool native = qEnvironmentVariable("NEKOTUNE_TEST_NATIVE_WALLPAPER") == "1";
        setup(native);
        auto data = snapshot();
        auto payload = data["data"].toObject();
        payload["position"] = 45000; payload["duration"] = 163000;
        auto song = payload["song"].toObject();
        song["title"] = "T氏の話を信じるな"; song["artist"] = "ピノキオピー feat. 初音ミク・重音テト";
        song["cover_url"] = "qrc:/artwork/default-cover.png"; payload["song"] = song;
        payload["lyrics"] = QJsonObject{{"track_id", "track-a"}, {"state", "ready"},
            {"document", QJsonObject{{"lines", QJsonArray{
                QJsonObject{{"time_ms", 0}, {"text", "信じなきゃ狂っちゃうわ"}},
                QJsonObject{{"time_ms", 40000}, {"text", "T氏の話を信じるな"}},
                QJsonObject{{"time_ms", 80000}, {"text", "信じなきゃ狂っちゃうわ"}}}}}}};
        data["data"] = payload; send(data);
        QTRY_VERIFY(m_manager->dataReady());
        QTRY_VERIFY(m_controllers->extensions->appearanceReady());
        publishTheme(directory);
        QVERIFY(m_manager->setOption("style", "theme"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->runningCount(), 1, 10000);
        if (!native) window()->resize(size);
        QTRY_COMPARE_WITH_TIMEOUT(window()->property("themeStatus").toString(), QString("active"), 5000);
        QTest::qWait(100);
        QVERIFY(themeView());
        QPointer<QQuickItem> item = themeView()->item(); QVERIFY(item);
        for (const auto &name : {"lumenMusicCard", "lumenLyrics", "lumenTrackInfo", "lumenSpectrum"}) {
            auto *child = item->findChild<QQuickItem *>(name); QVERIFY2(child, name);
            const auto bounds = child->mapRectToScene(child->boundingRect());
            QVERIFY2(bounds.width() > 0 && bounds.height() > 0 && bounds.left() >= 0 && bounds.top() >= 0
                && bounds.right() <= window()->width() && bounds.bottom() <= window()->height(), name);
        }
        auto *spectrum = item->findChild<QObject *>("lumenSpectrumController"); QVERIFY(spectrum);
        QTRY_VERIFY(!spectrum->property("token").toString().isEmpty());
        QJsonArray bands;
        for (int i = 0; i < 48; ++i) bands.append(std::max(0., (.5 + .5 * std::sin(i * 1.8)) * std::sin(i * 3.14159 / 48)));
        send({{"event", "extension.nekotune.spectrum.frame"}, {"data", QJsonObject{
            {"version", 1}, {"generation", 1}, {"sequence", 1}, {"bands", bands}}}});
        QTRY_VERIFY(spectrum->property("lastFrame").toDouble() > 0);
        QTest::qWait(100);
        const auto picture = window()->grabWindow(); QVERIFY(!picture.isNull());
        QCOMPARE(picture.pixelColor(0, 0).alpha(), 0);
        const auto output = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output)); QVERIFY(picture.save(output + "/lumen-alpha-" + QTest::currentDataTag() + ".png"));
            // A test-only image behind the transparent surface. Never packaged in the theme.
            QQmlComponent backdrop(m_engine.get());
            backdrop.setData(R"(import QtQuick; Image { anchors.fill: parent; z: -100; source: "qrc:/artwork/default-cover.png"; fillMode: Image.PreserveAspectCrop })", QUrl());
            auto *background = qobject_cast<QQuickItem *>(backdrop.create()); QVERIFY(background);
            background->setParentItem(window()->contentItem());
            QTest::qWait(80);
            QVERIFY(window()->grabWindow().save(output + "/lumen-" + QTest::currentDataTag() + ".png"));
            delete background;
        }
        if (native) QTest::qWait(std::clamp(qEnvironmentVariableIntValue("NEKOTUNE_TEST_PREVIEW_MS"), 0, 10000));
        QVERIFY(m_manager->setOption("enabled", false)); QVERIFY(!window());
    }
    void offlineBlurSizeLimitRevisionIsolationAndFallback() {
        // 1. Offline blur strictly enforces <= 360px bounds and smooths sharp contrast.
        QImage large(1600, 900, QImage::Format_ARGB32);
        large.fill(QColor(24, 96, 220));
        for (int y = 0; y < large.height(); ++y) {
            for (int x = large.width() / 2; x < large.width(); ++x)
                large.setPixelColor(x, y, QColor(240, 80, 140));
        }
        const auto landscapeBlur = WallpaperBlurController::blurImageOffline(large);
        QVERIFY(landscapeBlur.valid);
        QVERIFY(landscapeBlur.image.width() <= WallpaperBlurController::kMaxBlurDimension);
        QVERIFY(landscapeBlur.image.height() <= WallpaperBlurController::kMaxBlurDimension);
        QCOMPARE(landscapeBlur.image.width(), 360);
        QVERIFY(landscapeBlur.dominantColor.isValid());
        // Center seam must be blended rather than a sharp binary jump.
        const QColor leftEdge = landscapeBlur.image.pixelColor(landscapeBlur.image.width() / 2 - 2, 100);
        const QColor rightEdge = landscapeBlur.image.pixelColor(landscapeBlur.image.width() / 2 + 2, 100);
        QVERIFY(std::abs(leftEdge.red() - rightEdge.red()) < 90);

        QImage portrait(900, 1600, QImage::Format_ARGB32);
        portrait.fill(QColor(40, 180, 110));
        const auto portraitBlur = WallpaperBlurController::blurImageOffline(portrait);
        QVERIFY(portraitBlur.valid);
        QVERIFY(portraitBlur.image.width() <= WallpaperBlurController::kMaxBlurDimension);
        QCOMPARE(portraitBlur.image.height(), 360);
        QVERIFY(portraitBlur.dominantColor.green() > portraitBlur.dominantColor.red());

        QImage small(120, 90, QImage::Format_ARGB32);
        small.fill(QColor(210, 140, 40));
        const auto smallBlur = WallpaperBlurController::blurImageOffline(small);
        QVERIFY(smallBlur.valid);
        QCOMPARE(smallBlur.image.size(), QSize(120, 90));

        // 2. Null image fails cleanly.
        const auto invalidBlur = WallpaperBlurController::blurImageOffline(QImage());
        QVERIFY(!invalidBlur.valid);

        // 3. Revision & song identity strictly reject stale / late worker completions.
        auto cache = std::make_shared<WallpaperBlurCache>();
        WallpaperBlurController controller(nullptr, cache);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString coverAPath = temp.filePath("cover-a.png");
        const QString coverBPath = temp.filePath("cover-b.png");
        QImage coverA(480, 480, QImage::Format_ARGB32);
        coverA.fill(QColor(220, 40, 60));
        QVERIFY(coverA.save(coverAPath));
        QImage coverB(480, 480, QImage::Format_ARGB32);
        coverB.fill(QColor(30, 190, 220));
        QVERIFY(coverB.save(coverBPath));

        controller.requestBlur("song-a", QUrl::fromLocalFile(coverAPath).toString());
        const quint64 revA = controller.revision();
        QTRY_VERIFY(controller.ready());
        const QString urlA = controller.blurredImageUrl();
        const int countAfterA = controller.computeCount();
        QVERIFY(urlA.startsWith("image://wallpaper-blur/"));
        QVERIFY(controller.dominantColor().red() > 150);

        // Re-requesting the exact same song + cover must be a 0-cost no-op.
        controller.requestBlur("song-a", QUrl::fromLocalFile(coverAPath).toString());
        QCOMPARE(controller.computeCount(), countAfterA);

        // Switch to song-b and inject a late result for song-a / revA.
        controller.requestBlur("song-b", QUrl::fromLocalFile(coverBPath).toString());
        QTRY_VERIFY(controller.ready());
        const QString urlB = controller.blurredImageUrl();
        QVERIFY(urlB != urlA);
        QVERIFY(controller.dominantColor().blue() > 150);

        QVERIFY(!controller.deliverResult(revA, "song-a", QUrl::fromLocalFile(coverAPath).toString(), landscapeBlur));
        QVERIFY(!controller.deliverResult(controller.revision(), "wrong-song",
                                          QUrl::fromLocalFile(coverBPath).toString(), landscapeBlur));
        QCOMPARE(controller.blurredImageUrl(), urlB);
        QVERIFY(controller.dominantColor().blue() > 150);

        // 4. Empty or unreadable cover URL falls back cleanly without keeping stale blur.
        controller.requestBlur("song-empty", "");
        QVERIFY(!controller.ready());
        QVERIFY(!controller.busy());
        QVERIFY(controller.blurredImageUrl().isEmpty());

        controller.requestBlur("song-broken", QUrl::fromLocalFile(temp.filePath("missing.png")).toString());
        QTRY_VERIFY(!controller.busy());
        QVERIFY(!controller.ready());
        QVERIFY(controller.blurredImageUrl().isEmpty());

        // 5. Provider serves cached blurred cover and radial gradient particle textures.
        WallpaperBlurProvider provider(cache);
        QSize outSize;
        const QImage served = provider.requestImage(urlB.mid(QString("image://wallpaper-blur/").size()),
                                                    &outSize, QSize());
        QVERIFY(!served.isNull());
        QCOMPARE(outSize, served.size());
        QVERIFY(served.width() <= WallpaperBlurController::kMaxBlurDimension);

        const QImage particle = provider.requestImage("particle/ff6699", &outSize, QSize());
        QVERIFY(!particle.isNull());
        QCOMPARE(particle.size(), QSize(64, 64));
        QVERIFY(particle.pixelColor(32, 32).alpha() > 200);
        QCOMPARE(particle.pixelColor(0, 0).alpha(), 0);
    }

    void softwareBackendUsesOfflineBlurWithoutPerFrameRecompute() {
        setup();
        auto message = snapshot();
        auto data = message.value("data").toObject();
        auto song = data.value("song").toObject();
        song["cover_url"] = "qrc:/artwork/default-cover.png";
        data["song"] = song;
        message["data"] = data;
        send(message);
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOptions({{"enabled", true}, {"coverBackground", true}, {"blur", true}}));
        QTRY_COMPARE(m_manager->runningCount(), 1);

        QTRY_VERIFY(m_manager->blurReady());
        auto *blurLoader = window()->findChild<QObject *>("wallpaperBlur");
        QVERIFY(blurLoader);
        QTRY_VERIFY(blurLoader->property("active").toBool());
        auto *blurredImage = window()->findChild<QQuickItem *>("wallpaperBlurredImage");
        QVERIFY(blurredImage);
        QTRY_COMPARE(blurredImage->property("status").toInt(), 1);

        auto *blurCtrl = qobject_cast<WallpaperBlurController *>(m_manager->blurController());
        QVERIFY(blurCtrl);
        const int computeCount = blurCtrl->computeCount();
        QCOMPARE(computeCount, 1);

        // Playback ticks and window resizes must NOT recompute the offline blur.
        send({{"event", "player.position_changed"}, {"position", 4000}});
        send({{"event", "player.position_changed"}, {"position", 8000}});
        window()->resize(640, 480);
        QTest::qWait(80);
        QCOMPARE(blurCtrl->computeCount(), computeCount);
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window()->grabWindow().save(directory + "/software-offline-blur.png"));
        }

        QVERIFY(m_manager->setOption("blur", false));
        QVERIFY(!blurLoader->property("active").toBool());
        QVERIFY(!blurLoader->property("item").value<QObject *>());
    }

    void flyingLyricsStateMachineBilingualCapClearAndZeroFpsSleep() {
        FlyingLyricsController controller;
        controller.seedRandom(42);
        controller.setViewportWidth(1280);
        controller.setViewportHeight(720);
        controller.setPreferences({{"updateHz", 30}, {"intensity", 0.5}, {"lyrics", true}, {"nextLine", true}});
        controller.setActive(true);
        controller.setUpdating(true);
        controller.setPlaying(true);

        // 1. Bilingual same-timestamp merging (both interleaved and appended translation blocks).
        QVariantList rawLines;
        for (int i = 0; i < 20; ++i) {
            rawLines.append(QVariantMap{{"time_ms", i * 1000}, {"text", QString("Line %1").arg(i)}});
        }
        // Interleaved translation at t=0 and appended translation at t=1000 (+10ms tolerance).
        rawLines.append(QVariantMap{{"time_ms", 0}, {"text", "第 0 行译文"}});
        rawLines.append(QVariantMap{{"time_ms", 1010}, {"text", "第 1 行译文"}});
        // KRC word-only fallback line at t=25000.
        rawLines.append(QVariantMap{
            {"time_ms", 25000},
            {"duration_ms", 700},
            {"text", ""},
            {"words", QVariantList{QVariantMap{{"time_ms", 25000}, {"duration_ms", 300}, {"text", "逐字"}},
                                   QVariantMap{{"time_ms", 25300}, {"duration_ms", 400}, {"text", "歌词"}}}}});

        controller.setSong({{"resource_key", "track-fly-1"}, {"title", "Flying Song"}});
        controller.setLyrics({{"track_id", "track-fly-1"},
                              {"state", "ready"},
                              {"document", QVariantMap{{"lines", rawLines}}}});

        QCOMPARE(controller.mergedLineCount(), 21);
        QCOMPARE(controller.mergedLineAt(0).value("text").toString(), QString("Line 0"));
        QCOMPARE(controller.mergedLineAt(0).value("secondary_text").toString(), QString("第 0 行译文"));
        QCOMPARE(controller.mergedLineAt(1).value("secondary_text").toString(), QString("第 1 行译文"));
        const QVariantMap krcLine = controller.mergedLineAt(20);
        QCOMPARE(krcLine.value("text").toString(), QString("逐字歌词"));
        QCOMPARE(krcLine.value("duration_ms").toLongLong(), 700);
        const QVariantList krcWords = krcLine.value("words").toList();
        QCOMPARE(krcWords.size(), 2);
        QCOMPARE(krcWords.at(0).toMap().value("text").toString(), QString("逐字"));
        QCOMPARE(krcWords.at(0).toMap().value("time_ms").toLongLong(), 25000);
        QCOMPARE(krcWords.at(0).toMap().value("duration_ms").toLongLong(), 300);
        QCOMPARE(krcWords.at(1).toMap().value("text").toString(), QString("歌词"));
        QCOMPARE(krcWords.at(1).toMap().value("time_ms").toLongLong(), 25300);
        QCOMPARE(krcWords.at(1).toMap().value("duration_ms").toLongLong(), 400);

        // Bilingual merging preserves words regardless of order (KRC+trans and trans+KRC) and keeps spaces.
        const auto bilingualKrcFirst = FlyingLyricsController::mergeLyricLines(QVariantList{
            QVariantMap{
                {"time_ms", 1000},
                {"text", "Hello world"},
                {"words", QVariantList{QVariantMap{{"time_ms", 1000}, {"duration_ms", 400}, {"text", "Hello "}},
                                       QVariantMap{{"time_ms", 1400}, {"duration_ms", 500}, {"text", "world"}}}}},
            QVariantMap{{"time_ms", 1005}, {"text", "你好世界"}}});
        QCOMPARE(bilingualKrcFirst.size(), size_t(1));
        QCOMPARE(bilingualKrcFirst[0].primaryText, QString("Hello world"));
        QCOMPARE(bilingualKrcFirst[0].secondaryText, QString("你好世界"));
        QCOMPARE(bilingualKrcFirst[0].words.size(), 2);
        QCOMPARE(bilingualKrcFirst[0].words.at(0).toMap().value("text").toString(), QString("Hello "));

        const auto bilingualTransFirst = FlyingLyricsController::mergeLyricLines(QVariantList{
            QVariantMap{{"time_ms", 1000}, {"text", "你好世界"}},
            QVariantMap{
                {"time_ms", 1010},
                {"text", "Hello world"},
                {"words", QVariantList{QVariantMap{{"time_ms", 1000}, {"duration_ms", 400}, {"text", "Hello "}},
                                       QVariantMap{{"time_ms", 1400}, {"duration_ms", 500}, {"text", "world"}}}}}});
        QCOMPARE(bilingualTransFirst.size(), size_t(1));
        QCOMPARE(bilingualTransFirst[0].primaryText, QString("Hello world"));
        QCOMPARE(bilingualTransFirst[0].secondaryText, QString("你好世界"));
        QCOMPARE(bilingualTransFirst[0].words.size(), 2);
        QCOMPARE(bilingualTransFirst[0].words.at(0).toMap().value("text").toString(), QString("Hello "));

        // 2. Rapid line switches transition old active lines to drifting and cap total <= 12.
        for (int i = 0; i < 20; ++i) {
            controller.setPosition(i * 1000 + 100);
            controller.stepForTesting(0.05);
            QVERIFY2(controller.visibleLyricCount() <= FlyingLyricsController::kMaxVisibleLyrics,
                     qPrintable(QString("Exceeded max visible lyrics: %1").arg(controller.visibleLyricCount())));
        }
        QCOMPARE(controller.visibleLyricCount(), FlyingLyricsController::kMaxVisibleLyrics);
        QVERIFY(controller.driftingCount() >= 1);
        QCOMPARE(controller.activeIndex(), 19);
        QCOMPARE(controller.nextLineText(), QString("逐字歌词"));
        QCOMPARE(controller.particleCount(), FlyingLyricsController::kParticleCount);
        QVERIFY(controller.timerRunning());
        QVERIFY(!controller.sleeping());
        QCOMPARE(controller.updateIntervalMs(), 33);

        // UpdateHz 60 locks interval to 16 ms.
        controller.setPreferences({{"updateHz", 60}, {"intensity", 0.5}, {"lyrics", true}, {"nextLine", true}});
        QCOMPARE(controller.updateIntervalMs(), 16);

        // 3. Pause -> drifting lyrics keep animating until faded out -> automatic 0 FPS sleep!
        const double beforeStepPos = controller.shownPosition();
        controller.stepForTesting(0.1);
        QVERIFY(controller.shownPosition() > beforeStepPos);

        controller.setPlaying(false);
        const double pausedPos = controller.shownPosition();
        QVERIFY(controller.timerRunning()); // Still fading drifting lyrics.
        for (int step = 0; step < 80 && controller.timerRunning(); ++step)
            controller.stepForTesting(0.1);
        QCOMPARE(controller.shownPosition(), pausedPos);
        QCOMPARE(controller.driftingCount(), 0);
        QCOMPARE(controller.visibleLyricCount(), 1); // Active lyric settled cleanly in center.
        QVERIFY(!controller.timerRunning());
        QVERIFY(controller.sleeping());

        // 4. Song change clears all lyrics and isolates late lyrics from previous track.
        controller.setPlaying(true);
        controller.setSong({{"resource_key", "track-fly-2"}, {"title", "Next Song"}});
        QCOMPARE(controller.shownPosition(), 0.0);
        QCOMPARE(controller.visibleLyricCount(), 0);
        QCOMPARE(controller.activeIndex(), -1);
        // Late lyrics from track-fly-1 must be ignored.
        controller.setLyrics({{"track_id", "track-fly-1"},
                              {"state", "ready"},
                              {"document", QVariantMap{{"lines", rawLines}}}});
        QCOMPARE(controller.mergedLineCount(), 0);
        QCOMPARE(controller.visibleLyricCount(), 0);

        // Reduced motion disables drifting, anchors shownPosition, and sleeps immediately on pause.
        controller.setLyrics({{"track_id", "track-fly-2"},
                              {"state", "ready"},
                              {"document", QVariantMap{{"lines", rawLines}}}});
        controller.setPosition(100);
        controller.setReducedMotion(true);
        controller.setPosition(1100);
        QCOMPARE(controller.shownPosition(), 1100.0);
        controller.stepForTesting(0.1);
        QCOMPARE(controller.shownPosition(), 1100.0);
        QCOMPARE(controller.driftingCount(), 0);
        controller.setPlaying(false);
        QVERIFY(!controller.timerRunning());
        QVERIFY(controller.sleeping());
    }

    void flyingStyleRuntimeSwitchAndSleepIntegration() {
        setup();
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("style", "flying"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);

        QPointer<QQuickWindow> first = window();
        const auto nativeId = first->winId();
        auto *flyingView = first->findChild<QQuickItem *>("flyingLyricsWallpaper");
        QVERIFY(flyingView);
        auto *ctx = first->property("wallpaperData").value<QObject *>();
        QVERIFY(ctx);
        auto *ctrl = qobject_cast<FlyingLyricsController *>(ctx->property("flyingLyrics").value<QObject *>());
        QVERIFY(ctrl);
        QTRY_VERIFY(ctrl->active());
        QTRY_COMPARE(ctrl->activeIndex(), 0);
        QTRY_VERIFY(ctrl->visibleLyricCount() >= 1);
        QVERIFY(ctrl->timerRunning());

        // Advance lyric line -> previous becomes drifting.
        send({{"event", "player.position_changed"}, {"position", 7000}});
        QTRY_COMPARE(ctrl->activeIndex(), 1);
        QVERIFY(ctrl->driftingCount() >= 1);
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        if (!directory.isEmpty()) {
            QVERIFY(m_manager->setOptions({{"coverBackground", true}, {"blur", true}}));
            auto song = m_controllers->playback->song();
            song["cover_url"] = "qrc:/artwork/default-cover.png";
            m_controllers->playback->apply({{"song", QJsonObject::fromVariantMap(song)}});
            QTRY_VERIFY(m_manager->blurReady());
            for (int step = 0; step < 8; ++step)
                ctrl->stepForTesting(0.08);
            QTest::qWait(60);
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window()->grabWindow().save(directory + "/flying-blurred-settled.png"));
        }

        // Switching back to classic reuses the same native window and stops the flying timer.
        QVERIFY(m_manager->setOption("style", "classic"));
        QTRY_VERIFY(!ctrl->active());
        QVERIFY(!ctrl->timerRunning());
        QCOMPARE(window(), first.data());
        QCOMPARE(window()->winId(), nativeId);
    }

    void flyingStyleWordByWordHighlightAndDrifting() {
        setup();
        auto message = snapshot();
        auto data = message.value("data").toObject();
        data["state"] = "paused";
        data["position"] = 1500;
        data["playback_rate"] = 1.0;
        data["lyrics"] = QJsonObject{
            {"track_id", "track-a"},
            {"state", "ready"},
            {"document",
             QJsonObject{
                 {"lines",
                  QJsonArray{
                      QJsonObject{
                          {"time_ms", 1000},
                          {"duration_ms", 3000},
                          {"text", "星光落入眼眸"},
                          {"words",
                           QJsonArray{
                               QJsonObject{{"time_ms", 1000}, {"duration_ms", 1000}, {"text", "星光"}},
                               QJsonObject{{"time_ms", 2000}, {"duration_ms", 1000}, {"text", "落入"}},
                               QJsonObject{{"time_ms", 3000}, {"duration_ms", 1000}, {"text", "眼眸"}}}}},
                      QJsonObject{{"time_ms", 6000}, {"text", "Ordinary LRC line"}}}}}}};
        message["data"] = data;
        send(message);
        QTRY_VERIFY(m_manager->dataReady());
        QVERIFY(m_manager->setOption("style", "flying"));
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE(m_manager->runningCount(), 1);

        auto *flyingView = window()->findChild<QQuickItem *>("flyingLyricsWallpaper");
        QVERIFY(flyingView);
        auto *ctx = window()->property("wallpaperData").value<QObject *>();
        QVERIFY(ctx);
        auto *ctrl = qobject_cast<FlyingLyricsController *>(ctx->property("flyingLyrics").value<QObject *>());
        QVERIFY(ctrl);
        QTRY_COMPARE(ctrl->activeIndex(), 0);
        QTRY_VERIFY(ctrl->visibleLyricCount() == 1);
        auto findVisualChild = [](auto &self, QQuickItem *rootItem, const QString &name) -> QQuickItem * {
            if (!rootItem)
                return nullptr;
            if (rootItem->objectName() == name)
                return rootItem;
            const auto children = rootItem->childItems();
            for (QQuickItem *child : children) {
                if (QQuickItem *found = self(self, child, name))
                    return found;
            }
            return nullptr;
        };
        auto findAllVisualChildren = [](auto &self, QQuickItem *rootItem, const QString &name,
                                        QList<QQuickItem *> &out) -> void {
            if (!rootItem)
                return;
            if (rootItem->objectName() == name)
                out.append(rootItem);
            const auto children = rootItem->childItems();
            for (QQuickItem *child : children)
                self(self, child, name, out);
        };

        QQuickItem *activeItem = nullptr;
        QTRY_VERIFY((activeItem = findVisualChild(findVisualChild, flyingView, QStringLiteral("flyingActiveLyricItem"))) != nullptr);
        QQuickItem *wordFlow = nullptr;
        QTRY_VERIFY((wordFlow = findVisualChild(findVisualChild, activeItem, QStringLiteral("flyingWordFlow"))) &&
                    wordFlow->isVisible());
        QQuickItem *word0 = nullptr;
        QQuickItem *word1 = nullptr;
        QQuickItem *word2 = nullptr;
        QTRY_VERIFY((word0 = findVisualChild(findVisualChild, activeItem, QStringLiteral("flyingWord_0"))) != nullptr);
        QTRY_VERIFY((word1 = findVisualChild(findVisualChild, activeItem, QStringLiteral("flyingWord_1"))) != nullptr);
        QTRY_VERIFY((word2 = findVisualChild(findVisualChild, activeItem, QStringLiteral("flyingWord_2"))) != nullptr);
        QTRY_VERIFY(word0->width() > 0.0 && word1->width() > 0.0 && word2->width() > 0.0);

        QTRY_VERIFY(word0->property("appeared").toBool());
        QTRY_VERIFY(word0->property("isCurrentWord").toBool());
        QTRY_COMPARE(word0->property("opacity").toDouble(), 1.0);
        QVERIFY(!word1->property("appeared").toBool());
        QCOMPARE(word1->property("opacity").toDouble(), 0.0);
        QVERIFY(!word2->property("appeared").toBool());
        QCOMPARE(word2->property("opacity").toDouble(), 0.0);
        QTRY_VERIFY(qAbs(word0->property("progress").toDouble() - 0.5) < 0.02);

        auto *reveal0 = findVisualChild(findVisualChild, word0, QStringLiteral("flyingWordReveal_0"));
        auto *reveal1 = findVisualChild(findVisualChild, word1, QStringLiteral("flyingWordReveal_1"));
        auto *glow0 = findVisualChild(findVisualChild, word0, QStringLiteral("flyingWordGlow_0"));
        QVERIFY(reveal0 && reveal1 && glow0);
        QTRY_VERIFY(reveal0->isVisible());
        QTRY_VERIFY(glow0->isVisible());
        QTRY_VERIFY(reveal0->width() > 0.0 && reveal0->width() < word0->width());
        QVERIFY(!reveal1->isVisible());

        auto *highlightText0 = findVisualChild(findVisualChild, word0, QStringLiteral("flyingWordHighlightText_0"));
        QVERIFY(highlightText0);
        const QColor currentWordColor = flyingView->property("currentWordColor").value<QColor>();
        const QColor highlightColor = flyingView->property("highlightColor").value<QColor>();
        QCOMPARE(highlightText0->property("color").value<QColor>(), currentWordColor);
        QVERIFY(currentWordColor != highlightColor);

        // Advance to middle of second word: word0 stays visible, word1 appears & glows, word2 still hidden.
        send({{"event", "player.position_changed"}, {"position", 2500}});
        QTRY_VERIFY(!word0->property("isCurrentWord").toBool());
        QVERIFY(word0->property("appeared").toBool());
        QCOMPARE(word0->property("opacity").toDouble(), 1.0);
        QVERIFY(!reveal0->isVisible());

        QTRY_VERIFY(word1->property("appeared").toBool());
        QTRY_VERIFY(word1->property("isCurrentWord").toBool());
        QTRY_COMPARE(word1->property("opacity").toDouble(), 1.0);
        QTRY_VERIFY(qAbs(word1->property("progress").toDouble() - 0.5) < 0.02);
        QTRY_VERIFY(reveal1->isVisible());
        QTRY_VERIFY(reveal1->width() > 0.0 && reveal1->width() < word1->width());

        QVERIFY(!word2->property("appeared").toBool());
        QCOMPARE(word2->property("opacity").toDouble(), 0.0);

        // Advance to second line (ordinary LRC at 6000ms):
        // - Old KRC line drifts with all words visible and no active karaoke reveals.
        // - Ordinary LRC line also tokenizes and reveals word-by-word!
        send({{"event", "player.position_changed"}, {"position", 6020}});
        QTRY_COMPARE(ctrl->activeIndex(), 1);
        QTRY_COMPARE(ctrl->driftingCount(), 1);
        QTRY_VERIFY(word0->property("appeared").toBool());
        QVERIFY(word1->property("appeared").toBool());
        QVERIFY(word2->property("appeared").toBool());
        QTRY_VERIFY(!reveal0->isVisible());
        QVERIFY(!reveal1->isVisible());

        QQuickItem *lrcActiveItem = nullptr;
        QTRY_VERIFY((lrcActiveItem = findVisualChild(findVisualChild, flyingView, QStringLiteral("flyingActiveLyricItem"))) &&
                    lrcActiveItem != activeItem);
        QQuickItem *lrcWord0 = nullptr;
        QQuickItem *lrcWord2 = nullptr;
        QTRY_VERIFY((lrcWord0 = findVisualChild(findVisualChild, lrcActiveItem, QStringLiteral("flyingWord_0"))) != nullptr);
        QTRY_VERIFY((lrcWord2 = findVisualChild(findVisualChild, lrcActiveItem, QStringLiteral("flyingWord_2"))) != nullptr);
        QTRY_VERIFY(lrcWord0->property("appeared").toBool());
        QVERIFY(!lrcWord2->property("appeared").toBool());
        QCOMPARE(lrcWord2->property("opacity").toDouble(), 0.0);

        send({{"event", "player.position_changed"}, {"position", 7000}});
        QTRY_VERIFY(lrcWord2->property("appeared").toBool());
        QTRY_COMPARE(lrcWord2->property("opacity").toDouble(), 1.0);
        Q_UNUSED(findAllVisualChildren);
    }

    void nativeWallpaper() {
        if (qEnvironmentVariable("NEKOTUNE_TEST_NATIVE_WALLPAPER") != "1")
            QSKIP("Explicit native desktop acceptance only");
        setup(true);
        QVERIFY2(m_manager->supported(), qPrintable(m_manager->unavailableReason()));
        send(snapshot());
        QTRY_VERIFY(m_manager->dataReady());
        QQuickWindow ordinary;
        ordinary.setTitle("NekoTune ordinary window isolation test");
        ordinary.resize(400, 260);
        ordinary.show();
        QVERIFY(m_manager->setOption("enabled", true));
        QTRY_COMPARE_WITH_TIMEOUT(m_manager->runningCount(), 1, 10000);
        QVERIFY(ordinary.isVisible());
        QVERIFY(!window()->isActive());
        const auto directory = qEnvironmentVariable("NEKOTUNE_TEST_SCREENSHOT_DIR");
        QTest::qWait(1000);
        const auto picture = window()->grabWindow();
        QVERIFY(!picture.isNull());
        QCOMPARE(picture.pixelColor(0, 0).alpha(), m_manager->transparentOverlaySupported() ? 0 : 255);
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(picture.save(directory + "/native-wallpaper.png"));
        }
        auto song = m_controllers->playback->song();
        song["cover_url"] = "qrc:/artwork/default-cover.png";
        m_controllers->playback->apply({{"song", QJsonObject::fromVariantMap(song)}});
        QVERIFY(m_manager->setOption("coverBackground", true));
        QVERIFY(m_manager->setOption("blur", true));
        QTRY_VERIFY(window()->findChild<QObject *>("wallpaperBlur"));
        auto *blur = window()->findChild<QObject *>("wallpaperBlur");
        QTRY_VERIFY(blur->property("active").toBool());
        QTest::qWait(500);
        if (!directory.isEmpty())
            QVERIFY(window()->grabWindow().save(directory + "/native-wallpaper-blur.png"));
        QVERIFY(m_manager->setOption("blur", false));
        QVERIFY(!blur->property("active").toBool());
        QVERIFY(!blur->property("item").value<QObject *>());
        QVERIFY(m_manager->setOption("coverBackground", false));
        QTRY_VERIFY(!window()->findChild<QObject *>("wallpaperBlur"));
        const auto nativeId = window()->winId();
        for (const auto &style : {"vinyl", "lyrics", "flying", "classic"}) {
            QVERIFY(m_manager->setOption("style", style));
            QTest::qWait(350);
            QCOMPARE(window()->winId(), nativeId);
            QVERIFY(!window()->isActive());
            QVERIFY(window()->findChild<QObject *>("wallpaperLyrics"));
            if (!directory.isEmpty())
                QVERIFY(window()->grabWindow().save(directory + "/native-wallpaper-" + style + ".png"));
        }
        qputenv("NEKOTUNE_SAFE_MODE", "0");
        const auto example = QFINDTESTDATA("../examples/extensions/theme-qml/Wallpaper.qml");
        QVERIFY(!example.isEmpty());
        const auto themeDirectory = QFileInfo(example).absolutePath();
        publishTheme(themeDirectory);
        QVERIFY(m_manager->setOption("style", "theme"));
        QTRY_COMPARE(window()->property("themeStatus").toString(), QString("active"));
        QCOMPARE(window()->winId(), nativeId);
        QPointer<QQuickItem> previous = themeView()->item();
        publishTheme(themeDirectory, "Wallpaper.qml", 2);
        QTRY_VERIFY(previous.isNull());
        QTRY_VERIFY(themeView()->ready());
        QCOMPARE(window()->winId(), nativeId);
        QVERIFY(!window()->isActive());
        QTest::qWait(350);
        if (!directory.isEmpty())
            QVERIFY(window()->grabWindow().save(directory + "/native-wallpaper-theme.png"));
        QPointer<QQuickWindow> first = window();
        QVERIFY(m_manager->setOption("enabled", false));
        QVERIFY(first.isNull());
        QVERIFY(ordinary.isVisible());
    }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QQuickWindow::setDefaultAlphaBuffer(true);
    WallpaperTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "wallpaper_test.moc"
