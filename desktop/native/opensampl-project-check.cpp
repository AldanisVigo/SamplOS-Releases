// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/playlist.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using opensampl_playlist::Kind;
using opensampl_playlist::Playlist;

namespace {
struct Project {
    int version = 0;
    int tempo = 0;
    bool loopEnabled = false;
    int loopEnd = 0;
    int loopStart = 0;
    int meter = 0;
    std::array<int, 64> trackColours {};
    std::map<int, std::string> markers;
    Playlist playlist;
    std::set<std::string> audio;
};

void collectAudioPaths(const std::string& line, std::set<std::string>& paths) {
    // Only inspect lines that contain a quoted field. Full project decoding
    // remains the responsibility of the shared standalone loader.
    std::istringstream fields(line);
    char ch;
    while (fields.get(ch)) {
        if (ch != '"') continue;
        fields.unget();
        std::string value;
        if (!(fields >> std::quoted(value))) return;
        const fs::path path(value);
        if (!path.is_absolute()) continue;
        auto extension = path.extension().string();
        for (char& letter : extension)
            if (letter >= 'A' && letter <= 'Z') letter += 'a' - 'A';
        if (extension == ".wav" || extension == ".aif" || extension == ".aiff" ||
            extension == ".flac" || extension == ".mp3") paths.insert(std::move(value));
    }
}

Project inspect(const fs::path& projectPath) {
    std::ifstream in(projectPath);
    Project project;
    std::string magic;
    int sequence, bank;
    if (!(in >> magic >> project.version >> project.tempo >> sequence >> bank) ||
        magic != "OPENSAMPL" || project.version < 7 || project.version > 54 ||
        project.tempo < 30 || project.tempo > 300 || sequence < 0 ||
        sequence >= (project.version >= 20 ? 128 : 8) || bank < 0 || bank >= 8)
        throw std::runtime_error("Invalid or unsupported OPENSAMPL header");

    std::string line;
    bool playlistRead = false;
    while (std::getline(in, line)) {
        if (!playlistRead && line.rfind("PLAYLIST_MODE ", 0) == 0) {
            std::istringstream mode(line);
            int enabled;
            if (!(mode >> magic >> enabled) || (enabled != 0 && enabled != 1) ||
                !project.playlist.load(in))
                throw std::runtime_error("Invalid arrangement playlist");
            playlistRead = true;
        } else if (line.rfind("ARRANGER_LOOP ", 0) == 0) {
            std::istringstream loop(line);
            int enabled;
            if (!(loop >> magic >> enabled >> project.loopEnd) ||
                (enabled != 0 && enabled != 1) || project.loopEnd < 1 || project.loopEnd > 256)
                throw std::runtime_error("Invalid arrangement loop");
            loop >> std::ws;
            if (!loop.eof() && (!(loop >> project.loopStart) || project.loopStart < 0 ||
                                project.loopStart >= project.loopEnd))
                throw std::runtime_error("Invalid arrangement loop");
            loop >> std::ws;
            if (!loop.eof())
                throw std::runtime_error("Invalid arrangement loop");
            project.loopEnabled = enabled == 1;
        } else if (line.rfind("TRACK_COLORS_V30 ", 0) == 0) {
            std::istringstream colours(line);
            colours >> magic;
            for (auto& colour : project.trackColours)
                if (!(colours >> colour)) break;
        } else if (line.rfind("PROJECT_METER_V1 ", 0) == 0) {
            std::istringstream meter(line);
            if (!(meter >> magic >> project.meter) || project.meter < 0 || project.meter > 8)
                throw std::runtime_error("Invalid project meter");
        } else if (line.rfind("ARRANGER_MARKERS_V1 ", 0) == 0) {
            std::istringstream markers(line);
            int count;
            if (!(markers >> magic >> count) || count < 0 || count > 256)
                throw std::runtime_error("Invalid arrangement markers");
            for (int i = 0; i < count; ++i) {
                int bar;
                std::string name;
                if (!(in >> bar >> std::quoted(name)) || bar < 0 || bar >= 256)
                    throw std::runtime_error("Invalid arrangement marker");
                project.markers.emplace(bar, std::move(name));
            }
        } else if (line.find('"') != std::string::npos) {
            collectAudioPaths(line, project.audio);
        }
    }
    if (!playlistRead) throw std::runtime_error("Project has no arrangement playlist");
    for (const auto& clip : project.playlist.clips())
        if (clip.kind == Kind::Audio) project.audio.insert(clip.source);
    return project;
}

using Roots = std::map<std::string, fs::path, std::greater<>>;

fs::path resolveMedia(const std::string& source, const Roots& roots) {
    for (const auto& [prefix, root] : roots) {
        if (source.compare(0, prefix.size(), prefix) != 0) continue;
        const fs::path suffix(source.substr(prefix.size()));
        if (suffix.empty() || suffix.is_absolute()) return {};
        std::error_code error;
        auto file = fs::canonical(root / suffix, error);
        if (error == std::errc::no_such_file_or_directory && *suffix.begin() == "OpenSampl") {
            auto entry = suffix.begin();
            fs::path migrated = root / "SamplOS";
            for (++entry; entry != suffix.end(); ++entry) migrated /= *entry;
            file = fs::canonical(migrated, error);
        }
        if (error || !fs::is_regular_file(file, error) || error) return {};
        const auto relative = file.lexically_relative(root);
        return !relative.empty() && *relative.begin() != ".." ? file : fs::path{};
    }
    return {};
}

bool resolves(const std::string& source, const Roots& roots) {
    return !resolveMedia(source, roots).empty();
}
}

#ifndef OPENSAMPL_PREFLIGHT_LIBRARY
int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: opensampl-project-check PROJECT SD_ROOT [FACTORY_SAMPLES_ROOT]\n";
        return 2;
    }

    try {
        const auto cardRoot = fs::canonical(argv[2]);
        Roots roots{{"/media/SamplOS/", cardRoot}, {"/media/OPENSAMPLOS/", cardRoot},
                          {"/media/OpenSamplOS/", cardRoot}};
        if (argc == 4) roots.emplace("/content/Samples/", fs::canonical(argv[3]));
        if (argc > 4) throw std::runtime_error("Too many arguments");

        const auto project = inspect(argv[1]);
        const auto& clips = project.playlist.clips();
        const auto audioClips = std::count_if(clips.begin(), clips.end(), [](const auto& clip) {
            return clip.kind == Kind::Audio;
        });
        std::cout << "SamplOS v" << project.version << ", " << project.tempo << " BPM\n"
                  << clips.size() - audioClips << " pattern clips, " << audioClips << " audio clips\n";
        if (project.loopEnabled)
            std::cout << "Loop: bar " << project.loopStart + 1 << ", " << project.loopEnd - project.loopStart << " bars\n";

        size_t missing = 0;
        for (const auto& source : project.audio) {
            if (resolves(source, roots)) continue;
            std::cout << "Unresolved media: " << source << '\n';
            ++missing;
        }
        std::cout << project.audio.size() - missing << '/' << project.audio.size()
                  << " referenced media paths resolved\n";
        return missing == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
#endif
