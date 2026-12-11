// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/sample_analysis.h"
#include <cctype>
#include <optional>
#include <string>
#include <utility>

namespace opensampl_sample_match {
using opensampl_sample_analysis::Result;
using Tonality = Result::Tonality;

struct Target {
    int root = 0;
    Tonality tonality = Tonality::Major;
    int bpm = 120;
};

struct Score {
    int tempoDistance = 0; // half-BPM steps
    bool halfOrDouble = false;
    bool relative = false;

    int rank() const { return tempoDistance + 2 * halfOrDouble + 2 * relative; }
};

inline std::optional<Score> score(const Result& sample, const Target& target) {
    if (sample.bpm <= 0 || sample.root < 0) return {};
    const bool same = sample.root == target.root &&
        (sample.tonality == target.tonality || sample.tonality == Tonality::Note);
    const bool relative =
        (target.tonality == Tonality::Major && sample.tonality == Tonality::Minor &&
         sample.root == (target.root + 9) % 12) ||
        (target.tonality == Tonality::Minor && sample.tonality == Tonality::Major &&
         sample.root == (target.root + 3) % 12);
    if (!same && !relative) return {};

    const int straight = 2 * std::abs(sample.bpm - target.bpm);
    const int alternate = std::min(std::abs(sample.bpm - 2 * target.bpm),
                                   2 * std::abs(2 * sample.bpm - target.bpm));
    const int distance = std::min(straight, alternate);
    if (distance > std::max(6, target.bpm * 6 / 100)) return {}; // 3 BPM or 3%
    return Score {distance, alternate < straight, relative};
}

inline bool decimal(std::string_view token) {
    return !token.empty() && token.size() <= 3 &&
        std::all_of(token.begin(), token.end(), [](char c) { return c >= '0' && c <= '9'; });
}

inline int rootNote(std::string_view token) {
    constexpr std::array<int, 7> notes {9, 11, 0, 2, 4, 5, 7};
    if (token.empty() || token[0] < 'a' || token[0] > 'g' || token.size() > 2) return -1;
    int root = notes[size_t(token[0] - 'a')];
    if (token.size() == 2) {
        if (token[1] == '#') ++root;
        else if (token[1] == 'b') --root;
        else return -1;
    }
    return (root + 12) % 12;
}

inline Result filenameTags(std::string_view filename) {
    std::vector<std::string> words;
    std::string word;
    const auto flush = [&] {
        if (!word.empty()) words.push_back(std::exchange(word, {}));
    };
    for (unsigned char c : filename) {
        if (std::isalnum(c) || c == '#') word += char(std::tolower(c));
        else flush();
    }
    flush();

    Result result;
    bool explicitTempo = false;
    const auto mode = [](std::string_view text) {
        if (text == "min" || text == "minor" || text == "m") return Tonality::Minor;
        if (text == "maj" || text == "major") return Tonality::Major;
        return Tonality::Note;
    };
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string_view token = words[i];
        const std::string_view next = i + 1 < words.size() ? words[i + 1] : std::string_view{};
        const bool suffix = token.size() > 3 && token.substr(token.size() - 3) == "bpm";
        const bool prefix = token.size() > 3 && token.substr(0, 3) == "bpm";
        const auto digits = suffix ? token.substr(0, token.size() - 3) : prefix ? token.substr(3) : token;
        if (decimal(digits)) {
            const int bpm = std::stoi(std::string(digits));
            if (bpm >= 40 && bpm <= 240 && (prefix || suffix || next == "bpm")) {
                result.bpm = bpm;
                explicitTempo = true;
            }
        }
        const auto noteLength = token.size() >= 2 && (token[1] == '#' || token[1] == 'b') ? 2u : 1u;
        const auto root = rootNote(token.substr(0, noteLength));
        if (root < 0) continue;
        const auto tonality = token.size() > noteLength ? mode(token.substr(noteLength)) : mode(next);
        if (tonality != Tonality::Note) {
            result.root = root;
            result.tonality = tonality;
            // In pack names like "Loop 95 Bb minor", only accept the unlabelled
            // number immediately before a recognizable key tag as a tempo.
            if (!explicitTempo) {
                const auto after = i + (token.size() == noteLength ? 2 : 1);
                const auto nearby = i > 0 && decimal(words[i - 1]) ? std::string_view(words[i - 1]) :
                    after < words.size() ? std::string_view(words[after]) : std::string_view{};
                if (decimal(nearby)) {
                    const int bpm = std::stoi(std::string(nearby));
                    if (bpm >= 40 && bpm <= 240) result.bpm = bpm;
                }
            }
        }
    }
    return result;
}
}
