// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/mute_group.h"
#include <map>
#include <set>
#include <sys/stat.h>

namespace {
constexpr int programLimit = 4 * 1024 * 1024;
constexpr int expansionIndexLimit = 32 * 1024 * 1024;
constexpr int expansionIndexVersion = 1;
constexpr int previewFrames = 12 * 48000;
constexpr size_t sampleBudget = 128 * 1024 * 1024;

bool inside(const juce::File& file, const juce::File& root) {
    if (file != root && !file.isAChildOf(root)) return false;
    for (auto path = file; path != root; path = path.getParentDirectory())
        if (path.isSymbolicLink()) return false;
    return !root.isSymbolicLink();
}

std::unique_ptr<juce::XmlElement> readXml(const juce::File& file, int limit) {
    if (!file.existsAsFile() || file.getSize() <= 0 || file.getSize() > limit) return {};
    const auto data = file.loadFileAsString();
    if (data.containsIgnoreCase("<!DOCTYPE")) return {};
    return juce::XmlDocument::parse(data);
}

juce::String value(const juce::XmlElement& element, const char* key) {
    return element.getChildElementAllSubText(key, {}).trim();
}

float number(const juce::XmlElement& element, const char* key, float fallback, float low, float high) {
    const auto field = value(element, key);
    if (field.isEmpty()) return fallback;
    const float result = field.getFloatValue();
    return std::isfinite(result) ? std::clamp(result, low, high) : fallback;
}

bool flag(const juce::XmlElement& element, const char* key, bool fallback = false) {
    const auto field = value(element, key);
    return field.isEmpty() ? fallback : field == "1" || field.equalsIgnoreCase("true");
}

juce::String programTag(const juce::File& file) {
    juce::FileInputStream stream(file);
    if (!stream.openedOk() || file.getSize() > programLimit) return {};
    std::array<char, 4096> bytes {};
    const int count = stream.read(bytes.data(), int(bytes.size()));
    if (count <= 0) return {};
    const auto prefix = juce::String::fromUTF8(bytes.data(), count);
    const int start = prefix.indexOf("<Program ");
    return start < 0 ? juce::String{} : prefix.substring(start).upToFirstOccurrenceOf(">", false, false);
}

bool hasProgramType(const juce::String& tag, const juce::String& type) {
    return tag.containsIgnoreCase("type=\"" + type + "\"") || tag.containsIgnoreCase("type='" + type + "'");
}

// Cache only the catalog. A directory stamp detects additions and removals,
// and a program/manifest stamp detects metadata edits without opening the file.
// WAV contents and artwork are read on demand by the existing media loader.
juce::String fileStamp(const juce::File& path) {
    struct stat info {};
    if (::lstat(path.getFullPathName().toRawUTF8(), &info) != 0) return {};
    if (!S_ISDIR(info.st_mode) && !S_ISREG(info.st_mode)) return {};
#ifdef __APPLE__
    const auto nanos = info.st_mtimespec.tv_nsec;
#else
    const auto nanos = info.st_mtim.tv_nsec;
#endif
    return juce::String(S_ISDIR(info.st_mode) ? "D:" : "F:") + juce::String(juce::int64(info.st_size)) +
        ":" + juce::String(juce::int64(info.st_mtime)) + ":" + juce::String(juce::int64(nanos));
}

juce::String indexPath(const juce::File& file, const juce::File& root) {
    if (file == juce::File()) return {};
    if (file == root) return ".";
    return file.getFullPathName().substring(root.getFullPathName().length() + 1);
}

juce::File indexFile(const juce::String& path, const juce::File& root) {
    if (path.isEmpty() || juce::File::isAbsolutePath(path)) return {};
    const auto file = path == "." ? root : root.getChildFile(path);
    if ((file != root && !file.isAChildOf(root)) || indexPath(file, root) != path) return {};
    return file;
}

class ExpansionIndex {
public:
    explicit ExpansionIndex(juce::File expansionRoot)
        : root(std::move(expansionRoot)),
          cache(root.getSiblingFile("SamplOS").getChildFile("Cache/expansion-index.xml")) {
        document.setAttribute("version", expansionIndexVersion);
    }

    void watch(const juce::File& file) {
        const auto path = indexPath(file, root);
        if (!watched.insert(path).second) return;
        const auto stamp = fileStamp(file);
        if (stamp.isEmpty()) return;
        auto* entry = inputs->createNewChildElement("Path");
        entry->setAttribute("name", path);
        entry->setAttribute("stamp", stamp);
    }

    template <typename Pack>
    bool read(std::vector<Pack>& packs) const {
        if (!inside(cache, root.getParentDirectory())) return false;
        const auto xml = readXml(cache, expansionIndexLimit);
        if (!xml || !xml->hasTagName("ExpansionIndex") ||
            xml->getIntAttribute("version") != expansionIndexVersion) return false;
        const auto* savedInputs = xml->getChildByName("Inputs");
        const auto* savedPacks = xml->getChildByName("Packs");
        if (!savedInputs || !savedPacks) return false;

        std::set<juce::File> directories, programs;
        for (const auto* entry : savedInputs->getChildWithTagNameIterator("Path")) {
            const auto file = indexFile(entry->getStringAttribute("name"), root);
            const auto stamp = entry->getStringAttribute("stamp");
            // The cold scan records parents before their children, allowing
            // one lstat per input and avoiding traversal through replaced symlinks.
            if (file == juce::File() || (file != root && !directories.count(file.getParentDirectory())) ||
                stamp.isEmpty() || fileStamp(file) != stamp) return false;
            if (stamp.startsWith("D:")) directories.insert(file);
            else if (file.hasFileExtension("xpm")) programs.insert(file);
        }
        if (!directories.count(root)) return false;

        const auto mediaFile = [&](const juce::String& path) {
            const auto file = indexFile(path, root);
            return file != root && directories.count(file.getParentDirectory()) ? file : juce::File();
        };
        std::vector<Pack> result;
        for (const auto* entry : savedPacks->getChildWithTagNameIterator("Pack")) {
            if (result.size() >= 512) return false;
            Pack pack;
            pack.name = entry->getStringAttribute("name");
            pack.folder = indexFile(entry->getStringAttribute("folder"), root);
            const auto artworkPath = entry->getStringAttribute("artwork");
            pack.artwork = mediaFile(artworkPath);
            if (pack.folder == root || !directories.count(pack.folder) ||
                (artworkPath.isNotEmpty() && pack.artwork == juce::File())) return false;
            for (const auto* kit : entry->getChildWithTagNameIterator("Kit")) {
                const auto program = indexFile(kit->getStringAttribute("program"), root);
                if (pack.kits.size() >= 16000 || !programs.count(program) || !program.isAChildOf(pack.folder))
                    return false;
                const auto previewPath = kit->getStringAttribute("preview");
                const auto preview = mediaFile(previewPath);
                if (previewPath.isNotEmpty() && preview == juce::File()) return false;
                pack.kits.push_back({kit->getStringAttribute("name"), program, preview, kit->getBoolAttribute("keygroup")});
            }
            if (pack.kits.empty()) return false;
            result.push_back(std::move(pack));
        }
        packs = std::move(result);
        return true;
    }

    template <typename Pack>
    void write(const std::vector<Pack>& packs) {
        if (!inside(cache, root.getParentDirectory()) || !cache.getParentDirectory().createDirectory()) return;
        auto* savedPacks = document.createNewChildElement("Packs");
        for (const auto& pack : packs) {
            auto* entry = savedPacks->createNewChildElement("Pack");
            entry->setAttribute("name", pack.name);
            entry->setAttribute("folder", indexPath(pack.folder, root));
            entry->setAttribute("artwork", indexPath(pack.artwork, root));
            for (const auto& kit : pack.kits) {
                auto* item = entry->createNewChildElement("Kit");
                item->setAttribute("name", kit.name);
                item->setAttribute("program", indexPath(kit.program, root));
                item->setAttribute("preview", indexPath(kit.preview, root));
                item->setAttribute("keygroup", kit.keygroup);
            }
        }
        const juce::TemporaryFile temporary(cache);
        if (document.writeTo(temporary.getFile()) && temporary.getFile().getSize() <= expansionIndexLimit)
            temporary.overwriteTargetFileWithTemporary();
    }

private:
    const juce::File root, cache;
    juce::XmlElement document {"ExpansionIndex"};
    juce::XmlElement* const inputs = document.createNewChildElement("Inputs");
    std::set<juce::String> watched;
};

std::vector<juce::File> packFiles(const juce::File& folder, ExpansionIndex* index = nullptr) {
    std::vector<juce::File> result;
    if (folder.isSymbolicLink()) return result;
    const auto visit = [&](const auto& descend, const juce::File& directory, int depth) -> void {
        if (depth > 8 || result.size() >= 16000) return;
        if (index) index->watch(directory);
        for (const auto& entry : juce::RangedDirectoryIterator(directory, false, "*",
                juce::File::findFilesAndDirectories, juce::File::FollowSymlinks::no)) {
            const auto file = entry.getFile();
            if (file.isSymbolicLink()) continue;
            if (entry.isDirectory()) {
                const auto name = file.getFileName();
                if (!name.startsWithChar('.') && !name.endsWithIgnoreCase("_[ProjectData]"))
                    descend(descend, file, depth + 1);
            } else result.push_back(file);
            if (result.size() >= 16000) return;
        }
    };
    visit(visit, folder, 0);
    return result;
}

bool previewFolder(const juce::File& file) {
    const auto name = file.getParentDirectory().getFileName();
    return name.equalsIgnoreCase("[Previews]") || name.equalsIgnoreCase("Previews");
}
} // namespace

const opensampl_keygroup::Envelope& OpenSamplApp::KeygroupProgram::defaultEnvelope() const {
    const PadLayer* first = nullptr;
    for (const auto& zone : zones) {
        for (const auto& layer : zone.samples.layers) {
            if (!layer.sample || layer.muted) continue;
            if (!first) first = &layer;
            if (zone.low <= 60 && zone.high >= 60) return layer.envelope;
        }
    }
    static constexpr opensampl_keygroup::Envelope fallback;
    return first ? first->envelope : fallback;
}

bool OpenSamplApp::writeCollectedKeygroup(
    const KeygroupProgram& keygroup, const juce::File& target,
    const std::function<juce::File(const juce::File&)>& copySample) const {
    auto xml = readXml(keygroup.program, programLimit);
    auto* program = xml && xml->hasTagName("MPCVObject") ? xml->getChildByName("Program") : nullptr;
    auto* instruments = program && program->getStringAttribute("type").equalsIgnoreCase("Keygroup")
        ? program->getChildByName("Instruments") : nullptr;
    if (!instruments) return false;
    size_t zone = 0;
    for (auto* instrument : instruments->getChildWithTagNameIterator("Instrument")) {
        auto* layers = instrument->getChildByName("Layers");
        if (!layers || flag(*instrument, "Mute")) continue;
        size_t index = 0;
        for (auto* layer : layers->getChildWithTagNameIterator("Layer")) {
            if (!flag(*layer, "Active", true) ||
                (value(*layer, "SampleName").isEmpty() && value(*layer, "SampleFile").isEmpty())) continue;
            if (zone >= keygroup.zones.size() || index >= keygroup.zones[zone].samples.layers.size())
                return false;
            const auto& sample = keygroup.zones[zone].samples.layers[index++].sample;
            if (!sample) return false;
            const auto copy = copySample(juce::File(sample->path));
            if (copy == juce::File()) return false;
            const auto replaceText = [&](const char* name, const juce::String& text) {
                if (auto* item = layer->getChildByName(name)) layer->removeChildElement(item, true);
                layer->createNewChildElement(name)->addTextElement(text);
            };
            replaceText("SampleFile", copy.getRelativePathFrom(target.getParentDirectory()));
            replaceText("SampleName", copy.getFileNameWithoutExtension());
        }
        if (index) {
            const auto& sourceLayers = keygroup.zones[zone++].samples.layers;
            if (index < sourceLayers.size() && sourceLayers[index].sample) return false;
        }
    }
    return zone == keygroup.zones.size() && target.getParentDirectory().createDirectory() && xml->writeTo(target);
}

bool OpenSamplApp::isKeygroupProgram(const juce::File& file) {
    return file.hasFileExtension("xpm") && hasProgramType(programTag(file), "Keygroup");
}

juce::File OpenSamplApp::keygroupPack(const juce::File& program, const juce::File& root) {
    const auto expansions = root.getChildFile("Expansions");
    if (program.isAChildOf(expansions)) {
        const auto content = expansions.getChildFile("Content");
        const auto parent = program.isAChildOf(content) ? content : expansions;
        auto pack = program.getParentDirectory();
        while (pack != parent && pack.getParentDirectory() != parent)
            pack = pack.getParentDirectory();
        return pack;
    }
    return program.getParentDirectory();
}

std::vector<OpenSamplApp::ExpansionPack> OpenSamplApp::scanExpansions(const juce::File& root, bool refresh) {
    std::vector<ExpansionPack> packs;
    if (!root.isDirectory() || root.isSymbolicLink()) return packs;
    ExpansionIndex index(root);
    if (!refresh && index.read(packs)) return packs;
    index.watch(root);
    const auto manifests = root.getChildFile("Expansions");
    if (manifests.isDirectory() && !manifests.isSymbolicLink()) index.watch(manifests);
    std::vector<juce::File> folders;
    for (const auto& directory : {root, root.getChildFile("Content")}) {
        if (!directory.isDirectory() || !inside(directory, root)) continue;
        index.watch(directory);
        for (const auto& entry : juce::RangedDirectoryIterator(directory, false, "*",
                juce::File::findDirectories, juce::File::FollowSymlinks::no)) {
            const auto folder = entry.getFile();
            const auto name = folder.getFileName();
            if (!folder.isSymbolicLink() && !name.startsWithChar('.') &&
                !name.equalsIgnoreCase("Content") && !name.equalsIgnoreCase("Expansions"))
                folders.push_back(folder);
        }
    }
    for (const auto& folder : folders) {
        if (packs.size() >= 512) break;
        ExpansionPack pack;
        pack.folder = folder;
        const auto id = folder.getFileName();
        pack.name = id.startsWith("com.akaipro.mpc.expansion.") ?
            id.fromFirstOccurrenceOf("com.akaipro.mpc.expansion.", false, false) : id;
        const auto files = packFiles(folder, &index);
        std::map<juce::String, juce::File> previews;
        std::vector<ExpansionKit> programs;
        for (const auto& file : files) {
            if (file.hasFileExtension("wav") && previewFolder(file))
                previews.emplace(file.getFileName().toLowerCase(), file);
            else if (file.hasFileExtension("xpm")) {
                index.watch(file);
                const auto tag = programTag(file);
                const bool keygroup = hasProgramType(tag, "Keygroup");
                if (keygroup || hasProgramType(tag, "Drum"))
                    programs.push_back({file.getFileNameWithoutExtension(), file, {}, keygroup});
            }
        }
        if (programs.empty()) continue;
        for (const auto& manifest : {folder.getChildFile("Expansion.xml"), folder.getChildFile("expansion.xml"),
                                    root.getChildFile(id + ".xml"), root.getChildFile("Expansions/" + id + ".xml")}) {
            if (!inside(manifest, root)) continue;
            if (manifest.existsAsFile()) index.watch(manifest);
            const auto xml = readXml(manifest, 256 * 1024);
            if (!xml || !xml->getTagName().equalsIgnoreCase("expansion")) continue;
            if (const auto name = value(*xml, "title"); name.isNotEmpty()) pack.name = name;
            const auto image = value(*xml, "img").replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false);
            if (image.isNotEmpty()) {
                for (const auto& base : {manifest.getParentDirectory(), folder}) {
                    const auto cover = base.getChildFile(image);
                    if (inside(cover, root) && cover.existsAsFile() && cover.hasFileExtension("png;jpg;jpeg")) {
                        pack.artwork = cover;
                        break;
                    }
                }
            }
            break;
        }
        if (pack.artwork == juce::File()) {
            for (const auto& candidate : {folder.getChildFile("Artwork.png"), folder.getChildFile("Artwork.jpg"),
                    folder.getChildFile(id + ".jpg"), root.getChildFile(id + ".jpg"),
                    root.getChildFile("Expansions/" + id + ".jpg")}) {
                if (inside(candidate, root) && candidate.existsAsFile()) { pack.artwork = candidate; break; }
            }
        }
        for (auto& kit : programs) {
            const auto& program = kit.program;
            const auto direct = program.getSiblingFile(program.getFileName() + ".wav");
            if (inside(direct, root) && direct.existsAsFile()) kit.preview = direct;
            else {
                auto preview = previews.find((program.getFileName() + ".wav").toLowerCase());
                if (preview == previews.end()) preview = previews.find((kit.name + ".wav").toLowerCase());
                if (preview != previews.end()) kit.preview = preview->second;
            }
            pack.kits.push_back(std::move(kit));
        }
        std::sort(pack.kits.begin(), pack.kits.end(), [](const auto& a, const auto& b) {
            return a.name.compareNatural(b.name) < 0;
        });
        packs.push_back(std::move(pack));
    }
    std::sort(packs.begin(), packs.end(), [](const auto& a, const auto& b) {
        return a.name.compareNatural(b.name) < 0;
    });
    index.write(packs);
    return packs;
}

OpenSamplApp::ExpansionMedia OpenSamplApp::readExpansion(const ExpansionRequest& request) {
    ExpansionMedia result;
    if (request.artwork != juce::File() && inside(request.artwork, request.root) &&
        request.artwork.getSize() <= 4 * 1024 * 1024) {
        const auto cover = juce::ImageFileFormat::loadFrom(request.artwork);
        if (cover.isValid()) {
            const auto scale = 120.f / float(std::max(cover.getWidth(), cover.getHeight()));
            result.artwork = scale < 1.f ? cover.rescaled(std::max(1, int(cover.getWidth() * scale)),
                std::max(1, int(cover.getHeight() * scale))) : cover;
        }
    }
    const bool readKit = request.load || request.preparePads;
    if (!request.audition && !readKit) return result;
    if (request.audition && request.preview != juce::File() && inside(request.preview, request.root)) {
        result.preview = decodeWav(request.preview, true, previewFrames);
        if (result.preview) { result.status = "Kit preview"; return result; }
    }
    if (!inside(request.program, request.root)) { result.status = "Kit file unavailable"; return result; }
    const auto xml = readXml(request.program, programLimit);
    const auto* program = xml && xml->hasTagName("MPCVObject") ? xml->getChildByName("Program") : nullptr;
    const auto type = program ? program->getStringAttribute("type") : juce::String{};
    const bool keygroup = type.equalsIgnoreCase("Keygroup");
    const auto* instruments = program && (keygroup || type.equalsIgnoreCase("Drum")) ?
        program->getChildByName("Instruments") : nullptr;
    if (!instruments) { result.status = "Unsupported MPC program"; return result; }
    if (keygroup && !request.load && request.preparePads) return result;

    using AudioIndex = std::multimap<juce::String, juce::File>;
    AudioIndex audio, trimmedAudio;
    for (const auto& file : packFiles(request.pack)) {
        if (!file.hasFileExtension("wav") || previewFolder(file)) continue;
        const auto stem = file.getFileNameWithoutExtension().toLowerCase();
        audio.emplace(stem, file);
        trimmedAudio.emplace(stem.trim(), file);
    }
    const auto programFolder = request.program.getParentDirectory();
    const auto uniqueSample = [&](AudioIndex::const_iterator first, AudioIndex::const_iterator last) {
        if (first == last) return juce::File();
        if (std::next(first) == last) return first->second;
        juce::File sibling;
        for (auto candidate = first; candidate != last; ++candidate) {
            if (candidate->second.getParentDirectory() != programFolder) continue;
            if (sibling != juce::File()) return juce::File();
            sibling = candidate->second;
        }
        return sibling;
    };
    const auto resolve = [&](const juce::XmlElement& layer) {
        auto name = value(layer, "SampleName");
        const auto path = value(layer, "SampleFile").replaceCharacter('\\', '/');
        if (path.isNotEmpty() && !juce::File::isAbsolutePath(path)) {
            const auto relative = programFolder.getChildFile(path);
            if (inside(relative, keygroup ? request.root : request.pack) &&
                relative.existsAsFile() && relative.hasFileExtension("wav"))
                return relative;
        }
        if (name.isEmpty()) name = path;
        name = name.fromLastOccurrenceOf("/", false, false);
        if (name.endsWithIgnoreCase(".wav")) name = name.dropLastCharacters(4);
        const auto stem = name.toLowerCase();
        const auto [first, last] = audio.equal_range(stem);
        if (first != last) return uniqueSample(first, last);
        // Some MPC packs include a space before the WAV extension even
        // though the program references the trimmed stem.
        const auto [trimmedFirst, trimmedLast] = trimmedAudio.equal_range(stem.trim());
        return uniqueSample(trimmedFirst, trimmedLast);
    };

    auto kit = readKit && !keygroup ? std::make_unique<SoundKit>() : nullptr;
    auto groups = keygroup && readKit ? std::make_shared<KeygroupProgram>() : nullptr;
    if (groups) {
        groups->program = request.program;
        groups->pack = request.pack;
        groups->polyphony = flag(*program, "Mono") ? 1u :
            unsigned(number(*program, "Program_Polyphony", 0.f, 0.f, float(maxActiveVoices)));
    }
    std::map<juce::String, std::shared_ptr<const Sample>> decoded;
    size_t bytes = 0;
    for (const auto* instrument : instruments->getChildWithTagNameIterator("Instrument")) {
        const int pad = instrument->getIntAttribute("number", 0) - 1;
        const auto* sourceLayers = instrument->getChildByName("Layers");
        if ((!keygroup && (pad < 0 || pad >= 128)) || !sourceLayers ||
            (keygroup && flag(*instrument, "Mute"))) continue;
        if (groups && groups->zones.size() >= 128) {
            result.status = "Too many keygroup zones";
            return result;
        }
        auto layers = std::make_shared<PadLayers>();
        layers->mode = LayerPlay(std::clamp(int(number(*instrument, "ZonePlay", 1.f, 0.f, 2.f)), 0, 2));
        PadAssignment assignment;
        unsigned layerCount = 0;
        for (const auto* source : sourceLayers->getChildWithTagNameIterator("Layer")) {
            if (!flag(*source, "Active", true) ||
                (value(*source, "SampleName").isEmpty() && value(*source, "SampleFile").isEmpty())) continue;
            if (layerCount >= layers->layers.size()) { result.status = "More than four layers on one pad"; return result; }
            const auto file = resolve(*source);
            if (!readKit) {
                if (!flag(*source, "Mute") && file != juce::File() && inside(file, keygroup ? request.root : request.pack)) {
                    result.preview = decodeWav(file, true, previewFrames);
                    if (result.preview) { result.status = "Pad sample preview"; return result; }
                }
                continue;
            }
            if (file == juce::File() || !inside(file, keygroup ? request.root : request.pack)) {
                result.status = "Missing or ambiguous WAV: " + value(*source, "SampleName");
                return result;
            }
            auto& sample = decoded[file.getFullPathName()];
            if (!sample) {
                sample = decodeWav(file, false, 0, maxExpansionSampleSeconds);
                if (!sample) { result.status = "Unsupported WAV: " + file.getFileName(); return result; }
                bytes += sample->stereo.size() * sizeof(float);
                if (bytes > sampleBudget) { result.status = "Kit exceeds the sample memory limit"; return result; }
            }
            auto& layer = layers->layers[layerCount];
            const float frames = float(sample->frames());
            const bool customSlice = keygroup && number(*source, "SliceIndex", 128.f, 0.f, 129.f) == 129.f;
            const float begin = number(*source, customSlice ? "SliceStart" : "SampleStart", 0.f, 0.f, frames - 1);
            const float end = number(*source, customSlice ? "SliceEnd" : "SampleEnd", 0.f, 0.f, frames);
            layer.start = begin / frames;
            layer.end = end > begin ? end / frames : 1.f;
            layer.gain = number(*source, "Volume", 1.f, 0.f, 2.f);
            layer.pan = number(*source, "Pan", .5f, 0.f, 1.f) * 2.f - 1.f;
            layer.tune = number(*source, "TuneCoarse", 0.f, -36.f, 36.f) +
                         number(*source, "TuneFine", 0.f, -100.f, 100.f) / 100.f;
            layer.low = int(number(*source, "VelStart", number(*source, "LowVel", 0.f, 0.f, 127.f), 0.f, 127.f));
            layer.high = int(number(*source, "VelEnd", number(*source, "HighVel", 127.f, float(layer.low), 127.f),
                                    float(layer.low), 127.f));
            if (keygroup) {
                layer.keygroup = true;
                layer.fixedPitch = flag(*instrument, "IgnoreBaseNote");
                auto& envelope = layer.envelope;
                using opensampl_keygroup::envelopeTime;
                envelope.attack = std::max(.001f, envelopeTime(number(*instrument, "VolumeAttack", 0.f, 0.f, 1.f)));
                envelope.hold = envelopeTime(number(*instrument, "VolumeHold", 0.f, 0.f, 1.f));
                envelope.decay = envelopeTime(number(*instrument, "VolumeDecay", 0.f, 0.f, 1.f));
                envelope.sustain = number(*instrument, "VolumeSustain", 1.f, 0.f, 1.f);
                envelope.release = std::max(.003f, envelopeTime(number(*instrument, "VolumeRelease", .15f, 0.f, 1.f)));
                envelope.attackShape = number(*instrument, "VolumeAttackCurve", 0.f, -1.f, 1.f);
                envelope.decayShape = number(*instrument, "VolumeDecayCurve", 0.f, -1.f, 1.f);
                envelope.releaseShape = number(*instrument, "VolumeReleaseCurve", 0.f, -1.f, 1.f);
                envelope.oneShot = flag(*instrument, "OneShot", false);
                layer.velocitySensitivity = number(*instrument, "VelocitySensitivity", 1.f, 0.f, 1.f);
                // MPC layers encode MIDI root notes as one-based values (61 = MIDI 60).
                const float root = number(*source, "RootNote", 0.f, 0.f, 128.f);
                if (!layer.fixedPitch && root > 0.f) layer.tune += 61.f - root;
                if (!envelope.oneShot && flag(*source, customSlice ? "SliceLoop" : "Loop")) {
                    layer.loopBegin = size_t(number(*source, customSlice ? "SliceLoopStart" : "LoopStart",
                                                   begin, begin, frames - 1));
                    const float stop = end > begin ? end : frames;
                    layer.loopEnd = customSlice ? size_t(stop) :
                        size_t(number(*source, "LoopEnd", stop, 0.f, stop));
                    if (layer.loopEnd <= layer.loopBegin + 1) layer.loopEnd = 0;
                    if (layer.loopEnd) {
                        const auto maximum = (layer.loopEnd - layer.loopBegin) / 2;
                        layer.loopCrossfade = size_t(number(*source, customSlice ?
                            "SliceLoopCrossFadeLength" : "LoopCrossfadeLength", 0.f, 0.f, float(maximum)));
                    }
                }
                layer.tune += number(*instrument, "TuneCoarse", 0.f, -36.f, 36.f) +
                              number(*instrument, "TuneFine", 0.f, -100.f, 100.f) / 100.f;
                layer.tune += number(*program, "TuneCoarse", 0.f, -36.f, 36.f) +
                              number(*program, "TuneFine", 0.f, -100.f, 100.f) / 100.f;
                layer.gain *= number(*instrument, "Volume", 1.f, 0.f, 2.f) *
                              number(*program, "Volume", 1.f, 0.f, 2.f);
                layer.pan = std::clamp(layer.pan + number(*instrument, "Pan", .5f, 0.f, 1.f) * 2.f - 1.f +
                    number(*program, "Pan", .5f, 0.f, 1.f) * 2.f - 1.f, -1.f, 1.f);
            }
            layer.muted = flag(*source, "Mute");
            layer.reverse = number(*source, "Direction", 0.f, 0.f, 2.f) == 1.f;
            if (groups) {
                layer.sample = sample;
                if (!groups->firstSample && !layer.muted) groups->firstSample = sample;
                ++layerCount;
            } else if (layerCount++ == 0) {
                assignment.sample = sample;
                assignment.start = layer.start;
                assignment.end = layer.end;
                assignment.reverse = layer.reverse;
            } else layer.sample = sample;
        }
        if (!layerCount) continue;
        if (groups) {
            const int low = int(number(*instrument, "LowNote", 0.f, 0.f, 127.f));
            const int high = int(number(*instrument, "HighNote", 127.f, float(low), 127.f));
            groups->zones.push_back({low, high, std::move(*layers)});
            continue;
        }
        if ((*kit)[size_t(pad)].sample) { result.status = "Duplicate pad in drum program"; return result; }
        assignment.layers = std::move(layers);
        assignment.gain = number(*instrument, "Volume", 1.f, 0.f, 2.f);
        assignment.pan = number(*instrument, "Pan", .5f, 0.f, 1.f) * 2.f - 1.f;
        assignment.pitch = int(number(*instrument, "TuneCoarse", 0.f, -24.f, 24.f));
        assignment.fineTune = number(*instrument, "TuneFine", 0.f, -100.f, 100.f);
        assignment.muteGroup = int(number(*instrument, "MuteGroup", 0.f, 0.f,
                                           float(opensampl_mute_group::maxGroup)));
        assignment.gated = !flag(*instrument, "OneShot", true);
        assignment.mono = flag(*instrument, "Mono", true);
        assignment.muted = flag(*instrument, "Mute");
        (*kit)[size_t(pad)] = std::move(assignment);
        ++result.pads;
        if (layerCount > 1) ++result.layeredPads;
    }
    if (groups) {
        if (groups->firstSample) {
            result.keygroup = std::move(groups);
            result.status = "Keygroup ready";
        } else result.status = "No playable keygroup samples";
        return result;
    }
    if (result.pads) result.kit = std::move(kit);
    else result.status = readKit ? "No mapped WAV pads in kit" : "No playable preview";
    return result;
}
