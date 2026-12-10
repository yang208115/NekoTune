#include "wallpaper/flying_lyrics_controller.h"
#include "wallpaper/wallpaper_manager.h"

#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

constexpr double kPi = 3.14159265358979323846;

QString extractSongIdentity(const QVariantMap &song) {
    const QString resourceKey = song.value(QStringLiteral("resource_key")).toString().trimmed();
    if (!resourceKey.isEmpty())
        return resourceKey;
    return song.value(QStringLiteral("song_hash")).toString().trimmed();
}

QString extractLineText(const QVariantMap &lineMap) {
    const QString text = lineMap.value(QStringLiteral("text")).toString().trimmed();
    if (!text.isEmpty())
        return text;
    const QVariantList words = lineMap.value(QStringLiteral("words")).toList();
    if (words.isEmpty())
        return {};
    QString combined;
    for (const QVariant &wordVar : words)
        combined += wordVar.toMap().value(QStringLiteral("text")).toString();
    return combined.trimmed();
}

QVariantList extractLineWords(const QVariantMap &lineMap, qint64 fallbackTimeMs) {
    const QVariantList rawWords = lineMap.value(QStringLiteral("words")).toList();
    if (rawWords.isEmpty())
        return {};
    QVariantList normalized;
    normalized.reserve(rawWords.size());
    for (const QVariant &wordVar : rawWords) {
        const QVariantMap wordMap = wordVar.toMap();
        const QString text = wordMap.value(QStringLiteral("text")).toString();
        if (text.isEmpty())
            continue;
        const QVariant timeVar = wordMap.value(QStringLiteral("time_ms"));
        const double rawTime = timeVar.isValid() ? timeVar.toDouble() : static_cast<double>(fallbackTimeMs);
        const qint64 wordTimeMs =
            std::isfinite(rawTime) ? static_cast<qint64>(std::llround(rawTime)) : fallbackTimeMs;
        const double rawDuration = wordMap.value(QStringLiteral("duration_ms")).toDouble();
        const qint64 durationMs =
            std::isfinite(rawDuration) ? std::max<qint64>(0, static_cast<qint64>(std::llround(rawDuration))) : 0;
        normalized.append(QVariantMap{
            {QStringLiteral("text"), text},
            {QStringLiteral("time_ms"), wordTimeMs},
            {QStringLiteral("duration_ms"), durationMs},
        });
    }
    return normalized;
}

QStringList tokenizeLineForWordReveal(const QString &text) {
    QStringList tokens;
    const int n = text.size();
    int i = 0;
    auto isAsciiWordChar = [](QChar ch) {
        return (ch >= QLatin1Char('a') && ch <= QLatin1Char('z')) ||
               (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z')) ||
               (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
               ch == QLatin1Char('\'') || ch == QLatin1Char('-');
    };
    while (i < n) {
        const QChar ch = text.at(i);
        if (ch.isSpace()) {
            if (!tokens.isEmpty())
                tokens.back() += ch;
            ++i;
            continue;
        }
        int end = i;
        if (isAsciiWordChar(ch)) {
            while (end < n && isAsciiWordChar(text.at(end)))
                ++end;
        } else if (ch.isHighSurrogate() && i + 1 < n && text.at(i + 1).isLowSurrogate()) {
            end = i + 2;
        } else {
            end = i + 1;
        }
        while (end < n && text.at(end) == QLatin1Char(' '))
            ++end;
        tokens.append(text.mid(i, end - i));
        i = end;
    }
    return tokens;
}

QString firstNonEmptyLine(const QString &plainText) {
    const QStringList parts = plainText.split(QLatin1Char('\n'));
    for (const QString &part : parts) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty())
            return trimmed;
    }
    return {};
}

QString phaseToString(FlyingLyricListModel::Phase phase) {
    switch (phase) {
    case FlyingLyricListModel::Phase::Entering:
        return QStringLiteral("entering");
    case FlyingLyricListModel::Phase::Active:
        return QStringLiteral("active");
    case FlyingLyricListModel::Phase::Drifting:
        return QStringLiteral("drifting");
    }
    return QStringLiteral("drifting");
}

} // namespace

FlyingLyricListModel::FlyingLyricListModel(QObject *parent) : QAbstractListModel(parent) {}

int FlyingLyricListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_items.size());
}

QVariant FlyingLyricListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(m_items.size()))
        return {};
    const Item &item = m_items[static_cast<size_t>(index.row())];
    switch (role) {
    case IdRole:
        return item.id;
    case TextRole:
        return item.text;
    case SecondaryTextRole:
        return item.secondaryText;
    case WordsRole:
        return item.words;
    case HasWordsRole:
        return !item.words.isEmpty();
    case TimeMsRole:
        return item.timeMs;
    case DurationMsRole:
        return item.durationMs;
    case XRole:
        return item.x;
    case YRole:
        return item.y;
    case OpacityRole:
        return item.opacity;
    case ScaleRole:
        return item.scale;
    case RotationRole:
        return item.rotation;
    case IsActiveRole:
        return item.phase != Phase::Drifting;
    case StateRole:
        return phaseToString(item.phase);
    default:
        return {};
    }
}

QHash<int, QByteArray> FlyingLyricListModel::roleNames() const {
    return {
        {IdRole, "lyricId"},
        {TextRole, "text"},
        {SecondaryTextRole, "secondaryText"},
        {WordsRole, "words"},
        {HasWordsRole, "hasWords"},
        {TimeMsRole, "timeMs"},
        {DurationMsRole, "durationMs"},
        {XRole, "posX"},
        {YRole, "posY"},
        {OpacityRole, "itemOpacity"},
        {ScaleRole, "itemScale"},
        {RotationRole, "itemRotation"},
        {IsActiveRole, "isActive"},
        {StateRole, "phase"},
    };
}

void FlyingLyricListModel::appendItem(Item item) {
    const int row = static_cast<int>(m_items.size());
    beginInsertRows(QModelIndex(), row, row);
    m_items.push_back(std::move(item));
    endInsertRows();
}

void FlyingLyricListModel::removeItemAt(int row) {
    if (row < 0 || row >= static_cast<int>(m_items.size()))
        return;
    beginRemoveRows(QModelIndex(), row, row);
    m_items.erase(m_items.begin() + row);
    endRemoveRows();
}

void FlyingLyricListModel::clearAll() {
    if (m_items.empty())
        return;
    beginResetModel();
    m_items.clear();
    endResetModel();
}

void FlyingLyricListModel::notifyAllGeometryChanged() {
    if (m_items.empty())
        return;
    const QModelIndex first = index(0);
    const QModelIndex last = index(static_cast<int>(m_items.size()) - 1);
    emit dataChanged(first, last,
                     {XRole, YRole, OpacityRole, ScaleRole, RotationRole, IsActiveRole, StateRole});
}

void FlyingLyricListModel::notifyRowStateChanged(int row) {
    if (row < 0 || row >= static_cast<int>(m_items.size()))
        return;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {IsActiveRole, StateRole, OpacityRole, ScaleRole, RotationRole});
}

AmbientParticleListModel::AmbientParticleListModel(QObject *parent) : QAbstractListModel(parent) {}

int AmbientParticleListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_particles.size());
}

QVariant AmbientParticleListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(m_particles.size()))
        return {};
    const Particle &p = m_particles[static_cast<size_t>(index.row())];
    switch (role) {
    case XRole:
        return p.x;
    case YRole:
        return p.y;
    case SizeRole:
        return p.size;
    case OpacityRole:
        return p.opacity;
    case TintMixRole:
        return p.tintMix;
    default:
        return {};
    }
}

QHash<int, QByteArray> AmbientParticleListModel::roleNames() const {
    return {
        {XRole, "posX"},
        {YRole, "posY"},
        {SizeRole, "particleSize"},
        {OpacityRole, "particleOpacity"},
        {TintMixRole, "tintMix"},
    };
}

void AmbientParticleListModel::setParticles(std::vector<Particle> particles) {
    beginResetModel();
    m_particles = std::move(particles);
    endResetModel();
}

void AmbientParticleListModel::notifyAllUpdated() {
    if (m_particles.empty())
        return;
    const QModelIndex first = index(0);
    const QModelIndex last = index(static_cast<int>(m_particles.size()) - 1);
    emit dataChanged(first, last, {XRole, YRole, SizeRole, OpacityRole});
}

FlyingLyricsController::FlyingLyricsController(QObject *parent)
    : QObject(parent), m_lyricsModel(this), m_particlesModel(this), m_rng(0x4E656B6Fu) {
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &FlyingLyricsController::onTick);
    initParticles();
}

FlyingLyricsController::~FlyingLyricsController() {
    m_timer.stop();
}

void FlyingLyricsController::seedRandom(uint32_t seed) {
    m_rng.seed(seed);
}

void FlyingLyricsController::bindContext(WallpaperContext *context) {
    if (m_context == context)
        return;
    if (m_context)
        m_context->disconnect(this);
    m_context = context;
    if (!m_context)
        return;

    connect(m_context, &WallpaperContext::songChanged, this, [this] {
        if (m_context)
            setSong(m_context->song());
    });
    connect(m_context, &WallpaperContext::lyricsChanged, this, [this] {
        if (m_context)
            setLyrics(m_context->lyrics());
    });
    connect(m_context, &WallpaperContext::positionChanged, this, [this] {
        if (m_context)
            setPosition(m_context->position());
    });
    connect(m_context, &WallpaperContext::playbackRateChanged, this, [this] {
        if (m_context)
            setPlaybackRate(m_context->playbackRate());
    });
    connect(m_context, &WallpaperContext::playbackStateChanged, this, [this] {
        if (!m_context)
            return;
        setUpdating(m_context->updating());
        setPlaying(m_context->playing());
    });
    connect(m_context, &WallpaperContext::preferencesChanged, this, [this] {
        if (m_context)
            setPreferences(m_context->preferences());
    });

    syncFromContext();
}

void FlyingLyricsController::syncFromContext() {
    if (!m_context)
        return;
    setPreferences(m_context->preferences());
    setSong(m_context->song());
    setLyrics(m_context->lyrics());
    setPlaybackRate(m_context->playbackRate());
    setPosition(m_context->position());
    setUpdating(m_context->updating());
    setPlaying(m_context->playing());
}

void FlyingLyricsController::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    if (!m_active) {
        clearLyricsVisuals();
        m_activeIndex = -1;
        emit activeIndexChanged();
    } else {
        syncFromContext();
        updateParticlePositions(0.0, false);
        updateShownPosition(m_reducedMotion ? m_anchorPositionMs : interpolatedPositionMs());
        updateActiveLine(interpolatedPositionMs());
    }
    updateTimerState();
    emit activeChanged();
}

void FlyingLyricsController::setReducedMotion(bool reducedMotion) {
    if (m_reducedMotion == reducedMotion)
        return;
    m_reducedMotion = reducedMotion;
    if (m_reducedMotion) {
        m_trackTransition = 1.0;
        emit transitionChanged();
        auto &items = m_lyricsModel.items();
        for (int i = static_cast<int>(items.size()) - 1; i >= 0; --i) {
            if (items[static_cast<size_t>(i)].phase == FlyingLyricListModel::Phase::Drifting) {
                m_lyricsModel.removeItemAt(i);
            } else {
                auto &item = items[static_cast<size_t>(i)];
                item.phase = FlyingLyricListModel::Phase::Active;
                item.x = item.targetX;
                item.y = item.targetY;
                item.opacity = 1.0;
                item.scale = 1.0;
                item.rotation = 0.0;
            }
        }
        m_lyricsModel.notifyAllGeometryChanged();
        emit metricsChanged();
        updateShownPosition(m_anchorPositionMs);
    }
    updateParticlePositions(0.0, false);
    updateTimerState();
    emit stateChanged();
}

void FlyingLyricsController::setViewportWidth(double width) {
    const double safe = std::max(1.0, width);
    if (std::abs(m_viewportWidth - safe) < 0.5)
        return;
    const double ratio = safe / std::max(1.0, m_viewportWidth);
    m_viewportWidth = safe;
    for (auto &item : m_lyricsModel.items()) {
        item.x *= ratio;
        item.startX *= ratio;
        item.targetX *= ratio;
    }
    m_lyricsModel.notifyAllGeometryChanged();
    updateParticlePositions(0.0, false);
    emit viewportChanged();
}

void FlyingLyricsController::setViewportHeight(double height) {
    const double safe = std::max(1.0, height);
    if (std::abs(m_viewportHeight - safe) < 0.5)
        return;
    const double ratio = safe / std::max(1.0, m_viewportHeight);
    m_viewportHeight = safe;
    for (auto &item : m_lyricsModel.items()) {
        item.y *= ratio;
        item.startY *= ratio;
        item.targetY *= ratio;
    }
    m_lyricsModel.notifyAllGeometryChanged();
    updateParticlePositions(0.0, false);
    emit viewportChanged();
}

void FlyingLyricsController::setSong(const QVariantMap &song) {
    const QString nextId = extractSongIdentity(song);
    if (nextId == m_songIdentity)
        return;

    const bool hadPreviousSong = !m_songIdentity.isEmpty();
    m_songIdentity = nextId;
    m_lyricsTrackId.clear();
    m_lyricsState.clear();
    m_unsyncedPreview.clear();
    m_lastRawLines.clear();
    m_mergedLines.clear();
    m_activeIndex = -1;
    m_anchorPositionMs = 0.0;
    m_virtualElapsedMs = 0.0;
    m_hasPositionClock = false;

    clearLyricsVisuals();
    updateShownPosition(0.0);
    m_trackTransition =
        (!m_active || !hadPreviousSong || m_reducedMotion || m_intensity <= 0.0 || nextId.isEmpty())
            ? 1.0
            : 0.65;

    emit trackChanged();
    emit lyricsDataChanged();
    emit activeIndexChanged();
    emit transitionChanged();
    updateTimerState();
}

void FlyingLyricsController::setLyrics(const QVariantMap &lyrics) {
    const QString trackId = lyrics.value(QStringLiteral("track_id")).toString().trimmed();
    if (m_songIdentity.isEmpty() || trackId != m_songIdentity) {
        if (!m_mergedLines.empty() || !m_unsyncedPreview.isEmpty() || !m_lyricsState.isEmpty()) {
            m_lyricsTrackId.clear();
            m_lyricsState.clear();
            m_unsyncedPreview.clear();
            m_lastRawLines.clear();
            m_mergedLines.clear();
            m_activeIndex = -1;
            clearLyricsVisuals();
            emit lyricsDataChanged();
            emit activeIndexChanged();
            updateTimerState();
        }
        return;
    }

    const QString nextState = lyrics.value(QStringLiteral("state")).toString();
    const QVariantMap document = lyrics.value(QStringLiteral("document")).toMap();
    const QVariantList rawLines = document.value(QStringLiteral("lines")).toList();
    const QString nextUnsynced = firstNonEmptyLine(document.value(QStringLiteral("plain_text")).toString());

    const bool sameTrackAndLines = (m_lyricsTrackId == trackId && m_lastRawLines == rawLines);
    const bool metadataChanged = (m_lyricsState != nextState || m_unsyncedPreview != nextUnsynced);

    m_lyricsTrackId = trackId;
    m_lyricsState = nextState;
    m_unsyncedPreview = nextUnsynced;

    if (!sameTrackAndLines) {
        m_lastRawLines = rawLines;
        m_mergedLines = mergeLyricLines(rawLines);
        m_activeIndex = -1;
        clearLyricsVisuals();
        emit lyricsDataChanged();
        emit activeIndexChanged();
        if (m_active)
            updateActiveLine(interpolatedPositionMs());
    } else if (metadataChanged) {
        emit lyricsDataChanged();
    }
    updateTimerState();
}

void FlyingLyricsController::setPosition(double positionMs) {
    m_anchorPositionMs = std::max(0.0, positionMs);
    m_virtualElapsedMs = 0.0;
    if (m_playing && m_updating) {
        m_positionClock.restart();
        m_hasPositionClock = true;
    } else {
        m_hasPositionClock = false;
    }
    if (m_active)
        updateActiveLine(m_anchorPositionMs);
    updateShownPosition(m_anchorPositionMs);
    updateTimerState();
}

void FlyingLyricsController::setPlaybackRate(double rate) {
    const double clamped = std::isfinite(rate) && rate > 0.0 ? rate : 1.0;
    if (std::abs(m_playbackRate - clamped) < 1e-6)
        return;
    if (m_playing && m_updating) {
        m_anchorPositionMs = interpolatedPositionMs();
        m_virtualElapsedMs = 0.0;
        m_positionClock.restart();
        m_hasPositionClock = true;
    }
    m_playbackRate = clamped;
    emit stateChanged();
}

void FlyingLyricsController::setPlaying(bool playing) {
    if (m_playing == playing)
        return;
    if (m_playing && !playing) {
        // Freeze interpolated position at the exact pause moment.
        m_anchorPositionMs = interpolatedPositionMs();
        m_virtualElapsedMs = 0.0;
        m_hasPositionClock = false;
        updateShownPosition(m_anchorPositionMs);
    }
    m_playing = playing;
    if (m_playing && m_updating) {
        m_positionClock.restart();
        m_hasPositionClock = true;
    }
    updateTimerState();
    emit stateChanged();
}

void FlyingLyricsController::setUpdating(bool updating) {
    if (m_updating == updating)
        return;
    if (m_updating && !updating) {
        m_anchorPositionMs = interpolatedPositionMs();
        m_virtualElapsedMs = 0.0;
        m_hasPositionClock = false;
        updateShownPosition(m_anchorPositionMs);
    }
    m_updating = updating;
    if (m_playing && m_updating) {
        m_positionClock.restart();
        m_hasPositionClock = true;
    }
    updateTimerState();
    emit stateChanged();
}

void FlyingLyricsController::setPreferences(const QVariantMap &preferences) {
    const int hz = preferences.value(QStringLiteral("updateHz"), 30).toInt() == 60 ? 60 : 30;
    const double rawIntensity = preferences.value(QStringLiteral("intensity"), 0.35).toDouble();
    const double intensity = std::isfinite(rawIntensity) ? std::clamp(rawIntensity, 0.0, 1.0) : 0.35;
    const bool lyricsEnabled = preferences.value(QStringLiteral("lyrics"), true).toBool();

    const bool changedAny = (hz != m_updateHz) || (std::abs(intensity - m_intensity) > 1e-6) ||
                            (lyricsEnabled != m_lyricsEnabled);
    m_updateHz = hz;
    m_intensity = intensity;
    m_lyricsEnabled = lyricsEnabled;

    if (m_timer.interval() != updateIntervalMs())
        m_timer.setInterval(updateIntervalMs());

    if (!m_lyricsEnabled) {
        clearLyricsVisuals();
        if (m_activeIndex != -1) {
            m_activeIndex = -1;
            emit activeIndexChanged();
        }
    } else if (m_active && m_lyricsModel.rowCount() == 0 && !m_mergedLines.empty()) {
        updateActiveLine(interpolatedPositionMs());
    }

    if (m_intensity <= 0.0) {
        m_trackTransition = 1.0;
        emit transitionChanged();
        auto &items = m_lyricsModel.items();
        for (int i = static_cast<int>(items.size()) - 1; i >= 0; --i) {
            if (items[static_cast<size_t>(i)].phase == FlyingLyricListModel::Phase::Drifting) {
                m_lyricsModel.removeItemAt(i);
            } else {
                auto &item = items[static_cast<size_t>(i)];
                item.phase = FlyingLyricListModel::Phase::Active;
                item.x = item.targetX;
                item.y = item.targetY;
                item.opacity = 1.0;
                item.scale = 1.0;
                item.rotation = 0.0;
            }
        }
        m_lyricsModel.notifyAllGeometryChanged();
        emit metricsChanged();
        updateShownPosition(m_anchorPositionMs);
    }

    updateParticlePositions(0.0, false);
    updateTimerState();
    if (changedAny)
        emit stateChanged();
}

std::vector<MergedLyricLine> FlyingLyricsController::mergeLyricLines(const QVariantList &rawLines) {
    struct IndexedEntry {
        qint64 timeMs = 0;
        qint64 durationMs = 0;
        QString text;
        QVariantList words;
    };

    std::vector<IndexedEntry> parsed;
    parsed.reserve(static_cast<size_t>(rawLines.size()));
    for (const QVariant &entryVar : rawLines) {
        const QVariantMap map = entryVar.toMap();
        const QString text = extractLineText(map);
        if (text.isEmpty())
            continue;
        const double rawTime = map.value(QStringLiteral("time_ms")).toDouble();
        const qint64 timeMs = std::isfinite(rawTime) ? static_cast<qint64>(std::llround(rawTime)) : 0;
        const double rawDuration = map.value(QStringLiteral("duration_ms")).toDouble();
        const qint64 durationMs =
            std::isfinite(rawDuration) ? std::max<qint64>(0, static_cast<qint64>(std::llround(rawDuration))) : 0;
        QVariantList words = extractLineWords(map, timeMs);
        parsed.push_back(IndexedEntry{timeMs, durationMs, text, std::move(words)});
    }

    std::stable_sort(parsed.begin(), parsed.end(),
                     [](const IndexedEntry &a, const IndexedEntry &b) { return a.timeMs < b.timeMs; });

    std::vector<MergedLyricLine> merged;
    merged.reserve(parsed.size());
    for (const auto &entry : parsed) {
        if (!merged.empty() &&
            std::llabs(entry.timeMs - merged.back().timeMs) <= kBilingualMergeToleranceMs) {
            auto &back = merged.back();
            if (back.words.isEmpty() && !entry.words.isEmpty()) {
                if (entry.text != back.primaryText) {
                    if (back.secondaryText.isEmpty()) {
                        back.secondaryText = back.primaryText;
                    } else if (!back.secondaryText.split(QLatin1Char('\n')).contains(back.primaryText)) {
                        back.secondaryText = back.primaryText + QLatin1Char('\n') + back.secondaryText;
                    }
                    back.primaryText = entry.text;
                }
                back.words = entry.words;
                back.durationMs = entry.durationMs;
                continue;
            }
            if (entry.text == back.primaryText)
                continue;
            if (back.secondaryText.isEmpty()) {
                back.secondaryText = entry.text;
            } else if (!back.secondaryText.split(QLatin1Char('\n')).contains(entry.text)) {
                back.secondaryText += QLatin1Char('\n') + entry.text;
            }
        } else {
            merged.push_back(MergedLyricLine{entry.timeMs, entry.durationMs, entry.text, {}, entry.words});
        }
    }
    return merged;
}

QVariantMap FlyingLyricsController::mergedLineAt(int index) const {
    if (index < 0 || index >= static_cast<int>(m_mergedLines.size()))
        return {};
    const auto &line = m_mergedLines[static_cast<size_t>(index)];
    return {
        {QStringLiteral("time_ms"), line.timeMs},
        {QStringLiteral("duration_ms"), line.durationMs},
        {QStringLiteral("text"), line.primaryText},
        {QStringLiteral("secondary_text"), line.secondaryText},
        {QStringLiteral("words"), line.words},
    };
}

QString FlyingLyricsController::nextLineText() const {
    const int nextIndex = m_activeIndex + 1;
    if (nextIndex < 0 || nextIndex >= static_cast<int>(m_mergedLines.size()))
        return {};
    return m_mergedLines[static_cast<size_t>(nextIndex)].primaryText;
}

int FlyingLyricsController::driftingCount() const {
    int count = 0;
    for (const auto &item : m_lyricsModel.items()) {
        if (item.phase == FlyingLyricListModel::Phase::Drifting)
            ++count;
    }
    return count;
}

bool FlyingLyricsController::hasDriftingLyrics() const {
    for (const auto &item : m_lyricsModel.items()) {
        if (item.phase == FlyingLyricListModel::Phase::Drifting)
            return true;
    }
    return false;
}

bool FlyingLyricsController::hasEnteringLyric() const {
    for (const auto &item : m_lyricsModel.items()) {
        if (item.phase == FlyingLyricListModel::Phase::Entering)
            return true;
    }
    return false;
}

int FlyingLyricsController::findLineIndex(double positionMs) const {
    int low = 0;
    int high = static_cast<int>(m_mergedLines.size());
    while (low < high) {
        const int mid = (low + high) / 2;
        if (static_cast<double>(m_mergedLines[static_cast<size_t>(mid)].timeMs) <= positionMs)
            low = mid + 1;
        else
            high = mid;
    }
    return low - 1;
}

double FlyingLyricsController::interpolatedPositionMs() const {
    if (!m_playing || !m_updating)
        return m_anchorPositionMs;
    const double elapsed = m_hasPositionClock ? static_cast<double>(m_positionClock.elapsed())
                                              : m_virtualElapsedMs;
    return m_anchorPositionMs + std::max(0.0, elapsed) * m_playbackRate;
}

void FlyingLyricsController::updateShownPosition(double positionMs) {
    const double clamped = std::max(0.0, std::isfinite(positionMs) ? positionMs : 0.0);
    if (std::abs(m_shownPositionMs - clamped) < 0.25)
        return;
    m_shownPositionMs = clamped;
    emit shownPositionChanged();
}

QVariantList FlyingLyricsController::buildDisplayWords(int lineIndex) const {
    if (lineIndex < 0 || lineIndex >= static_cast<int>(m_mergedLines.size()))
        return {};
    const auto &line = m_mergedLines[static_cast<size_t>(lineIndex)];
    if (!line.words.isEmpty())
        return line.words;

    const QStringList tokens = tokenizeLineForWordReveal(line.primaryText);
    if (tokens.isEmpty())
        return {};

    const double gapMs = (lineIndex + 1 < static_cast<int>(m_mergedLines.size()))
                             ? static_cast<double>(m_mergedLines[static_cast<size_t>(lineIndex + 1)].timeMs -
                                                   line.timeMs)
                             : 3000.0;
    const int count = tokens.size();
    double spanMs = count * 100.0;
    if (gapMs > 0.0) {
        const double maxSpan = std::max(260.0, gapMs * 0.72);
        const double targetSpan = std::min(maxSpan, count * 130.0);
        spanMs = std::clamp(targetSpan, std::min(maxSpan, 300.0), maxSpan);
    }

    QVariantList result;
    result.reserve(count);
    const qint64 perWordDur = std::max<qint64>(80, static_cast<qint64>(std::llround(spanMs / count)));
    for (int k = 0; k < count; ++k) {
        const qint64 wordTime = line.timeMs + static_cast<qint64>(std::llround(spanMs * k / count));
        result.append(QVariantMap{
            {QStringLiteral("text"), tokens.at(k)},
            {QStringLiteral("time_ms"), wordTime},
            {QStringLiteral("duration_ms"), perWordDur},
        });
    }
    return result;
}

void FlyingLyricsController::updateActiveLine(double positionMs) {
    if (!m_lyricsEnabled || m_mergedLines.empty()) {
        if (m_activeIndex != -1) {
            m_activeIndex = -1;
            clearLyricsVisuals();
            emit activeIndexChanged();
        }
        return;
    }

    const int nextIndex = findLineIndex(positionMs);
    if (nextIndex == m_activeIndex) {
        if (nextIndex >= 0 && m_lyricsModel.rowCount() == 0)
            spawnActiveLyric(nextIndex);
        return;
    }

    m_activeIndex = nextIndex;
    if (nextIndex < 0) {
        convertActiveToDrifting();
    } else {
        convertActiveToDrifting();
        spawnActiveLyric(nextIndex);
    }
    emit activeIndexChanged();
    emit metricsChanged();
}

void FlyingLyricsController::convertActiveToDrifting() {
    auto &items = m_lyricsModel.items();
    const bool instant = m_reducedMotion || m_intensity <= 0.0;
    std::uniform_real_distribution<double> angleDist(0.0, 2.0 * kPi);
    std::uniform_real_distribution<double> speedDist(26.0, 62.0);
    std::uniform_real_distribution<double> spinDist(-7.5, 7.5);
    std::uniform_real_distribution<double> lifeDist(3.6, 5.2);

    for (int i = static_cast<int>(items.size()) - 1; i >= 0; --i) {
        auto &item = items[static_cast<size_t>(i)];
        if (item.phase == FlyingLyricListModel::Phase::Drifting)
            continue;
        if (instant) {
            m_lyricsModel.removeItemAt(i);
            continue;
        }
        item.phase = FlyingLyricListModel::Phase::Drifting;
        item.phaseAge = 0.0;
        item.driftStartOpacity = std::clamp(item.opacity, 0.25, 0.92);
        item.driftStartScale = item.scale;
        const double angle = angleDist(m_rng);
        const double speed = speedDist(m_rng) * (0.45 + 0.55 * m_intensity);
        item.vx = std::cos(angle) * speed;
        item.vy = std::sin(angle) * speed;
        item.angularVelocity = spinDist(m_rng) * (0.4 + 0.6 * m_intensity);
        item.driftDuration = lifeDist(m_rng);
        m_lyricsModel.notifyRowStateChanged(i);
    }
}

void FlyingLyricsController::spawnActiveLyric(int lineIndex) {
    if (lineIndex < 0 || lineIndex >= static_cast<int>(m_mergedLines.size()))
        return;

    // Strictly enforce <= 12 concurrent lyric items on screen.
    while (m_lyricsModel.rowCount() >= kMaxVisibleLyrics) {
        const auto &items = m_lyricsModel.items();
        int victim = 0;
        double oldestAge = -1.0;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            if (items[static_cast<size_t>(i)].phase == FlyingLyricListModel::Phase::Drifting &&
                items[static_cast<size_t>(i)].phaseAge > oldestAge) {
                oldestAge = items[static_cast<size_t>(i)].phaseAge;
                victim = i;
            }
        }
        m_lyricsModel.removeItemAt(victim);
    }

    const auto &line = m_mergedLines[static_cast<size_t>(lineIndex)];
    const double w = std::max(320.0, m_viewportWidth);
    const double h = std::max(240.0, m_viewportHeight);

    const bool animate = !m_reducedMotion && m_intensity > 0.0;
    std::uniform_real_distribution<double> jitterX(-0.08 * w, 0.08 * w);
    std::uniform_real_distribution<double> jitterY(-0.06 * h, 0.06 * h);
    std::uniform_real_distribution<double> edgePos(0.15, 0.85);
    std::uniform_int_distribution<int> edgeSide(0, 3);
    std::uniform_real_distribution<double> rotDist(-5.5, 5.5);
    std::uniform_real_distribution<double> phaseDist(0.0, 2.0 * kPi);

    FlyingLyricListModel::Item item;
    item.id = m_nextItemId++;
    item.lineIndex = lineIndex;
    item.timeMs = line.timeMs;
    item.durationMs = line.durationMs;
    item.text = line.primaryText;
    item.secondaryText = line.secondaryText;
    item.words = buildDisplayWords(lineIndex);

    // Keep the center safe zone comfortably above the bottom track card.
    const double safeCenterX = w * 0.50;
    const double safeCenterY = h * 0.41;
    item.targetX = animate ? std::clamp(safeCenterX + jitterX(m_rng), w * 0.24, w * 0.76) : safeCenterX;
    item.targetY = animate ? std::clamp(safeCenterY + jitterY(m_rng), h * 0.22, h * 0.58) : safeCenterY;

    if (!animate) {
        item.phase = FlyingLyricListModel::Phase::Active;
        item.startX = item.targetX;
        item.startY = item.targetY;
        item.x = item.targetX;
        item.y = item.targetY;
        item.opacity = 1.0;
        item.scale = 1.0;
        item.rotation = 0.0;
    } else {
        item.phase = FlyingLyricListModel::Phase::Entering;
        const int side = edgeSide(m_rng);
        switch (side) {
        case 0: // Left edge
            item.startX = -w * 0.08;
            item.startY = h * edgePos(m_rng) * 0.8;
            break;
        case 1: // Right edge
            item.startX = w * 1.08;
            item.startY = h * edgePos(m_rng) * 0.8;
            break;
        case 2: // Top edge
            item.startX = w * edgePos(m_rng);
            item.startY = -h * 0.08;
            break;
        default: // Bottom edge
            item.startX = w * edgePos(m_rng);
            item.startY = h * 0.92;
            break;
        }
        item.x = item.startX;
        item.y = item.startY;
        item.startRotation = rotDist(m_rng) * (0.4 + 0.6 * m_intensity);
        item.rotation = item.startRotation;
        item.opacity = 0.15;
        item.scale = 0.84;
        item.enterDuration = 0.55;
        item.hoverFreqX = 0.85;
        item.hoverFreqY = 0.68;
        item.hoverPhaseX = phaseDist(m_rng);
        item.hoverPhaseY = phaseDist(m_rng);
    }

    m_lyricsModel.appendItem(std::move(item));
    emit metricsChanged();
}

void FlyingLyricsController::clearLyricsVisuals() {
    if (m_lyricsModel.rowCount() == 0)
        return;
    m_lyricsModel.clearAll();
    emit metricsChanged();
}

void FlyingLyricsController::initParticles() {
    std::mt19937 particleRng(0x50415254u);
    std::uniform_real_distribution<double> unitDist(0.0, 1.0);
    std::uniform_real_distribution<double> sizeDist(20.0, 56.0);
    std::uniform_real_distribution<double> speedDist(0.010, 0.028);
    std::uniform_real_distribution<double> swayDist(0.008, 0.026);
    std::uniform_real_distribution<double> freqDist(0.35, 0.85);
    std::uniform_real_distribution<double> opacityDist(0.14, 0.34);

    std::vector<AmbientParticleListModel::Particle> particles;
    particles.reserve(kParticleCount);
    for (int i = 0; i < kParticleCount; ++i) {
        AmbientParticleListModel::Particle p;
        p.nx = (i + 0.25 + 0.5 * unitDist(particleRng)) / static_cast<double>(kParticleCount);
        p.ny = unitDist(particleRng);
        p.baseSize = sizeDist(particleRng);
        p.speedY = -speedDist(particleRng);
        p.swayAmp = swayDist(particleRng);
        p.swayFreq = freqDist(particleRng);
        p.phase = unitDist(particleRng) * 2.0 * kPi;
        p.baseOpacity = opacityDist(particleRng);
        p.tintMix = (i % 2 == 0) ? 0.0 : 1.0;
        particles.push_back(p);
    }
    m_particlesModel.setParticles(std::move(particles));
    updateParticlePositions(0.0, false);
}

void FlyingLyricsController::updateParticlePositions(double dtSeconds, bool animate) {
    auto &particles = m_particlesModel.particles();
    const double w = std::max(1.0, m_viewportWidth);
    const double h = std::max(1.0, m_viewportHeight);
    const bool motion = animate && !m_reducedMotion && m_intensity > 0.0;
    const double intensityScale = std::clamp(m_intensity, 0.0, 1.0);

    if (motion)
        m_particleAge += dtSeconds;

    for (auto &p : particles) {
        if (motion) {
            p.ny += p.speedY * dtSeconds * (0.45 + 0.55 * intensityScale);
            if (p.ny < -0.08)
                p.ny += 1.16;
        }
        const double sway = motion
                                ? std::sin(m_particleAge * p.swayFreq + p.phase) * p.swayAmp *
                                      (0.4 + 0.6 * intensityScale)
                                : 0.0;
        const double pulse = motion ? (0.68 + 0.32 * std::sin(m_particleAge * 0.85 + p.phase)) : 0.75;
        p.x = (p.nx + sway) * w;
        p.y = p.ny * h;
        p.size = p.baseSize * (0.85 + 0.25 * intensityScale);
        p.opacity = (m_intensity <= 0.0) ? 0.0 : p.baseOpacity * pulse * std::clamp(0.45 + intensityScale * 0.75, 0.0, 1.0);
    }
    m_particlesModel.notifyAllUpdated();
}

void FlyingLyricsController::onTick() {
    double dt = updateIntervalMs() / 1000.0;
    if (m_hasFrameAnchor) {
        dt = std::clamp(m_frameClock.restart() / 1000.0, 0.001, 0.1);
    } else {
        m_frameClock.restart();
        m_hasFrameAnchor = true;
    }
    advanceSimulation(dt, false);
}

void FlyingLyricsController::stepForTesting(double dtSeconds) {
    const double dt = std::clamp(dtSeconds, 0.001, 0.5);
    advanceSimulation(dt, true);
}

void FlyingLyricsController::advanceSimulation(double dtSeconds, bool advancePlaybackClock) {
    if (!m_active || !m_updating) {
        updateTimerState();
        return;
    }

    if (advancePlaybackClock && m_playing) {
        m_hasPositionClock = false;
        m_virtualElapsedMs += dtSeconds * 1000.0;
    }

    if (m_playing && m_lyricsEnabled && !m_mergedLines.empty())
        updateActiveLine(interpolatedPositionMs());

    if (m_playing && m_updating) {
        updateShownPosition(m_reducedMotion ? m_anchorPositionMs : interpolatedPositionMs());
    } else {
        updateShownPosition(m_anchorPositionMs);
    }

    // Advance track-switch fade-in transition.
    if (m_trackTransition < 1.0) {
        if (m_reducedMotion || m_intensity <= 0.0) {
            m_trackTransition = 1.0;
        } else {
            m_trackTransition = std::min(1.0, m_trackTransition + dtSeconds / 0.35);
        }
        emit transitionChanged();
    }

    // Advance flying / hovering / drifting lyrics.
    auto &items = m_lyricsModel.items();
    bool removedAny = false;
    const bool allowMotion = !m_reducedMotion && m_intensity > 0.0;

    for (int i = static_cast<int>(items.size()) - 1; i >= 0; --i) {
        auto &item = items[static_cast<size_t>(i)];
        item.phaseAge += dtSeconds;

        if (item.phase == FlyingLyricListModel::Phase::Entering) {
            const double t = allowMotion ? std::clamp(item.phaseAge / std::max(0.05, item.enterDuration), 0.0, 1.0) : 1.0;
            const double inv = 1.0 - t;
            const double ease = 1.0 - inv * inv * inv;
            item.x = item.startX + (item.targetX - item.startX) * ease;
            item.y = item.startY + (item.targetY - item.startY) * ease;
            item.opacity = std::clamp(0.15 + t / 0.50, 0.15, 1.0);
            item.scale = 0.84 + 0.16 * ease;
            item.rotation = item.startRotation * (1.0 - ease);
            if (t >= 1.0) {
                item.phase = FlyingLyricListModel::Phase::Active;
                item.phaseAge = 0.0;
                item.x = item.targetX;
                item.y = item.targetY;
                item.opacity = 1.0;
                item.scale = 1.0;
                item.rotation = 0.0;
            }
        } else if (item.phase == FlyingLyricListModel::Phase::Active) {
            if (allowMotion && m_playing) {
                const double ampX = 9.0 * m_intensity;
                const double ampY = 6.5 * m_intensity;
                item.x = item.targetX + std::sin(item.phaseAge * item.hoverFreqX + item.hoverPhaseX) * ampX;
                item.y = item.targetY + std::cos(item.phaseAge * item.hoverFreqY + item.hoverPhaseY) * ampY;
                item.scale = 1.0 + std::sin(item.phaseAge * 1.3 + item.hoverPhaseX) * (0.025 * m_intensity);
                item.rotation = std::sin(item.phaseAge * 0.75 + item.hoverPhaseY) * (1.1 * m_intensity);
                item.opacity = 1.0;
            } else {
                item.x = item.targetX;
                item.y = item.targetY;
                item.scale = 1.0;
                item.rotation = 0.0;
                item.opacity = 1.0;
            }
        } else {
            const double life = item.phaseAge / std::max(0.1, item.driftDuration);
            if (!allowMotion || life >= 1.0) {
                m_lyricsModel.removeItemAt(i);
                removedAny = true;
                continue;
            }
            const double drag = std::max(0.0, 1.0 - 0.12 * dtSeconds);
            item.vx *= drag;
            item.vy *= drag;
            item.x += item.vx * dtSeconds;
            item.y += item.vy * dtSeconds;
            item.rotation += item.angularVelocity * dtSeconds;
            const double remaining = 1.0 - life;
            item.opacity = item.driftStartOpacity * remaining * remaining;
            item.scale = item.driftStartScale * (1.0 - 0.14 * life);
            if (item.opacity <= 0.004) {
                m_lyricsModel.removeItemAt(i);
                removedAny = true;
            }
        }
    }

    m_lyricsModel.notifyAllGeometryChanged();
    if (removedAny)
        emit metricsChanged();

    // Particles animate only during active playback so paused states can settle to 0 FPS.
    if (m_playing)
        updateParticlePositions(dtSeconds, true);

    updateTimerState();
}

void FlyingLyricsController::updateTimerState() {
    const bool allowMotion = !m_reducedMotion && m_intensity > 0.0;
    const bool pendingTransition =
        hasDriftingLyrics() || (allowMotion && hasEnteringLyric()) ||
        (allowMotion && m_trackTransition < 1.0);

    bool shouldRun = false;
    if (m_active && m_updating) {
        if (m_playing) {
            shouldRun = allowMotion || (m_lyricsEnabled && !m_mergedLines.empty()) || pendingTransition;
        } else {
            shouldRun = pendingTransition;
        }
    }

    const bool wasRunning = m_timer.isActive();
    if (shouldRun) {
        if (m_timer.interval() != updateIntervalMs())
            m_timer.setInterval(updateIntervalMs());
        if (!wasRunning) {
            m_frameClock.restart();
            m_hasFrameAnchor = true;
            m_timer.start();
            emit runningStateChanged();
        }
    } else if (wasRunning) {
        m_timer.stop();
        m_hasFrameAnchor = false;
        emit runningStateChanged();
    }
}
