#include "falcon/audio/sound_system.hpp"

#include <algorithm>
#include <cmath>

namespace falcon {
namespace {

constexpr float kButtonClickVolume = 0.25f;  // SimpleSoundInstance.forUI(event, pitch) default volume
constexpr float kPitchMin = 0.5f;            // SoundEngine.PITCH_MIN / PITCH_MAX
constexpr float kPitchMax = 2.0f;

// The file an entry of sounds.json names: "block/beep" is the game's own assets/minecraft/sounds/block/beep.ogg, and a namespaced one ("mymod:block/beep", as a mod's
// sounds.json lists it) is assets/mymod/sounds/block/beep.ogg - which is what lets a mod ship its own sound files instead of putting them among the game's.
ResourceLocation soundFileFor(const std::string& name) {
    const ResourceLocation id = ResourceLocation::parse(name);
    return ResourceLocation(id.ns, "sounds/" + id.path + ".ogg");
}

}  // namespace

SoundSystem::SoundSystem(const ResourceManager& resources, AudioEngine& engine,
                         const GameOptions& options, std::uint32_t seed)
    : SoundSystem(resources, engine, options, seed, SoundRegistry::load(resources)) {}

SoundSystem::SoundSystem(const ResourceManager& resources, AudioEngine& engine,
                         const GameOptions& options, std::uint32_t seed, SoundRegistry registry)
    : resources_(resources),
      engine_(engine),
      options_(options),
      registry_(std::move(registry)),
      rng_(seed) {}

void SoundSystem::reloadResources(std::optional<SoundRegistry> registry, const ResourceManager& next) {
    if (registry) registry_ = std::move(*registry);
    for (auto it = cache_.begin(); it != cache_.end();) {
        const ResourceLocation file = soundFileFor(it->first);
        const bool changed = !it->second || resources_.providers(file) != next.providers(file);
        it = changed ? cache_.erase(it) : std::next(it);  // misses are forgotten too: they may exist now
    }
}

float SoundSystem::calculateVolume(float instanceVolume, SoundSource source) const {
    const float category = std::clamp(static_cast<float>(options_.finalVolume(source)), 0.0f, 1.0f);
    return std::clamp(instanceVolume, 0.0f, 1.0f) * category;
}

std::shared_ptr<const PcmSound> SoundSystem::loadSound(const std::string& name) {
    if (const auto it = cache_.find(name); it != cache_.end()) return it->second;
    std::shared_ptr<const PcmSound> sound;
    if (const auto bytes = resources_.readBytes(soundFileFor(name))) {
        if (auto decoded = decodeOgg(*bytes)) sound = std::make_shared<PcmSound>(std::move(*decoded));
    }
    cache_.emplace(name, sound);  // cache misses too, so a missing file is only tried once
    return sound;
}

void SoundSystem::computeSpatialGain(const std::array<double, 3>& pos, float baseVolume,
                                     SoundSource source, int attenuationDistance,
                                     float& outL, float& outR) const {
    const float masterGain = calculateVolume(baseVolume, source);
    if (!hasListener_ || masterGain <= 0.0f) {
        outL = outR = masterGain;
        return;
    }
    const double dx = pos[0] - listenerPos_[0];
    const double dy = pos[1] - listenerPos_[1];
    const double dz = pos[2] - listenerPos_[2];
    const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double baseRange = static_cast<double>(std::max(1, attenuationDistance));
    const double range = baseRange * static_cast<double>(std::max(1.0f, baseVolume));
    if (distance >= range) {
        outL = outR = 0.0f;
        return;
    }
    const float atten = static_cast<float>(1.0 - std::max(0.0, distance - 1.0) / std::max(1.0, range - 1.0));
    const float gain = masterGain * atten;
    const double horiz = std::sqrt(dx * dx + dz * dz);
    if (horiz < 1e-4) {
        outL = outR = gain;
        return;
    }
    // Facing vector for MC yaw (0 = +z, +90 = -x): forward = (-sin, cos), right = (-cos, -sin).
    const double rad = static_cast<double>(listenerYawDegrees_) * 0.017453292519943295;
    const double rightX = -std::cos(rad);
    const double rightZ = -std::sin(rad);
    const double pan = std::clamp((dx * rightX + dz * rightZ) / horiz, -1.0, 1.0);
    // Equal-power stereo curve with slight blend so sounds don't vanish completely in one ear.
    const double angle = (pan * 0.85 + 1.0) * 0.7853981633974483;  // (p*0.85 + 1) * pi/4
    outL = gain * static_cast<float>(std::cos(angle) * 1.15);
    outR = gain * static_cast<float>(std::sin(angle) * 1.15);
    outL = std::clamp(outL, 0.0f, 1.0f);
    outR = std::clamp(outR, 0.0f, 1.0f);
}

std::uint64_t SoundSystem::play(const std::string& event, SoundSource source, float volume,
                                float pitch) {
    const auto picked = registry_.pick(event, rng_);
    if (!picked) return 0;
    const float gain = calculateVolume(volume * picked->volume, source);
    if (gain <= 0.0f) return 0;  // silent sounds are not started
    const float clampedPitch = std::clamp(pitch * picked->pitch, kPitchMin, kPitchMax);
    std::uint64_t id = 0;
    if (picked->stream) {
        if (auto bytes = resources_.readBytes(soundFileFor(picked->name))) {
            if (auto stream = OggStream::open(std::move(*bytes))) {
                id = engine_.playStream(std::move(stream), gain, gain, clampedPitch);
            }
        }
    }
    if (id == 0) {
        const auto sound = loadSound(picked->name);
        if (!sound) return 0;
        id = engine_.playSoundPanned(sound, gain, gain, clampedPitch);
    }
    if (id != 0) {
        played_.push_back({id, event, source, false, {}, volume * picked->volume, picked->attenuationDistance});
        if (played_.size() > 256) played_.pop_front();
    }
    return id;
}

std::uint64_t SoundSystem::playAt(const std::string& event, SoundSource source, float volume,
                                  float pitch, const std::array<double, 3>& pos) {
    const auto picked = registry_.pick(event, rng_);
    if (!picked) return 0;
    const float baseVol = volume * picked->volume;
    float gainL = 0.0f, gainR = 0.0f;
    computeSpatialGain(pos, baseVol, source, picked->attenuationDistance, gainL, gainR);
    if (gainL <= 0.0f && gainR <= 0.0f) return 0;
    const float clampedPitch = std::clamp(pitch * picked->pitch, kPitchMin, kPitchMax);
    std::uint64_t id = 0;
    if (picked->stream) {
        if (auto bytes = resources_.readBytes(soundFileFor(picked->name))) {
            if (auto stream = OggStream::open(std::move(*bytes))) {
                id = engine_.playStream(std::move(stream), gainL, gainR, clampedPitch);
            }
        }
    }
    if (id == 0) {
        const auto sound = loadSound(picked->name);
        if (!sound) return 0;
        id = engine_.playSoundPanned(sound, gainL, gainR, clampedPitch);
    }
    if (id != 0) {
        played_.push_back({id, event, source, true, pos, baseVol, picked->attenuationDistance});
        if (played_.size() > 256) played_.pop_front();
    }
    return id;
}

void SoundSystem::updateListener(const std::array<double, 3>& pos, float yawDegrees) {
    hasListener_ = true;
    listenerPos_ = pos;
    listenerYawDegrees_ = yawDegrees;
    engine_.pumpStreams();
    refreshVoiceGains();
}

void SoundSystem::refreshVoiceGains() {
    for (PlayedVoice& voice : played_) {
        if (voice.id == 0) continue;
        if (!engine_.isSoundActive(voice.id)) {
            voice.id = 0;
            continue;
        }
        if (voice.positional) {
            float gainL = 0.0f, gainR = 0.0f;
            computeSpatialGain(voice.pos, voice.baseVolume, voice.source, voice.attenuationDistance, gainL, gainR);
            engine_.setSoundGain(voice.id, gainL, gainR);
        } else {
            const float g = calculateVolume(voice.baseVolume, voice.source);
            engine_.setSoundGain(voice.id, g, g);
        }
    }
}

// /stopsound: everything this system started that matches. A voice that has already finished is simply no longer there; the engine
// is asked, so the count is what was really stopped.
int SoundSystem::stopWhere(const std::string& event, const std::string& sourceName) {
    int stopped = 0;
    for (PlayedVoice& voice : played_) {
        if (voice.id == 0) continue;
        if (!event.empty() && voice.event != event) continue;
        if (!sourceName.empty() && sourceName != soundSourceName(voice.source)) continue;
        if (!engine_.isSoundActive(voice.id)) {
            voice.id = 0;
            continue;
        }
        engine_.stopSound(voice.id);
        voice.id = 0;
        ++stopped;
    }
    return stopped;
}

void SoundSystem::playButtonClick() {
    play("ui.button.click", SoundSource::Ui, kButtonClickVolume, 1.0f);
}

SoundSystem::MusicStatus SoundSystem::startMusic(const std::string& event) {
    const auto picked = registry_.pick(event, rng_);
    if (!picked) return MusicStatus::NotStarted;

    // A track is several megabytes: play a loose file from disk, and only hold what a pack has to unpack.
    std::unique_ptr<OggStream> stream;
    if (const auto file = resources_.looseFile(soundFileFor(picked->name))) {
        stream = OggStream::openFile(*file);
    } else if (auto bytes = resources_.readBytes(soundFileFor(picked->name))) {
        stream = OggStream::open(std::move(*bytes));
    }
    if (!stream) return MusicStatus::NotStarted;

    musicTrack_ = picked->name;
    musicEntryVolume_ = picked->volume;
    const float gain = calculateVolume(musicEntryVolume_, SoundSource::Music);
    engine_.playMusic(std::move(stream), gain);
    return gain > 0.0f ? MusicStatus::Started : MusicStatus::StartedSilently;
}

void SoundSystem::fadeOutMusic(float seconds) {
    engine_.fadeOutMusic(seconds);
    musicTrack_.clear();
}

void SoundSystem::stopMusic() {
    engine_.stopMusic();
    musicTrack_.clear();
}

void SoundSystem::refreshMusicGain() {
    if (engine_.musicPlaying()) {
        engine_.setMusicVolume(calculateVolume(musicEntryVolume_, SoundSource::Music));
    }
}

const char* SoundSystem::previewEvent(SoundSource source) {
    switch (source) {
        case SoundSource::Records: return "block.note_block.guitar";
        case SoundSource::Weather: return "entity.lightning_bolt.thunder";
        case SoundSource::Blocks: return "block.grass.place";
        case SoundSource::Hostile: return "entity.zombie.ambient";
        case SoundSource::Neutral: return "entity.cow.ambient";
        case SoundSource::Players: return "entity.generic.eat";
        case SoundSource::Ambient: return "ambient.cave";
        case SoundSource::Ui: return "ui.button.click";
        default: return "";  // master, music and voice have no preview
    }
}

void SoundSystem::preview(SoundSource source, float value) {
    // SoundPreviewHandler.preview: moving to another category stops the running preview; a new
    // one only starts when none is playing.
    if (source != previewSource_ && previewId_ != 0) engine_.stopSound(previewId_);
    previewSource_ = source;
    if (previewId_ != 0 && engine_.isSoundActive(previewId_)) return;

    const std::string event = previewEvent(source);
    if (event.empty()) return;
    // The preview is a UI sound whose instance volume is the slider's new value.
    previewId_ = play(event, SoundSource::Ui, value, 1.0f);
}

void SoundSystem::onVolumeChanged(SoundSource source, double newValue) {
    if (source == SoundSource::Master || source == SoundSource::Music) refreshMusicGain();
    refreshVoiceGains();
    preview(source, static_cast<float>(newValue));
}

}  // namespace falcon
