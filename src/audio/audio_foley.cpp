#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "solengine/audio_foley.hpp"
#include "eatsbits/eatscript/evaluator.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>

namespace solengine {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = 1.5707963267948966f;

inline AudioFoleyEngine::BiquadCoeffs makeBandpass(float f0, float Q, float sr) noexcept {
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float alpha = std::sin(w0) / (2.0f * std::max(0.1f, Q));
    float a0 = 1.0f + alpha;
    return {
        alpha / a0,
        0.0f,
        -alpha / a0,
        (-2.0f * std::cos(w0)) / a0,
        (1.0f - alpha) / a0
    };
}

inline AudioFoleyEngine::BiquadCoeffs makeHighpass(float f0, float Q, float sr) noexcept {
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float alpha = std::sin(w0) / (2.0f * std::max(0.1f, Q));
    float cosw = std::cos(w0);
    float a0 = 1.0f + alpha;
    float b0 = (1.0f + cosw) * 0.5f;
    return {
        b0 / a0,
        -(1.0f + cosw) / a0,
        b0 / a0,
        (-2.0f * cosw) / a0,
        (1.0f - alpha) / a0
    };
}

inline AudioFoleyEngine::BiquadCoeffs makeLowpass(float f0, float Q, float sr) noexcept {
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float alpha = std::sin(w0) / (2.0f * std::max(0.1f, Q));
    float cosw = std::cos(w0);
    float a0 = 1.0f + alpha;
    float b1 = 1.0f - cosw;
    float b0 = b1 * 0.5f;
    return {
        b0 / a0,
        b1 / a0,
        b0 / a0,
        (-2.0f * cosw) / a0,
        (1.0f - alpha) / a0
    };
}

inline AudioFoleyEngine::BiquadCoeffs makeHighshelf(float f0, float gainDb, float sr) noexcept {
    float A = std::pow(10.0f, gainDb / 40.0f);
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw * 0.70710678f; // S = 1
    float sqrtA2Alpha = 2.0f * std::sqrt(A) * alpha;

    float a0 = (A + 1.0f) - (A - 1.0f) * cosw + sqrtA2Alpha;
    float b0 = A * ((A + 1.0f) + (A - 1.0f) * cosw + sqrtA2Alpha);
    float b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosw);
    float b2 = A * ((A + 1.0f) + (A - 1.0f) * cosw - sqrtA2Alpha);
    float a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cosw);
    float a2 = (A + 1.0f) - (A - 1.0f) * cosw - sqrtA2Alpha;

    return {
        b0 / a0,
        b1 / a0,
        b2 / a0,
        a1 / a0,
        a2 / a0
    };
}

inline AudioFoleyEngine::BiquadCoeffs makeLowshelf(float f0, float gainDb, float sr) noexcept {
    float A = std::pow(10.0f, gainDb / 40.0f);
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw * 0.70710678f; // S = 1
    float sqrtA2Alpha = 2.0f * std::sqrt(A) * alpha;

    float a0 = (A + 1.0f) + (A - 1.0f) * cosw + sqrtA2Alpha;
    float b0 = A * ((A + 1.0f) - (A - 1.0f) * cosw + sqrtA2Alpha);
    float b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosw);
    float b2 = A * ((A + 1.0f) - (A - 1.0f) * cosw - sqrtA2Alpha);
    float a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cosw);
    float a2 = (A + 1.0f) + (A - 1.0f) * cosw - sqrtA2Alpha;

    return {
        b0 / a0,
        b1 / a0,
        b2 / a0,
        a1 / a0,
        a2 / a0
    };
}

inline AudioFoleyEngine::BiquadCoeffs makeNotch(float f0, float Q, float sr) noexcept {
    float w0 = kTwoPi * std::clamp(f0, 20.0f, sr * 0.45f) / sr;
    float alpha = std::sin(w0) / (2.0f * std::max(0.1f, Q));
    float cosw = std::cos(w0);
    float a0 = 1.0f + alpha;
    return {
        1.0f / a0,
        (-2.0f * cosw) / a0,
        1.0f / a0,
        (-2.0f * cosw) / a0,
        (1.0f - alpha) / a0
    };
}

    // 16th-order Linear Predictive Coding coefficients trained on high-passed (>800Hz) cardsounds/deal-series.wav
    // Captures crisp cellulose friction formants (3.2kHz - 11.6kHz) without sub-bass room rumble
    static constexpr std::array<float, 16> kLpcDeal = {
        -1.168223f, +1.387953f, -1.097906f, +1.122381f, -0.722576f, +0.756491f, -0.510131f, +0.565147f,
        -0.340207f, +0.447785f, -0.235281f, +0.312767f, -0.165578f, +0.212225f, -0.070013f, +0.085553f
    };
    static constexpr float kLpcDealGain = 0.0811f;

void miniaudioCallback(ma_device* pDevice, void* pOutput, const void* /*pInput*/, ma_uint32 frameCount) {
    auto* engine = static_cast<AudioFoleyEngine*>(pDevice->pUserData);
    if (engine && pOutput) {
        engine->mixSamples(static_cast<float*>(pOutput), frameCount, pDevice->sampleRate);
    }
}
} // namespace

AudioFoleyEngine::AudioFoleyEngine() {
    velvetNoiseBuffer_.resize(kNoiseBufferSize, 0.0f);
    continuousNoiseBuffer_.resize(kNoiseBufferSize, 0.0f);
    regenerateVelvetBuffer(4200.0f, 48000.0f);
    generateContinuousNoise(48000.0f);

    populateDefaultBank(soundBanks_[0]);
    soundBanks_[1] = soundBanks_[0];
    activeBankIndex_.store(0, std::memory_order_relaxed);
}

AudioFoleyEngine::~AudioFoleyEngine() {
    shutdown();
}

void AudioFoleyEngine::regenerateVelvetBuffer(float density, float sampleRate) {
    if (velvetNoiseBuffer_.size() < kNoiseBufferSize) {
        velvetNoiseBuffer_.resize(kNoiseBufferSize, 0.0f);
    }
    std::fill(velvetNoiseBuffer_.begin(), velvetNoiseBuffer_.end(), 0.0f);
    const float avgInterval = sampleRate / std::clamp(density, 500.0f, 20000.0f);
    size_t cursor = 0;
    while (cursor < velvetNoiseBuffer_.size()) {
        float randVal = static_cast<float>(nextNoise() * 0.5f + 0.5f);
        size_t step = static_cast<size_t>(avgInterval * (0.55f + randVal * 0.90f));
        cursor += std::max<size_t>(1, step);
        if (cursor < velvetNoiseBuffer_.size()) {
            float sign = (nextNoise() > 0.0f) ? 1.0f : -1.0f;
            float amp = 0.5f + std::abs(nextNoise()) * 0.5f;
            velvetNoiseBuffer_[cursor] = sign * amp;
        }
    }
}

void AudioFoleyEngine::generateContinuousNoise(float /*sampleRate*/) {
    if (continuousNoiseBuffer_.size() < kNoiseBufferSize) {
        continuousNoiseBuffer_.resize(kNoiseBufferSize, 0.0f);
    }
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
    for (size_t i = 0; i < continuousNoiseBuffer_.size(); ++i) {
        float white = nextNoise();
        b0 = 0.99765f * b0 + white * 0.0990460f;
        b1 = 0.96300f * b1 + white * 0.1600000f;
        b2 = 0.57000f * b2 + white * 0.5692600f;
        continuousNoiseBuffer_[i] = (b0 + b1 + b2 + white * 0.5362f) * 0.15f;
    }
}

void AudioFoleyEngine::populateDefaultBank(FoleySoundBank& bank) {
    bank.masterVariance = 1.0f;
    bank.physicalParams = {4200.0f, 0.85f, 5.0f, 0.00018f, 7500.0f, 3200.0f, 0.0f, 1.5f, 0.30f};
    bank.customSounds.clear();
    bank.customSequences.clear();

    // Tap/Snap baseline (Physical Card Tap modeled from cardsounds/card-tap.wav)
    {
        auto& sn = bank.coreSounds[FoleySound::Snap];
        sn.name = "snap";
        sn.soundId = FoleySound::Snap;
        sn.isCustom = false;
        sn.hasModalResonators = false;
        sn.durationBase = 0.042f;
        sn.durationDev = 0.16f;
        sn.gainBase = 1.0f;
        sn.gainDev = 0.07f;
        sn.panBase = 0.0f;
        sn.panDev = 0.04f;
    }

    // Deal baseline (Quick deal: Snap + trailing slide)
    {
        auto& d = bank.coreSounds[FoleySound::Deal];
        d.name = "deal";
        d.soundId = FoleySound::Deal;
        d.isCustom = false;
        d.hasModalResonators = false;
        d.durationBase = 0.22f;
        d.durationDev = 0.12f;
        d.gainBase = 1.0f;
        d.gainDev = 0.05f;
        d.panBase = 0.0f;
        d.panDev = 0.05f;
    }

    // Place baseline (Table Drop / Thud, modeled from cardsounds/place.wav)
    {
        auto& p = bank.coreSounds[FoleySound::Place];
        p.name = "place";
        p.soundId = FoleySound::Place;
        p.isCustom = false;
        p.hasModalResonators = false;
        p.durationBase = 0.055f;
        p.durationDev = 0.08f;
        p.gainBase = 1.0f;
        p.gainDev = 0.05f;
        p.panBase = 0.0f;
        p.panDev = 0.04f;
    }

    // Shuffle baseline (Riffle cascade)
    {
        auto& sh = bank.coreSounds[FoleySound::Shuffle];
        sh.name = "shuffle";
        sh.soundId = FoleySound::Shuffle;
        sh.isCustom = false;
        sh.durationBase = 0.52f;
        sh.durationDev = 0.08f;
        sh.gainBase = 1.0f;
        sh.gainDev = 0.05f;
        sh.panBase = 0.0f;
        sh.panDev = 0.10f;
    }

    // Texas Pitch baseline (Dealing flurry)
    {
        auto& tp = bank.coreSounds[FoleySound::TexasPitch];
        tp.name = "texas_pitch";
        tp.soundId = FoleySound::TexasPitch;
        tp.isCustom = false;
        tp.durationBase = 0.70f;
        tp.durationDev = 0.06f;
        tp.gainBase = 1.0f;
        tp.gainDev = 0.05f;
        tp.panBase = 0.0f;
        tp.panDev = 0.08f;
    }

    // Flip baseline (Turnover flip)
    {
        auto& fl = bank.coreSounds[FoleySound::Flip];
        fl.name = "flip";
        fl.soundId = FoleySound::Flip;
        fl.isCustom = false;
        fl.durationBase = 0.18f;
        fl.durationDev = 0.08f;
        fl.gainBase = 1.0f;
        fl.gainDev = 0.05f;
        fl.panBase = 0.0f;
        fl.panDev = 0.05f;
    }

    // Slide baseline (Velvet baize slide)
    {
        auto& sl = bank.coreSounds[FoleySound::Slide];
        sl.name = "slide";
        sl.soundId = FoleySound::Slide;
        sl.isCustom = false;
        sl.durationBase = 0.22f;
        sl.durationDev = 0.12f;
        sl.gainBase = 1.0f;
        sl.gainDev = 0.05f;
        sl.panBase = 0.0f;
        sl.panDev = 0.05f;
    }

    // Spectre Whisper baseline
    {
        auto& sp = bank.coreSounds[FoleySound::SpectreWhisper];
        sp.name = "spectre";
        sp.soundId = FoleySound::SpectreWhisper;
        sp.isCustom = false;
        sp.durationBase = 0.350f;
        sp.durationDev = 0.05f;
        sp.gainBase = 1.0f;
        sp.gainDev = 0.05f;
        sp.panBase = 0.0f;
        sp.panDev = 0.08f;

        auto& mt = bank.coreSounds[FoleySound::MagicTine];
        mt.name = "magictine";
        mt.soundId = FoleySound::MagicTine;
        mt.isCustom = false;
        mt.durationBase = 0.14f;
        mt.durationDev = 0.03f;
        mt.gainBase = 0.75f;
        mt.gainDev = 0.10f;
        mt.panBase = 0.0f;
        mt.panDev = 0.20f;
    }

    // Drag baseline (Low-pass filtered wind-like card drag)
    {
        auto& dr = bank.coreSounds[FoleySound::Drag];
        dr.name = "drag";
        dr.soundId = FoleySound::Drag;
        dr.isCustom = false;
        dr.durationBase = 0.14f;
        dr.durationDev = 0.12f;
        dr.gainBase = 1.0f;
        dr.gainDev = 0.06f;
        dr.panBase = 0.0f;
        dr.panDev = 0.04f;
    }

    // Classic sequence structures preserved for custom script backward compatibility
    {
        auto& shSeq = bank.coreSequences[FoleySound::Shuffle];
        shSeq.name = "shuffle";
        shSeq.sequenceId = FoleySound::Shuffle;
        shSeq.isCustom = false;
        shSeq.minFlips = 6;
        shSeq.maxFlips = 8;
        shSeq.baseGapSec = 0.056f;
        shSeq.gapDev = 0.15f;
        shSeq.dealToPlaceDelaySec = 0.036f;
        shSeq.dealToPlaceDelayDev = 0.10f;
        shSeq.doubleDropChance = 0.25f;
        shSeq.doubleDropMinSec = 0.008f;
        shSeq.doubleDropMaxSec = 0.014f;
        shSeq.stereoAlternation = 0.12f;
        shSeq.introSoundId = FoleySound::Slide;
        shSeq.introGain = 0.90f;
        shSeq.interspersedSoundId = FoleySound::Slide;
        shSeq.interspersedChance = 0.40f;
        shSeq.interspersedMaxCount = 3;
    }

    {
        auto& flSeq = bank.coreSequences[FoleySound::Flip];
        flSeq.name = "flip";
        flSeq.sequenceId = FoleySound::Flip;
        flSeq.isCustom = false;
        flSeq.dealToPlaceDelaySec = 0.048f;
        flSeq.dealToPlaceDelayDev = 0.12f;
    }
}

void AudioFoleyEngine::resetToDefaults() {
    uint32_t inactiveIdx = 1 - activeBankIndex_.load(std::memory_order_relaxed);
    populateDefaultBank(soundBanks_[inactiveIdx]);
    regenerateVelvetBuffer(soundBanks_[inactiveIdx].physicalParams.velvetDensity);
    masterVariance_.store(1.0f, std::memory_order_relaxed);
    activeBankIndex_.store(inactiveIdx, std::memory_order_release);
}

void AudioFoleyEngine::setPhysicalParams(const PhysicalAcousticParams& params) {
    uint32_t inactiveIdx = 1 - activeBankIndex_.load(std::memory_order_relaxed);
    FoleySoundBank& targetBank = soundBanks_[inactiveIdx];
    targetBank = soundBanks_[activeBankIndex_.load(std::memory_order_relaxed)];
    targetBank.physicalParams = params;
    regenerateVelvetBuffer(params.velvetDensity);
    activeBankIndex_.store(inactiveIdx, std::memory_order_release);
}

PhysicalAcousticParams AudioFoleyEngine::getPhysicalParams() const noexcept {
    const auto& bank = soundBanks_[activeBankIndex_.load(std::memory_order_relaxed)];
    return bank.physicalParams;
}

void AudioFoleyEngine::applyPreset(const std::string& presetName) {
    std::string lower;
    for (char c : presetName) lower += static_cast<char>(std::tolower(c));
    PhysicalAcousticParams p = getPhysicalParams();

    if (lower == "casino" || lower == "casino_baize" || lower == "default") {
        p = {4200.0f, 0.85f, 5.0f, 0.00018f, 7500.0f, 3200.0f};
    } else if (lower == "glass" || lower == "crystal") {
        loadFromEatsFile("sounds/glass_crystal.eats");
        return;
    } else if (lower == "plastic" || lower == "copag" || lower == "copag_plastic") {
        p = {6000.0f, 1.40f, 9.0f, 0.00009f, 13500.0f, 4800.0f};
    } else if (lower == "bicycle" || lower == "vintage_bicycle" || lower == "paper") {
        p = {2200.0f, 0.70f, -1.5f, 0.00026f, 4800.0f, 2350.0f};
    } else if (lower == "futuristic" || lower == "cyberdeck" || lower == "scifi") {
        p = {4800.0f, 1.15f, 8.5f, 0.00035f, 12500.0f, 4200.0f, 0.00055f, 1.8f, 0.38f};
    }
    setPhysicalParams(p);
}

bool AudioFoleyEngine::init(bool enableHardwareDevice) {
    if (initialized_) return true;

    // Check for optional default soundpack script on disk
    loadFromEatsFile("sounds/default.eats");

    if (!enableHardwareDevice) {
        initialized_ = true;
        return true;
    }

    auto* device = new ma_device{};
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format   = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate        = 48000;
    config.dataCallback      = miniaudioCallback;
    config.pUserData         = this;

    if (ma_device_init(nullptr, &config, device) != MA_SUCCESS) {
        delete device;
        initialized_ = true;
        return false;
    }

    ma_device_start(device);
    maDevicePtr_ = device;
    initialized_ = true;
    return true;
}

void AudioFoleyEngine::shutdown() {
    if (maDevicePtr_) {
        auto* device = static_cast<ma_device*>(maDevicePtr_);
        ma_device_uninit(device);
        delete device;
        maDevicePtr_ = nullptr;
    }
    initialized_ = false;
}

void AudioFoleyEngine::triggerSound(uint16_t soundId, float intensity, float pan, float pitchScale, float posY, float posZ) {
    uint32_t w = writeIdx_.load(std::memory_order_relaxed);
    uint32_t r = readIdx_.load(std::memory_order_acquire);
    if (w - r < kQueueCapacity) {
        cmdQueue_[w % kQueueCapacity] = {soundId, intensity, pan, pitchScale, std::clamp(posY, 0.0f, 1.0f), std::clamp(posZ, 0.0f, 1.0f)};
        writeIdx_.store(w + 1, std::memory_order_release);
    }
}

void AudioFoleyEngine::allocateVoice(const Voice& v) noexcept {
    Voice assigned = v;
    assigned.posY = currentTriggerPosY_;
    assigned.posZ = currentTriggerPosZ_;

    // 3D Top-Down Card Table Spatializer (listener head at bottom-center above the felt)
    const float sr = (lastAcousticSampleRate_ > 8000.0f) ? lastAcousticSampleRate_ : 48000.0f;
    const float openAir = currentOpenAirAmount_;
    const float px = std::clamp(assigned.pan, -1.0f, 1.0f) * 0.56f;
    const float dy = 0.34f + (1.0f - std::clamp(assigned.posY, 0.0f, 1.0f)) * 0.72f; // 0.34m near bottom .. 1.06m far top
    const float dz = std::max(0.18f, 0.68f - std::clamp(assigned.posZ, 0.0f, 1.0f) * 0.28f);
    const float dist = std::sqrt(px * px + dy * dy + dz * dz);
    constexpr float kRefDist = 0.88f;

    // 1. Environment-aware 3D distance attenuation (steeper free-field drop-off in open air)
    const float rolloffExp = 0.28f + openAir * 0.46f;
    const float distAtten = std::clamp(std::pow(kRefDist / std::max(0.42f, dist), rolloffExp), 0.56f, 1.16f);

    // 2. True horizontal azimuth from listener -> constant-power ILD panning
    const float azimuth = std::atan2(px, dy);
    const float sinAz = std::clamp(std::sin(azimuth) * 1.18f, -0.92f, 0.92f);
    const float panAngle = (sinAz + 1.0f) * 0.25f * kPi;
    assigned.gainL = std::cos(panAngle) * distAtten * 0.72f;
    assigned.gainR = std::sin(panAngle) * distAtten * 0.72f;

    // 3. Micro-ITD (Interaural Time Difference: 0..0.32ms -> 0..15 samples at 48kHz)
    const float absSinAz = std::abs(sinAz);
    const float itdSec = absSinAz * 0.00032f;
    assigned.itdDelaySamples = static_cast<uint8_t>(std::clamp(std::round(itdSec * sr), 0.0f, static_cast<float>(Voice::kItdBufferSize - 2)));
    assigned.itdDelayRight = (sinAz < 0.0f); // Sound on left arrives slightly later at right ear

    // 4. Far-ear head-shadow lowpass (gentle 9-16kHz roll-off on the shadowed ear)
    if (absSinAz > 0.12f) {
        const float shadowCut = 16500.0f - absSinAz * 7800.0f;
        const float rc = 1.0f / (kTwoPi * std::max(4500.0f, shadowCut));
        const float dt = 1.0f / sr;
        assigned.headShadowAlpha = std::clamp(dt / (rc + dt), 0.22f, 1.0f);
    } else {
        assigned.headShadowAlpha = 1.0f;
    }

    // 5. Distance-dependent air absorption (stronger in OpenAir so far deals/places feel authentically open-air)
    const float farFactor = std::clamp((dist - 0.75f) / 0.65f, 0.0f, 1.0f);
    if (farFactor > 0.05f && (openAir > 0.1f || farFactor > 0.35f)) {
        const float airCut = 16500.0f - farFactor * (2200.0f + openAir * 5200.0f);
        const float rc = 1.0f / (kTwoPi * std::max(6000.0f, airCut));
        const float dt = 1.0f / sr;
        assigned.distAirAlpha = std::clamp(dt / (rc + dt), 0.28f, 1.0f);
    } else {
        assigned.distAirAlpha = 1.0f;
    }

    for (auto& slot : voices_) {
        if (!slot.active) {
            slot = assigned;
            return;
        }
    }
    // All voices busy: steal the voice closest to finishing its duration
    size_t oldestIdx = 0;
    float maxNormAge = -1.0f;
    for (size_t i = 0; i < voices_.size(); ++i) {
        float normAge = voices_[i].ageSec / std::max(0.001f, voices_[i].durationSec);
        if (normAge > maxNormAge) {
            maxNormAge = normAge;
            oldestIdx = i;
        }
    }
    voices_[oldestIdx] = assigned;
}

void AudioFoleyEngine::handleTrigger(uint16_t soundId, float intensity, float pan, float sampleRate,
                                     float pitchScale, float posY, float posZ) noexcept {
    currentTriggerPosY_ = std::clamp(posY, 0.0f, 1.0f);
    currentTriggerPosZ_ = std::clamp(posZ, 0.0f, 1.0f);
    const float sr = (sampleRate > 8000.0f) ? sampleRate : 48000.0f;
    const auto& bank = soundBanks_[activeBankIndex_.load(std::memory_order_acquire)];
    const float varScale = masterVariance_.load(std::memory_order_relaxed);
    const auto& pp = bank.physicalParams;
    const float trigPitch = std::clamp(pitchScale, 0.55f, 1.85f);

    // Helper to spawn a procedural Snap voice
    auto makeSnapVoice = [&](float delay, float amp, float pitchMod = 1.0f, float voicePan = 0.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::Snap;
        v.soundId = FoleySound::Snap;
        v.delaySec = std::max(0.0f, delay);
        v.durationSec = std::clamp(0.042f + std::abs(nextNoise()) * 0.008f * varScale, 0.035f, 0.060f);
        v.intensity = amp;
        v.pitchMod = pitchMod;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = 1.0f + (nextNoise() * 0.12f * varScale);

        float finalFreq = pp.cardRigidityFreq * v.pitchMod;
        float feltCutoff = pp.feltDampingCutoff * (1.0f + nextNoise() * 0.08f * varScale);
        float airBoost = pp.airBoostDb + nextNoise() * 0.8f * varScale;
        float combDelay = pp.combDelayTime * (1.0f + nextNoise() * 0.06f * varScale);

        v.biquad1.c = makeLowpass(feltCutoff, 0.707f, sr); // Felt cutoff
        v.biquad2.c = makeBandpass(finalFreq, 4.2f, sr);   // Snap bandpass
        v.biquad3.c = makeHighshelf(8000.0f, airBoost, sr); // Air presence shelf
        v.biquad4.c = makeHighpass(6500.0f, 0.707f, sr);   // Dirac HP
        v.biquad5.c = makeLowpass(feltCutoff, 0.707f, sr);
        v.combDelaySamples = std::clamp(combDelay * sr, 1.0f, static_cast<float>(Voice::kCombBufferSize - 4));
        v.lfoPhase = static_cast<float>(nextRng() % 1000) * 0.006283f;

        v.triFreq = finalFreq * 0.55f;
        float triSamples = std::max(1.0f, 0.022f * sr);
        v.triFreqStep = std::pow(130.0f / std::max(1.0f, v.triFreq), 1.0f / triSamples);

        v.diracFreq = 9400.0f * v.pitchMod;
        float diracSamples = std::max(1.0f, 0.0025f * sr);
        v.diracFreqStep = std::pow(1800.0f / std::max(1.0f, v.diracFreq), 1.0f / diracSamples);
        return v;
    };

    // Helper to spawn a procedural Card Tap voice modeled from cardsounds/card-tap.wav
    // Physical phenomenon: Crisp 5.05kHz/6.65kHz/3.45kHz cardstock tap transient with subtle micro-bounce,
    // 950Hz card body knock, and warm 74Hz->54Hz finger/table coupling thump.
    auto makeTapVoice = [&](float delay, float amp, float pitchMod = 1.0f, float lengthScale = 1.0f, float voicePan = 0.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::Tap;
        v.soundId = FoleySound::Snap;
        v.delaySec = std::max(0.0f, delay);
        v.tapLengthScale = std::clamp(lengthScale, 0.70f, 1.38f);
        v.durationSec = std::clamp(0.042f * v.tapLengthScale, 0.028f, 0.060f);
        v.intensity = amp;
        v.pitchMod = std::clamp(pitchMod, 0.60f, 1.65f);
        v.pan = std::clamp(voicePan + nextNoise() * 0.030f * varScale, -1.0f, 1.0f);

        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = std::clamp(v.pitchMod * (1.0f + nextNoise() * 0.06f * varScale), 0.80f, 1.25f);
        v.continuousIdx = static_cast<float>(nextRng() % kNoiseBufferSize);

        const float rigidityRatio = std::clamp(pp.cardRigidityFreq / 3200.0f, 0.55f, 1.85f);
        const float dampingRatio  = std::clamp(pp.feltDampingCutoff / 7500.0f, 0.45f, 1.85f);
        const float edgeRatio     = std::clamp(pp.edgeSnapCrispness / 0.90f, 0.40f, 1.85f);

        // Surface & open-air damping for Tap (avoids hard indoor tabletop resonance on sand/moss/beach)
        const SurfaceAcousticMaterial tapSurf = surfaceMaterial_.load(std::memory_order_relaxed);
        float tapSurfFreq = 1.0f;
        float tapSurfQ = 1.0f;
        float tapSurfBounce = 1.0f;
        float tapSurfThump = 1.0f;
        float tapSurfLen = 1.0f - currentOpenAirAmount_ * 0.16f;
        switch (tapSurf) {
            case SurfaceAcousticMaterial::Sand:
                tapSurfFreq = 0.85f;
                tapSurfQ = 0.62f;      // Broaden Q so sand tap never rings like a resonant filter
                tapSurfBounce = 0.20f; // No hard-table micro-bounce on sand
                tapSurfThump = 0.14f;
                tapSurfLen *= 0.84f;
                break;
            case SurfaceAcousticMaterial::Moss:
                tapSurfFreq = 0.80f;
                tapSurfQ = 0.68f;
                tapSurfBounce = 0.30f;
                tapSurfThump = 0.35f;
                tapSurfLen *= 0.88f;
                break;
            case SurfaceAcousticMaterial::Stone:
            case SurfaceAcousticMaterial::Metal:
                tapSurfFreq = 1.14f;
                tapSurfBounce = 1.18f;
                tapSurfThump = 0.25f;
                break;
            default: break;
        }
        v.tapLengthScale = std::clamp(v.tapLengthScale * tapSurfLen, 0.58f, 1.38f);
        v.durationSec = std::clamp(0.042f * v.tapLengthScale, 0.022f, 0.060f);

        const float tapFreqScale  = v.pitchMod * tapSurfFreq * (0.35f + 0.65f * rigidityRatio);

        float mainFreq = std::clamp(5050.0f * tapFreqScale * (1.0f + nextNoise() * 0.03f * varScale), 2200.0f, 9200.0f);
        float airFreq  = std::clamp(6650.0f * tapFreqScale * (0.60f + 0.40f * dampingRatio) * (1.0f + nextNoise() * 0.04f * varScale), 3000.0f, 12500.0f);
        float snapFreq = std::clamp(3450.0f * tapFreqScale * (1.0f + nextNoise() * 0.04f * varScale), 1500.0f, 6400.0f);
        float bodyFreq = std::clamp(950.0f  * tapFreqScale * (1.0f + nextNoise() * 0.06f * varScale), 460.0f, 1750.0f);
        float feltCutoff = pp.feltDampingCutoff * (1.0f + nextNoise() * 0.06f * varScale);

        v.biquad1.c = makeBandpass(mainFreq, std::max(0.70f, 2.2f * tapSurfQ), sr);
        v.biquad2.c = makeBandpass(airFreq,  std::max(0.70f, 2.1f * tapSurfQ), sr);
        v.biquad3.c = makeBandpass(snapFreq, std::max(0.65f, 1.8f * tapSurfQ), sr);
        v.biquad4.c = makeBandpass(bodyFreq, std::max(0.60f, 1.2f * tapSurfQ), sr);
        v.biquad5.c = makeLowpass(feltCutoff, 0.707f, sr);

        v.tapBounceDelaySec = std::clamp((0.0023f + nextNoise() * 0.0005f * varScale) * v.tapLengthScale, 0.0014f, 0.0040f);
        v.tapBounceGain = std::clamp((0.22f + nextNoise() * 0.06f * varScale) * (0.55f + 0.45f * edgeRatio) * tapSurfBounce, 0.02f, 0.44f);
        v.tapThumpGain *= tapSurfThump;
        v.tapBodyGain = std::clamp((0.24f + nextNoise() * 0.05f * varScale) * std::clamp(1.22f - 0.22f * rigidityRatio, 0.65f, 1.40f), 0.10f, 0.42f);
        v.tapThumpGain = std::clamp((0.14f + nextNoise() * 0.03f * varScale) * std::clamp(1.25f - 0.25f * rigidityRatio, 0.55f, 1.45f), 0.05f, 0.24f);

        v.dropFreq = (74.0f + nextNoise() * 5.0f * varScale) * v.pitchMod;
        float targetThumpFreq = (54.0f + nextNoise() * 3.0f * varScale) * v.pitchMod;
        float thumpSweepSamples = std::max(1.0f, 0.015f * v.tapLengthScale * sr);
        v.dropFreqStep = std::pow(std::max(25.0f, targetThumpFreq) / std::max(25.0f, v.dropFreq), 1.0f / thumpSweepSamples);
        return v;
    };

    // Helper to spawn a procedural Slide voice modeled on authentic paper baize friction via LPC-16 formants
    auto makeSlideVoice = [&](float delay, float amp, float duration = 0.11f, float voicePan = 0.0f, bool isDealSwell = false, float freqScale = 1.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::Slide;
        v.soundId = FoleySound::Slide;
        v.delaySec = std::max(0.0f, delay);
        v.durationSec = std::clamp(duration * (1.0f + nextNoise() * 0.08f * varScale), 0.045f, 0.35f);
        v.intensity = amp;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = isDealSwell
            ? std::clamp((1.05f + nextNoise() * 0.25f * varScale) * freqScale, 0.65f, 1.85f)
            : std::clamp((0.94f + std::abs(nextNoise()) * 0.14f * varScale) * freqScale, 0.65f, 1.85f);
        v.continuousIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.isDealSwell = isDealSwell;

        const SurfaceAcousticMaterial surf = surfaceMaterial_.load(std::memory_order_relaxed);
        float surfCutoffMult = 1.0f;
        float surfAirOffsetDb = 0.0f;
        float surfVelvetRateMult = 1.0f;
        switch (surf) {
            case SurfaceAcousticMaterial::Sand:
                surfCutoffMult = 0.88f;
                surfAirOffsetDb = 1.8f;   // Dry micro-grain grit
                surfVelvetRateMult = 1.24f;
                break;
            case SurfaceAcousticMaterial::Stone:
                surfCutoffMult = 1.28f;
                surfAirOffsetDb = 1.5f;   // Crisp glassy glide
                surfVelvetRateMult = 0.86f;
                break;
            case SurfaceAcousticMaterial::Metal:
                surfCutoffMult = 1.38f;
                surfAirOffsetDb = 2.2f;
                surfVelvetRateMult = 0.82f;
                break;
            case SurfaceAcousticMaterial::Wood:
                surfCutoffMult = 1.12f;
                surfAirOffsetDb = 0.6f;
                break;
            case SurfaceAcousticMaterial::Moss:
                surfCutoffMult = 0.68f;
                surfAirOffsetDb = -2.2f;  // Soft muted organic rustle
                surfVelvetRateMult = 0.78f;
                break;
            case SurfaceAcousticMaterial::Leather:
                surfCutoffMult = 0.84f;
                surfAirOffsetDb = -1.0f;
                surfVelvetRateMult = 0.90f;
                break;
            default: break;
        }
        v.velvetPlaybackRate = std::clamp(v.velvetPlaybackRate * surfVelvetRateMult, 0.55f, 2.15f);

        float feltCutoff = pp.feltDampingCutoff * surfCutoffMult * (1.0f + nextNoise() * 0.06f * varScale);
        float airBoost = (pp.airBoostDb * 0.45f) + surfAirOffsetDb + nextNoise() * 0.4f * varScale;

        if (isDealSwell) {
            const float rigidityRatio = std::clamp(pp.cardRigidityFreq / 3200.0f, 0.55f, 1.85f);
            const float dampingRatio  = std::clamp(pp.feltDampingCutoff / 7500.0f, 0.45f, 1.85f);

            // High-pass out low-end/boxy mud scaled by card rigidity, and shape cellulose shimmer by felt damping
            float dealHpFreq = std::clamp((1550.0f + nextNoise() * 380.0f * varScale) * freqScale * (0.45f + 0.55f * rigidityRatio), 850.0f, 3400.0f);
            float shelfFreq = std::clamp(6800.0f * freqScale * (0.65f + 0.35f * dampingRatio), 4200.0f, 11500.0f);
            float flexFreq = std::clamp((pp.cardRigidityFreq * 1.35f) * freqScale * (1.0f + nextNoise() * 0.14f * varScale), 2400.0f, 8400.0f);
            float flexQ = 1.8f + std::abs(nextNoise()) * 0.9f * varScale;

            // Subtle randomized low-pass sweep across the upper cellulose shimmer (up or down) for human nuance
            float dealLpStart = std::clamp((10200.0f + nextNoise() * 1400.0f * varScale) * freqScale * dampingRatio, 4600.0f, 17500.0f);
            float sweepRand = (nextNoise() + nextNoise()) * 0.5f; // Triangular distribution peaked around 0
            float sweepRatio = std::clamp(1.0f + sweepRand * 0.48f * varScale, 0.55f, 1.65f);
            float dealLpEnd = std::clamp(dealLpStart * sweepRatio, 4800.0f, 18000.0f);
            v.slideFreq = dealLpStart;
            float sweepTicks = std::max(1.0f, (v.durationSec * sr) / 16.0f);
            v.slideFreqStep = std::pow(dealLpEnd / std::max(100.0f, dealLpStart), 1.0f / sweepTicks);

            v.biquad1.c = makeHighpass(dealHpFreq, 0.707f, sr);
            v.biquad2.c = makeHighshelf(shelfFreq, airBoost + 2.5f, sr);
            v.biquad3.c = makeBandpass(flexFreq, flexQ, sr);
            v.biquad4.c = makeLowpass(dealLpStart, 0.707f, sr);
        } else {
            // Biquad 1: Felt acoustic damping lowpass
            v.biquad1.c = makeLowpass(std::clamp(feltCutoff * (0.75f + 0.25f * freqScale), 2400.0f, 18000.0f), 0.707f, sr);
            // Biquad 2: High-frequency air presence shelf
            v.biquad2.c = makeHighshelf(std::clamp(8500.0f * freqScale, 4200.0f, 15000.0f), airBoost, sr);
            // Biquad 3: Cardboard flexion resonance
            v.biquad3.c = makeBandpass(std::clamp(pp.cardRigidityFreq * freqScale * (1.0f + nextNoise() * 0.06f * varScale), 1200.0f, 9500.0f), 2.2f, sr);
        }

        v.combDelaySamples = 0.0f;
        v.lfoPhase = 0.0f;
        return v;
    };

    // Helper to spawn an authentic single-voice Procedural Shuffle Riffle
    // Physical phenomenon: Interleaving card flutter friction with dynamic PhISEM micro-snap releases & Baize gather
    auto makeShuffleRiffleVoice = [&](ShuffleStyle style, float delay, float amp, float voicePan = 0.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::ShuffleRiffle;
        v.soundId = FoleySound::Shuffle;
        v.delaySec = std::max(0.0f, delay);
        v.shuffleMode = (style == ShuffleStyle::Loud) ? 1 : 0;
        v.intensity = amp;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = 1.0f + nextNoise() * 0.08f * varScale;
        v.continuousIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.snapEnv = 0.0f;
        v.snapIdx = 0;

        // Dynamic PhISEM stochastic particle cascade generation:
        const float edgeRatio = std::clamp(pp.edgeSnapCrispness / 0.85f, 0.25f, 2.0f);
        const float rigidityRatio = std::clamp(pp.cardRigidityFreq / 3200.0f, 0.55f, 1.85f);
        const float dampingRatio = std::clamp(pp.feltDampingCutoff / 7500.0f, 0.45f, 1.85f);

        int nSnaps = (style == ShuffleStyle::Loud) ? (13 + static_cast<int>(nextRng() % 5))
                                                   : (8 + static_cast<int>(nextRng() % 5));
        nSnaps = std::min<int>(nSnaps, static_cast<int>(Voice::kMaxRiffleSnaps));
        v.numRiffleSnaps = static_cast<uint8_t>(nSnaps);

        float curTime = (style == ShuffleStyle::Loud) ? 0.045f : 0.040f;
        curTime += std::abs(nextNoise()) * 0.010f * varScale;
        float baseGap = (style == ShuffleStyle::Loud) ? 0.024f : 0.032f;
        for (int i = 0; i < nSnaps; ++i) {
            float progress = (nSnaps > 1) ? (static_cast<float>(i) / static_cast<float>(nSnaps - 1)) : 0.5f;
            // Physical U-gap interleave curve: slower thumb peel at start and end, rapid flurry zipper in middle
            float gapMult = 1.35f - 0.70f * std::sin(progress * kPi);
            float step = baseGap * gapMult + (nextNoise() * 0.0035f * varScale);
            curTime += std::max(0.010f, step);
            v.riffleSnaps[i].timeSec = curTime;

            float ampBase = (style == ShuffleStyle::Loud) ? 0.45f : 0.28f;
            float ampPeak = (style == ShuffleStyle::Loud) ? 0.55f : 0.42f;
            float snapAmp = (ampBase + ampPeak * std::sin(progress * kPi)) * (1.0f + nextNoise() * 0.15f * varScale) * (0.40f + 0.60f * edgeRatio);
            v.riffleSnaps[i].amplitude = std::clamp(snapAmp, 0.10f, 1.35f);
            v.riffleSnaps[i].pitchMod = 1.0f + (nextNoise() * 0.07f * varScale);
        }
        v.durationSec = curTime + 0.12f;

        // Filter 1: Discrete card snap edge release bandpass
        // Soft shuffle has primary resonance around 2800 Hz; Loud has crisp resonance around 4170 Hz
        float fSnap = ((style == ShuffleStyle::Loud) ? 4170.0f : 2800.0f) * rigidityRatio;
        fSnap = std::clamp(fSnap * (1.0f + nextNoise() * 0.04f * varScale), 1400.0f, 8200.0f);
        v.biquad1.c = makeBandpass(fSnap, (style == ShuffleStyle::Loud) ? 2.4f : 2.0f, sr);

        // Filter 2: High frequency air / paper edge presence
        float fAirHp = std::clamp(((style == ShuffleStyle::Loud) ? 6500.0f : 5500.0f) * (0.60f + 0.40f * dampingRatio), 2800.0f, 11000.0f);
        v.biquad2.c = makeHighpass(fAirHp, 0.707f, sr);

        // Filter 3: Background card-on-card friction flutter bandpass
        float fFlutter = std::clamp(((style == ShuffleStyle::Loud) ? 2400.0f : 1800.0f) * rigidityRatio, 900.0f, 4800.0f);
        v.biquad3.c = makeBandpass(fFlutter, 1.4f, sr);

        // Filter 4: Final Baize gather slide
        float fGather = std::clamp(2200.0f * (0.55f + 0.45f * dampingRatio), 1000.0f, 4200.0f);
        v.biquad4.c = makeBandpass(fGather, 1.2f, sr);

        return v;
    };

    // Helper to spawn a procedural Drop / Thud voice modeled from cardsounds/place.wav
    // Physical phenomenon: Two-stage contact (leading corner edge touch at t=0, card face air slap & table thump at t=~9.5ms)
    auto makeDropVoice = [&](float delay, float amp, float voicePan = 0.0f, bool lightDealTouch = false, float freqScale = 1.0f, float lengthScale = 1.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::Drop;
        v.soundId = FoleySound::Place;
        v.delaySec = std::max(0.0f, delay);
        v.durationSec = lightDealTouch
            ? std::clamp(0.038f * (1.0f + nextNoise() * 0.12f * varScale), 0.026f, 0.055f)
            : std::clamp(0.055f * lengthScale * (1.0f + nextNoise() * 0.10f * varScale), 0.036f, 0.082f);
        v.intensity = amp;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
        v.continuousIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = 1.0f + (nextNoise() * 0.10f * varScale);

        // Randomize contact tilt angle: flat landing ~4.5ms split, tilted landing ~16ms split
        float split = 0.0050f + (0.5f + 0.5f * nextNoise()) * 0.0105f * varScale;
        v.dropSplitSec = std::clamp(split, 0.0045f, 0.0165f);

        // Tilt-dependent balance between leading corner impact and air squeeze slap
        const float edgeRatio = std::clamp(pp.edgeSnapCrispness / 0.85f, 0.25f, 2.0f);
        const float rigidityRatio = std::clamp(pp.cardRigidityFreq / 3200.0f, 0.55f, 1.85f);
        const float dampingRatio = std::clamp(pp.feltDampingCutoff / 7500.0f, 0.45f, 1.85f);

        const SurfaceAcousticMaterial surf = surfaceMaterial_.load(std::memory_order_relaxed);
        float surfEdgeGain = 1.0f;
        float surfSlapGain = 1.0f;
        float surfKnockGain = 1.0f;
        float surfThudGain = 1.0f;
        float surfFreqMult = 1.0f;
        float surfQMult = 1.0f;
        float surfSplitMult = 1.0f - currentOpenAirAmount_ * 0.14f;
        float surfThudFreqMult = 1.0f;
        switch (surf) {
            case SurfaceAcousticMaterial::Sand:
                // Beach sand absorbs resonance: lower Q (broadband un-resonant soft pat), softer frequencies, tight split
                surfEdgeGain = 0.58f;
                surfSlapGain = 0.78f;
                surfKnockGain = 0.28f;
                surfThudGain = 0.08f;
                surfFreqMult = 0.84f;
                surfQMult = 0.60f;
                surfSplitMult *= 0.65f;
                surfThudFreqMult = 0.76f;
                break;
            case SurfaceAcousticMaterial::Stone:
                // Marble/stone: sharp crisp edge click & slap, almost no wooden cabinet thump
                surfEdgeGain = 1.32f;
                surfSlapGain = 1.12f;
                surfKnockGain = 0.88f;
                surfThudGain = 0.20f;
                surfFreqMult = 1.22f;
                surfQMult = 1.05f;
                surfThudFreqMult = 1.40f;
                break;
            case SurfaceAcousticMaterial::Metal:
                surfEdgeGain = 1.38f;
                surfSlapGain = 1.10f;
                surfKnockGain = 0.98f;
                surfThudGain = 0.16f;
                surfFreqMult = 1.28f;
                surfQMult = 1.08f;
                surfThudFreqMult = 1.55f;
                break;
            case SurfaceAcousticMaterial::Wood:
                // Hollow wood cabinet resonance + slightly firmer knock
                surfEdgeGain = 1.10f;
                surfSlapGain = 1.04f;
                surfKnockGain = 1.24f;
                surfThudGain = 1.26f;
                surfFreqMult = 1.06f;
                surfThudFreqMult = 1.24f;
                break;
            case SurfaceAcousticMaterial::Moss:
                // Soft earthy forest floor: muted, un-resonant cushioned touchdown
                surfEdgeGain = 0.52f;
                surfSlapGain = 0.66f;
                surfKnockGain = 0.42f;
                surfThudGain = 0.36f;
                surfFreqMult = 0.78f;
                surfQMult = 0.66f;
                surfSplitMult *= 0.72f;
                surfThudFreqMult = 0.80f;
                break;
            case SurfaceAcousticMaterial::Leather:
                surfEdgeGain = 0.82f;
                surfSlapGain = 0.94f;
                surfKnockGain = 1.08f;
                surfThudGain = 1.12f;
                surfFreqMult = 0.92f;
                surfQMult = 0.88f;
                surfThudFreqMult = 0.96f;
                break;
            default: break;
        }
        v.dropSplitSec = std::clamp(v.dropSplitSec * surfSplitMult, 0.0028f, 0.0165f);
        if (currentOpenAirAmount_ > 0.1f) {
            v.durationSec = std::max(0.024f, v.durationSec * (1.0f - currentOpenAirAmount_ * 0.18f));
        }

        float tilt = nextNoise() * 0.5f + 0.5f;
        v.dropEdgeGain = (0.60f + 0.65f * tilt) * (0.35f + 0.65f * edgeRatio) * surfEdgeGain;
        v.dropSlapGain = (1.32f - 0.42f * tilt) * surfSlapGain;
        v.dropKnockGain = (lightDealTouch
            ? (0.14f * (1.0f + nextNoise() * 0.12f * varScale))
            : std::clamp(0.45f * (1.0f + nextNoise() * 0.22f * varScale) * std::clamp(1.18f - 0.18f * rigidityRatio, 0.70f, 1.35f), 0.24f, 0.72f)) * surfKnockGain;
        v.dropThudGain = (lightDealTouch
            ? 0.0f
            : std::clamp(0.16f * (1.0f + nextNoise() * 0.25f * varScale) * std::clamp(1.25f - 0.25f * rigidityRatio, 0.55f, 1.45f), 0.06f, 0.28f)) * surfThudGain;

        // Filter 1: Main card face air slap bandpass
        float slapFreq = lightDealTouch
            ? std::clamp(5200.0f * freqScale * surfFreqMult * (0.45f + 0.55f * rigidityRatio) * (1.0f + nextNoise() * 0.12f * varScale), 2000.0f, 10500.0f)
            : std::clamp(4150.0f * freqScale * surfFreqMult * rigidityRatio * (0.60f + 0.40f * dampingRatio) * (1.0f + nextNoise() * 0.10f * varScale), 1600.0f, 9600.0f);
        float slapQ = lightDealTouch
            ? std::max(0.60f, 1.45f * surfQMult * (1.0f + nextNoise() * 0.08f * varScale))
            : std::clamp(1.45f * surfQMult * (1.0f + nextNoise() * 0.18f * varScale), 0.60f, 2.2f);
        v.biquad1.c = makeBandpass(slapFreq, slapQ, sr);

        // Filter 2: Leading edge touch tick bandpass
        float edgeFreq = lightDealTouch
            ? std::clamp(7400.0f * freqScale * surfFreqMult * (0.45f + 0.55f * rigidityRatio) * (1.0f + nextNoise() * 0.12f * varScale), 2800.0f, 13800.0f)
            : std::clamp(6100.0f * freqScale * surfFreqMult * rigidityRatio * (0.55f + 0.45f * dampingRatio) * (1.0f + nextNoise() * 0.10f * varScale), 2200.0f, 12800.0f);
        float edgeQ = lightDealTouch
            ? std::max(0.65f, 1.9f * surfQMult * (1.0f + nextNoise() * 0.08f * varScale))
            : std::clamp(1.9f * surfQMult * (1.0f + nextNoise() * 0.15f * varScale), 0.65f, 2.6f);
        v.biquad2.c = makeBandpass(edgeFreq, edgeQ, sr);

        // Filter 3: Card body acoustic knock bandpass
        float knockFreq = lightDealTouch
            ? std::clamp(3300.0f * freqScale * surfFreqMult * (0.45f + 0.55f * rigidityRatio) * (1.0f + nextNoise() * 0.10f * varScale), 1200.0f, 6500.0f)
            : std::clamp(2450.0f * freqScale * surfFreqMult * rigidityRatio * (1.0f + nextNoise() * 0.12f * varScale), 950.0f, 5800.0f);
        float knockQ = lightDealTouch
            ? std::max(0.65f, 1.8f * surfQMult * (1.0f + nextNoise() * 0.08f * varScale))
            : std::clamp(1.8f * surfQMult * (1.0f + nextNoise() * 0.15f * varScale), 0.65f, 2.5f);
        v.biquad3.c = makeBandpass(knockFreq, knockQ, sr);

        // Low table coupling thump: starts around 88Hz and rapidly settles to 46Hz
        float fStart = std::clamp((88.0f + nextNoise() * 14.0f * varScale) * surfThudFreqMult * (0.90f + 0.10f * freqScale), 55.0f, 165.0f);
        float fEnd = std::clamp((46.0f + nextNoise() * 7.0f * varScale) * surfThudFreqMult * (0.92f + 0.08f * freqScale), 30.0f, 92.0f);
        v.dropFreq = fStart;
        float dropSamples = std::max(1.0f, 0.020f * sr);
        v.dropFreqStep = std::pow(fEnd / fStart, 1.0f / dropSamples);
        return v;
    };

    // Custom DSP voice builder for .eats defined sounds
    auto makeCustomVoice = [&](const FoleySoundDef& def, float delay, float amp, float voicePan) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.soundId = def.soundId;
        v.type = VoiceType::CustomDSP;
        v.isCustomDSP = true;
        v.delaySec = std::max(0.0f, delay);
        v.pan = std::clamp(voicePan + def.panBase + nextNoise() * def.panDev * varScale, -1.0f, 1.0f);
        v.intensity = amp * def.gainBase * (1.0f + nextNoise() * def.gainDev * varScale);

        float durJitter = 1.0f + (nextNoise() * def.durationDev * varScale);
        v.durationSec = std::max(0.010f, def.durationBase * durJitter);
        v.numLayers = static_cast<uint8_t>(def.numLayers);

        for (size_t i = 0; i < def.numLayers; ++i) {
            const auto& lDef = def.layers[i];
            auto& l = v.layers[i];
            l.active = true;
            l.generator = lDef.generator;
            l.filterType = lDef.filter;
            l.envelope = lDef.envelope;
            l.phase = 0.0f;
            l.dutyCycle = lDef.dutyCycle;
            l.attackSec = lDef.attackSec;
            l.decayRate = lDef.decayRate;

            float jFreq = (1.0f + (nextNoise() * lDef.freqStartDev * varScale)) * trigPitch;
            l.fStart = std::clamp(lDef.freqStartBase * jFreq, 20.0f, 20000.0f);
            l.fEnd   = std::clamp(lDef.freqEndBase * (1.0f + nextNoise() * lDef.freqEndDev * varScale) * trigPitch, 20.0f, 20000.0f);

            float jWeight = 1.0f + (nextNoise() * lDef.weightDev * varScale);
            l.weight = std::max(0.0f, lDef.weightBase * jWeight);

            if (l.filterType != FoleyFilter::None) {
                float jCutoff = (1.0f + (nextNoise() * lDef.filterCutoffDev * varScale)) * trigPitch;
                float fCut = std::clamp(lDef.filterCutoffBase * jCutoff, 20.0f, sr * 0.45f);
                float jQ = 1.0f + (nextNoise() * lDef.filterQDev * varScale);
                float qVal = std::clamp(lDef.filterQBase * jQ, 0.1f, 30.0f);

                switch (l.filterType) {
                    case FoleyFilter::Lowpass:
                        l.filter.c = makeLowpass(fCut, qVal, sr);
                        break;
                    case FoleyFilter::Highpass:
                        l.filter.c = makeHighpass(fCut, qVal, sr);
                        break;
                    case FoleyFilter::Bandpass:
                        l.filter.c = makeBandpass(fCut, qVal, sr);
                        break;
                    default:
                        break;
                }
            }
        }
        return v;
    };

    // Helper to spawn a physics-based 4-pole Modal Resonator Card Voice
    auto makeModalSnapVoice = [&](float delay, float amp, const std::array<FoleyModalModeDef, 4>& modes, size_t numModes, float pitchMod = 1.0f, float voicePan = 0.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::ModalCard;
        v.soundId = FoleySound::Snap;
        v.delaySec = std::max(0.0f, delay);
        v.intensity = amp;
        v.pitchMod = pitchMod;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);

        float maxDecay = 0.035f;
        for (size_t i = 0; i < std::min<size_t>(numModes, 4); ++i) {
            float f = modes[i].freqBase * (1.0f + nextNoise() * modes[i].freqDev * varScale) * pitchMod;
            float d = modes[i].decayBase * (1.0f + nextNoise() * modes[i].decayDev * varScale);
            float q = (modes[i].q > 0.5f) ? modes[i].q : (kPi * f * d);
            maxDecay = std::max(maxDecay, d * 2.5f);
            v.modeGains[i] = modes[i].gain;

            if (i == 0) v.biquad1.c = makeBandpass(f, q, sr);
            else if (i == 1) v.biquad2.c = makeBandpass(f, q, sr);
            else if (i == 2) v.biquad3.c = makeBandpass(f, q, sr);
            else if (i == 3) v.biquad4.c = makeBandpass(f, q, sr);
        }
        float feltCutoff = pp.feltDampingCutoff * (1.0f + nextNoise() * 0.08f * varScale);
        v.biquad5.c = makeLowpass(feltCutoff, 0.707f, sr);
        v.durationSec = std::clamp(maxDecay, 0.025f, 0.080f);
        return v;
    };

    // Helper to spawn a pre-snap thumb peel friction voice
    auto makePeelVoice = [&](float delay, float amp, float duration = 0.018f, float cutoff = 6800.0f, float voicePan = 0.0f) noexcept -> Voice {
        Voice v{};
        v.reset();
        v.active = true;
        v.type = VoiceType::PeelFriction;
        v.soundId = FoleySound::Slide;
        v.delaySec = std::max(0.0f, delay);
        v.durationSec = std::clamp(duration * (1.0f + nextNoise() * 0.15f * varScale), 0.006f, 0.045f);
        v.intensity = amp;
        v.pan = std::clamp(voicePan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
        v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
        v.velvetPlaybackRate = 1.0f + (nextNoise() * 0.15f * varScale);

        float fCenter = cutoff * (1.0f + nextNoise() * 0.08f * varScale);
        v.biquad1.c = makeBandpass(fCenter, 1.4f, sr);
        return v;
    };

    auto dispatchModalSound = [&](const FoleySoundDef& def, float trigAmp, float trigPan) noexcept {
        float pitchJitter = (1.0f + (nextNoise() * 0.045f * varScale)) * trigPitch;
        float peelDur = def.peelFriction.durationBase * (1.0f + nextNoise() * def.peelFriction.durationDev * varScale);
        float snapDelay = (def.peelFriction.gainBase > 0.01f) ? peelDur : 0.0f;
        float landingDelay = snapDelay + def.landing.delayBase * (1.0f + nextNoise() * def.landing.delayDev * varScale);

        // 1. Peel friction
        if (def.peelFriction.gainBase > 0.01f) {
            allocateVoice(makePeelVoice(0.0f, trigAmp * def.peelFriction.gainBase, peelDur, def.peelFriction.filterCutoff, trigPan));
        }

        // 2. Modal card snap
        allocateVoice(makeModalSnapVoice(snapDelay, trigAmp * def.gainBase, def.modes, def.numModes, pitchJitter, trigPan));

        // 3. Landing thud
        if (def.landing.gainBase > 0.01f) {
            allocateVoice(makeDropVoice(landingDelay, trigAmp * def.landing.gainBase, trigPan));
            // Optional double tap
            if (def.landing.doubleTapChance > 0.01f && (static_cast<float>(nextRng() % 1000) / 1000.0f) < def.landing.doubleTapChance * varScale) {
                float split = def.landing.doubleTapSplit * (1.0f + nextNoise() * 0.15f * varScale);
                allocateVoice(makeDropVoice(landingDelay + split, trigAmp * def.landing.gainBase * 0.55f, trigPan));
            }
        }
    };

    // 1. Custom Procedural DSP & Modal Resonator Layer Fast-Path (audio.define_sound):
    // If the active Eatscript soundpack defined custom procedural synth layers or modal physics,
    // they take highest priority over default routines:
    if (soundId < FoleySound::MaxCoreSounds && bank.coreSounds[soundId].hasModalResonators) {
        dispatchModalSound(bank.coreSounds[soundId], intensity, pan + bank.coreSounds[soundId].panBase);
        return;
    }
    for (const auto& cDef : bank.customSounds) {
        if (cDef.soundId == soundId) {
            if (cDef.hasModalResonators) {
                dispatchModalSound(cDef, intensity, pan + cDef.panBase);
                return;
            }
            allocateVoice(makeCustomVoice(cDef, 0.0f, intensity, pan + cDef.panBase));
            return;
        }
    }
    if (soundId < FoleySound::MaxCoreSounds && bank.coreSounds[soundId].isCustom) {
        allocateVoice(makeCustomVoice(bank.coreSounds[soundId], 0.0f, intensity, pan + bank.coreSounds[soundId].panBase));
        return;
    }

    // Apply per-sound gain/pan overrides if configured on a non-custom core sound
    if (soundId < FoleySound::MaxCoreSounds) {
        intensity *= bank.coreSounds[soundId].gainBase;
        pan = std::clamp(pan + bank.coreSounds[soundId].panBase, -1.0f, 1.0f);
    }

    // 2. HD Physical Procedural Synthesis Routines (Built-in LPC-16, Dirac snaps, 2-stage touchdown, discrete riffle):
    switch (soundId) {
        case FoleySound::Snap: {
            // Physical Card Tap modeled from cardsounds/card-tap.wav with organic pitch & length variation
            tapAlternator_++;
            float pitchCycle = (static_cast<float>((tapAlternator_ * 3) % 7) - 3.0f) * 0.022f;
            float pitchJitter = std::clamp((1.0f + (pitchCycle + nextNoise() * 0.055f) * varScale) * trigPitch, 0.60f, 1.65f);

            float lenCycle = (static_cast<float>((tapAlternator_ * 5) % 9) - 4.0f) * 0.038f;
            float lengthScale = std::clamp(1.0f + (lenCycle + nextNoise() * 0.12f) * varScale, 0.74f, 1.32f);

            float tapAmp = intensity * (1.0f + nextNoise() * 0.07f * varScale);
            float tapPan = std::clamp(pan + ((static_cast<float>(tapAlternator_ % 5) - 2.0f) * 0.015f * varScale), -1.0f, 1.0f);
            allocateVoice(makeTapVoice(0.0f, tapAmp, pitchJitter, lengthScale, tapPan));
            break;
        }

        case FoleySound::Deal: {
            // Authentic Deal swipe modeled directly from cardsounds/deal-series.wav
            // Structure: Crisp high-freq deck-lift flick (t=0) + accelerating high-freq baize swell (t=2ms) + light touchdown tap (t=slideDur)
            dealAlternator_++;
            float dealPan = std::clamp(pan + ((static_cast<float>(dealAlternator_ % 5) - 2.0f) * 0.035f * varScale), -1.0f, 1.0f);
            float pitchOffset = std::clamp((1.0f + ((static_cast<float>(dealAlternator_ % 9) - 4.0f) * 0.042f * varScale) + (nextNoise() * 0.075f * varScale)) * trigPitch, 0.65f, 1.70f);

            // Variable swipe duration matching empirical deals in deal-series.wav (~52ms to ~122ms)
            static constexpr std::array<float, 7> kDealDurations = { 0.056f, 0.074f, 0.092f, 0.064f, 0.108f, 0.082f, 0.118f };
            float baseDur = kDealDurations[dealAlternator_ % kDealDurations.size()];
            float slideDur = std::clamp(baseDur * (1.0f + nextNoise() * 0.14f * varScale), 0.048f, 0.132f);
            float slideAmp = 1.12f * intensity * (1.0f + nextNoise() * 0.08f * varScale);

            // 1. Crisp deck-lift flick (high-frequency edge snap, ~3.4-4.5kHz)
            float liftAmp = 0.22f * intensity * (1.0f + nextNoise() * 0.10f * varScale);
            allocateVoice(makeSnapVoice(0.0f, liftAmp, std::clamp(pitchOffset * 1.15f, 0.70f, 1.75f), dealPan));

            // 2. High-frequency swell card glide across baize (accelerates from t=0 up to slideDur)
            allocateVoice(makeSlideVoice(0.002f, slideAmp, slideDur, dealPan, true, pitchOffset));

            // 3. Light high-frequency arrival touchdown tap right at the end of the slide (no sub-bass thump)
            float hitDelay = std::max(0.020f, slideDur - (0.005f + std::abs(nextNoise()) * 0.004f * varScale));
            float hitAmp = 0.52f * intensity * (1.0f + nextNoise() * 0.10f * varScale);
            allocateVoice(makeDropVoice(hitDelay, hitAmp, dealPan, true, pitchOffset));
            break;
        }

        case FoleySound::Place: {
            // Table Drop / Thud (card landing on surface with 3-stage physical contact)
            placeAlternator_++;
            float pitchCycle = (static_cast<float>((placeAlternator_ * 5) % 9) - 4.0f) * 0.045f;
            float dropPitch = std::clamp((1.0f + (pitchCycle + nextNoise() * 0.07f) * varScale) * trigPitch, 0.62f, 1.70f);

            float lenCycle = (static_cast<float>((placeAlternator_ * 3) % 7) - 3.0f) * 0.06f;
            float lengthScale = std::clamp(1.0f + (lenCycle + nextNoise() * 0.10f) * varScale, 0.76f, 1.30f);

            float dropPan = std::clamp(pan + ((static_cast<float>(placeAlternator_ % 5) - 2.0f) * 0.03f * varScale), -1.0f, 1.0f);
            float dropAmp = intensity * (1.0f + nextNoise() * 0.09f * varScale);
            allocateVoice(makeDropVoice(0.0f, dropAmp, dropPan, false, dropPitch, lengthScale));
            break;
        }

        case FoleySound::Shuffle: {
            // Authentic Single-Voice Procedural Riffle Cascade
            // Physical model: Interleaving card flutter friction with dynamic PhISEM micro-snap releases & Baize gather
            const auto style = shuffleStyle_.load(std::memory_order_relaxed);
            allocateVoice(makeShuffleRiffleVoice(style, 0.0f, intensity, pan));
            break;
        }

        case FoleySound::TexasPitch: {
            // Texas Pitch (4 crisp dealer tosses with trailing friction)
            static constexpr std::array<float, 4> kTossDurs = { 0.078f, 0.064f, 0.092f, 0.070f };
            for (int i = 0; i < 4; ++i) {
                float tossDelay = static_cast<float>(i) * 0.138f + (nextNoise() * 0.008f * varScale);
                float slideDur = kTossDurs[i % 4] * (1.0f + nextNoise() * 0.12f * varScale);
                float pitch = std::clamp((0.96f + static_cast<float>(i) * 0.045f + nextNoise() * 0.05f * varScale) * trigPitch, 0.65f, 1.70f);
                float tossPan = std::clamp(pan + (static_cast<float>(i) - 1.5f) * 0.09f * varScale, -1.0f, 1.0f);
                float tossAmp = intensity * 0.92f * (1.0f + nextNoise() * 0.06f * varScale);

                // Lift
                allocateVoice(makeSnapVoice(tossDelay, tossAmp * 0.20f, std::clamp(pitch * 1.12f, 0.70f, 1.75f), tossPan));
                // Swell slide
                allocateVoice(makeSlideVoice(tossDelay + 0.002f, tossAmp * 1.08f, slideDur, tossPan, true, pitch));
                // Light arrival tap
                float hitDelay = tossDelay + slideDur - 0.006f;
                allocateVoice(makeDropVoice(hitDelay, tossAmp * 0.50f, tossPan, true, pitch));
            }
            break;
        }

        case FoleySound::Flip: {
            // Turnover Flip (Edge peel friction into crisp snap & drop)
            dealAlternator_++;
            float flipPan = std::clamp(pan + nextNoise() * 0.035f * varScale, -1.0f, 1.0f);
            float slideDur = 0.085f * (1.0f + nextNoise() * 0.08f * varScale);
            float contactDelay = slideDur + 0.015f + std::abs(nextNoise()) * 0.010f * varScale;
            float snapPitch = std::clamp(1.10f * (1.0f + nextNoise() * 0.04f * varScale) * trigPitch, 0.65f, 1.75f);

            allocateVoice(makeSlideVoice(0.0f, intensity * 1.15f, slideDur, flipPan, false, trigPitch));
            allocateVoice(makeSnapVoice(contactDelay, intensity * 0.50f, snapPitch, flipPan));
            allocateVoice(makeDropVoice(contactDelay, intensity * 0.85f, flipPan, false, trigPitch));
            break;
        }

        case FoleySound::Slide: {
            // Standalone card drag / glide sweep across felt
            float slideDur = std::clamp(0.12f * (1.0f + nextNoise() * 0.12f * varScale), 0.07f, 0.25f);
            float slideAmp = intensity * 0.90f * (1.0f + nextNoise() * 0.08f * varScale);
            float slidePan = std::clamp(pan + nextNoise() * 0.04f * varScale, -1.0f, 1.0f);
            allocateVoice(makeSlideVoice(0.0f, slideAmp, slideDur, slidePan, false, trigPitch));
            break;
        }

        case FoleySound::Drag: {
            // Dual-band airborne card-drag: soft lower air-displacement whoosh + delicate high paper-edge air whisper
            // (scoops out boxy 1-3 kHz mud while staying half as loud and seamlessly Hann-windowed)
            Voice v{};
            v.reset();
            v.active = true;
            v.type = VoiceType::Drag;
            v.soundId = FoleySound::Drag;
            v.durationSec = std::clamp(0.15f * (1.0f + nextNoise() * 0.14f * varScale), 0.11f, 0.22f);
            v.intensity = intensity * (1.0f + nextNoise() * 0.06f * varScale);
            v.pan = std::clamp(pan + nextNoise() * 0.04f * varScale, -1.0f, 1.0f);
            v.continuousIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
            v.velvetIdx = static_cast<float>(nextRng() % kNoiseBufferSize);
            v.velvetPlaybackRate = std::clamp(0.90f + nextNoise() * 0.18f * varScale, 0.65f, 1.35f);

            // Cutoff gently scales with drag speed (intensity ~0.19..0.45), pitchScale, physical params, and surface material
            const float dampingRatio = std::clamp(pp.feltDampingCutoff / 7500.0f, 0.45f, 1.85f);
            const float rigidityRatio = std::clamp(pp.cardRigidityFreq / 3200.0f, 0.55f, 1.85f);
            const SurfaceAcousticMaterial surf = surfaceMaterial_.load(std::memory_order_relaxed);
            float dragHp = 110.0f;
            float dragLpMult = 1.0f;
            float airBpFreq = 4600.0f;
            switch (surf) {
                case SurfaceAcousticMaterial::Sand:    dragHp = 180.0f; dragLpMult = 1.12f; airBpFreq = 5200.0f; break;
                case SurfaceAcousticMaterial::Stone:   dragHp = 150.0f; dragLpMult = 1.15f; airBpFreq = 5400.0f; break;
                case SurfaceAcousticMaterial::Metal:   dragHp = 160.0f; dragLpMult = 1.18f; airBpFreq = 5800.0f; break;
                case SurfaceAcousticMaterial::Wood:    dragHp = 130.0f; dragLpMult = 1.05f; airBpFreq = 4700.0f; break;
                case SurfaceAcousticMaterial::Moss:    dragHp = 110.0f; dragLpMult = 0.82f; airBpFreq = 3600.0f; break;
                case SurfaceAcousticMaterial::Leather: dragHp = 100.0f; dragLpMult = 0.90f; airBpFreq = 4100.0f; break;
                default: break;
            }
            float speedNorm = std::clamp((intensity - 0.18f) / 0.28f, 0.0f, 1.0f);
            // Lower, warmer air-whoosh cutoff (~440..780 Hz) instead of boxy 800..1360 Hz
            float baseLp = 440.0f + speedNorm * 340.0f;
            float lpFreq = std::clamp(baseLp * dragLpMult * trigPitch * (0.55f + 0.45f * dampingRatio) * (1.0f + nextNoise() * 0.10f * varScale), 260.0f, 1650.0f);
            // Parallel high air-whisper bandpass (~3.6..6.8 kHz, gentle broad Q)
            float hiFreq = std::clamp((airBpFreq + speedNorm * 1400.0f) * trigPitch * (0.65f + 0.35f * rigidityRatio) * (1.0f + nextNoise() * 0.08f * varScale), 2600.0f, 8800.0f);

            v.biquad1.c = makeHighpass(dragHp, 0.707f, sr);
            v.biquad2.c = makeLowpass(lpFreq, 0.80f, sr);
            v.biquad3.c = makeLowpass(lpFreq * 1.40f, 0.707f, sr);
            v.biquad4.c = makeBandpass(hiFreq, 0.95f, sr); // Delicate airy paper-edge whisper
            v.combDelaySamples = 0.0f;
            v.lfoPhase = 0.0f;
            allocateVoice(v);
            break;
        }

        case FoleySound::SpectreWhisper:
        default: {
            // Ethereal ZAngband Nether-Sight shimmer
            float jitter = (1.0f + (nextNoise() * 0.035f * varScale)) * trigPitch;
            Voice v{};
            v.reset();
            v.active = true;
            v.type = VoiceType::SpectreWhisper;
            v.soundId = FoleySound::SpectreWhisper;
            v.intensity = intensity;
            v.pitchMod = jitter;
            v.pan = std::clamp(pan + nextNoise() * 0.06f * varScale, -1.0f, 1.0f);
            v.durationSec = 0.350f;
            v.phaseBody = 396.0f * jitter;
            v.biquad1.c = makeBandpass(880.0f * jitter, 2.5f, sr);
            allocateVoice(v);
            break;
        }
        case FoleySound::MagicTine: {
            float jitter = (1.0f + (nextNoise() * 0.08f * varScale)) * trigPitch;
            Voice v{};
            v.reset();
            v.active = true;
            v.type = VoiceType::MagicTine;
            v.soundId = FoleySound::MagicTine;
            v.intensity = intensity;
            v.pitchMod = jitter;
            v.pan = std::clamp(pan + nextNoise() * 0.14f * varScale, -1.0f, 1.0f);
            v.durationSec = 0.10f;
            v.biquad1.c = makeBandpass(2800.0f * jitter, 1.4f, sr);
            v.biquad2.c = makeHighpass(4800.0f * jitter, 0.707f, sr);
            allocateVoice(v);
            break;
        }
    }
}

void AudioFoleyEngine::mixSamples(float* outInterleavedStereo, uint32_t frameCount, uint32_t sampleRate) noexcept {
    const float sr = (sampleRate > 8000.0f) ? static_cast<float>(sampleRate) : 48000.0f;
    const float dt = 1.0f / sr;

    // Process queued triggers from the main thread
    uint32_t r = readIdx_.load(std::memory_order_relaxed);
    uint32_t w = writeIdx_.load(std::memory_order_acquire);
    while (r != w) {
        const auto& cmd = cmdQueue_[r % kQueueCapacity];
        handleTrigger(cmd.soundId, cmd.intensity, cmd.pan, sr, cmd.pitchScale, cmd.posY, cmd.posZ);
        ++r;
    }
    readIdx_.store(r, std::memory_order_release);

    if (muted_.load(std::memory_order_relaxed)) {
        std::fill(outInterleavedStereo, outInterleavedStereo + frameCount * 2, 0.0f);
        return;
    }
    const float masterVol = masterVolume_.load(std::memory_order_relaxed);
    const float ambVol = masterVol * ambienceVolume_.load(std::memory_order_relaxed);
    const auto& bank = soundBanks_[activeBankIndex_.load(std::memory_order_acquire)];
    const auto& pp = bank.physicalParams;

    const bool hasVelvet = !velvetNoiseBuffer_.empty();
    const bool hasContinuous = !continuousNoiseBuffer_.empty();

    // Sync space acoustics (open-air EQ + sparse early-reflection FIR) only when ambience or sample rate changes
    const uint32_t curAmbGen = ambienceGeneration_.load(std::memory_order_acquire);
    const bool curAmbEnabled = ambienceEnabled_.load(std::memory_order_acquire);
    if (curAmbGen != lastAcousticGen_ || curAmbEnabled != lastAcousticEnabled_ || std::abs(sr - lastAcousticSampleRate_) > 1.0f) {
        if (curAmbEnabled) {
            const auto& env = ambienceBanks_[activeAmbienceBankIdx_.load(std::memory_order_acquire)];
            SpaceAcousticProfile prof = env.acoustics.hasExplicitOverride ? env.acoustics : inferSpaceAcoustics(env.id);
            rebuildSpaceAcoustics(prof, sr);
        } else {
            SpaceAcousticProfile neutral{};
            rebuildSpaceAcoustics(neutral, sr);
        }
        lastAcousticGen_ = curAmbGen;
        lastAcousticEnabled_ = curAmbEnabled;
        lastAcousticSampleRate_ = sr;
    }

    // Fast-path: detect active voices once per mix buffer to eliminate idle overhead
    uint8_t activeVoiceIndices[kMaxVoices];
    uint8_t activeCount = 0;
    for (uint8_t vi = 0; vi < static_cast<uint8_t>(voices_.size()); ++vi) {
        if (voices_[vi].active) {
            activeVoiceIndices[activeCount++] = vi;
        }
    }
    if (activeCount > 0) {
        earlyReflTailSamples_ = (numEarlyReflTaps_ > 0 && earlyReflWetGain_ > 0.001f) ? (earlyReflMaxDelay_ + 256u) : 0u;
    } else if (earlyReflTailSamples_ > 0) {
        earlyReflTailSamples_ = (earlyReflTailSamples_ > frameCount) ? (earlyReflTailSamples_ - frameCount) : 0u;
    }
    if (activeCount == 0 && earlyReflTailSamples_ == 0) {
        std::fill_n(outInterleavedStereo, frameCount * 2, 0.0f);
        mixAmbience(outInterleavedStereo, frameCount, sr, ambVol);
        mixVoiceWav(outInterleavedStereo, frameCount);
        return;
    }

    for (uint32_t f = 0; f < frameCount; ++f) {
        float mixL = 0.0f;
        float mixR = 0.0f;

        for (uint8_t vi = 0; vi < activeCount; ++vi) {
            auto& v = voices_[activeVoiceIndices[vi]];
            if (!v.active) continue;

            if (v.delaySec > 0.0f) {
                v.delaySec -= dt;
                continue;
            }

            v.ageSec += dt;
            if (v.ageSec >= v.durationSec) {
                v.active = false;
                continue;
            }

            v.subCounter++;
            const float normAge = v.ageSec / std::max(0.0001f, v.durationSec);
            float sample = 0.0f;

            if (v.isCustomDSP) {
                const float noise = nextNoise();
                for (size_t li = 0; li < v.numLayers; ++li) {
                    auto& l = v.layers[li];
                    if (!l.active) continue;

                    float raw = 0.0f;
                    float curFreq = l.fStart + (l.fEnd - l.fStart) * normAge;
                    l.phase += curFreq * dt;
                    if (l.phase >= 1.0f) l.phase -= std::floor(l.phase);

                    switch (l.generator) {
                        case FoleyGenerator::Sine:
                            raw = std::sin(l.phase * kTwoPi);
                            break;
                        case FoleyGenerator::Triangle:
                            raw = std::abs(l.phase * 4.0f - 2.0f) - 1.0f;
                            break;
                        case FoleyGenerator::Square:
                            raw = (l.phase < l.dutyCycle) ? 0.85f : -0.85f;
                            break;
                        case FoleyGenerator::Saw:
                            raw = l.phase * 2.0f - 1.0f;
                            break;
                        case FoleyGenerator::Noise:
                        default:
                            raw = noise;
                            break;
                    }

                    float filtered = (l.filterType != FoleyFilter::None) ? l.filter.process(raw) : raw;

                    float env = 0.0f;
                    switch (l.envelope) {
                        case FoleyEnvelope::Exponential:
                            env = std::exp(-l.decayRate * normAge);
                            break;
                        case FoleyEnvelope::HalfSine:
                            env = std::sin(normAge * kPi);
                            break;
                        case FoleyEnvelope::AttackRelease: {
                            float att = (l.attackSec > 0.0001f) ? std::clamp(v.ageSec / l.attackSec, 0.0f, 1.0f) : 1.0f;
                            float dec = std::exp(-l.decayRate * normAge);
                            env = att * dec;
                            break;
                        }
                        case FoleyEnvelope::PunchSub:
                            env = (normAge * 12.0f) * std::exp(-l.decayRate * normAge);
                            break;
                        case FoleyEnvelope::LinearDecay:
                            env = std::max(0.0f, 1.0f - normAge);
                            break;
                        default:
                            env = std::exp(-l.decayRate * normAge);
                            break;
                    }

                    sample += filtered * env * l.weight;
                }
                sample *= v.intensity;
            } else {
                switch (v.type) {
                    case VoiceType::ModalCard: {
                        float impulse = 0.0f;
                        if (!v.impulseInjected) {
                            impulse = 1.0f;
                            v.impulseInjected = true;
                        }
                        float m1 = v.biquad1.process(impulse) * v.modeGains[0];
                        float m2 = v.biquad2.process(impulse) * v.modeGains[1];
                        float m3 = v.biquad3.process(impulse) * v.modeGains[2];
                        float m4 = v.biquad4.process(impulse) * v.modeGains[3];
                        float modalSum = m1 + m2 + m3 + m4;
                        float feltSig = v.biquad5.process(modalSum);
                        float env = std::exp(-v.ageSec * 45.0f);
                        sample = feltSig * env * v.intensity * 95.0f;
                        break;
                    }

                    case VoiceType::PeelFriction: {
                        if (hasVelvet) {
                            size_t vIdx = static_cast<size_t>(v.velvetIdx) % kNoiseBufferSize;
                            float velvet = velvetNoiseBuffer_[vIdx];
                            v.velvetIdx += v.velvetPlaybackRate;
                            if (v.velvetIdx >= static_cast<float>(kNoiseBufferSize)) v.velvetIdx -= static_cast<float>(kNoiseBufferSize);

                            float filtered = v.biquad1.process(velvet);
                            float att = std::min(1.0f, v.ageSec / std::max(0.002f, v.durationSec * 0.35f));
                            float dec = std::max(0.0f, 1.0f - (v.ageSec / v.durationSec));
                            float env = std::sin(att * kHalfPi) * dec;
                            sample = filtered * env * v.intensity * 1.5f;
                        }
                        break;
                    }

                    case VoiceType::Snap: {
                        const float finalFreq = pp.cardRigidityFreq * v.pitchMod;

                        // 1. Triangle Card Deflection Transient (sweeping down to 130Hz in 22ms)
                        float triOut = 0.0f;
                        if (v.ageSec < 0.022f) {
                            float norm22 = v.ageSec / 0.022f;
                            v.triFreq = std::max(130.0f, v.triFreq * v.triFreqStep);
                            v.phaseTri += v.triFreq * dt;
                            if (v.phaseTri >= 1.0f) v.phaseTri -= 1.0f;
                            float rawTri = std::abs(v.phaseTri * 4.0f - 2.0f) - 1.0f;
                            float triGain = 0.42f * v.intensity * std::exp(-8.34f * norm22);
                            triOut = v.biquad1.process(rawTri * triGain);
                        }

                        // 2. Core Velvet Noise Burst (sweeping down in 28ms, through snap BP -> air shelf -> felt cutoff)
                        float noiseOut = 0.0f;
                        if (v.ageSec < 0.038f && hasVelvet) {
                            size_t vIdx = static_cast<size_t>(v.velvetIdx) % kNoiseBufferSize;
                            float velvet = velvetNoiseBuffer_[vIdx];
                            v.velvetIdx += v.velvetPlaybackRate;
                            if (v.velvetIdx >= static_cast<float>(kNoiseBufferSize)) v.velvetIdx -= static_cast<float>(kNoiseBufferSize);

                            // Control-rate filter update every 16 samples for performance
                            if ((v.subCounter & 15) == 0) {
                                float norm28 = std::min(1.0f, v.ageSec / 0.028f);
                                float fSnap = finalFreq * std::pow(0.65f, norm28);
                                v.biquad2.c = makeBandpass(fSnap, 4.2f, sr);
                            }

                            float bp = v.biquad2.process(velvet);
                            float air = v.biquad3.process(bp);
                            float felt = v.biquad5.process(air);

                            float noiseGain = 0.0f;
                            if (v.ageSec < 0.0008f) {
                                noiseGain = 0.0001f + (0.85f * v.intensity - 0.0001f) * (v.ageSec / 0.0008f);
                            } else {
                                noiseGain = 0.85f * v.intensity * std::exp(-8.9f * ((v.ageSec - 0.0008f) / 0.0372f));
                            }
                            noiseOut = felt * noiseGain;
                        }

                        // 3. Dirac Edge-Snap Needle Pulse (9.4kHz square down to 1.8kHz in 2.5ms + Comb Dispersion)
                        float diracOut = 0.0f;
                        if (v.ageSec < 0.0025f && pp.edgeSnapCrispness > 0.05f) {
                            v.diracFreq = std::max(1800.0f, v.diracFreq * v.diracFreqStep);
                            v.phaseDirac += v.diracFreq * dt;
                            if (v.phaseDirac >= 1.0f) v.phaseDirac -= 1.0f;
                            float rawSquare = (v.phaseDirac < 0.5f) ? 0.90f : -0.90f;
                            float hp = v.biquad4.process(rawSquare);

                            float diracGain = 0.90f * pp.edgeSnapCrispness * v.intensity * std::exp(-8.9f * (v.ageSec / 0.0022f));
                            float sig = hp * diracGain;

                            // Comb dispersion / sweeping flanger delay
                            float curDelay = v.combDelaySamples;
                            if (pp.flangerDepth > 0.00001f) {
                                v.lfoPhase += pp.flangerRate * kTwoPi * dt;
                                if (v.lfoPhase >= kTwoPi) v.lfoPhase -= kTwoPi;
                                curDelay += (pp.flangerDepth * sr) * (0.5f + 0.5f * std::sin(v.lfoPhase));
                            }
                            curDelay = std::clamp(curDelay, 1.0f, static_cast<float>(Voice::kCombBufferSize - 2));

                            float readPos = static_cast<float>(v.combWriteIdx) - curDelay;
                            while (readPos < 0.0f) readPos += static_cast<float>(Voice::kCombBufferSize);
                            size_t i0 = static_cast<size_t>(readPos) % Voice::kCombBufferSize;
                            size_t i1 = (i0 + 1) % Voice::kCombBufferSize;
                            float frac = readPos - std::floor(readPos);
                            float delayed = v.combBuffer[i0] * (1.0f - frac) + v.combBuffer[i1] * frac;

                            float feedback = (pp.flangerDepth > 0.00001f) ? pp.flangerFeedback : 0.0f;
                            v.combBuffer[v.combWriteIdx] = sig + feedback * delayed;
                            diracOut = sig + 0.55f * delayed;
                            v.combWriteIdx = (v.combWriteIdx + 1) % Voice::kCombBufferSize;
                        }

                        sample = (triOut + noiseOut + diracOut) * 0.95f;
                        break;
                    }

                    case VoiceType::Tap: {
                        // Procedural Physical Card Tap modeled from cardsounds/card-tap.wav
                        float velvet = 0.0f;
                        if (hasVelvet) {
                            size_t vIdx = static_cast<size_t>(v.velvetIdx) % kNoiseBufferSize;
                            velvet = velvetNoiseBuffer_[vIdx];
                            v.velvetIdx += v.velvetPlaybackRate;
                            if (v.velvetIdx >= static_cast<float>(kNoiseBufferSize)) v.velvetIdx -= static_cast<float>(kNoiseBufferSize);
                        } else {
                            velvet = nextNoise();
                        }

                        float cont = nextNoise();
                        if (hasContinuous) {
                            size_t cIdx = static_cast<size_t>(v.continuousIdx) % kNoiseBufferSize;
                            cont = continuousNoiseBuffer_[cIdx] * 3.5f;
                            v.continuousIdx += 1.0f;
                            if (v.continuousIdx >= static_cast<float>(kNoiseBufferSize)) v.continuousIdx -= static_cast<float>(kNoiseBufferSize);
                        }

                        const float exc = cont * 0.55f + velvet * 0.45f;
                        const float bpMain = v.biquad1.process(exc);
                        const float bpAir  = v.biquad2.process(exc);
                        const float bpSnap = v.biquad3.process(exc);
                        const float bpBody = v.biquad4.process(cont);

                        const float lenScale = v.tapLengthScale;
                        const float attTap = std::min(1.0f, v.ageSec / 0.0004f);
                        const float tauTap = 0.0018f * lenScale;
                        float tapEnv = std::exp(-v.ageSec / tauTap);
                        if (v.ageSec >= v.tapBounceDelaySec) {
                            const float bounceAge = v.ageSec - v.tapBounceDelaySec;
                            tapEnv += v.tapBounceGain * std::exp(-bounceAge / (0.0009f * lenScale));
                        }
                        tapEnv *= attTap;

                        const float tauBody = 0.0024f * lenScale;
                        const float bodyEnv = attTap * std::exp(-v.ageSec / tauBody);

                        const float crispOut = (bpMain * 1.25f + bpAir * 0.65f + bpSnap * 0.32f) * tapEnv
                                             + (bpBody * v.tapBodyGain) * bodyEnv;
                        const float feltCrisp = v.biquad5.process(crispOut);

                        // Warm finger/table coupling thump (74Hz -> 54Hz)
                        v.dropFreq = std::max(30.0f, v.dropFreq * v.dropFreqStep);
                        v.phaseSine += v.dropFreq * dt;
                        if (v.phaseSine >= 1.0f) v.phaseSine -= 1.0f;
                        const float thumpAtt = std::min(1.0f, v.ageSec / 0.0012f);
                        const float thumpEnv = thumpAtt * std::exp(-v.ageSec / (0.010f * lenScale));
                        const float thumpOut = std::sin(v.phaseSine * kTwoPi) * v.tapThumpGain * thumpEnv;

                        sample = (feltCrisp + thumpOut) * v.intensity * 1.15f;
                        break;
                    }

                    case VoiceType::Slide: {
                        // 100% Procedural LPC-16 Cellulose Multi-Formant Synthesis
                        // Derived from cardsounds/deal-series.wav (LSD = 1.08 dB)
                        // Captures authentic paper cellulose resonance (3.5kHz, 6.3kHz, 11.0kHz, 13.7kHz)
                        float inNoise = 0.0f;
                        if (hasVelvet) {
                            size_t vIdx = static_cast<size_t>(v.velvetIdx) % kNoiseBufferSize;
                            inNoise = velvetNoiseBuffer_[vIdx] * 0.70f;
                            v.velvetIdx += v.velvetPlaybackRate;
                            if (v.velvetIdx >= static_cast<float>(kNoiseBufferSize)) v.velvetIdx -= static_cast<float>(kNoiseBufferSize);
                        }
                        if (hasContinuous) {
                            size_t cIdx = static_cast<size_t>(v.continuousIdx) % kNoiseBufferSize;
                            inNoise += continuousNoiseBuffer_[cIdx] * 0.30f;
                            v.continuousIdx += 1.0f;
                        }
                        if (!hasVelvet && !hasContinuous) {
                            inNoise = nextNoise();
                        }

                        // All-Pole LPC-16 Multi-Formant Recursion:
                        float lpcOut = kLpcDealGain * inNoise;
                        size_t curIdx = v.lpcIdx;
                        for (size_t k = 0; k < 16; ++k) {
                            size_t prevPos = (curIdx - 1 - k) & 15;
                            lpcOut -= kLpcDeal[k] * v.lpcHistory[prevPos];
                        }
                        v.lpcHistory[curIdx] = lpcOut;
                        v.lpcIdx = static_cast<uint8_t>((curIdx + 1) & 15);

                        // Felt acoustic damping lowpass (or deal HPF) + Air presence shelf
                        float feltFiltered = v.biquad1.process(lpcOut);
                        float airFiltered = v.biquad2.process(feltFiltered);
                        float flexFiltered = v.biquad3.process(inNoise) * 0.25f;

                        // Envelope selection: accelerating swell for deal swipes vs smooth ease for drags
                        float fricGain = 0.0f;
                        if (v.isDealSwell) {
                            // Authentic accelerating deal swipe modeled from cardsounds/deal-series.wav
                            // Friction swells as card is flicked across baize, peaking at arrival (t ~ durationSec - 10ms)
                            const float swellPeak = std::max(0.020f, v.durationSec - 0.010f);
                            if (v.ageSec < swellPeak) {
                                float progress = v.ageSec / swellPeak;
                                fricGain = 0.16f + 0.84f * std::pow(progress, 1.35f);
                            } else {
                                float decayFraction = (v.ageSec - swellPeak) / 0.010f;
                                fricGain = 1.0f * std::exp(-6.5f * decayFraction);
                            }
                        } else {
                            // Standard ease-in card drag across baize
                            const float attT = 0.014f;
                            if (v.ageSec < attT) {
                                fricGain = 0.95f * (v.ageSec / attT);
                            } else {
                                float decayFraction = (v.ageSec - attT) / std::max(0.010f, v.durationSec - attT);
                                fricGain = 0.95f * std::exp(-5.2f * decayFraction);
                            }
                        }

                        float slideOut = airFiltered + flexFiltered;
                        if (v.isDealSwell) {
                            // Control-rate low-pass filter sweep for subtle high-frequency air variation (every 16 samples)
                            if ((v.subCounter & 15) == 0) {
                                v.slideFreq = std::clamp(v.slideFreq * v.slideFreqStep, 4800.0f, 18000.0f);
                                v.biquad4.c = makeLowpass(v.slideFreq, 0.707f, sr);
                            }
                            slideOut = v.biquad4.process(slideOut);
                        }

                        sample = slideOut * fricGain * v.intensity * 2.2f;

                        // Sweeping flanger comb modulation for futuristic flare on card slides & deals
                        if (pp.flangerDepth > 0.00001f) {
                            v.lfoPhase += pp.flangerRate * kTwoPi * dt;
                            if (v.lfoPhase >= kTwoPi) v.lfoPhase -= kTwoPi;
                            float curDelay = v.combDelaySamples + (pp.flangerDepth * sr) * (0.5f + 0.5f * std::sin(v.lfoPhase));
                            curDelay = std::clamp(curDelay, 1.0f, static_cast<float>(Voice::kCombBufferSize - 2));

                            float readPos = static_cast<float>(v.combWriteIdx) - curDelay;
                            while (readPos < 0.0f) readPos += static_cast<float>(Voice::kCombBufferSize);
                            size_t i0 = static_cast<size_t>(readPos) % Voice::kCombBufferSize;
                            size_t i1 = (i0 + 1) % Voice::kCombBufferSize;
                            float frac = readPos - std::floor(readPos);
                            float delayed = v.combBuffer[i0] * (1.0f - frac) + v.combBuffer[i1] * frac;

                            v.combBuffer[v.combWriteIdx] = sample + pp.flangerFeedback * delayed;
                            sample = sample * 0.65f + delayed * 0.55f;
                            v.combWriteIdx = (v.combWriteIdx + 1) % Voice::kCombBufferSize;
                        }
                        break;
                    }

                    case VoiceType::Drag: {
                        // Dual-band airborne card drag: soft lower air whoosh + delicate high paper-edge whisper
                        float inNoise = nextNoise();
                        if (hasContinuous) {
                            size_t cIdx = static_cast<size_t>(v.continuousIdx) % kNoiseBufferSize;
                            inNoise = continuousNoiseBuffer_[cIdx] * 3.2f;
                            v.continuousIdx += 1.0f;
                        }
                        float hpOut = v.biquad1.process(inNoise);
                        float lp1Out = v.biquad2.process(hpOut);
                        float lowWhoosh = v.biquad3.process(lp1Out);
                        // Parallel airy high-frequency whisper (natural mid-scoop between ~600Hz and ~4.5kHz)
                        float airWhisper = v.biquad4.process(inNoise) * 0.38f;

                        float progress = std::clamp(v.ageSec / std::max(0.001f, v.durationSec), 0.0f, 1.0f);
                        float s = std::sin(kPi * progress);
                        float env = s * s; // Smooth Hann bell for seamless overlap during drag
                        sample = (lowWhoosh + airWhisper) * env * v.intensity * 0.052f;

                        if (pp.flangerDepth > 0.00001f) {
                            v.lfoPhase += pp.flangerRate * kTwoPi * dt;
                            if (v.lfoPhase >= kTwoPi) v.lfoPhase -= kTwoPi;
                            float curDelay = v.combDelaySamples + (pp.flangerDepth * sr) * (0.5f + 0.5f * std::sin(v.lfoPhase));
                            curDelay = std::clamp(curDelay, 1.0f, static_cast<float>(Voice::kCombBufferSize - 2));

                            float readPos = static_cast<float>(v.combWriteIdx) - curDelay;
                            while (readPos < 0.0f) readPos += static_cast<float>(Voice::kCombBufferSize);
                            size_t i0 = static_cast<size_t>(readPos) % Voice::kCombBufferSize;
                            size_t i1 = (i0 + 1) % Voice::kCombBufferSize;
                            float frac = readPos - std::floor(readPos);
                            float delayed = v.combBuffer[i0] * (1.0f - frac) + v.combBuffer[i1] * frac;

                            v.combBuffer[v.combWriteIdx] = sample + pp.flangerFeedback * delayed;
                            sample = sample * 0.65f + delayed * 0.55f;
                            v.combWriteIdx = (v.combWriteIdx + 1) % Voice::kCombBufferSize;
                        }
                        break;
                    }

                    case VoiceType::Drop: {
                        // Two-stage physical touchdown modeled from cardsounds/place.wav:
                        // Stage 1 (t=0 to split): Leading corner/edge touch (crisp 5.8kHz micro-tick)
                        // Stage 2 (t >= split): Card face air slap (3.8kHz) + body knock (920Hz) + table thump (95->48Hz)
                        float edgeOut = 0.0f;
                        float slapOut = 0.0f;
                        float knockOut = 0.0f;
                        float thudOut = 0.0f;

                        float noiseSample = nextNoise();
                        if (hasContinuous) {
                            size_t cIdx = static_cast<size_t>(v.continuousIdx) % kNoiseBufferSize;
                            noiseSample = continuousNoiseBuffer_[cIdx] * 3.5f;
                            v.continuousIdx += 1.0f;
                        }

                        // Stage 1: Leading edge touch tick
                        if (v.ageSec < v.dropSplitSec) {
                            float edgeFilt = v.biquad2.process(noiseSample);
                            float edgeGain = 0.0f;
                            if (v.ageSec < 0.0008f) {
                                edgeGain = v.dropEdgeGain * (v.ageSec / 0.0008f);
                            } else {
                                edgeGain = v.dropEdgeGain * std::exp(-(v.ageSec - 0.0008f) / 0.0022f);
                            }
                            edgeOut = edgeFilt * edgeGain;
                        }

                        // Stage 2: Main touchdown
                        if (v.ageSec >= v.dropSplitSec) {
                            const float bodyAge = v.ageSec - v.dropSplitSec;

                            // 1. Air Slap (3.8kHz)
                            float slapFilt = v.biquad1.process(noiseSample);
                            float slapGain = 0.0f;
                            if (bodyAge < 0.0010f) {
                                slapGain = v.dropSlapGain * (bodyAge / 0.0010f);
                            } else {
                                slapGain = v.dropSlapGain * std::exp(-(bodyAge - 0.0010f) / 0.0050f);
                            }
                            slapOut = slapFilt * slapGain;

                            // 2. Card Body Knock (920Hz)
                            float knockFilt = v.biquad3.process(noiseSample);
                            float knockGain = 0.0f;
                            if (bodyAge < 0.0012f) {
                                knockGain = v.dropKnockGain * (bodyAge / 0.0012f);
                            } else {
                                knockGain = v.dropKnockGain * std::exp(-(bodyAge - 0.0012f) / 0.0065f);
                            }
                            knockOut = knockFilt * knockGain;

                            // 3. Deep Table Thump (95Hz -> 48Hz in 20ms)
                            v.dropFreq = std::max(48.0f, v.dropFreq * v.dropFreqStep);
                            v.phaseSine += v.dropFreq * dt;
                            if (v.phaseSine >= 1.0f) v.phaseSine -= 1.0f;
                            float rawSine = std::sin(v.phaseSine * kTwoPi);
                            float thudGain = v.dropThudGain * std::exp(-bodyAge / 0.014f);
                            thudOut = rawSine * thudGain;
                        }

                        sample = (edgeOut + slapOut + knockOut + thudOut) * v.intensity * 0.95f;
                        break;
                    }

                    case VoiceType::ShuffleRiffle: {
                        // 100% Procedural Single-Voice Discrete Transient Riffle Cascade
                        // Models dynamic PhISEM card corner releases with non-repeating stochastic intervals
                        float inNoise = 0.0f;
                        if (hasVelvet) {
                            size_t vIdx = static_cast<size_t>(v.velvetIdx) % kNoiseBufferSize;
                            inNoise = velvetNoiseBuffer_[vIdx];
                            v.velvetIdx += v.velvetPlaybackRate;
                            if (v.velvetIdx >= static_cast<float>(kNoiseBufferSize)) v.velvetIdx -= static_cast<float>(kNoiseBufferSize);
                        } else {
                            inNoise = nextNoise();
                        }

                        const bool isLoud = (v.shuffleMode == 1);

                        // Check dynamic PhISEM card snap schedule:
                        if (v.snapIdx < v.numRiffleSnaps) {
                            if (v.ageSec >= v.riffleSnaps[v.snapIdx].timeSec) {
                                v.snapEnv = v.riffleSnaps[v.snapIdx].amplitude;
                                v.snapIdx++;
                            }
                        }

                        // Exponential decay of discrete card corner snap (~2.6 ms)
                        v.snapEnv *= 0.9926f;

                        // 1. Discrete card corner snap impulse (formant bandpass + crisp air presence)
                        float snapSignal = inNoise * v.snapEnv;
                        float snapBp = v.biquad1.process(snapSignal);
                        float snapAir = v.biquad2.process(snapSignal) * 0.35f;
                        float snapOut = (snapBp + snapAir) * (isLoud ? 1.45f : 1.10f);

                        // 2. Continuous background card-on-card friction flutter
                        float flutterFilt = v.biquad3.process(inNoise);
                        // Riffle bow envelope: rises smoothly, peaks during main interleave, settles before gather
                        float flutterEnv = std::sin(std::clamp(normAge / 0.85f, 0.0f, 1.0f) * kPi);
                        float flutterOut = flutterFilt * flutterEnv * (isLoud ? 0.32f : 0.25f);

                        // 3. Trailing Baize gather slide as packets square up (after final card drop)
                        float gatherOut = 0.0f;
                        if (normAge > 0.72f) {
                            float normTail = (normAge - 0.72f) / 0.28f;
                            float gatherFilt = v.biquad4.process(inNoise);
                            gatherOut = gatherFilt * std::sin(normTail * kPi) * 0.50f;
                        }

                        sample = (snapOut + flutterOut + gatherOut) * v.intensity * 1.15f;
                        break;
                    }

                    case VoiceType::SpectreWhisper:
                    default: {
                        v.phaseBody += 396.0f * v.pitchMod * dt;
                        if (v.phaseBody >= 1.0f) v.phaseBody -= 1.0f;

                        v.phaseThud += (396.0f * v.pitchMod * 1.503f) * dt;
                        if (v.phaseThud >= 1.0f) v.phaseThud -= 1.0f;

                        float whisper = v.biquad1.process(nextNoise()) * 0.25f;
                        float env = std::sin(normAge * kPi) * std::exp(-2.2f * normAge);
                        float tone = 0.55f * std::sin(v.phaseBody * kTwoPi) + 0.45f * std::sin(v.phaseThud * kTwoPi);
                        sample = (tone * 0.75f + whisper * 0.25f) * env * v.intensity * 0.35f;
                        break;
                    }
                    case VoiceType::MagicTine: {
                        float raw = nextNoise();
                        float body = v.biquad1.process(raw);
                        float edge = v.biquad2.process(raw);
                        float puff1 = std::exp(-((normAge - 0.08f) * (normAge - 0.08f)) / 0.0045f);
                        float puff2 = std::exp(-((normAge - 0.56f) * (normAge - 0.56f)) / 0.0035f);
                        float env = 0.65f * puff1 + 0.90f * puff2;
                        sample = (body * 0.65f + edge * 0.35f) * env * 0.24f * v.intensity;
                        break;
                    }
                }
            }

            // Per-voice 3D distance air absorption + micro-ITD & far-ear head shadow
            if (v.distAirAlpha < 0.995f) {
                v.distAirLp += v.distAirAlpha * (sample - v.distAirLp);
                sample = v.distAirLp;
            }
            if (v.itdDelaySamples > 0) {
                v.itdBuf[v.itdWriteIdx] = sample;
                const uint8_t rIdx = static_cast<uint8_t>((v.itdWriteIdx + Voice::kItdBufferSize - v.itdDelaySamples) & (Voice::kItdBufferSize - 1));
                float farSample = v.itdBuf[rIdx];
                v.itdWriteIdx = static_cast<uint8_t>((v.itdWriteIdx + 1) & (Voice::kItdBufferSize - 1));
                if (v.headShadowAlpha < 0.995f) {
                    v.headShadowLp += v.headShadowAlpha * (farSample - v.headShadowLp);
                    farSample = v.headShadowLp;
                }
                if (v.itdDelayRight) {
                    mixL += sample * v.gainL;
                    mixR += farSample * v.gainR;
                } else {
                    mixL += farSample * v.gainL;
                    mixR += sample * v.gainR;
                }
            } else {
                mixL += sample * v.gainL;
                mixR += sample * v.gainR;
            }
        }

        // Space Acoustics Master Foley Bus (direct open-air EQ + sparse velvet-noise early-reflection FIR)
        if (directLowShelfActive_) {
            mixL = directLowShelfL_.process(mixL);
            mixR = directLowShelfR_.process(mixR);
        }
        if (directAirAlpha_ < 0.995f) {
            directAirLpL_ += directAirAlpha_ * (mixL - directAirLpL_);
            directAirLpR_ += directAirAlpha_ * (mixR - directAirLpR_);
            mixL = directAirLpL_;
            mixR = directAirLpR_;
        }
        if (numEarlyReflTaps_ > 0 && earlyReflWetGain_ > 0.001f) {
            const size_t wIdx = earlyReflWriteIdx_;
            earlyReflBufL_[wIdx] = mixL;
            earlyReflBufR_[wIdx] = mixR;
            float wetL = 0.0f;
            float wetR = 0.0f;
            for (uint8_t t = 0; t < numEarlyReflTaps_; ++t) {
                const auto& tap = earlyReflTaps_[t];
                const size_t rIdx = (wIdx + kEarlyReflBufferSize - tap.delaySamples) & (kEarlyReflBufferSize - 1);
                wetL += earlyReflBufL_[rIdx] * tap.gainL;
                wetR += earlyReflBufR_[rIdx] * tap.gainR;
            }
            earlyReflLpL_ += earlyReflDampAlpha_ * (wetL - earlyReflLpL_);
            earlyReflLpR_ += earlyReflDampAlpha_ * (wetR - earlyReflLpR_);
            mixL += earlyReflLpL_ * earlyReflWetGain_;
            mixR += earlyReflLpR_ * earlyReflWetGain_;
            earlyReflWriteIdx_ = (wIdx + 1) & (kEarlyReflBufferSize - 1);
        }

        // Soft saturation limiter to protect against digital clipping
        mixL = std::clamp(mixL * masterVol, -0.92f, 0.92f);
        mixR = std::clamp(mixR * masterVol, -0.92f, 0.92f);
        outInterleavedStereo[f * 2 + 0] = mixL;
        outInterleavedStereo[f * 2 + 1] = mixR;
    }

    mixAmbience(outInterleavedStereo, frameCount, sr, ambVol);
    mixVoiceWav(outInterleavedStereo, frameCount);
}

bool AudioFoleyEngine::playVoiceWav(const std::string& wavPath, float gain) {
    if (wavPath.empty()) return false;
    ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 2, 48000);
    ma_decoder decoder{};
    if (ma_decoder_init_file(wavPath.c_str(), &decCfg, &decoder) != MA_SUCCESS) {
        return false;
    }

    ma_uint64 totalFrames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
    std::vector<float> decoded;
    if (totalFrames > 0) {
        decoded.resize(static_cast<size_t>(totalFrames) * 2);
        ma_uint64 framesRead = 0;
        ma_decoder_read_pcm_frames(&decoder, decoded.data(), totalFrames, &framesRead);
        decoded.resize(static_cast<size_t>(framesRead) * 2);
    } else {
        std::vector<float> chunk(8192 * 2);
        for (;;) {
            ma_uint64 framesRead = 0;
            ma_result res = ma_decoder_read_pcm_frames(&decoder, chunk.data(), 8192, &framesRead);
            if (framesRead > 0) {
                decoded.insert(decoded.end(), chunk.begin(), chunk.begin() + static_cast<size_t>(framesRead) * 2);
            }
            if (res != MA_SUCCESS || framesRead == 0) break;
        }
    }
    ma_decoder_uninit(&decoder);
    if (decoded.empty()) return false;

    std::lock_guard<std::mutex> lk(voiceWavMutex_);
    voiceWavStereo_ = std::move(decoded);
    voiceWavCursor_ = 0;
    voiceWavGain_ = std::clamp(gain, 0.0f, 2.0f);
    voiceWavPlaying_ = true;
    return true;
}

void AudioFoleyEngine::stopVoiceWav() {
    std::lock_guard<std::mutex> lk(voiceWavMutex_);
    voiceWavPlaying_ = false;
    voiceWavCursor_ = 0;
}

void AudioFoleyEngine::mixVoiceWav(float* outInterleavedStereo, uint32_t frameCount) noexcept {
    std::unique_lock<std::mutex> lk(voiceWavMutex_, std::try_to_lock);
    if (!lk.owns_lock() || !voiceWavPlaying_ || voiceWavStereo_.empty()) return;

    const size_t totalFrames = voiceWavStereo_.size() / 2;
    for (uint32_t f = 0; f < frameCount; ++f) {
        if (voiceWavCursor_ >= totalFrames) {
            voiceWavPlaying_ = false;
            break;
        }
        const float l = voiceWavStereo_[voiceWavCursor_ * 2 + 0] * voiceWavGain_;
        const float r = voiceWavStereo_[voiceWavCursor_ * 2 + 1] * voiceWavGain_;
        outInterleavedStereo[f * 2 + 0] = std::clamp(outInterleavedStereo[f * 2 + 0] + l, -0.96f, 0.96f);
        outInterleavedStereo[f * 2 + 1] = std::clamp(outInterleavedStereo[f * 2 + 1] + r, -0.96f, 0.96f);
        ++voiceWavCursor_;
    }
}

bool AudioFoleyEngine::loadFromEatsScript(const std::string& script) {
    if (script.empty()) return false;

    uint32_t inactiveIdx = 1 - activeBankIndex_.load(std::memory_order_relaxed);
    FoleySoundBank& targetBank = soundBanks_[inactiveIdx];
    // Start from a clean default baseline so custom DSP overrides or embedded samples
    // from a previously loaded pack do not leak into the new soundpack.
    populateDefaultBank(targetBank);

    auto parseDev = [](const eatsbits::eatscript::Value& val, float defBase, float defDev) -> std::pair<float, float> {
        if (val.isNumber()) {
            return { val.asFloat(defBase), defDev };
        }
        if (val.isDict()) {
            float b = val.hasKey("base") ? val.get("base").asFloat(defBase) : defBase;
            float d = val.hasKey("dev") ? val.get("dev").asFloat(defDev) : defDev;
            return { b, d };
        }
        return { defBase, defDev };
    };

    auto mapSoundName = [](const std::string& name) -> uint16_t {
        std::string lower;
        for (char c : name) lower += static_cast<char>(std::tolower(c));
        if (lower == "snap" || lower == "tap" || lower == "cardsnap" || lower == "card_snap" || lower == "cardtap" || lower == "card_tap" || lower == "woodclick" || lower == "wood_click") return FoleySound::Snap;
        if (lower == "deal" || lower == "cardslide" || lower == "card_deal" || lower == "card_deal_series" || lower == "deal_series" || lower == "single" || lower == "card_single") return FoleySound::Deal;
        if (lower == "place" || lower == "drop" || lower == "cardplace" || lower == "card_place" || lower == "carddrop" || lower == "card_drop" || lower == "authentic_place") return FoleySound::Place;
        if (lower == "shuffle" || lower == "deckshuffle" || lower == "deck_shuffle" || lower == "riffle") return FoleySound::Shuffle;
        if (lower == "texas_pitch" || lower == "texaspitch" || lower == "flurry" || lower == "deal_flurry") return FoleySound::TexasPitch;
        if (lower == "flip" || lower == "turnover") return FoleySound::Flip;
        if (lower == "slide" || lower == "sweep") return FoleySound::Slide;
        if (lower == "drag" || lower == "carddrag" || lower == "card_drag") return FoleySound::Drag;
        if (lower == "spectre" || lower == "spectrewhisper" || lower == "spectre_whisper") return FoleySound::SpectreWhisper;
        return 0xFFFF;
    };

    eatsbits::eatscript::Evaluator evaluator;

    auto defineSoundFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                             const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (args.empty()) return eatsbits::eatscript::Value(false);
        std::string soundName;
        uint16_t sId = 0xFFFF;
        if (args[0].isString()) {
            soundName = args[0].asString();
            sId = mapSoundName(soundName);
        } else if (args[0].isNumber()) {
            sId = static_cast<uint16_t>(args[0].asInt());
        }

        const eatsbits::eatscript::Value* opts = nullptr;
        if (args.size() > 1 && args[1].isDict()) {
            opts = &args[1];
        }
        if (!opts) return eatsbits::eatscript::Value(false);

        FoleySoundDef soundDef{};
        soundDef.name = soundName;
        soundDef.soundId = sId;
        soundDef.isCustom = true;

        if (opts->hasKey("duration")) {
            auto [b, d] = parseDev(opts->get("duration"), 0.060f, 0.10f);
            soundDef.durationBase = b;
            soundDef.durationDev = d;
        }
        if (opts->hasKey("gain") || opts->hasKey("volume")) {
            auto [b, d] = parseDev(opts->hasKey("gain") ? opts->get("gain") : opts->get("volume"), 1.0f, 0.05f);
            soundDef.gainBase = b;
            soundDef.gainDev = d;
        }
        if (opts->hasKey("pan")) {
            auto [b, d] = parseDev(opts->get("pan"), 0.0f, 0.05f);
            soundDef.panBase = b;
            soundDef.panDev = d;
        }

        // Parse modal resonators (modes, peel_friction, landing)
        if (opts->hasKey("modes") && opts->get("modes").isList()) {
            const auto& modeList = opts->get("modes").listVal;
            soundDef.hasModalResonators = true;
            soundDef.numModes = std::min<size_t>(modeList.size(), 4);
            for (size_t i = 0; i < soundDef.numModes; ++i) {
                const auto& mVal = modeList[i];
                if (!mVal.isDict()) continue;
                auto& mDef = soundDef.modes[i];

                if (mVal.hasKey("freq") || mVal.hasKey("freq_base")) {
                    const auto& fKey = mVal.hasKey("freq") ? mVal.get("freq") : mVal.get("freq_base");
                    auto [b, d] = parseDev(fKey, 2600.0f, 0.05f);
                    mDef.freqBase = b;
                    mDef.freqDev = d;
                }
                if (mVal.hasKey("freq_dev")) {
                    mDef.freqDev = mVal.get("freq_dev").asFloat(0.05f);
                }

                if (mVal.hasKey("decay") || mVal.hasKey("decay_base")) {
                    const auto& dKey = mVal.hasKey("decay") ? mVal.get("decay") : mVal.get("decay_base");
                    auto [b, d] = parseDev(dKey, 0.015f, 0.08f);
                    mDef.decayBase = b;
                    mDef.decayDev = d;
                }
                if (mVal.hasKey("decay_dev")) {
                    mDef.decayDev = mVal.get("decay_dev").asFloat(0.08f);
                }

                if (mVal.hasKey("gain") || mVal.hasKey("weight")) {
                    mDef.gain = mVal.hasKey("gain") ? mVal.get("gain").asFloat(1.0f) : mVal.get("weight").asFloat(1.0f);
                }
                if (mVal.hasKey("q") || mVal.hasKey("resonance")) {
                    mDef.q = mVal.hasKey("q") ? mVal.get("q").asFloat(10.0f) : mVal.get("resonance").asFloat(10.0f);
                }
            }

            if (opts->hasKey("peel_friction") && opts->get("peel_friction").isDict()) {
                const auto& pDict = opts->get("peel_friction");
                if (pDict.hasKey("duration") || pDict.hasKey("duration_base")) {
                    auto [b, d] = parseDev(pDict.hasKey("duration") ? pDict.get("duration") : pDict.get("duration_base"), 0.016f, 0.20f);
                    soundDef.peelFriction.durationBase = b;
                    soundDef.peelFriction.durationDev = d;
                }
                if (pDict.hasKey("duration_dev")) soundDef.peelFriction.durationDev = pDict.get("duration_dev").asFloat(0.20f);
                if (pDict.hasKey("filter_cutoff") || pDict.hasKey("cutoff")) {
                    soundDef.peelFriction.filterCutoff = pDict.hasKey("filter_cutoff") ? pDict.get("filter_cutoff").asFloat(7200.0f)
                                                                                      : pDict.get("cutoff").asFloat(7200.0f);
                }
                if (pDict.hasKey("gain") || pDict.hasKey("gain_base")) {
                    soundDef.peelFriction.gainBase = pDict.hasKey("gain") ? pDict.get("gain").asFloat(0.35f)
                                                                          : pDict.get("gain_base").asFloat(0.35f);
                }
            }

            if (opts->hasKey("landing") && opts->get("landing").isDict()) {
                const auto& lDict = opts->get("landing");
                if (lDict.hasKey("delay") || lDict.hasKey("delay_base")) {
                    auto [b, d] = parseDev(lDict.hasKey("delay") ? lDict.get("delay") : lDict.get("delay_base"), 0.024f, 0.20f);
                    soundDef.landing.delayBase = b;
                    soundDef.landing.delayDev = d;
                }
                if (lDict.hasKey("delay_dev")) soundDef.landing.delayDev = lDict.get("delay_dev").asFloat(0.20f);
                if (lDict.hasKey("thud_frequency") || lDict.hasKey("freq")) {
                    soundDef.landing.thudFreq = lDict.hasKey("thud_frequency") ? lDict.get("thud_frequency").asFloat(320.0f)
                                                                               : lDict.get("freq").asFloat(320.0f);
                }
                if (lDict.hasKey("gain") || lDict.hasKey("gain_base")) {
                    soundDef.landing.gainBase = lDict.hasKey("gain") ? lDict.get("gain").asFloat(0.50f)
                                                                     : lDict.get("gain_base").asFloat(0.50f);
                }
                if (lDict.hasKey("double_tap_chance")) soundDef.landing.doubleTapChance = lDict.get("double_tap_chance").asFloat(0.45f);
                if (lDict.hasKey("double_tap_split")) soundDef.landing.doubleTapSplit = lDict.get("double_tap_split").asFloat(0.011f);
            }
        }

        if (opts->hasKey("layers") && opts->get("layers").isList()) {
            const auto& layerList = opts->get("layers").listVal;
            soundDef.numLayers = std::min(layerList.size(), kMaxLayersPerSound);
            for (size_t i = 0; i < soundDef.numLayers; ++i) {
                const auto& lVal = layerList[i];
                if (!lVal.isDict()) continue;
                auto& layer = soundDef.layers[i];

                // Generator
                std::string genStr = lVal.hasKey("generator") ? lVal.get("generator").asString()
                                                              : (lVal.hasKey("type") ? lVal.get("type").asString() : "noise");
                for (char& c : genStr) c = static_cast<char>(std::tolower(c));
                if (genStr == "sine") layer.generator = FoleyGenerator::Sine;
                else if (genStr == "triangle" || genStr == "tri") layer.generator = FoleyGenerator::Triangle;
                else if (genStr == "square" || genStr == "pulse") layer.generator = FoleyGenerator::Square;
                else if (genStr == "saw" || genStr == "sawtooth") layer.generator = FoleyGenerator::Saw;
                else layer.generator = FoleyGenerator::Noise;

                if (lVal.hasKey("duty")) layer.dutyCycle = std::clamp(lVal.get("duty").asFloat(0.5f), 0.05f, 0.95f);

                // Pitch / Frequency
                if (lVal.hasKey("freq")) {
                    auto [b, d] = parseDev(lVal.get("freq"), 440.0f, 0.05f);
                    layer.freqStartBase = layer.freqEndBase = b;
                    layer.freqStartDev = layer.freqEndDev = d;
                }
                if (lVal.hasKey("freq_start")) {
                    auto [b, d] = parseDev(lVal.get("freq_start"), 440.0f, 0.05f);
                    layer.freqStartBase = b;
                    layer.freqStartDev = d;
                }
                if (lVal.hasKey("freq_end")) {
                    auto [b, d] = parseDev(lVal.get("freq_end"), layer.freqStartBase, 0.05f);
                    layer.freqEndBase = b;
                    layer.freqEndDev = d;
                }

                // Filter
                if (lVal.hasKey("filter") && lVal.get("filter").isDict()) {
                    const auto& fDict = lVal.get("filter");
                    std::string fType = fDict.hasKey("type") ? fDict.get("type").asString() : "lowpass";
                    for (char& c : fType) c = static_cast<char>(std::tolower(c));
                    if (fType == "lowpass" || fType == "lp") layer.filter = FoleyFilter::Lowpass;
                    else if (fType == "highpass" || fType == "hp") layer.filter = FoleyFilter::Highpass;
                    else if (fType == "bandpass" || fType == "bp") layer.filter = FoleyFilter::Bandpass;
                    else layer.filter = FoleyFilter::None;

                    if (fDict.hasKey("cutoff") || fDict.hasKey("freq")) {
                        auto [b, d] = parseDev(fDict.hasKey("cutoff") ? fDict.get("cutoff") : fDict.get("freq"), 1000.0f, 0.06f);
                        layer.filterCutoffBase = b;
                        layer.filterCutoffDev = d;
                    }
                    if (fDict.hasKey("q") || fDict.hasKey("resonance")) {
                        auto [b, d] = parseDev(fDict.hasKey("q") ? fDict.get("q") : fDict.get("resonance"), 1.0f, 0.05f);
                        layer.filterQBase = b;
                        layer.filterQDev = d;
                    }
                }

                // Envelope
                if (lVal.hasKey("env")) {
                    if (lVal.get("env").isString()) {
                        std::string eStr = lVal.get("env").asString();
                        for (char& c : eStr) c = static_cast<char>(std::tolower(c));
                        if (eStr == "sine" || eStr == "halfsine") layer.envelope = FoleyEnvelope::HalfSine;
                        else if (eStr == "punch" || eStr == "sub") layer.envelope = FoleyEnvelope::PunchSub;
                        else if (eStr == "linear") layer.envelope = FoleyEnvelope::LinearDecay;
                        else if (eStr == "attack_release" || eStr == "ar") layer.envelope = FoleyEnvelope::AttackRelease;
                        else layer.envelope = FoleyEnvelope::Exponential;
                    } else if (lVal.get("env").isDict()) {
                        const auto& eDict = lVal.get("env");
                        if (eDict.hasKey("attack")) layer.attackSec = eDict.get("attack").asFloat(0.005f);
                        if (eDict.hasKey("decay")) layer.decayRate = eDict.get("decay").asFloat(2.0f);
                        if (eDict.hasKey("curve")) {
                            std::string cStr = eDict.get("curve").asString();
                            for (char& c : cStr) c = static_cast<char>(std::tolower(c));
                            if (cStr == "sine") layer.envelope = FoleyEnvelope::HalfSine;
                            else if (cStr == "punch") layer.envelope = FoleyEnvelope::PunchSub;
                            else if (cStr == "linear") layer.envelope = FoleyEnvelope::LinearDecay;
                            else layer.envelope = FoleyEnvelope::AttackRelease;
                        }
                    }
                }
                if (lVal.hasKey("decay")) {
                    layer.decayRate = lVal.get("decay").asFloat(2.0f);
                }
                if (lVal.hasKey("attack")) {
                    layer.attackSec = lVal.get("attack").asFloat(0.005f);
                    layer.envelope = FoleyEnvelope::AttackRelease;
                }

                // Weight / Gain
                if (lVal.hasKey("gain") || lVal.hasKey("weight") || lVal.hasKey("layer_weight")) {
                    const auto& wVal = lVal.hasKey("gain") ? lVal.get("gain")
                                                           : (lVal.hasKey("weight") ? lVal.get("weight") : lVal.get("layer_weight"));
                    auto [b, d] = parseDev(wVal, 1.0f, 0.08f);
                    layer.weightBase = b;
                    layer.weightDev = d;
                }
            }
        }

        if (sId < FoleySound::MaxCoreSounds) {
            if (soundDef.numLayers == 0 && !soundDef.hasModalResonators) {
                // Parameter-only override: preserve built-in physical routine while applying gain/pan/duration
                auto& dst = targetBank.coreSounds[sId];
                if (opts->hasKey("duration")) { dst.durationBase = soundDef.durationBase; dst.durationDev = soundDef.durationDev; }
                if (opts->hasKey("gain") || opts->hasKey("volume")) { dst.gainBase = soundDef.gainBase; dst.gainDev = soundDef.gainDev; }
                if (opts->hasKey("pan")) { dst.panBase = soundDef.panBase; dst.panDev = soundDef.panDev; }
            } else {
                targetBank.coreSounds[sId] = soundDef;
            }
        } else {
            bool found = false;
            for (auto& cs : targetBank.customSounds) {
                if (cs.name == soundName) {
                    cs = soundDef;
                    found = true;
                    break;
                }
            }
            if (!found) targetBank.customSounds.push_back(soundDef);
        }
        return eatsbits::eatscript::Value(true);
    };

    auto defineSeqFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                           const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (args.empty()) return eatsbits::eatscript::Value(false);
        std::string seqName = args[0].asString();
        uint16_t seqId = mapSoundName(seqName);

        const eatsbits::eatscript::Value* opts = nullptr;
        if (args.size() > 1 && args[1].isDict()) {
            opts = &args[1];
        }
        if (!opts) return eatsbits::eatscript::Value(false);

        FoleySequenceDef seq{};
        seq.name = seqName;
        seq.sequenceId = seqId;
        seq.isCustom = true;

        if (opts->hasKey("flips") && opts->get("flips").isDict()) {
            const auto& fDict = opts->get("flips");
            if (fDict.hasKey("count")) {
                if (fDict.get("count").isNumber()) {
                    seq.minFlips = seq.maxFlips = fDict.get("count").asInt();
                } else if (fDict.get("count").isDict()) {
                    seq.minFlips = fDict.get("count").get("min").asInt(6);
                    seq.maxFlips = fDict.get("count").get("max").asInt(8);
                }
            }
            if (fDict.hasKey("min_count")) seq.minFlips = fDict.get("min_count").asInt(6);
            if (fDict.hasKey("max_count")) seq.maxFlips = fDict.get("max_count").asInt(8);

            if (fDict.hasKey("base_gap")) seq.baseGapSec = fDict.get("base_gap").asFloat(0.056f);
            if (fDict.hasKey("gap_jitter")) seq.gapDev = fDict.get("gap_jitter").asFloat(0.15f);

            if (fDict.hasKey("deal_to_place_delay")) {
                auto [b, d] = parseDev(fDict.get("deal_to_place_delay"), 0.036f, 0.10f);
                seq.dealToPlaceDelaySec = b;
                seq.dealToPlaceDelayDev = d;
            }

            if (fDict.hasKey("double_drop_chance")) seq.doubleDropChance = fDict.get("double_drop_chance").asFloat(0.25f);
            if (fDict.hasKey("double_drop_delay") && fDict.get("double_drop_delay").isDict()) {
                seq.doubleDropMinSec = fDict.get("double_drop_delay").get("min").asFloat(0.008f);
                seq.doubleDropMaxSec = fDict.get("double_drop_delay").get("max").asFloat(0.014f);
            }

            if (fDict.hasKey("stereo_alternation")) seq.stereoAlternation = fDict.get("stereo_alternation").asFloat(0.12f);
        }

        if (opts->hasKey("intro_sound")) {
            seq.introSoundId = mapSoundName(opts->get("intro_sound").asString());
        }
        if (opts->hasKey("intro_gain")) seq.introGain = opts->get("intro_gain").asFloat(0.90f);

        if (opts->hasKey("interspersed_sweeps") && opts->get("interspersed_sweeps").isDict()) {
            const auto& swDict = opts->get("interspersed_sweeps");
            if (swDict.hasKey("chance")) seq.interspersedChance = swDict.get("chance").asFloat(0.40f);
            if (swDict.hasKey("max_sweeps")) seq.interspersedMaxCount = swDict.get("max_sweeps").asInt(3);
        }

        if (seqId < FoleySound::MaxCoreSounds) {
            targetBank.coreSequences[seqId] = seq;
        } else {
            targetBank.customSequences.push_back(seq);
        }
        return eatsbits::eatscript::Value(true);
    };

    auto setVarianceFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                             const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (!args.empty() && args[0].isNumber()) {
            targetBank.masterVariance = std::clamp(args[0].asFloat(1.0f), 0.0f, 3.0f);
            return eatsbits::eatscript::Value(true);
        }
        return eatsbits::eatscript::Value(false);
    };

    auto setVolumeFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                           const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (!args.empty() && args[0].isNumber()) {
            setMasterVolume(args[0].asFloat(0.85f));
            return eatsbits::eatscript::Value(true);
        }
        return eatsbits::eatscript::Value(false);
    };

    auto setPhysicalParamsFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                                   const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (!args.empty() && args[0].isDict()) {
            const auto& d = args[0];
            auto& p = targetBank.physicalParams;
            if (d.hasKey("velvet_density")) p.velvetDensity = d.get("velvet_density").asFloat(p.velvetDensity);
            if (d.hasKey("edge_snap")) p.edgeSnapCrispness = d.get("edge_snap").asFloat(p.edgeSnapCrispness);
            if (d.hasKey("air_boost")) p.airBoostDb = d.get("air_boost").asFloat(p.airBoostDb);
            if (d.hasKey("comb_delay")) p.combDelayTime = d.get("comb_delay").asFloat(p.combDelayTime);
            if (d.hasKey("felt_damping")) p.feltDampingCutoff = d.get("felt_damping").asFloat(p.feltDampingCutoff);
            if (d.hasKey("card_rigidity")) p.cardRigidityFreq = d.get("card_rigidity").asFloat(p.cardRigidityFreq);
            if (d.hasKey("flanger_depth")) p.flangerDepth = d.get("flanger_depth").asFloat(p.flangerDepth);
            if (d.hasKey("flanger_rate")) p.flangerRate = d.get("flanger_rate").asFloat(p.flangerRate);
            if (d.hasKey("flanger_feedback")) p.flangerFeedback = d.get("flanger_feedback").asFloat(p.flangerFeedback);
            regenerateVelvetBuffer(p.velvetDensity);
            return eatsbits::eatscript::Value(true);
        }
        return eatsbits::eatscript::Value(false);
    };

    auto applyPresetFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                             const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (!args.empty() && args[0].isString()) {
            std::string name = args[0].asString();
            std::string lower;
            for (char c : name) lower += static_cast<char>(std::tolower(c));
            auto& p = targetBank.physicalParams;
            if (lower == "casino" || lower == "casino_baize" || lower == "default") {
                p = {4200.0f, 0.85f, 5.0f, 0.00018f, 7500.0f, 3200.0f, 0.0f, 1.5f, 0.30f};
            } else if (lower == "glass" || lower == "crystal") {
                loadFromEatsFile("sounds/glass_crystal.eats");
                return eatsbits::eatscript::Value(true);
            } else if (lower == "plastic" || lower == "copag" || lower == "copag_plastic") {
                p = {6000.0f, 1.40f, 9.0f, 0.00009f, 13500.0f, 4800.0f, 0.0f, 1.5f, 0.30f};
            } else if (lower == "bicycle" || lower == "vintage_bicycle" || lower == "paper") {
                p = {2200.0f, 0.70f, -1.5f, 0.00026f, 4800.0f, 2350.0f, 0.0f, 1.5f, 0.30f};
            } else if (lower == "futuristic" || lower == "cyberdeck" || lower == "scifi") {
                p = {4800.0f, 1.15f, 8.5f, 0.00035f, 12500.0f, 4200.0f, 0.00055f, 1.8f, 0.38f};
            }
            regenerateVelvetBuffer(p.velvetDensity);
            return eatsbits::eatscript::Value(true);
        }
        return eatsbits::eatscript::Value(false);
    };

    auto embedNoop = [](const std::vector<eatsbits::eatscript::Value>&,
                        const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        return eatsbits::eatscript::Value(true);
    };

    evaluator.setVariable("sol", eatsbits::eatscript::Value(std::map<std::string, eatsbits::eatscript::Value>{}));
    evaluator.registerMemberFunction("sol", "define_sound_pack",
        [&](const std::vector<eatsbits::eatscript::Value>& args,
            const std::map<std::string, eatsbits::eatscript::Value>& kw) -> eatsbits::eatscript::Value {
            if (args.empty() || !args[0].isDict()) return eatsbits::eatscript::Value(false);
            const auto& d = args[0];
            if (d.hasKey("master_volume")) setVolumeFn({d.get("master_volume")}, kw);
            if (d.hasKey("master_variance")) setVarianceFn({d.get("master_variance")}, kw);
            if (d.hasKey("physical_params")) setPhysicalParamsFn({d.get("physical_params")}, kw);
            if (d.hasKey("configure") && d.get("configure").isFunction()) {
                evaluator.invokeCallable(d.get("configure"));
            }
            return eatsbits::eatscript::Value(true);
        });

    evaluator.setVariable("audio", eatsbits::eatscript::Value(std::map<std::string, eatsbits::eatscript::Value>{}));
    evaluator.registerMemberFunction("audio", "embed_sound", embedNoop);
    evaluator.registerMemberFunction("audio", "embed_sample", embedNoop);
    evaluator.registerMemberFunction("audio", "clear_embedded_sounds", embedNoop);
    evaluator.registerMemberFunction("audio", "clear_embeds", embedNoop);
    evaluator.registerMemberFunction("audio", "define_sound", defineSoundFn);
    evaluator.registerMemberFunction("audio", "define_sequence", defineSeqFn);
    evaluator.registerMemberFunction("audio", "set_master_variance", setVarianceFn);
    evaluator.registerMemberFunction("audio", "set_master_volume", setVolumeFn);
    evaluator.registerMemberFunction("audio", "set_physical_params", setPhysicalParamsFn);
    evaluator.registerMemberFunction("audio", "apply_preset", applyPresetFn);

    evaluator.registerFunction("embed_sound", embedNoop);
    evaluator.registerFunction("embed_sample", embedNoop);
    evaluator.registerFunction("clear_embedded_sounds", embedNoop);
    evaluator.registerFunction("clear_embeds", embedNoop);
    evaluator.registerFunction("define_sound", defineSoundFn);
    evaluator.registerFunction("define_sequence", defineSeqFn);
    evaluator.registerFunction("set_master_variance", setVarianceFn);
    evaluator.registerFunction("set_master_volume", setVolumeFn);
    evaluator.registerFunction("set_physical_params", setPhysicalParamsFn);
    evaluator.registerFunction("apply_preset", applyPresetFn);

    try {
        evaluator.evaluateSource(script);
        if (!evaluator.getLastError().empty()) {
            std::cerr << "[SolEngine Audio] Eatscript error: " << evaluator.getLastError() << std::endl;
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[SolEngine Audio] Exception parsing audio script: " << e.what() << std::endl;
        return false;
    }

    std::cout << "[SolEngine Audio] Successfully loaded custom audio soundpack. Master variance: "
              << targetBank.masterVariance << std::endl;

    // Atomically flip active bank
    masterVariance_.store(targetBank.masterVariance, std::memory_order_relaxed);
    activeBankIndex_.store(inactiveIdx, std::memory_order_release);
    return true;
}

bool AudioFoleyEngine::loadFromEatsFile(const std::string& filePath) {
    const std::vector<std::string> searchPaths = {
        filePath,
        "sounds/" + filePath,
        "web/sounds/" + filePath,
        "web/" + filePath,
        "../" + filePath,
        "../../" + filePath,
        "../../sounds/" + filePath,
        "../../web/sounds/" + filePath
    };

    for (const auto& candidate : searchPaths) {
        std::ifstream file(candidate);
        if (file.is_open()) {
            std::string script((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            return loadFromEatsScript(script);
        }
    }
    return false;
}

void AudioFoleyEngine::setSoundPackId(const std::string& packId) {
    std::string target = packId.empty() ? "default" : packId;
    if (target == activeSoundPackId_) {
        return;
    }
    for (const auto& sp : availableSoundPacks()) {
        if (sp.id == target) {
            if (!sp.scriptSource.empty() && loadFromEatsScript(sp.scriptSource)) {
                activeSoundPackId_ = target;
                return;
            }
            if (!sp.filePath.empty() && loadFromEatsFile(sp.filePath)) {
                activeSoundPackId_ = target;
                return;
            }
        }
    }
    if (target == "default") {
        if (!loadFromEatsFile("sounds/default.eats")) {
            resetToDefaults();
        }
        activeSoundPackId_ = "default";
        return;
    }
    std::string filename = target;
    if (filename.size() < 5 || filename.substr(filename.size() - 5) != ".eats") {
        filename += ".eats";
    }
    if (loadFromEatsFile(filename)) {
        activeSoundPackId_ = target;
    } else {
        resetToDefaults();
        activeSoundPackId_ = "default";
    }
}

void AudioFoleyEngine::clearAmbience() {
    activeAmbienceId_ = "off";
    ambienceEnabled_.store(false, std::memory_order_release);
}

bool AudioFoleyEngine::setAmbience(const std::string& envId) {
    std::string lower;
    for (char c : envId) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower.empty() || lower == "off" || lower == "none") {
        if (activeAmbienceId_ == "off" && !ambienceEnabled_.load(std::memory_order_acquire)) {
            return true;
        }
        clearAmbience();
        return true;
    }
    if ((lower == activeAmbienceId_ || envId == activeAmbienceId_) &&
        ambienceEnabled_.load(std::memory_order_acquire)) {
        return true;
    }

    for (const auto& amb : availableAmbiences()) {
        if (amb.id == lower || amb.id == envId) {
            if (!amb.layers.empty()) {
                uint32_t inactiveIdx = 1 - activeAmbienceBankIdx_.load(std::memory_order_relaxed);
                ambienceBanks_[inactiveIdx] = amb;
                activeAmbienceBankIdx_.store(inactiveIdx, std::memory_order_release);
                ambienceGeneration_.fetch_add(1, std::memory_order_release);
                ambienceEnabled_.store(true, std::memory_order_release);
                activeAmbienceId_ = amb.id;
                return true;
            }
        }
    }

    std::string filename = lower;
    if (filename.size() < 5 || filename.substr(filename.size() - 5) != ".eats") {
        filename += ".eats";
    }
    if (loadAmbienceFromEatsFile(filename)) {
        activeAmbienceId_ = lower;
        return true;
    }

    // Fallback to built-in procedural definition if .eats file wasn't found
    uint32_t inactiveIdx = 1 - activeAmbienceBankIdx_.load(std::memory_order_relaxed);
    AmbienceEnvDef def{};
    if (populateBuiltinAmbience(lower, def)) {
        ambienceBanks_[inactiveIdx] = std::move(def);
        activeAmbienceBankIdx_.store(inactiveIdx, std::memory_order_release);
        ambienceGeneration_.fetch_add(1, std::memory_order_release);
        ambienceEnabled_.store(true, std::memory_order_release);
        activeAmbienceId_ = lower;
        return true;
    }
    return false;
}

bool AudioFoleyEngine::loadAmbienceFromEatsFile(const std::string& filePath) {
    const std::vector<std::string> searchPaths = {
        filePath,
        "ambience/" + filePath,
        "web/ambience/" + filePath,
        "../ambience/" + filePath,
        "../../ambience/" + filePath,
        "../" + filePath,
        "../../" + filePath
    };

    for (const auto& candidate : searchPaths) {
        std::ifstream file(candidate);
        if (file.is_open()) {
            std::string script((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            return loadAmbienceFromEatsScript(script);
        }
    }
    return false;
}

bool AudioFoleyEngine::parseAmbienceDict(const eatsbits::eatscript::Value& d, AmbienceEnvDef& parsedEnv) {
    if (!d.isDict()) return false;
    if (d.hasKey("id") && d.get("id").isString()) parsedEnv.id = d.get("id").asString();
    if (d.hasKey("name") && d.get("name").isString()) parsedEnv.name = d.get("name").asString();
    if (d.hasKey("master_gain")) parsedEnv.masterGain = std::clamp(d.get("master_gain").asFloat(1.0f), 0.0f, 2.0f);

    parsedEnv.layers.clear();
    if (d.hasKey("layers") && d.get("layers").isList()) {
        const auto& list = d.get("layers").listVal;
        for (const auto& item : list) {
            if (!item.isDict() || parsedEnv.layers.size() >= kMaxAmbienceLayers) continue;
            AmbienceLayerDef layer{};

            std::string typeStr = (item.hasKey("type") && item.get("type").isString()) ? item.get("type").asString() : "noise_bed";
            for (char& c : typeStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (typeStr == "stochastic_grains" || typeStr == "grains") {
                layer.type = AmbienceLayerType::StochasticGrains;
            } else if (typeStr == "chirp_spawner" || typeStr == "chirps") {
                layer.type = AmbienceLayerType::ChirpSpawner;
            } else {
                layer.type = AmbienceLayerType::NoiseBed;
            }

            std::string colorStr = (item.hasKey("color") && item.get("color").isString()) ? item.get("color").asString() : "pink";
            for (char& c : colorStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (colorStr == "white") layer.noiseColor = AmbienceNoiseColor::White;
            else if (colorStr == "brown" || colorStr == "red") layer.noiseColor = AmbienceNoiseColor::Brown;
            else layer.noiseColor = AmbienceNoiseColor::Pink;

            std::string filtStr = (item.hasKey("filter") && item.get("filter").isString()) ? item.get("filter").asString() : "lowpass";
            for (char& c : filtStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (filtStr == "none") layer.filterType = FoleyFilter::None;
            else if (filtStr == "highpass") layer.filterType = FoleyFilter::Highpass;
            else if (filtStr == "bandpass") layer.filterType = FoleyFilter::Bandpass;
            else layer.filterType = FoleyFilter::Lowpass;

            if (item.hasKey("gain")) layer.gain = std::clamp(item.get("gain").asFloat(0.35f), 0.0f, 2.0f);
            if (item.hasKey("cutoff")) layer.cutoff = std::clamp(item.get("cutoff").asFloat(1000.0f), 20.0f, 20000.0f);
            if (item.hasKey("q")) layer.q = std::clamp(item.get("q").asFloat(0.707f), 0.1f, 20.0f);
            if (item.hasKey("lfo_rate")) layer.lfoRate = std::clamp(item.get("lfo_rate").asFloat(0.0f), 0.0f, 20.0f);
            if (item.hasKey("lfo_depth")) layer.lfoDepth = std::max(0.0f, item.get("lfo_depth").asFloat(0.0f));
            if (item.hasKey("amp_mod")) layer.ampModDepth = std::clamp(item.get("amp_mod").asFloat(0.0f), 0.0f, 0.95f);

            if (item.hasKey("rate")) layer.rate = std::clamp(item.get("rate").asFloat(8.0f), 0.05f, 200.0f);
            if (item.hasKey("freq_min")) layer.freqMin = std::clamp(item.get("freq_min").asFloat(800.0f), 40.0f, 18000.0f);
            if (item.hasKey("freq_max")) layer.freqMax = std::clamp(item.get("freq_max").asFloat(4000.0f), layer.freqMin, 19000.0f);
            if (item.hasKey("freq_sweep")) layer.freqSweep = std::clamp(item.get("freq_sweep").asFloat(1.0f), 0.1f, 4.0f);
            if (item.hasKey("decay")) layer.decaySec = std::clamp(item.get("decay").asFloat(0.02f), 0.002f, 1.5f);
            if (item.hasKey("stereo_spread")) layer.stereoSpread = std::clamp(item.get("stereo_spread").asFloat(0.5f), 0.0f, 1.0f);
            if (item.hasKey("tonal")) layer.tonal = item.get("tonal").asBoolean(false);

            parsedEnv.layers.push_back(layer);
        }
    }

    // Optional environmental space acoustics profile (or auto-inferred from ambience id)
    parsedEnv.acoustics = inferSpaceAcoustics(parsedEnv.id);
    if (d.hasKey("acoustics") && d.get("acoustics").isDict()) {
        const auto& ac = d.get("acoustics");
        if (ac.hasKey("preset") && ac.get("preset").isString()) {
            std::string pStr = ac.get("preset").asString();
            for (char& c : pStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (pStr == "open_air" || pStr == "beach" || pStr == "outdoor") {
                parsedEnv.acoustics = inferSpaceAcoustics("ocean_surf");
            } else if (pStr == "woodland" || pStr == "forest") {
                parsedEnv.acoustics = inferSpaceAcoustics("woodlands");
            } else if (pStr == "warm_room" || pStr == "parlor" || pStr == "room") {
                parsedEnv.acoustics = inferSpaceAcoustics("fireplace");
            } else if (pStr == "stone_hall" || pStr == "vault" || pStr == "dungeon") {
                parsedEnv.acoustics = inferSpaceAcoustics("catacombs");
            } else {
                parsedEnv.acoustics = SpaceAcousticProfile{};
            }
        }
        if (ac.hasKey("open_air")) parsedEnv.acoustics.openAirAmount = std::clamp(ac.get("open_air").asFloat(parsedEnv.acoustics.openAirAmount), 0.0f, 1.0f);
        if (ac.hasKey("reflection_gain")) parsedEnv.acoustics.reflectionGain = std::clamp(ac.get("reflection_gain").asFloat(parsedEnv.acoustics.reflectionGain), 0.0f, 0.55f);
        if (ac.hasKey("room_size_ms")) parsedEnv.acoustics.roomSizeMs = std::clamp(ac.get("room_size_ms").asFloat(parsedEnv.acoustics.roomSizeMs), 0.0f, 82.0f);
        if (ac.hasKey("wall_damping_hz")) parsedEnv.acoustics.wallDampingHz = std::clamp(ac.get("wall_damping_hz").asFloat(parsedEnv.acoustics.wallDampingHz), 800.0f, 16000.0f);
        if (ac.hasKey("air_cutoff_hz")) parsedEnv.acoustics.airCutoffHz = std::clamp(ac.get("air_cutoff_hz").asFloat(parsedEnv.acoustics.airCutoffHz), 3000.0f, 20000.0f);
        if (ac.hasKey("low_mid_cut_db")) parsedEnv.acoustics.lowMidCutDb = std::clamp(ac.get("low_mid_cut_db").asFloat(parsedEnv.acoustics.lowMidCutDb), -12.0f, 3.0f);
        parsedEnv.acoustics.hasExplicitOverride = true;
    }

    return !parsedEnv.layers.empty();
}

void AudioFoleyEngine::setSurfaceMaterialFromTheme(const std::string& themeSlug) noexcept {
    std::string s;
    s.reserve(themeSlug.size());
    for (char c : themeSlug) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    SurfaceAcousticMaterial mat = SurfaceAcousticMaterial::Felt;
    if (s.find("sand") != std::string::npos || s.find("beach") != std::string::npos ||
        s.find("dune") != std::string::npos || s.find("shore") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Sand;
    } else if (s.find("marble") != std::string::npos || s.find("stone") != std::string::npos ||
               s.find("slate") != std::string::npos || s.find("granite") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Stone;
    } else if (s.find("chrome") != std::string::npos || s.find("metal") != std::string::npos ||
               s.find("steel") != std::string::npos || s.find("iron") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Metal;
    } else if (s.find("wood") != std::string::npos || s.find("oak") != std::string::npos ||
               s.find("mahogany") != std::string::npos || s.find("walnut") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Wood;
    } else if (s.find("moss") != std::string::npos || s.find("forest") != std::string::npos ||
               s.find("grass") != std::string::npos || s.find("meadow") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Moss;
    } else if (s.find("leather") != std::string::npos || s.find("cowhide") != std::string::npos ||
               s.find("hide") != std::string::npos) {
        mat = SurfaceAcousticMaterial::Leather;
    }
    surfaceMaterial_.store(mat, std::memory_order_relaxed);
}

SpaceAcousticProfile AudioFoleyEngine::inferSpaceAcoustics(const std::string& envId) noexcept {
    std::string s;
    s.reserve(envId.size());
    for (char c : envId) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    SpaceAcousticProfile p{};
    if (s.find("ocean") != std::string::npos || s.find("shore") != std::string::npos ||
        s.find("cove") != std::string::npos || s.find("beach") != std::string::npos ||
        s.find("wind") != std::string::npos) {
        // Wide open coastal air: zero wall reflections, gentle proximity low-mid cut, natural open-air high roll-off
        p.preset = SpaceAcousticPreset::OpenAir;
        p.openAirAmount = 1.0f;
        p.reflectionGain = 0.0f;
        p.roomSizeMs = 0.0f;
        p.wallDampingHz = 4000.0f;
        p.airCutoffHz = 11200.0f;
        p.lowMidCutDb = -2.6f;
    } else if (s.find("woodland") != std::string::npos || s.find("river") != std::string::npos ||
               s.find("campfire") != std::string::npos || s.find("forest") != std::string::npos) {
        // Semi-open forest clearing: mostly open air with barely-there distant scatter
        p.preset = SpaceAcousticPreset::Woodland;
        p.openAirAmount = 0.78f;
        p.reflectionGain = 0.035f;
        p.roomSizeMs = 28.0f;
        p.wallDampingHz = 2600.0f;
        p.airCutoffHz = 12600.0f;
        p.lowMidCutDb = -1.8f;
    } else if (s.find("catacomb") != std::string::npos || s.find("vault") != std::string::npos ||
               s.find("dungeon") != std::string::npos || s.find("crypt") != std::string::npos) {
        // Stone hall / vault: crisp, sparse velvet-noise stone early reflections (no washy reverb)
        p.preset = SpaceAcousticPreset::StoneHall;
        p.openAirAmount = 0.0f;
        p.reflectionGain = 0.22f;
        p.roomSizeMs = 64.0f;
        p.wallDampingHz = 6400.0f;
        p.airCutoffHz = 16500.0f;
        p.lowMidCutDb = 0.0f;
    } else if (s.find("fireplace") != std::string::npos || s.find("rain") != std::string::npos ||
               s.find("parlor") != std::string::npos) {
        // Warm cozy indoor room: tight, intimate wood/fabric early reflections (4-17ms)
        p.preset = SpaceAcousticPreset::WarmRoom;
        p.openAirAmount = 0.0f;
        p.reflectionGain = 0.095f;
        p.roomSizeMs = 17.0f;
        p.wallDampingHz = 3400.0f;
        p.airCutoffHz = 15800.0f;
        p.lowMidCutDb = 0.0f;
    }
    return p;
}

void AudioFoleyEngine::rebuildSpaceAcoustics(const SpaceAcousticProfile& prof, float sampleRate) noexcept {
    currentOpenAirAmount_ = std::clamp(prof.openAirAmount, 0.0f, 1.0f);
    // 1. Direct-path low-mid proximity shelf (strips indoor warmth in open air)
    if (std::abs(prof.lowMidCutDb) > 0.1f) {
        const auto c = makeLowshelf(320.0f, prof.lowMidCutDb, sampleRate);
        directLowShelfL_.c = c;
        directLowShelfR_.c = c;
        directLowShelfL_.reset();
        directLowShelfR_.reset();
        directLowShelfActive_ = true;
    } else {
        directLowShelfActive_ = false;
    }

    // 2. Direct-path 1-pole air absorption lowpass
    if (prof.airCutoffHz < sampleRate * 0.34f) {
        const float rc = 1.0f / (kTwoPi * std::max(1000.0f, prof.airCutoffHz));
        const float dt = 1.0f / sampleRate;
        directAirAlpha_ = std::clamp(dt / (rc + dt), 0.05f, 1.0f);
    } else {
        directAirAlpha_ = 1.0f;
    }
    directAirLpL_ = 0.0f;
    directAirLpR_ = 0.0f;

    // 3. Sparse Velvet-Noise Early-Reflection FIR (0 taps for open air, 10-20 taps for enclosed spaces)
    earlyReflBufL_.fill(0.0f);
    earlyReflBufR_.fill(0.0f);
    earlyReflWriteIdx_ = 0;
    earlyReflLpL_ = 0.0f;
    earlyReflLpR_ = 0.0f;
    earlyReflMaxDelay_ = 0;
    earlyReflTailSamples_ = 0;

    if (prof.reflectionGain <= 0.005f || prof.roomSizeMs <= 1.0f) {
        numEarlyReflTaps_ = 0;
        earlyReflWetGain_ = 0.0f;
        return;
    }

    const float dampRc = 1.0f / (kTwoPi * std::clamp(prof.wallDampingHz, 600.0f, 16000.0f));
    const float dt = 1.0f / sampleRate;
    earlyReflDampAlpha_ = std::clamp(dt / (dampRc + dt), 0.05f, 0.95f);

    const uint8_t tapCount = (prof.preset == SpaceAcousticPreset::Woodland) ? 10u
                           : (prof.preset == SpaceAcousticPreset::WarmRoom) ? 14u
                           : static_cast<uint8_t>(kMaxEarlyReflTaps);
    numEarlyReflTaps_ = tapCount;
    earlyReflWetGain_ = std::clamp(prof.reflectionGain, 0.0f, 0.55f);

    const float minMs = (prof.preset == SpaceAcousticPreset::Woodland) ? 11.0f : 3.5f;
    const float maxMs = std::clamp(prof.roomSizeMs, minMs + 4.0f, 82.0f);
    const float spanMs = maxMs - minMs;

    // Deterministic velvet-noise tap placement with alternating signs & stereo decorrelation
    uint32_t h = 0x2F6E2B1u ^ (static_cast<uint32_t>(prof.preset) * 2654435761u);
    auto nextU = [&]() noexcept -> float {
        h ^= (h << 13);
        h ^= (h >> 17);
        h ^= (h << 5);
        return static_cast<float>(h & 0xFFFFu) / 65535.0f;
    };

    float energySum = 0.0f;
    for (uint8_t i = 0; i < tapCount; ++i) {
        const float frac = (static_cast<float>(i) + 0.25f + 0.50f * nextU()) / static_cast<float>(tapCount);
        // Slightly denser early reflections, sparser late tail
        const float ms = minMs + spanMs * (frac * frac * 0.45f + frac * 0.55f);
        const uint16_t dSamp = static_cast<uint16_t>(std::clamp(ms * 0.001f * sampleRate, 16.0f, static_cast<float>(kEarlyReflBufferSize - 2)));
        if (dSamp > earlyReflMaxDelay_) earlyReflMaxDelay_ = dSamp;

        const float decay = std::exp(-2.3f * frac);
        const float signL = ((i & 1u) == 0u) ? 1.0f : -1.0f;
        const float signR = (((i + (nextU() > 0.5f ? 1u : 0u)) & 1u) == 0u) ? 1.0f : -1.0f;
        const float panBias = 0.72f + 0.28f * nextU();
        const float gL = signL * decay * ((i & 1u) ? panBias : (1.72f - panBias));
        const float gR = signR * decay * ((i & 1u) ? (1.72f - panBias) : panBias);
        earlyReflTaps_[i] = EarlyReflTap{dSamp, gL, gR};
        energySum += 0.5f * (gL * gL + gR * gR);
    }

    // Normalize FIR tap energy so reflectionGain is predictable across presets
    const float norm = (energySum > 0.0001f) ? (1.0f / std::sqrt(energySum)) : 1.0f;
    for (uint8_t i = 0; i < tapCount; ++i) {
        earlyReflTaps_[i].gainL *= norm;
        earlyReflTaps_[i].gainR *= norm;
    }
}

namespace {
std::vector<SoundPackDef>& soundPackRegistryStorage() {
    static std::vector<SoundPackDef> s_packs;
    return s_packs;
}
bool& soundPacksScannedFlag() {
    static bool s_scanned = false;
    return s_scanned;
}
std::vector<AmbienceEnvDef>& ambienceRegistryStorage() {
    static std::vector<AmbienceEnvDef> s_ambiences;
    return s_ambiences;
}
bool& ambiencesScannedFlag() {
    static bool s_scanned = false;
    return s_scanned;
}
} // namespace

void AudioFoleyEngine::registerSoundPack(const SoundPackDef& def) {
    if (def.id.empty()) return;
    if (!soundPacksScannedFlag()) {
        scanSoundPacks("sounds");
    }
    auto& packs = soundPackRegistryStorage();
    for (auto& sp : packs) {
        if (sp.id == def.id) {
            sp = def;
            return;
        }
    }
    packs.push_back(def);
}

void AudioFoleyEngine::scanSoundPacks(const std::string& dir) {
    soundPacksScannedFlag() = true;
    auto& packs = soundPackRegistryStorage();
    const std::vector<std::pair<std::string, std::string>> builtins = {
        {"default", "Default"},
        {"copag_plastic", "Copag"},
        {"vintage_bicycle", "Bicycle"},
        {"bass_heavy", "Bass"},
        {"glass_crystal", "Crystal"},
        {"futuristic", "Futuristic"},
        {"retro_8bit", "8-Bit"}
    };
    for (const auto& [id, name] : builtins) {
        bool exists = false;
        for (const auto& sp : packs) {
            if (sp.id == id) { exists = true; break; }
        }
        if (!exists) {
            SoundPackDef def{};
            def.id = id;
            def.name = name;
            def.filePath = dir + "/" + id + ".eats";
            packs.push_back(std::move(def));
        }
    }
}

const std::vector<SoundPackDef>& AudioFoleyEngine::availableSoundPacks() {
    if (!soundPacksScannedFlag()) {
        scanSoundPacks("sounds");
    }
    return soundPackRegistryStorage();
}

void AudioFoleyEngine::registerAmbience(const AmbienceEnvDef& def) {
    if (def.id.empty()) return;
    if (!ambiencesScannedFlag()) {
        scanAmbiences("ambience");
    }
    auto& ambiences = ambienceRegistryStorage();
    for (auto& amb : ambiences) {
        if (amb.id == def.id) {
            amb = def;
            return;
        }
    }
    ambiences.push_back(def);
}

void AudioFoleyEngine::scanAmbiences(const std::string& dir) {
    (void)dir;
    ambiencesScannedFlag() = true;
    auto& ambiences = ambienceRegistryStorage();
    const std::vector<std::pair<std::string, std::string>> builtins = {
        {"off", "Off"},
        {"rain", "Rain"},
        {"fireplace", "Fireplace"},
        {"campfire", "Campfire"},
        {"wind", "Wind"},
        {"woodlands", "Woodlands"},
        {"riverbed", "Riverbed"},
        {"ocean_surf", "Ocean Surf"},
        {"rocky_cove", "Rocky Cove"},
        {"night_shore", "Night Shore"},
        {"torchlit_dungeon", "Torchlit Dungeon"},
        {"catacombs", "Dripping Catacombs"},
        {"deep_vault", "Deep Vault"},
        {"whitenoise", "White Noise"}
    };
    for (const auto& [id, name] : builtins) {
        bool exists = false;
        for (const auto& amb : ambiences) {
            if (amb.id == id) { exists = true; break; }
        }
        if (!exists) {
            AmbienceEnvDef def{};
            def.id = id;
            def.name = name;
            ambiences.push_back(std::move(def));
        }
    }
}

const std::vector<AmbienceEnvDef>& AudioFoleyEngine::availableAmbiences() {
    if (!ambiencesScannedFlag()) {
        scanAmbiences("ambience");
    }
    return ambienceRegistryStorage();
}

bool AudioFoleyEngine::loadAmbienceFromEatsScript(const std::string& script) {
    if (script.empty()) return false;

    uint32_t inactiveIdx = 1 - activeAmbienceBankIdx_.load(std::memory_order_relaxed);
    AmbienceEnvDef parsedEnv{};
    bool hasEnv = false;

    eatsbits::eatscript::Evaluator evaluator;

    auto defineEnvFn = [&](const std::vector<eatsbits::eatscript::Value>& args,
                           const std::map<std::string, eatsbits::eatscript::Value>&) -> eatsbits::eatscript::Value {
        if (args.empty()) return eatsbits::eatscript::Value(false);
        hasEnv = parseAmbienceDict(args[0], parsedEnv);
        return eatsbits::eatscript::Value(hasEnv);
    };

    evaluator.setVariable("sol", eatsbits::eatscript::Value(std::map<std::string, eatsbits::eatscript::Value>{}));
    evaluator.registerMemberFunction("sol", "define_ambience", defineEnvFn);
    evaluator.setVariable("ambience", eatsbits::eatscript::Value(std::map<std::string, eatsbits::eatscript::Value>{}));
    evaluator.registerMemberFunction("ambience", "define_environment", defineEnvFn);
    evaluator.registerFunction("define_environment", defineEnvFn);

    try {
        evaluator.evaluateSource(script);
        if (!evaluator.getLastError().empty() || !hasEnv) {
            return false;
        }
    } catch (...) {
        return false;
    }

    ambienceBanks_[inactiveIdx] = std::move(parsedEnv);
    activeAmbienceBankIdx_.store(inactiveIdx, std::memory_order_release);
    ambienceGeneration_.fetch_add(1, std::memory_order_release);
    ambienceEnabled_.store(true, std::memory_order_release);
    return true;
}

bool AudioFoleyEngine::populateBuiltinAmbience(const std::string& envId, AmbienceEnvDef& outDef) {
    outDef = AmbienceEnvDef{};
    outDef.id = envId;
    if (envId == "whitenoise") {
        outDef.name = "White Noise";
        AmbienceLayerDef l{};
        l.type = AmbienceLayerType::NoiseBed;
        l.noiseColor = AmbienceNoiseColor::White;
        l.filterType = FoleyFilter::Lowpass;
        l.cutoff = 11000.0f;
        l.q = 0.707f;
        l.gain = 0.22f;
        outDef.layers.push_back(l);
        return true;
    }
    if (envId == "rain") {
        outDef.name = "Rain";
        AmbienceLayerDef sheet{};
        sheet.type = AmbienceLayerType::NoiseBed;
        sheet.noiseColor = AmbienceNoiseColor::Pink;
        sheet.filterType = FoleyFilter::Lowpass;
        sheet.cutoff = 2400.0f;
        sheet.q = 0.7f;
        sheet.lfoRate = 0.08f;
        sheet.lfoDepth = 450.0f;
        sheet.ampModDepth = 0.15f;
        sheet.gain = 0.34f;
        AmbienceLayerDef drops{};
        drops.type = AmbienceLayerType::StochasticGrains;
        drops.rate = 38.0f;
        drops.freqMin = 1400.0f;
        drops.freqMax = 5200.0f;
        drops.decaySec = 0.012f;
        drops.q = 3.2f;
        drops.gain = 0.28f;
        drops.stereoSpread = 0.85f;
        outDef.layers = { sheet, drops };
        return true;
    }
    if (envId == "fireplace") {
        outDef.name = "Fireplace Crackle";
        AmbienceLayerDef rumble{};
        rumble.type = AmbienceLayerType::NoiseBed;
        rumble.noiseColor = AmbienceNoiseColor::Brown;
        rumble.filterType = FoleyFilter::Lowpass;
        rumble.cutoff = 240.0f;
        rumble.gain = 0.42f;
        rumble.lfoRate = 0.14f;
        rumble.lfoDepth = 60.0f;
        AmbienceLayerDef crackle{};
        crackle.type = AmbienceLayerType::StochasticGrains;
        crackle.rate = 14.0f;
        crackle.freqMin = 2000.0f;
        crackle.freqMax = 6500.0f;
        crackle.decaySec = 0.007f;
        crackle.q = 2.4f;
        crackle.gain = 0.48f;
        crackle.stereoSpread = 0.55f;
        outDef.layers = { rumble, crackle };
        return true;
    }
    return false;
}

void AudioFoleyEngine::mixAmbience(float* outInterleavedStereo, uint32_t frameCount, float sampleRate, float ambVol) noexcept {
    const bool enabled = ambienceEnabled_.load(std::memory_order_acquire);
    const uint32_t gen = ambienceGeneration_.load(std::memory_order_acquire);

    if (gen != lastObservedAmbienceGen_) {
        lastObservedAmbienceGen_ = gen;
        for (auto& bed : ambienceBedStates_) bed.reset();
        for (auto& g : ambienceGrains_) g.active = false;
        ambienceFadeGain_ = 0.0f;
    }

    if (!enabled && ambienceFadeGain_ <= 0.0001f) {
        return;
    }

    const auto& env = ambienceBanks_[activeAmbienceBankIdx_.load(std::memory_order_acquire)];
    const float dt = 1.0f / sampleRate;
    const float fadeStep = dt / 0.35f; // 350ms smooth fade in/out
    const float targetFade = enabled ? 1.0f : 0.0f;
    const size_t numLayers = std::min(env.layers.size(), kMaxAmbienceLayers);

    auto rand01 = [&]() noexcept -> float {
        return static_cast<float>(nextRng() & 0x00FFFFFFu) / 16777216.0f;
    };

    for (uint32_t f = 0; f < frameCount; ++f) {
        if (ambienceFadeGain_ < targetFade) {
            ambienceFadeGain_ = std::min(targetFade, ambienceFadeGain_ + fadeStep);
        } else if (ambienceFadeGain_ > targetFade) {
            ambienceFadeGain_ = std::max(targetFade, ambienceFadeGain_ - fadeStep);
        }
        if (ambienceFadeGain_ <= 0.0001f && !enabled) {
            break;
        }

        float ambL = 0.0f;
        float ambR = 0.0f;

        for (size_t li = 0; li < numLayers; ++li) {
            const auto& layer = env.layers[li];
            auto& bed = ambienceBedStates_[li];

            if (layer.type == AmbienceLayerType::NoiseBed) {
                float wL = nextNoise();
                float wR = nextNoise();
                float sL = wL;
                float sR = wR;

                if (layer.noiseColor == AmbienceNoiseColor::Pink) {
                    bed.pinkL0 = 0.99765f * bed.pinkL0 + wL * 0.0990460f;
                    bed.pinkL1 = 0.96300f * bed.pinkL1 + wL * 0.2965164f;
                    bed.pinkL2 = 0.57000f * bed.pinkL2 + wL * 1.0526913f;
                    sL = (bed.pinkL0 + bed.pinkL1 + bed.pinkL2 + wL * 0.1848f) * 0.18f;

                    bed.pinkR0 = 0.99765f * bed.pinkR0 + wR * 0.0990460f;
                    bed.pinkR1 = 0.96300f * bed.pinkR1 + wR * 0.2965164f;
                    bed.pinkR2 = 0.57000f * bed.pinkR2 + wR * 1.0526913f;
                    sR = (bed.pinkR0 + bed.pinkR1 + bed.pinkR2 + wR * 0.1848f) * 0.18f;
                } else if (layer.noiseColor == AmbienceNoiseColor::Brown) {
                    bed.brownL = std::clamp((bed.brownL + wL * 0.045f) * 0.9965f, -1.0f, 1.0f);
                    bed.brownR = std::clamp((bed.brownR + wR * 0.045f) * 0.9965f, -1.0f, 1.0f);
                    sL = bed.brownL * 1.6f;
                    sR = bed.brownR * 1.6f;
                } else {
                    sL = wL * 0.45f;
                    sR = wR * 0.45f;
                }

                // Dual-sine organic LFO for non-repetitive gusts & swells
                float lfoVal = 0.0f;
                if (layer.lfoRate > 0.001f) {
                    bed.lfoPhase1 += kTwoPi * layer.lfoRate * dt;
                    bed.lfoPhase2 += kTwoPi * (layer.lfoRate * 1.37f) * dt;
                    if (bed.lfoPhase1 >= kTwoPi) bed.lfoPhase1 -= kTwoPi;
                    if (bed.lfoPhase2 >= kTwoPi) bed.lfoPhase2 -= kTwoPi;
                    lfoVal = 0.65f * std::sin(bed.lfoPhase1) + 0.35f * std::sin(bed.lfoPhase2);
                }

                if ((bed.subCounter++ & 31) == 0 && layer.filterType != FoleyFilter::None) {
                    float modCutoff = std::clamp(layer.cutoff + lfoVal * layer.lfoDepth, 30.0f, sampleRate * 0.42f);
                    BiquadCoeffs c{};
                    if (layer.filterType == FoleyFilter::Highpass) c = makeHighpass(modCutoff, layer.q, sampleRate);
                    else if (layer.filterType == FoleyFilter::Bandpass) c = makeBandpass(modCutoff, layer.q, sampleRate);
                    else c = makeLowpass(modCutoff, layer.q, sampleRate);
                    bed.filterL.c = c;
                    bed.filterR.c = c;
                }

                if (layer.filterType != FoleyFilter::None) {
                    sL = bed.filterL.process(sL);
                    sR = bed.filterR.process(sR);
                }

                float ampMod = 1.0f + lfoVal * layer.ampModDepth;
                ambL += sL * layer.gain * ampMod;
                ambR += sR * layer.gain * ampMod;
            } else {
                // StochasticGrains / ChirpSpawner: check spawn every 32 samples
                if ((bed.subCounter++ & 31) == 0) {
                    float prob = layer.rate * (32.0f * dt);
                    if (rand01() < prob) {
                        for (auto& g : ambienceGrains_) {
                            if (!g.active) {
                                g.active = true;
                                g.isChirp = (layer.type == AmbienceLayerType::ChirpSpawner);
                                g.tonal = layer.tonal || g.isChirp;
                                g.ageSec = 0.0f;
                                g.durationSec = g.isChirp
                                    ? layer.decaySec * (0.75f + 0.55f * rand01())
                                    : std::max(0.004f, layer.decaySec * (0.65f + 0.75f * rand01()) * 4.5f);
                                g.decayRate = 1.0f / std::max(0.002f, layer.decaySec * (0.75f + 0.5f * rand01()));
                                g.phase = 0.0f;
                                g.freq = layer.freqMin + (layer.freqMax - layer.freqMin) * rand01();
                                float endFreq = std::clamp(g.freq * layer.freqSweep, 40.0f, sampleRate * 0.42f);
                                float totalSamples = std::max(1.0f, g.durationSec * sampleRate);
                                g.freqMult = std::pow(endFreq / std::max(40.0f, g.freq), 1.0f / totalSamples);
                                g.chirpModPhase = 0.0f;
                                const bool isLowNocturnalCall = g.isChirp && (g.freq < 700.0f);
                                g.chirpModRate = isLowNocturnalCall ? (3.5f + 2.5f * rand01()) : (14.0f + 16.0f * rand01());
                                g.chirpModDepth = g.isChirp ? (isLowNocturnalCall ? 0.012f : 0.14f) : 0.0f;

                                float pan = (rand01() * 2.0f - 1.0f) * layer.stereoSpread;
                                float amp = layer.gain * (0.55f + 0.45f * rand01());
                                g.gainL = amp * std::sqrt(0.5f * (1.0f - pan));
                                g.gainR = amp * std::sqrt(0.5f * (1.0f + pan));
                                g.filter.reset();
                                if (!g.tonal) {
                                    g.filter.c = makeBandpass(g.freq, layer.q, sampleRate);
                                }
                                break;
                            }
                        }
                    }
                }
            }
        }

        // Render active ambient grains / chirps
        for (auto& g : ambienceGrains_) {
            if (!g.active) continue;
            g.ageSec += dt;
            if (g.ageSec >= g.durationSec) {
                g.active = false;
                continue;
            }

            float sample = 0.0f;
            if (g.tonal) {
                float instFreq = g.freq;
                if (g.isChirp) {
                    g.chirpModPhase += kTwoPi * g.chirpModRate * dt;
                    instFreq *= (1.0f + g.chirpModDepth * std::sin(g.chirpModPhase));
                }
                g.phase += kTwoPi * instFreq * dt;
                if (g.phase >= kTwoPi) g.phase -= kTwoPi;
                g.freq *= g.freqMult;

                float grainEnv = 1.0f;
                if (g.isChirp) {
                    float tNorm = g.ageSec / g.durationSec;
                    if (g.chirpModDepth < 0.05f) {
                        // Soft distant owl hoot: gentle "hoo... hoooo" swell with zero harsh attack
                        float breathDip = 1.0f - 0.55f * std::exp(-std::pow((tNorm - 0.28f) / 0.075f, 2.0f));
                        grainEnv = std::sin(kPi * tNorm) * breathDip;
                    } else {
                        // Smooth bell/2-syllable woodland chirp envelope
                        grainEnv = std::sin(kPi * tNorm) * (0.65f + 0.35f * std::sin(kTwoPi * 2.0f * tNorm));
                    }
                } else {
                    float att = std::min(1.0f, g.ageSec / 0.0025f);
                    grainEnv = att * std::exp(-g.ageSec * g.decayRate);
                }
                sample = std::sin(g.phase) * grainEnv * 0.35f;
            } else {
                float grainEnv = std::exp(-g.ageSec * g.decayRate);
                sample = g.filter.process(nextNoise()) * grainEnv;
            }

            ambL += sample * g.gainL;
            ambR += sample * g.gainR;
        }

        const float scale = ambVol * env.masterGain * ambienceFadeGain_;
        outInterleavedStereo[f * 2 + 0] = std::clamp(outInterleavedStereo[f * 2 + 0] + ambL * scale, -0.95f, 0.95f);
        outInterleavedStereo[f * 2 + 1] = std::clamp(outInterleavedStereo[f * 2 + 1] + ambR * scale, -0.95f, 0.95f);
    }
}

} // namespace solengine
