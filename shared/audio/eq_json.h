#pragma once

#include "audio_engine/equalizer.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <algorithm>
#include <optional>

namespace nekotune {

inline QJsonArray eqBandsJson(std::span<const audio::EqBand> bands) {
    QJsonArray json;
    for (const auto &band : bands) {
        const auto &filter = band.filter;
        const auto name = audio::eqTypeName(filter.type);
        json.append(QJsonObject{{"type", QString::fromLatin1(name.data(), qsizetype(name.size()))},
                                {"frequency_hz", filter.frequencyHz}, {"q", filter.q},
                                {"gain_db", filter.gainDb}, {"enabled", band.enabled}});
    }
    return json;
}

inline std::optional<std::vector<audio::EqBand>> parseEqBands(const QJsonValue &value) {
    if (!value.isArray() || value.toArray().size() > qsizetype(audio::MaxEqBands))
        return {};
    std::vector<audio::EqBand> result;
    for (const auto &entry : value.toArray()) {
        const auto object = entry.toObject();
        const auto type = object.value("type").toString().toLatin1();
        audio::EqBand band;
        const auto matches = [&](audio::EqType candidate) {
            return audio::eqTypeName(candidate) == std::string_view(type.data(), std::size_t(type.size()));
        };
        const auto last = unsigned(audio::EqType::Notch);
        unsigned index = 0;
        while (index <= last && !matches(audio::EqType(index)))
            ++index;
        if (index > last || !object.value("frequency_hz").isDouble() || !object.value("q").isDouble() ||
            !object.value("gain_db").isDouble() || !object.value("enabled").isBool())
            return {};
        band.filter = {audio::EqType(index), object.value("frequency_hz").toDouble(),
                       object.value("q").toDouble(), object.value("gain_db").toDouble()};
        band.enabled = object.value("enabled").toBool();
        if (!audio::validEqBand(band))
            return {};
        result.push_back(band);
    }
    return result;
}

} // namespace nekotune
