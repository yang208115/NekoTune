#include "app_paths.h"
#include "controllers/app_controllers.h"
#include "dev/qml_hot_reloader.h"
#include "i18n.h"
#include "ipc_client.h"
#include "platform/playback_window_controller.h"
#include "platform/system_media_bridge.h"
#include "platform/system_tray_controller.h"
#include "wallpaper/wallpaper_manager.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {
bool writeTextFile(const QString &path, const QByteArray &content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(content) == content.size();
}

bool atomicWriteTextFile(const QString &path, const QByteArray &content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString tempPath = path + QStringLiteral(".staging");
    if (!writeTextFile(tempPath, content))
        return false;
    QFile::remove(path);
    return QFile::rename(tempPath, path);
}

QByteArray makeTestMainQml(const QString &bannerText) {
    return QStringLiteral(
               "import QtQuick\n"
               "import QtQuick.Controls\n"
               "ApplicationWindow {\n"
               "    id: root\n"
               "    width: 640\n"
               "    height: 480\n"
               "    visible: false\n"
               "    property bool appearanceStartupPending: true\n"
               "    property string viewMode: \"home\"\n"
               "    property string settingsSection: \"\"\n"
               "    property string audioEngineModule: \"\"\n"
               "    property bool nowPlayingOpen: false\n"
               "    property bool queueOpen: false\n"
               "    property int currentPlaylist: 0\n"
               "    property string bannerText: \"%1\"\n"
               "    onCurrentPlaylistChanged: if (!currentPlaylist && viewMode === \"queue\") viewMode = \"library\"\n"
               "    onViewModeChanged: queueOpen = false\n"
               "    Component.onCompleted: {\n"
               "        const hotReloading = typeof qmlHotReloader !== \"undefined\" && qmlHotReloader && qmlHotReloader.reloading\n"
               "        if (!hotReloading) {\n"
               "            appearanceStartupPending = false\n"
               "            visible = true\n"
               "        }\n"
               "    }\n"
               "}\n")
        .arg(bannerText)
        .toUtf8();
}
} // namespace

class QmlHotReloadTest final : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_tempDir;
    QString m_devDir;

    void prepareFixture(const QString &banner = QStringLiteral("v1")) {
        m_devDir = m_tempDir->filePath(QStringLiteral("dev-frontend"));
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"), makeTestMainQml(banner)));
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/ExtensionsWindow.qml"),
                              "import QtQuick\nimport QtQuick.Controls\nApplicationWindow { width: 400; height: 300; property bool appearance: false }\n"));
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/i18n/en.json"),
                              "{\"greeting\": \"Hello\"}\n"));
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/i18n/zh.json"),
                              "{\"greeting\": \"你好\"}\n"));
    }

  private slots:
    void init() {
        m_tempDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_tempDir->isValid());
        qputenv("NEKOTUNE_HOME", m_tempDir->filePath(QStringLiteral("home")).toUtf8());
        qputenv("NEKOTUNE_SOCKET", m_tempDir->filePath(QStringLiteral("unused.sock")).toUtf8());
        qputenv("NEKOTUNE_SAFE_MODE", "1");
        qputenv("NEKOTUNE_LANGUAGE", "en");
        qunsetenv("NEKOTUNE_QML_DEV");
        qunsetenv("NEKOTUNE_QML_DEV_DIR");
        QVERIFY(nekotune::AppPaths::prepare());
    }

    void cleanup() {
        qunsetenv("NEKOTUNE_QML_DEV");
        qunsetenv("NEKOTUNE_QML_DEV_DIR");
        m_tempDir.reset();
    }

    void productionModeUsesQrcUrls() {
        QmlHotReloader reloader;
        QCOMPARE(reloader.enabled(), false);
        QCOMPARE(reloader.qmlBaseUrl(), QUrl(QStringLiteral("qrc:/qml/")));
        QCOMPARE(reloader.mainQmlUrl(), QUrl(QStringLiteral("qrc:/qml/Main.qml")));
        QCOMPARE(reloader.recoveryQmlUrl(), QUrl(QStringLiteral("qrc:/qml/ExtensionsWindow.qml")));
    }

    void resolveDevDirectoryValidation() {
        prepareFixture();

        QString error;
        QVERIFY(QmlHotReloader::resolveDevDirectory(false, QString(), &error).isEmpty());
        QVERIFY(error.isEmpty());

        const QString missingDir = m_tempDir->filePath(QStringLiteral("missing-dir"));
        QVERIFY(QmlHotReloader::resolveDevDirectory(false, missingDir, &error).isEmpty());
        QVERIFY(!error.isEmpty());

        error.clear();
        const QString resolved = QmlHotReloader::resolveDevDirectory(false, m_devDir, &error);
        QCOMPARE(resolved, QDir::cleanPath(m_devDir));
        QVERIFY(error.isEmpty());
    }

    void hotReloadUpdatesQmlAndPreservesState() {
        prepareFixture(QStringLiteral("v1"));

        I18n i18n;
        i18n.setCatalogDirectory(m_devDir + QStringLiteral("/i18n"));

        QmlHotReloader reloader;
        reloader.setDevDirectory(m_devDir);
        reloader.setI18n(&i18n);
        reloader.setMainEngineConfigurer([&i18n](QQmlApplicationEngine &engine) {
            engine.rootContext()->setContextProperty(QStringLiteral("i18n"), &i18n);
        });
        QVERIFY(reloader.start());

        QWindow *firstWindow = reloader.mainWindow();
        QVERIFY(firstWindow != nullptr);
        QCOMPARE(firstWindow->property("bannerText").toString(), QStringLiteral("v1"));

        firstWindow->setGeometry(QRect(40, 50, 720, 540));
        firstWindow->setProperty("currentPlaylist", 7);
        firstWindow->setProperty("viewMode", QStringLiteral("queue"));
        firstWindow->setProperty("queueOpen", true);

        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"),
                              makeTestMainQml(QStringLiteral("v2_manual"))));

        QSignalSpy reloadedSpy(&reloader, &QmlHotReloader::reloaded);
        QVERIFY(reloader.reloadNow());
        QCOMPARE(reloadedSpy.count(), 1);
        QCOMPARE(reloader.reloadCount(), 1);

        QWindow *secondWindow = reloader.mainWindow();
        QVERIFY(secondWindow != nullptr);
        QVERIFY(secondWindow != firstWindow);
        QCOMPARE(secondWindow->property("bannerText").toString(), QStringLiteral("v2_manual"));
        QCOMPARE(secondWindow->property("currentPlaylist").toInt(), 7);
        QCOMPARE(secondWindow->property("viewMode").toString(), QStringLiteral("queue"));
        QCOMPARE(secondWindow->property("queueOpen").toBool(), true);
        QCOMPARE(secondWindow->property("appearanceStartupPending").toBool(), false);
        QCOMPARE(secondWindow->size(), QSize(720, 540));

        // Verify file-watcher auto-reload on disk change.
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"),
                              makeTestMainQml(QStringLiteral("v3_watched_auto"))));
        QTRY_COMPARE_WITH_TIMEOUT(reloader.reloadCount(), 2, 3000);
        QWindow *thirdWindow = reloader.mainWindow();
        QVERIFY(thirdWindow != nullptr);
        QVERIFY(thirdWindow != secondWindow);
        QCOMPARE(thirdWindow->property("bannerText").toString(), QStringLiteral("v3_watched_auto"));
        QCOMPARE(thirdWindow->property("viewMode").toString(), QStringLiteral("queue"));
        QCOMPARE(thirdWindow->property("queueOpen").toBool(), true);
    }

    void syntaxErrorPreservesExistingWindowAndRecovers() {
        prepareFixture(QStringLiteral("v1_valid"));

        QmlHotReloader reloader;
        reloader.setDevDirectory(m_devDir);
        QVERIFY(reloader.start());

        QPointer<QWindow> originalWindow = reloader.mainWindow();
        QVERIFY(originalWindow != nullptr);

        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"),
                              "import QtQuick\nApplicationWindow { this is invalid syntax }\n"));

        QSignalSpy failedSpy(&reloader, &QmlHotReloader::reloadFailed);
        QVERIFY(!reloader.reloadNow());
        QCOMPARE(failedSpy.count(), 1);
        QVERIFY(!reloader.lastError().isEmpty());
        QCOMPARE(reloader.mainWindow(), originalWindow.data());
        QCOMPARE(reloader.reloadCount(), 0);
        QCOMPARE(originalWindow->property("bannerText").toString(), QStringLiteral("v1_valid"));

        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"),
                              makeTestMainQml(QStringLiteral("v3_recovered"))));
        QVERIFY(reloader.reloadNow());
        QVERIFY(reloader.lastError().isEmpty());
        QCOMPARE(reloader.reloadCount(), 1);
        QVERIFY(reloader.mainWindow() != nullptr);
        QCOMPARE(reloader.mainWindow()->property("bannerText").toString(), QStringLiteral("v3_recovered"));
    }

    void i18nOnlyEditReloadsWithoutRebuildingEngine() {
        prepareFixture(QStringLiteral("v1"));

        I18n i18n;
        i18n.setCatalogDirectory(m_devDir + QStringLiteral("/i18n"));
        QCOMPARE(i18n.text(QStringLiteral("greeting")), QStringLiteral("Hello"));

        QmlHotReloader reloader;
        reloader.setDevDirectory(m_devDir);
        reloader.setI18n(&i18n);
        reloader.setMainEngineConfigurer([&i18n](QQmlApplicationEngine &engine) {
            engine.rootContext()->setContextProperty(QStringLiteral("i18n"), &i18n);
        });
        QVERIFY(reloader.start());

        QQmlApplicationEngine *initialEngine = reloader.mainEngine();
        QVERIFY(initialEngine != nullptr);

        QSignalSpy langSpy(&i18n, &I18n::languageChanged);
        QVERIFY(atomicWriteTextFile(m_devDir + QStringLiteral("/i18n/en.json"),
                                    "{\"greeting\": \"Hello Updated\"}\n"));

        QTRY_COMPARE_WITH_TIMEOUT(i18n.text(QStringLiteral("greeting")),
                                  QStringLiteral("Hello Updated"), 3000);
        QVERIFY(langSpy.count() >= 1);
        QCOMPARE(reloader.mainEngine(), initialEngine);
        QCOMPARE(reloader.reloadCount(), 0);

        // Malformed JSON must preserve previous valid catalog.
        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/i18n/en.json"), "{ invalid json"));
        QVERIFY(!i18n.reloadCatalogs());
        QCOMPARE(i18n.text(QStringLiteral("greeting")), QStringLiteral("Hello Updated"));
    }

    void controllerReattachmentAcrossReload() {
        prepareFixture(QStringLiteral("v1"));
        // Copy real window QML dependencies or use minimal window QML for PlaybackWindowController test.
        QVERIFY(writeTextFile(
            m_devDir + QStringLiteral("/qml/windows/MiniPlayerWindow.qml"),
            "import QtQuick\nWindow { property var manager; property var app; property var translator; property var transport; width: 380; height: 150 }\n"));
        QVERIFY(writeTextFile(
            m_devDir + QStringLiteral("/qml/windows/DesktopLyricsWindow.qml"),
            "import QtQuick\nWindow { property var manager; property var app; property var translator; property var transport; width: 600; height: 120 }\n"));

        IpcClient client;
        I18n i18n;
        AppControllers controllers(client);
        SystemMediaBridge mediaBridge(client, *controllers.playback, controllers.lyrics);
        SystemTrayController tray(mediaBridge, i18n, nullptr, [] { return false; });
        PlaybackWindowController playbackWindows(nullptr, QStringLiteral("xcb"));
        WallpaperManager wallpaper;
        tray.setPlaybackWindows(&playbackWindows);

        QmlHotReloader reloader;
        reloader.setDevDirectory(m_devDir);
        reloader.setI18n(&i18n);
        reloader.setDesktopIntegration(&tray);
        reloader.setPlaybackWindows(&playbackWindows);
        reloader.setWallpaperManager(&wallpaper);
        playbackWindows.setQmlBaseUrl(reloader.qmlBaseUrl());
        wallpaper.setQmlBaseUrl(reloader.qmlBaseUrl());
        reloader.setMainEngineConfigurer([&](QQmlApplicationEngine &engine) {
            engine.rootContext()->setContextProperty(QStringLiteral("ipcClient"), &client);
            engine.rootContext()->setContextProperty(QStringLiteral("i18n"), &i18n);
            engine.rootContext()->setContextProperty(QStringLiteral("controllers"), &controllers);
            engine.rootContext()->setContextProperty(QStringLiteral("playbackWindows"), &playbackWindows);
        });
        QVERIFY(reloader.start());

        playbackWindows.initialize(reloader.mainEngine(), reloader.mainWindow());
        tray.attachWindow(reloader.mainWindow());
        wallpaper.initialize(reloader.mainEngine(), &client);

        playbackWindows.setMiniMode(true);
        QVERIFY(playbackWindows.miniMode());

        QVERIFY(writeTextFile(m_devDir + QStringLiteral("/qml/Main.qml"),
                              makeTestMainQml(QStringLiteral("v2_reattached"))));
        QVERIFY(reloader.reloadNow());
        QVERIFY(reloader.mainWindow() != nullptr);
        QCOMPARE(reloader.mainWindow()->property("bannerText").toString(),
                 QStringLiteral("v2_reattached"));
        QVERIFY(playbackWindows.miniMode());
        QVERIFY(playbackWindows.findChild<QWindow *>() != nullptr);

        reloader.stopWatching();
        wallpaper.shutdown();
        playbackWindows.shutdown();
        tray.shutdown();
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QQuickWindow::setDefaultAlphaBuffer(true);
    QmlHotReloadTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "qml_hot_reload_test.moc"
