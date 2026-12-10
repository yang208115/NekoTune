#pragma once
#include "controllers/ai_controller.h"
#include "controllers/audio_output_controller.h"
#include "controllers/extensions_controller.h"
#include "controllers/history_controller.h"
#include "controllers/library_controller.h"
#include "controllers/library_storage_controller.h"
#include "controllers/lyrics_controller.h"
#include "controllers/navidrome_controller.h"
#include "controllers/playback_controller.h"
#include "controllers/playlist_controller.h"
#include "controllers/queue_controller.h"
#include "controllers/settings_controller.h"
#include "controllers/tag_controller.h"
#include "controllers/theme_controller.h"
/// Owns stable feature controller objects for the QML engine lifetime.
/// Each feature subscribes only to relevant events and response fields.
/// This separates frequent playback updates from library selection state.
/// Constant object properties let pages bind once to feature identities.
/// Reconnection supplies fresh backend state through the shared transport.
/// Database location is descriptive backend state rather than a local handle.
class AppControllers final : public QObject {
    Q_OBJECT
    Q_PROPERTY(PlaybackController *playback MEMBER playback CONSTANT)
    Q_PROPERTY(AudioOutputController *audioOutput MEMBER audioOutput CONSTANT)
    Q_PROPERTY(QueueController *queue MEMBER queue CONSTANT)
    Q_PROPERTY(PlaylistController *playlists MEMBER playlists CONSTANT)
    Q_PROPERTY(LibraryController *library MEMBER library CONSTANT)
    Q_PROPERTY(LibraryStorageController *storage MEMBER storage CONSTANT)
    Q_PROPERTY(HistoryController *history MEMBER history CONSTANT)
    Q_PROPERTY(TagController *tags MEMBER tags CONSTANT)
    Q_PROPERTY(LyricsController *lyrics MEMBER lyrics CONSTANT)
    Q_PROPERTY(SettingsController *settings MEMBER settings CONSTANT)
    Q_PROPERTY(AiController *ai MEMBER ai CONSTANT)
    Q_PROPERTY(ExtensionsController *extensions MEMBER extensions CONSTANT)
    Q_PROPERTY(ThemeController *theme MEMBER theme CONSTANT)
    Q_PROPERTY(NavidromeController *navidrome MEMBER navidrome CONSTANT)
    Q_PROPERTY(QString databasePath READ databasePath NOTIFY databasePathChanged)
  public:
    explicit AppControllers(IpcClient &client);
    QString databasePath() const { return m_databasePath; }
    PlaybackController *playback;
    AudioOutputController *audioOutput;
    QueueController *queue;
    PlaylistController *playlists;
    LibraryController *library;
    LibraryStorageController *storage;
    HistoryController *history;
    TagController *tags;
    LyricsController *lyrics;
    SettingsController *settings;
    AiController *ai;
    ExtensionsController *extensions;
    ThemeController *theme;
    NavidromeController *navidrome;
  signals:
    void databasePathChanged();

  private:
    QString m_databasePath;
};
