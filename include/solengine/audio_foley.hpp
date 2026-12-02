#ifndef SOLENGINE_AUDIO_FOLEY_HPP
#define SOLENGINE_AUDIO_FOLEY_HPP

#include <atomic>
#include <cstdint>
#include <array>
#include <vector>
#include <string>
#include <algorithm>
#include <mutex>

namespace eatsbits::eatscript { struct Value; }

namespace solengine {

namespace FoleySound {
    // Defined core sounds and sound sequences:
    constexpr uint16_t Snap           = 0;  // Dirac Edge Snap (needle transient, card tap/touch)
    constexpr uint16_t Deal           = 1;  // Quick Deal (Snap + 26ms trailing baize slide)
    constexpr uint16_t Place          = 2;  // Card drop / table thud (surface landing with air slap)
    constexpr uint16_t Shuffle        = 3;  // Riffle cascade: 26 micro-interleaved snaps + baize slide
    constexpr uint16_t TexasPitch     = 4;  // Quick deal flurry: 4 dealer tosses with trailing friction
    constexpr uint16_t Flip           = 5;  // Turnover flip: edge peel friction into crisp snap & drop
    constexpr uint16_t Slide          = 6;  // Velvet baize slide across felt
    constexpr uint16_t SpectreWhisper = 7;  // Ethereal ZAngband Spectre Nether-Sight shimmer
    constexpr uint16_t MagicTine      = 8;  // High-frequency crystalline magic particle tine
    constexpr uint16_t Drag           = 9;  // Soft low-pass filtered wind-like card drag across felt
    constexpr uint16_t MaxCoreSounds  = 10;

    // Semantic aliases for compatibility across call sites:
    constexpr uint16_t Tap             = Snap;
    constexpr uint16_t CardSnap        = Snap;
    constexpr uint16_t CardTap         = Snap;
    constexpr uint16_t Drop            = Place;
    constexpr uint16_t CardPlace       = Place;
    constexpr uint16_t DeckShuffle     = Shuffle;
    constexpr uint16_t Riffle          = Shuffle;
    constexpr uint16_t Flurry          = TexasPitch;
    constexpr uint16_t CardSlide       = Slide;
    constexpr uint16_t Sweep           = Slide;
    constexpr uint16_t CardDrag        = Drag;
    constexpr uint16_t WoodClick       = Snap;  // UI clicks become tactile Dirac needle snaps
    constexpr uint16_t FoundationChime = Snap;
    constexpr uint16_t CardDealSingle  = Deal;
    constexpr uint16_t CardDealAlt     = Deal;
    constexpr uint16_t DealSeries      = Deal;
} // namespace FoleySound

enum class ShuffleStyle : uint8_t {
    Soft = 0, // Gentle cascading brush / gather
    Loud = 1  // Crisp energetic riffle snaps
};

struct PhysicalAcousticParams {
    float velvetDensity{4200.0f};       // Micro-impulses per second (3500 - 6000)
    float edgeSnapCrispness{0.85f};     // Sub-ms Dirac snap mix
    float airBoostDb{5.0f};             // 8kHz - 14kHz shelf boost (dB)
    float combDelayTime{0.00018f};      // ~5.5kHz notch dispersion (0.18 ms)
    float feltDampingCutoff{7500.0f};   // Open frequency ceiling (Hz)
    float cardRigidityFreq{3200.0f};    // Card flexion resonance (Hz)
    float flangerDepth{0.0f};           // Flanger LFO modulation depth in sec (0.0 = disabled)
    float flangerRate{1.5f};            // Flanger LFO sweep rate in Hz
    float flangerFeedback{0.30f};       // Flanger resonance feedback (0.0 - 0.7)
};

namespace FoleyGenerator {
    constexpr uint8_t Noise    = 0;
    constexpr uint8_t Sine     = 1;
    constexpr uint8_t Triangle = 2;
    constexpr uint8_t Square   = 3;
    constexpr uint8_t Saw      = 4;
}

namespace FoleyFilter {
    constexpr uint8_t None     = 0;
    constexpr uint8_t Lowpass  = 1;
    constexpr uint8_t Highpass = 2;
    constexpr uint8_t Bandpass = 3;
}

namespace FoleyEnvelope {
    constexpr uint8_t Exponential   = 0;
    constexpr uint8_t HalfSine      = 1;
    constexpr uint8_t AttackRelease = 2;
    constexpr uint8_t PunchSub      = 3;
    constexpr uint8_t LinearDecay   = 4;
}

struct FoleyLayerDef {
    uint8_t generator{FoleyGenerator::Noise};
    uint8_t filter{FoleyFilter::None};
    uint8_t envelope{FoleyEnvelope::Exponential};

    float freqStartBase{440.0f};
    float freqStartDev{0.0f};
    float freqEndBase{440.0f};
    float freqEndDev{0.0f};

    float filterCutoffBase{1000.0f};
    float filterCutoffDev{0.0f};
    float filterQBase{1.0f};
    float filterQDev{0.0f};

    float attackSec{0.005f};
    float decayRate{2.0f};
    float dutyCycle{0.5f};

    float weightBase{1.0f};
    float weightDev{0.0f};
};

static constexpr size_t kMaxLayersPerSound = 4;

struct FoleyModalModeDef {
    float freqBase{2640.0f};
    float freqDev{0.05f};
    float decayBase{0.015f};
    float decayDev{0.08f};
    float gain{1.0f};
    float q{10.0f};
};

struct FoleyPeelFrictionDef {
    float durationBase{0.016f};
    float durationDev{0.20f};
    float filterCutoff{7200.0f};
    float gainBase{0.35f};
};

struct FoleyLandingDef {
    float delayBase{0.024f};
    float delayDev{0.20f};
    float thudFreq{320.0f};
    float gainBase{0.50f};
    float doubleTapChance{0.45f};
    float doubleTapSplit{0.011f};
};

struct FoleySoundDef {
    std::string name;
    uint16_t soundId{0};
    bool isCustom{false};

    float durationBase{0.060f};
    float durationDev{0.10f};

    float gainBase{1.0f};
    float gainDev{0.05f};

    float panBase{0.0f};
    float panDev{0.05f};

    size_t numLayers{0};
    std::array<FoleyLayerDef, kMaxLayersPerSound> layers{};

    // Physics-based modal resonance & contact modeling:
    bool hasModalResonators{false};
    size_t numModes{0};
    std::array<FoleyModalModeDef, 4> modes{};
    FoleyPeelFrictionDef peelFriction{};
    FoleyLandingDef landing{};
};

struct FoleySequenceDef {
    std::string name;
    uint16_t sequenceId{0};
    bool isCustom{false};

    int minFlips{6};
    int maxFlips{8};

    float baseGapSec{0.056f};
    float gapDev{0.15f};

    float dealToPlaceDelaySec{0.036f};
    float dealToPlaceDelayDev{0.10f};

    float doubleDropChance{0.25f};
    float doubleDropMinSec{0.008f};
    float doubleDropMaxSec{0.014f};

    float stereoAlternation{0.12f};

    uint16_t introSoundId{FoleySound::Sweep};
    float introGain{0.90f};

    uint16_t interspersedSoundId{FoleySound::Sweep};
    float interspersedChance{0.40f};
    int interspersedMaxCount{3};
};

struct FoleySoundBank {
    PhysicalAcousticParams physicalParams{};
    std::array<FoleySoundDef, FoleySound::MaxCoreSounds> coreSounds{};
    std::vector<FoleySoundDef> customSounds{};
    std::array<FoleySequenceDef, FoleySound::MaxCoreSounds> coreSequences{};
    std::vector<FoleySequenceDef> customSequences{};
    float masterVariance{1.0f};
};

enum class AmbienceLayerType : uint8_t {
    NoiseBed = 0,
    StochasticGrains = 1,
    ChirpSpawner = 2
};

enum class AmbienceNoiseColor : uint8_t {
    White = 0,
    Pink = 1,
    Brown = 2
};

struct AmbienceLayerDef {
    AmbienceLayerType type{AmbienceLayerType::NoiseBed};
    AmbienceNoiseColor noiseColor{AmbienceNoiseColor::Pink};
    uint8_t filterType{FoleyFilter::Lowpass};

    float gain{0.35f};
    float cutoff{1000.0f};
    float q{0.707f};

    float lfoRate{0.0f};
    float lfoDepth{0.0f};
    float ampModDepth{0.0f};

    float rate{8.0f};
    float freqMin{800.0f};
    float freqMax{4000.0f};
    float freqSweep{1.0f};
    float decaySec{0.020f};
    float stereoSpread{0.5f};
    bool tonal{false};
};

enum class SurfaceAcousticMaterial : uint8_t {
    Felt    = 0, // Classic tournament baize
    Wood    = 1, // Painted / lacquered wood table
    Stone   = 2, // Marble / slate slab
    Sand    = 3, // Beach sand (heavily damped, zero cabinet resonance, granular grit)
    Moss    = 4, // Forest floor / moss (soft organic damping)
    Leather = 5, // Leather / cowhide (warm firm matte contact)
    Metal   = 6  // Brushed chrome / metal (crisp bright click & smooth glide)
};

enum class SpaceAcousticPreset : uint8_t {
    NeutralRoom = 0, // Default balanced room (ambience off)
    OpenAir     = 1, // Beach / coast / wind: zero wall reflections, dry open-air EQ
    Woodland    = 2, // Forest / riverbed: mostly open air + very sparse soft distant scatter
    WarmRoom    = 3, // Parlor / fireplace / indoor rain: tight warm early reflections (4-24ms)
    StoneHall   = 4  // Catacombs / vault / dungeon: crisp stone early reflections (6-82ms)
};

struct SpaceAcousticProfile {
    SpaceAcousticPreset preset{SpaceAcousticPreset::NeutralRoom};
    bool hasExplicitOverride{false};
    float openAirAmount{0.0f};    // 0.0 = enclosed, 1.0 = wide open sky
    float reflectionGain{0.0f};   // 0.0 (open air) .. 0.45 (stone hall)
    float roomSizeMs{0.0f};       // Early reflection span in ms (0..85)
    float wallDampingHz{5200.0f}; // Lowpass cutoff on reflected energy
    float airCutoffHz{16500.0f};  // Direct-path air absorption lowpass
    float lowMidCutDb{0.0f};      // Low-shelf cut (<= 0 dB) to strip indoor proximity outdoors
};

struct AmbienceEnvDef {
    std::string id{"off"};
    std::string name{"Off"};
    float masterGain{1.0f};
    std::vector<AmbienceLayerDef> layers;
    SpaceAcousticProfile acoustics{};
};

struct SoundPackDef {
    std::string id;
    std::string name;
    std::string author;
    std::string description;
    std::string filePath;
    std::string scriptSource;
};

/**
 * Real-Time Multi-Modal Procedural Card & Solitaire Foley Synthesizer.
 * Built on miniaudio with zero sample dependencies: physically synthesizes
 * parchment micro-friction via sparse Velvet Noise micro-impulses, sub-ms Dirac
 * edge transients with comb aperture dispersion, cardboard deflection, and table landings.
 * Fully configurable via declarative Eatscript (.eats) files with bounded organic variance.
 */
class AudioFoleyEngine {
public:
    AudioFoleyEngine();
    ~AudioFoleyEngine();

    bool init(bool enableHardwareDevice = true);
    void shutdown();

    void triggerSound(uint16_t soundId, float intensity = 1.0f, float pan = 0.0f, float pitchScale = 1.0f,
                      float posY = 0.55f, float posZ = 0.0f);
    void mixSamples(float* outInterleavedStereo, uint32_t frameCount, uint32_t sampleRate = 48000) noexcept;

    // External narration / voice-over WAV playback (mixed cleanly on the audio thread)
    bool playVoiceWav(const std::string& wavPath, float gain = 1.0f);
    void stopVoiceWav();

    // Eatscript (.eats) sound pack configuration API
    bool loadFromEatsFile(const std::string& filePath);
    bool loadFromEatsScript(const std::string& script);
    void resetToDefaults();

    void setPhysicalParams(const PhysicalAcousticParams& params);
    [[nodiscard]] PhysicalAcousticParams getPhysicalParams() const noexcept;
    void applyPreset(const std::string& presetName);

    void setShufflePreference(ShuffleStyle style) noexcept { shuffleStyle_.store(style, std::memory_order_relaxed); }
    ShuffleStyle getShufflePreference() const noexcept { return shuffleStyle_.load(std::memory_order_relaxed); }

    void setMasterVolume(float vol) noexcept { masterVolume_.store(std::clamp(vol, 0.0f, 1.0f), std::memory_order_relaxed); }
    [[nodiscard]] float getMasterVolume() const noexcept { return masterVolume_.load(std::memory_order_relaxed); }

    void setMasterVariance(float v) noexcept { masterVariance_.store(std::clamp(v, 0.0f, 3.0f), std::memory_order_relaxed); }
    [[nodiscard]] float getMasterVariance() const noexcept { return masterVariance_.load(std::memory_order_relaxed); }

    void setMuted(bool m) noexcept { muted_.store(m, std::memory_order_relaxed); }
    [[nodiscard]] bool isMuted() const noexcept { return muted_.load(std::memory_order_relaxed); }

    // Procedural Environmental Ambience API (/ambience/*.eats)
    bool loadAmbienceFromEatsFile(const std::string& filePath);
    bool loadAmbienceFromEatsScript(const std::string& script);
    bool setAmbience(const std::string& envId);
    void clearAmbience();
    [[nodiscard]] std::string getActiveAmbienceId() const { return activeAmbienceId_; }

    void setAmbienceVolume(float vol) noexcept { ambienceVolume_.store(std::clamp(vol, 0.0f, 1.0f), std::memory_order_relaxed); }
    [[nodiscard]] float getAmbienceVolume() const noexcept { return ambienceVolume_.load(std::memory_order_relaxed); }

    // Tabletop Surface Acoustic Material (driven by active background theme)
    void setSurfaceMaterial(SurfaceAcousticMaterial mat) noexcept { surfaceMaterial_.store(mat, std::memory_order_relaxed); }
    void setSurfaceMaterialFromTheme(const std::string& themeSlug) noexcept;
    [[nodiscard]] SurfaceAcousticMaterial getSurfaceMaterial() const noexcept { return surfaceMaterial_.load(std::memory_order_relaxed); }
    static SpaceAcousticProfile inferSpaceAcoustics(const std::string& envId) noexcept;

    void setSoundPackId(const std::string& packId);
    [[nodiscard]] std::string getSoundPackId() const { return activeSoundPackId_; }

    // Dynamic Registries for Sound Packs & Ambience Environments
    static void scanSoundPacks(const std::string& dir = "sounds");
    static void registerSoundPack(const SoundPackDef& def);
    [[nodiscard]] static const std::vector<SoundPackDef>& availableSoundPacks();

    static void scanAmbiences(const std::string& dir = "ambience");
    static void registerAmbience(const AmbienceEnvDef& def);
    [[nodiscard]] static const std::vector<AmbienceEnvDef>& availableAmbiences();
    static bool parseAmbienceDict(const eatsbits::eatscript::Value& d, AmbienceEnvDef& outEnv);

    struct BiquadCoeffs {
        float b0{1.0f}, b1{0.0f}, b2{0.0f};
        float a1{0.0f}, a2{0.0f};
    };

    struct BiquadFilter {
        BiquadCoeffs c;
        float x1{0.0f}, x2{0.0f};
        float y1{0.0f}, y2{0.0f};

        inline float process(float in) noexcept {
            float out = c.b0 * in + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
            x2 = x1;
            x1 = in;
            y2 = y1;
            y1 = out;
            return out;
        }

        void reset() noexcept {
            x1 = x2 = y1 = y2 = 0.0f;
        }
    };

    enum class VoiceType : uint8_t {
        Snap,
        Slide,
        Drop,
        SpectreWhisper,
        CustomDSP,
        ModalCard,
        PeelFriction,
        ShuffleRiffle,
        MagicTine,
        Tap,
        Drag
    };

private:
    struct VoiceLayer {
        bool active{false};
        uint8_t generator{FoleyGenerator::Noise};
        uint8_t filterType{FoleyFilter::None};
        uint8_t envelope{FoleyEnvelope::Exponential};

        float phase{0.0f};
        float fStart{440.0f};
        float fEnd{440.0f};
        float dutyCycle{0.5f};

        float attackSec{0.005f};
        float decayRate{2.0f};
        float weight{1.0f};

        BiquadFilter filter;
    };

    struct Voice {
        bool active{false};
        VoiceType type{VoiceType::Snap};
        uint16_t soundId{0};
        bool isCustomDSP{false};

        float delaySec{0.0f};
        float ageSec{0.0f};
        float durationSec{0.045f};
        float intensity{1.0f};
        float pitchMod{1.0f};
        float pan{0.0f}; // -1.0 left to +1.0 right (board X)
        float posY{0.55f}; // 0.0 top/far edge to 1.0 bottom/near edge
        float posZ{0.0f};  // 0.0 resting on table to 1.0 lifted/arcing high
        float gainL{0.5f};
        float gainR{0.5f};

        // 3D Binaural / Table Spatializer state (micro-ITD + far-ear head shadow + distance air roll-off)
        static constexpr size_t kItdBufferSize = 32; // Up to ~0.66ms at 48kHz
        std::array<float, kItdBufferSize> itdBuf{};
        uint8_t itdWriteIdx{0};
        uint8_t itdDelaySamples{0};
        bool itdDelayRight{false};
        float headShadowAlpha{1.0f};
        float headShadowLp{0.0f};
        float distAirAlpha{1.0f};
        float distAirLp{0.0f};

        // Sweep state & control-rate sub-counter for DSP efficiency
        uint8_t subCounter{0};
        float triFreq{1760.0f};
        float triFreqStep{1.0f};
        float diracFreq{9400.0f};
        float diracFreqStep{1.0f};
        float dropFreq{220.0f};
        float dropFreqStep{1.0f};
        float slideFreq{3400.0f};
        float slideFreqStep{1.0f};

        // Custom DSP layers
        uint8_t numLayers{0};
        std::array<VoiceLayer, kMaxLayersPerSound> layers{};

        // Physical Velvet/Dirac modeling state
        float phaseTri{0.0f};
        float phaseDirac{0.0f};
        float phaseSine{0.0f};
        float phaseBody{0.0f};
        float phaseThud{0.0f};

        float velvetIdx{0.0f};
        float velvetPlaybackRate{1.0f};
        float grainIdx{0.0f};
        float grainPlaybackRate{1.35f};
        float continuousIdx{0.0f};

        // Flanger / Comb dispersion delay line (circular buffer)
        static constexpr size_t kCombBufferSize = 256;
        std::array<float, kCombBufferSize> combBuffer{};
        size_t combWriteIdx{0};
        float combDelaySamples{8.64f};
        float lfoPhase{0.0f};

        // Multi-modal biquad filters
        BiquadFilter biquad1; // Snap: felt cutoff / Slide: primary BP / Drop: slap BP / Spectre: bandpass / Modal: Mode 1
        BiquadFilter biquad2; // Snap: snap BP / Slide: felt cutoff / Modal: Mode 2
        BiquadFilter biquad3; // Snap: air shelf / Slide: grain HP / Modal: Mode 3
        BiquadFilter biquad4; // Snap: dirac HP / Slide: grain shelf / Modal: Mode 4
        BiquadFilter biquad5; // Snap: 2nd felt lowpass / Modal: Felt acoustic radiation lowpass

        std::array<float, 4> modeGains{1.0f, 1.0f, 1.0f, 1.0f};
        bool impulseInjected{false};

        // High-order LPC-16 all-pole filter state for authentic paper cardstock resonance
        std::array<float, 16> lpcHistory{};
        uint8_t lpcIdx{0};

        // Dynamic PhISEM shuffle riffle particle cascade
        struct RiffleSnap {
            float timeSec{0.0f};
            float amplitude{0.0f};
            float pitchMod{1.0f};
        };
        static constexpr size_t kMaxRiffleSnaps = 24;
        std::array<RiffleSnap, kMaxRiffleSnaps> riffleSnaps{};
        uint8_t numRiffleSnaps{0};
        float snapEnv{0.0f};
        float prevLfoPhase{0.0f};
        uint8_t snapIdx{0};
        uint8_t shuffleMode{0}; // 0 = soft, 1 = loud

        // Slide envelope state (true = accelerating deal swipe swell, false = regular ease slide)
        bool isDealSwell{false};

        // Drop physical touchdown contact parameters
        float dropSplitSec{0.0095f};
        float dropEdgeGain{0.95f};
        float dropSlapGain{1.10f};
        float dropKnockGain{0.45f};
        float dropThudGain{0.16f};

        // Card Tap physical parameters (modeled from cardsounds/card-tap.wav)
        float tapLengthScale{1.0f};
        float tapBounceDelaySec{0.0023f};
        float tapBounceGain{0.22f};
        float tapBodyGain{0.24f};
        float tapThumpGain{0.14f};

        void reset() noexcept {
            active = false;
            type = VoiceType::Snap;
            soundId = 0;
            isCustomDSP = false;
            isDealSwell = false;
            snapEnv = 0.0f;
            prevLfoPhase = 0.0f;
            snapIdx = 0;
            shuffleMode = 0;
            numRiffleSnaps = 0;
            dropSplitSec = 0.0095f;
            dropEdgeGain = 0.95f;
            dropSlapGain = 1.10f;
            dropKnockGain = 0.45f;
            dropThudGain = 0.16f;
            tapLengthScale = 1.0f;
            tapBounceDelaySec = 0.0023f;
            tapBounceGain = 0.22f;
            tapBodyGain = 0.24f;
            tapThumpGain = 0.14f;
            lpcHistory.fill(0.0f);
            lpcIdx = 0;
            delaySec = 0.0f;
            ageSec = 0.0f;
            durationSec = 0.045f;
            intensity = 1.0f;
            pitchMod = 1.0f;
            pan = 0.0f;
            posY = 0.55f;
            posZ = 0.0f;
            gainL = 0.5f;
            gainR = 0.5f;
            itdBuf.fill(0.0f);
            itdWriteIdx = 0;
            itdDelaySamples = 0;
            itdDelayRight = false;
            headShadowAlpha = 1.0f;
            headShadowLp = 0.0f;
            distAirAlpha = 1.0f;
            distAirLp = 0.0f;
            subCounter = 0;
            triFreq = 1760.0f;
            triFreqStep = 1.0f;
            diracFreq = 9400.0f;
            diracFreqStep = 1.0f;
            dropFreq = 220.0f;
            dropFreqStep = 1.0f;
            slideFreq = 3400.0f;
            slideFreqStep = 1.0f;
            phaseTri = phaseDirac = phaseSine = phaseBody = phaseThud = 0.0f;
            velvetIdx = grainIdx = continuousIdx = 0.0f;
            velvetPlaybackRate = 1.0f;
            grainPlaybackRate = 1.35f;
            combBuffer.fill(0.0f);
            combWriteIdx = 0;
            combDelaySamples = 8.64f;
            lfoPhase = 0.0f;
            numLayers = 0;
            modeGains.fill(1.0f);
            impulseInjected = false;
            biquad1.reset();
            biquad2.reset();
            biquad3.reset();
            biquad4.reset();
            biquad5.reset();
            for (auto& l : layers) {
                l.active = false;
                l.phase = 0.0f;
                l.filter.reset();
            }
        }
    };

    struct TriggerCmd {
        uint16_t soundId{0};
        float intensity{1.0f};
        float pan{0.0f};
        float pitchScale{1.0f};
        float posY{0.55f};
        float posZ{0.0f};
    };

    void allocateVoice(const Voice& v) noexcept;
    void handleTrigger(uint16_t soundId, float intensity, float pan, float sampleRate,
                       float pitchScale = 1.0f, float posY = 0.55f, float posZ = 0.0f) noexcept;
    uint32_t nextRng() noexcept {
        rngState_ ^= rngState_ << 13;
        rngState_ ^= rngState_ >> 17;
        rngState_ ^= rngState_ << 5;
        return rngState_;
    }
    float nextNoise() noexcept {
        return static_cast<float>(static_cast<int32_t>(nextRng())) * (1.0f / 2147483648.0f);
    }

    void regenerateVelvetBuffer(float density, float sampleRate = 48000.0f);
    void generateContinuousNoise(float sampleRate = 48000.0f);

    void populateDefaultBank(FoleySoundBank& bank);

    static constexpr int kMaxVoices = 64;
    std::array<Voice, kMaxVoices> voices_{};

    // Lock-free single-producer single-consumer ring buffer for triggers
    static constexpr size_t kQueueCapacity = 64;
    std::array<TriggerCmd, kQueueCapacity> cmdQueue_{};
    std::atomic<uint32_t> writeIdx_{0};
    std::atomic<uint32_t> readIdx_{0};

    // Double-buffered SoundBank for wait-free hot reloading
    std::array<FoleySoundBank, 2> soundBanks_{};
    std::atomic<uint32_t> activeBankIndex_{0};

    static constexpr size_t kNoiseBufferSize = 96000; // 2.0s at 48kHz
    std::vector<float> velvetNoiseBuffer_;
    std::vector<float> continuousNoiseBuffer_;
    size_t continuousNoiseReadIdx_{0};

    std::atomic<ShuffleStyle> shuffleStyle_{ShuffleStyle::Soft};
    std::atomic<float> masterVolume_{0.85f};
    std::atomic<float> masterVariance_{1.0f};
    std::atomic<bool> muted_{false};
    std::atomic<float> ambienceVolume_{0.55f};
    std::atomic<SurfaceAcousticMaterial> surfaceMaterial_{SurfaceAcousticMaterial::Felt};
    std::string activeSoundPackId_{"default"};
    std::string activeAmbienceId_{"off"};

    // Space Acoustics & Sparse Velvet-Noise Early-Reflection FIR (audio-thread only, zero heap alloc)
    static constexpr size_t kEarlyReflBufferSize = 4096; // ~85ms at 48kHz, fits in L1 cache
    static constexpr size_t kMaxEarlyReflTaps = 20;
    struct EarlyReflTap {
        uint16_t delaySamples{1};
        float gainL{0.0f};
        float gainR{0.0f};
    };
    std::array<float, kEarlyReflBufferSize> earlyReflBufL_{};
    std::array<float, kEarlyReflBufferSize> earlyReflBufR_{};
    size_t earlyReflWriteIdx_{0};
    std::array<EarlyReflTap, kMaxEarlyReflTaps> earlyReflTaps_{};
    uint8_t numEarlyReflTaps_{0};
    float earlyReflWetGain_{0.0f};
    float earlyReflDampAlpha_{0.35f};
    float earlyReflLpL_{0.0f};
    float earlyReflLpR_{0.0f};
    float directAirAlpha_{1.0f};
    float directAirLpL_{0.0f};
    float directAirLpR_{0.0f};
    bool directLowShelfActive_{false};
    BiquadFilter directLowShelfL_{};
    BiquadFilter directLowShelfR_{};
    uint32_t lastAcousticGen_{0xFFFFFFFFu};
    bool lastAcousticEnabled_{false};
    float lastAcousticSampleRate_{0.0f};
    uint32_t earlyReflMaxDelay_{0};
    uint32_t earlyReflTailSamples_{0};
    float currentOpenAirAmount_{0.0f};
    float currentTriggerPosY_{0.55f};
    float currentTriggerPosZ_{0.0f};
    void rebuildSpaceAcoustics(const SpaceAcousticProfile& prof, float sampleRate) noexcept;

    // Double-buffered Procedural Ambience state (single miniaudio thread, zero-lock swap)
    static constexpr size_t kMaxAmbienceLayers = 6;
    static constexpr size_t kMaxAmbienceGrains = 24;

    struct AmbienceBedState {
        float pinkL0{0.0f}, pinkL1{0.0f}, pinkL2{0.0f};
        float pinkR0{0.0f}, pinkR1{0.0f}, pinkR2{0.0f};
        float brownL{0.0f}, brownR{0.0f};
        float lfoPhase1{0.0f};
        float lfoPhase2{0.0f};
        uint8_t subCounter{0};
        BiquadFilter filterL;
        BiquadFilter filterR;
        void reset() noexcept {
            pinkL0 = pinkL1 = pinkL2 = 0.0f;
            pinkR0 = pinkR1 = pinkR2 = 0.0f;
            brownL = brownR = 0.0f;
            lfoPhase1 = lfoPhase2 = 0.0f;
            subCounter = 0;
            filterL.reset();
            filterR.reset();
        }
    };

    struct AmbienceGrain {
        bool active{false};
        bool tonal{false};
        bool isChirp{false};
        float ageSec{0.0f};
        float durationSec{0.02f};
        float decayRate{1.0f};
        float phase{0.0f};
        float freq{1000.0f};
        float freqMult{1.0f};
        float chirpModPhase{0.0f};
        float chirpModRate{18.0f};
        float chirpModDepth{0.15f};
        float gainL{0.5f};
        float gainR{0.5f};
        BiquadFilter filter;
    };

    std::array<AmbienceEnvDef, 2> ambienceBanks_{};
    std::atomic<uint32_t> activeAmbienceBankIdx_{0};
    std::atomic<uint32_t> ambienceGeneration_{0};
    std::atomic<bool> ambienceEnabled_{false};
    uint32_t lastObservedAmbienceGen_{0};
    float ambienceFadeGain_{0.0f};
    std::array<AmbienceBedState, kMaxAmbienceLayers> ambienceBedStates_{};
    std::array<AmbienceGrain, kMaxAmbienceGrains> ambienceGrains_{};

    void mixAmbience(float* outInterleavedStereo, uint32_t frameCount, float sampleRate, float ambVol) noexcept;
    void mixVoiceWav(float* outInterleavedStereo, uint32_t frameCount) noexcept;
    bool populateBuiltinAmbience(const std::string& envId, AmbienceEnvDef& outDef);

    std::mutex voiceWavMutex_;
    std::vector<float> voiceWavStereo_;
    size_t voiceWavCursor_{0};
    float voiceWavGain_{1.0f};
    bool voiceWavPlaying_{false};

    uint32_t rngState_{0x9E3779B9u};
    uint32_t dealAlternator_{0};
    uint32_t tapAlternator_{0};
    uint32_t placeAlternator_{0};
    bool initialized_{false};
    void* maDevicePtr_{nullptr};
};

} // namespace solengine

#endif // SOLENGINE_AUDIO_FOLEY_HPP
