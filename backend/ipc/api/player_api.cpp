#include "ipc/api/api_context.h"
#include <QJsonArray>
#include "ipc/serialization/audio_serialization.h"
#include <cmath>
#include <limits>
namespace nekotune {
// Navigation/queue mutations join the serialized command scheduler.
// Pause, stop, seek, volume and status remain directly responsive.
// Playing a path includes asynchronous inspection in that mutation slot.
// Playing without a path resumes the existing queue through PlayerEngine.
// Responses include authoritative state after the accepted operation.
// The client should reconcile that state instead of predicting selection.
void registerPlayerApi(IpcRouter &router, ApiContext &api) {
    router.registerMethod("player.shuffle_strategies", [&api](const auto &, auto done) {
        done(api.shuffleStrategies ? success(QJsonObject::fromVariantMap(api.shuffleStrategies->status()))
                                   : error(failure("Shuffle strategies unavailable", ErrorCode::Unavailable)));
    });
    router.registerMethod("player.set_shuffle_strategy", [&api](const QJsonObject &params, auto done) {
        if (!api.shuffleStrategies) {
            done(error(failure("Shuffle strategies unavailable", ErrorCode::Unavailable)));
            return;
        }
        if (!params.value("id").isString() || params.value("id").toString().isEmpty()) {
            done(error(failure("id must be a nonempty shuffle strategy ID")));
            return;
        }
        const auto result = api.shuffleStrategies->select(params.value("id").toString());
        done(response(result, api.status()));
    }, true);
    router.registerMethod("player.audio_settings", [&api](const auto &, auto done) {
        done(api.audioSettings ? success(api.audioSettingsStatus()) : error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
    });
    for (const auto &method : {QString("player.set_transition"), QString("player.set_equalizer"), QString("player.set_replay_gain"), QString("player.set_dsp_rack")}) {
        router.registerMethod(method, [&api, method](const QJsonObject &params, auto done) {
            if (!api.audioSettings) { done(error(failure("Audio settings unavailable", ErrorCode::Unavailable))); return; }
            QJsonObject patch;
            if (method == "player.set_transition") {
                if (!params.contains("crossfade_seconds")) { done(error(failure("crossfade_seconds is required"))); return; }
                patch.insert("crossfade_seconds", params.value("crossfade_seconds"));
            } else if (method == "player.set_dsp_rack") {
                patch.insert("effects", params);
            } else {
                patch.insert(method == "player.set_replay_gain" ? "replay_gain" : "equalizer", params);
            }
            const auto candidate = parseAudioSettings(patch, api.audioSettings->settings());
            if (!candidate) { done(error(candidate.error())); return; }
            const auto result = api.audioSettings->update(candidate.value());
            done(response(result, api.audioSettingsStatus()));
        }, true);
    }
    router.registerMethod("player.set_extension_dsp", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) {
            done(error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
            return;
        }
        if (params.contains("order")) {
            if (params.size() != 1 || !params.value("order").isArray()) {
                done(error(failure("Invalid extension DSP order")));
                return;
            }
            QStringList order;
            for (const auto &value : params.value("order").toArray()) {
                if (!value.isString()) {
                    done(error(failure("DSP IDs must be strings")));
                    return;
                }
                order.append(value.toString());
            }
            const auto result = api.audioSettings->reorderExtensionDsp(order);
            done(response(result, api.audioSettingsStatus()));
            return;
        }
        const auto id = params.value("id").toString();
        const auto enabled = params.value("enabled");
        const auto values = params.value("parameters");
        const bool hasEnabled = params.contains("enabled"), hasValues = params.contains("parameters");
        if (id.isEmpty() || (!hasEnabled && !hasValues) || params.size() != 1 + int(hasEnabled) + int(hasValues) ||
            (hasEnabled && !enabled.isBool()) || (hasValues && !values.isObject())) {
            done(error(failure("Invalid extension DSP node update")));
            return;
        }
        QMap<QString, double> parameters;
        const auto object = values.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (!it->isDouble() || !std::isfinite(it->toDouble())) {
                done(error(failure("DSP parameter values must be finite numbers")));
                return;
            }
            parameters.insert(it.key(), it->toDouble());
        }
        const auto result = api.audioSettings->updateExtensionDsp(
            id, hasEnabled ? std::optional<bool>(enabled.toBool()) : std::nullopt, parameters);
        done(response(result, api.audioSettingsStatus()));
    }, true);
    router.registerMethod("player.set_convolution", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) {
            done(error(failure("convolution_unavailable", ErrorCode::Unavailable)));
            return;
        }
        const auto candidate = parseConvolutionSettings(params, api.audioSettings->settings().convolution);
        if (!candidate) {
            done(error(candidate.error()));
            return;
        }
        api.audioSettings->updateConvolution(candidate.value(), params.contains("path"),
            [&api, done = std::move(done)](Result<void> result) {
                done(response(result, api.audioSettingsStatus()));
            });
    });
    router.registerMethod("player.preview_equalizer", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) {
            done(error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
            return;
        }
        const auto current = api.audioSettings->settings();
        if (!current.equalizer.parametricMode || !params.value("parametric").isObject()) {
            done(error(failure("Parametric settings required")));
            return;
        }
        const auto candidate = parseAudioSettings(
            {{"equalizer", QJsonObject{{"parametric", params.value("parametric")}}}}, current);
        if (!candidate) {
            done(error(candidate.error()));
            return;
        }
        done(response(api.audioSettings->previewEqualizer(candidate.value().equalizer), {}));
    }, true);
    router.registerMethod("player.import_equalizer_preset", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) {
            done(error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
            return;
        }
        if (!params.value("name").isString() || !params.value("text").isString()) {
            done(error(failure("EQ preset requires name and text")));
            return;
        }
        const auto imported = api.audioSettings->importEqPreset(params.value("name").toString(),
                                                                  params.value("text").toString());
        if (!imported) {
            done(error(imported.error()));
            return;
        }
        const auto &report = imported.value().report;
        QJsonArray warnings;
        for (const auto &warning : report.warnings) {
            if (warnings.size() == 12)
                break;
            static constexpr std::array<const char *, 4> reasons{"invalid", "unsupported", "band_limit", "duplicate_preamp"};
            warnings.append(QJsonObject{{"line", qint64(warning.line)}, {"reason", reasons[std::size_t(warning.reason)]}});
        }
        auto data = api.audioSettingsStatus();
        data.insert("import", QJsonObject{{"name", imported.value().name}, {"bands", qint64(report.preset.bands.size())},
                                          {"preamp", report.hasPreamp}, {"skipped", qint64(report.skipped)},
                                          {"unsupported", qint64(report.unsupported)}, {"warnings", warnings}});
        done(success(data));
    }, true);
    router.registerMethod("player.save_equalizer_preset", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) {
            done(error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
            return;
        }
        if (!params.value("name").isString()) {
            done(error(failure("EQ preset name is required")));
            return;
        }
        const auto saved = api.audioSettings->saveEqPreset(params.value("name").toString(),
                                                            params.value("overwrite").toBool(false));
        if (!saved) {
            done(error(saved.error()));
            return;
        }
        auto data = api.audioSettingsStatus();
        data.insert("saved_name", saved.value());
        done(success(data));
    }, true);
    router.registerMethod("player.export_equalizer_preset", [&api](const auto &, auto done) {
        done(api.audioSettings ? success(QJsonObject{{"text", api.audioSettings->exportEqPreset()}})
                               : error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
    });
    for (const bool remove : {false, true}) {
        router.registerMethod(remove ? "player.remove_equalizer_preset" : "player.load_equalizer_preset",
                              [&api, remove](const QJsonObject &params, auto done) {
            if (!api.audioSettings) {
                done(error(failure("Audio settings unavailable", ErrorCode::Unavailable)));
                return;
            }
            if (!params.value("name").isString()) {
                done(error(failure("EQ preset name is required")));
                return;
            }
            const auto name = params.value("name").toString();
            const auto result = remove ? api.audioSettings->removeEqPreset(name) : api.audioSettings->loadEqPreset(name);
            done(response(result, api.audioSettingsStatus()));
        }, true);
    }
    router.registerMethod("player.analyze_loudness", [&api](const QJsonObject &params, auto done) {
        if (!api.audioSettings) { done(error(failure("Audio settings unavailable", ErrorCode::Unavailable))); return; }
        QVector<int> ids;
        if (params.contains("ids")) {
            if (!params.value("ids").isArray() || params.value("ids").toArray().isEmpty() || params.value("ids").toArray().size() > 10000) {
                done(error(failure("ids must contain 1 to 10000 song IDs"))); return;
            }
            for (const auto &value : params.value("ids").toArray()) {
                const double id = value.toDouble(-1);
                if (!value.isDouble() || !std::isfinite(id) || id < 1 || id > std::numeric_limits<int>::max() || std::floor(id) != id) {
                    done(error(failure("ids must be positive integers"))); return;
                }
                if (!ids.contains(int(id))) ids.append(int(id));
            }
        }
        const auto result = api.audioSettings->startAnalysis(ids);
        done(response(result, api.audioSettingsStatus()));
    }, true);
    router.registerMethod("player.cancel_loudness_analysis", [&api](const auto &, auto done) {
        if (!api.audioSettings) { done(error(failure("Audio settings unavailable", ErrorCode::Unavailable))); return; }
        api.audioSettings->cancelAnalysis(); done(success(api.audioSettingsStatus()));
    });
    router.registerMethod("player.audio_outputs", [&api](const auto &, auto done) {
        done(api.audioOutputs ? success(api.audioOutputStatus())
                              : error(failure("Audio outputs unavailable", ErrorCode::Unavailable)));
    });
    router.registerMethod("player.set_audio_output", [&api](const QJsonObject &params, auto done) {
        if (!api.audioOutputs) {
            done(error(failure("Audio outputs unavailable", ErrorCode::Unavailable)));
            return;
        }
        if (!params.value("device_id").isString()) {
            done(error(failure("device_id must be a string")));
            return;
        }
        if (params.contains("port_id") && !params.value("port_id").isString()) {
            done(error(failure("port_id must be a string")));
            return;
        }
        if (!params.value("port_id").toString().isEmpty()) {
            api.audioOutputs->selectPort(params.value("device_id").toString(), params.value("port_id").toString(),
                                         [&api, done](Result<void> result) { done(response(result, api.audioOutputStatus())); });
            return;
        }
        const auto result = api.audioOutputs->select(params.value("device_id").toString());
        done(response(result, api.audioOutputStatus()));
    });
    auto control = [&](const QString &name, auto operation, bool serialized) {
        router.registerMethod(
            name,
            [&api, operation](const QJsonObject &, auto done) {
                auto result = (api.player.*operation)();
                done(response(result, api.status()));
            },
            serialized);
    };
    control("player.toggle_play_pause", &PlayerEngine::toggle, true);
    control("player.pause", &PlayerEngine::pause, false);
    control("player.stop", &PlayerEngine::stop, false);
    for (bool forward : {true, false}) {
        router.registerMethod(forward ? "player.next" : "player.previous",
                              [&api, forward](const QJsonObject &params, auto done) {
            if (params.contains("preserve_state") && !params.value("preserve_state").isBool()) {
                done(error(failure("preserve_state must be a boolean")));
                return;
            }
            const bool preserve = params.value("preserve_state").toBool();
            auto result = forward ? api.player.next(preserve) : api.player.previous(preserve);
            done(response(result, api.status()));
        }, true);
    }
    router.registerMethod("player.set_playback_mode", [&api](const QJsonObject &params, auto done) {
        const auto value = params.value("mode");
        const auto mode = value.isString() ? playbackModeFromString(value.toString()) : std::nullopt;
        if (!mode) {
            done(error(failure("mode must be sequential, repeat_one, shuffle, or repeat_all")));
            return;
        }
        const auto result = api.player.setPlaybackMode(*mode);
        done(response(result, api.status()));
    }, true);
    router.registerMethod("player.status", [&api](const auto &, auto done) { done(success(api.status())); });
    router.registerMethod("player.set_playback_rate", [&api](const QJsonObject &params, auto done) {
        if (!params.value("rate").isDouble()) {
            done(error(failure("rate must be a number")));
            return;
        }
        const auto result = api.player.setPlaybackRate(params.value("rate").toDouble());
        done(response(result, api.status()));
    });
    router.registerMethod("queue.status",
                          [&api](const auto &, auto done) { done(success(api.queueStatus())); });
    router.registerMethod("queue.move", [&api](const QJsonObject &params, auto done) {
        auto id = requiredId(params, "queue_id");
        const auto position = params.value("position");
        const double number = position.toDouble(-1);
        if (!id) { done(error(id.error())); return; }
        if (!position.isDouble() || !std::isfinite(number) || number < 0 ||
            number >= api.queue.queue().size() || std::trunc(number) != number) {
            done(error(failure("position must be a zero-based queue index")));
            return;
        }
        const auto result = api.queue.move(id.value(), int(number));
        done(response(result, api.queueStatus()));
    }, true);
    router.registerMethod("player.seek", [&api, &router](const QJsonObject &params, auto done) {
        const bool relative = params.contains("offset");
        if (relative == params.contains("position")) {
            done(error(failure("Exactly one of position or offset is required")));
            return;
        }
        std::optional<int> queueId;
        if (params.contains("queue_id")) {
            auto id = requiredId(params, "queue_id");
            if (!id) { done(error(id.error())); return; }
            queueId = id.value();
        }
        auto value = params.value(relative ? "offset" : "position");
        // Validate before converting floating point to signed milliseconds.
        // Infinity, negative values and out-of-range doubles must be rejected.
        // The domain seek operation then receives a representable nonnegative value.
        // Submillisecond input is intentionally truncated to the playback clock unit.
        double number = value.toDouble(-1);
        if (!value.isDouble() || !std::isfinite(number) || (!relative && number < 0) ||
            number < double(std::numeric_limits<qint64>::min()) ||
            number >= double(std::numeric_limits<qint64>::max())) {
            done(error(failure(relative ? "offset must be a finite signed number" :
                                           "position must be a nonnegative finite number")));
            return;
        }
        auto execute = [&api, number, relative, queueId, done] {
            auto result = relative || queueId ? api.player.seekTrack(qint64(number), relative, queueId)
                                              : api.player.seek(qint64(number));
            done(response(result, api.status()));
        };
        // Relative seeks can cross a track boundary and commit a queue selection.
        // Keep them in the existing mutation scheduler; absolute seeks stay responsive.
        if (relative) {
            router.commands().submit([execute](CommandScheduler::Done next) { execute(); next(); },
                                [done] { done(error(failure("Backend is shutting down", ErrorCode::Cancelled))); });
        } else {
            execute();
        }
    });
    router.registerMethod("player.set_volume", [&api](const QJsonObject &params, auto done) {
        if (!params.value("volume").isDouble()) {
            done(error(failure("volume must be a number")));
            return;
        }
        auto result = api.player.setVolume(params.value("volume").toDouble());
        done(response(result, api.status()));
    });
    router.registerMethod(
        "queue.clear",
        [&api](const auto &, auto done) {
            auto result = api.player.clear();
            done(response(result, api.queueStatus()));
        },
        true);
    for (bool play : {true, false})
        router.registerMethod(
            play ? "queue.play" : "queue.remove",
            [&api, play](const QJsonObject &params, auto done) {
                auto id = requiredId(params, "id");
                if (!id) {
                    done(error(id.error()));
                    return;
                }
                auto result = play ? api.player.playItem(id.value()) : api.player.removeItem(id.value());
                done(response(result, play ? api.status() : api.queueStatus()));
            },
            true);
    for (bool play : {true, false})
        router.registerMethod(
            play ? "player.play" : "queue.add",
            [&api, play](const QJsonObject &params, auto done) {
                int position = -1;
                const bool playNext = !play && params.value("next").toBool();
                if (!play) {
                    if ((params.contains("next") && !params.value("next").isBool()) ||
                        (params.contains("next") && params.contains("position"))) {
                        done(error(failure("next must be boolean and cannot be combined with position")));
                        return;
                    }
                    if (params.contains("position")) {
                        const auto value = params.value("position");
                        const double number = value.toDouble(-1);
                        if (!value.isDouble() || !std::isfinite(number) || number < 0 ||
                            number > api.queue.queue().size() || std::trunc(number) != number) {
                            done(error(failure("position must be an integer from 0 through queue size")));
                            return;
                        }
                        position = int(number);
                    }
                    if (int(params.contains("path")) + int(params.contains("song_id")) +
                            int(params.contains("song_ids")) != 1) {
                        done(error(failure("Exactly one of path, song_id or song_ids is required")));
                        return;
                    }
                    if (params.contains("song_id") || params.contains("song_ids")) {
                        QJsonArray values;
                        if (params.contains("song_id")) values.append(params.value("song_id"));
                        else if (params.value("song_ids").isArray()) values = params.value("song_ids").toArray();
                        QVector<int> ids;
                        for (const auto &value : values) {
                            if (!positiveId(value)) {
                                done(error(failure("song_ids must contain positive integer IDs")));
                                return;
                            }
                            ids.append(value.toInt());
                        }
                        if (ids.isEmpty()) {
                            done(error(failure("song_ids must be a non-empty array")));
                            return;
                        }
                        const auto result = api.collections.enqueueSongs(ids, position, playNext);
                        done(response(result, api.queueStatus()));
                        return;
                    }
                }
                const auto path = params.value("path");
                if (play && (path.isUndefined() || (path.isString() && path.toString().isEmpty()))) {
                    auto result = api.player.play();
                    done(response(result, api.status()));
                    return;
                }
                if (!path.isString() || path.toString().isEmpty()) {
                    done(error(failure("path is required")));
                    return;
                }
                api.imports.inspect(path.toString(), [&api, play, position, playNext, done](Result<ImportedFile> file) {
                    if (!file) {
                        done(error(file.error()));
                        return;
                    }
                    auto result = api.collections.enqueue(file.value(), play, position, playNext);
                    done(result ? success(play ? api.status() : api.queueStatus()) : error(result.error()));
                });
            },
            true);
}
} // namespace nekotune
