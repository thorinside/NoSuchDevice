#ifndef METAMODULE

#include "plugin.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace beau_std {
using std::exp;
using std::sin;

// IEEE-754 float32 log2 matching vendor/beau/nt/beau.cpp (C++17 memcpy equivalent
// of std::bit_cast) for exact single-voice reference parity with BEAU v0.5.0.
inline float log2(float x) noexcept {
	if (!(x > 0.f))
		return -126.f;
	uint32_t bits = 0;
	std::memcpy(&bits, &x, sizeof(bits));
	int e = int((bits >> 23) & 0xffu) - 127;
	if (e == -127) {
		x *= 16777216.f;
		std::memcpy(&bits, &x, sizeof(bits));
		e = int((bits >> 23) & 0xffu) - 151;
	}
	uint32_t mbits = (bits & 0x007fffffu) | 0x3f800000u;
	float m = 0.f;
	std::memcpy(&m, &mbits, sizeof(m));
	if (m >= 1.41421356f) {
		m *= 0.5f;
		e += 1;
	}
	float u = (m - 1.f) / (m + 1.f);
	float u2 = u * u;
	return float(e) + 2.88539008f * u *
	                      (1.f + u2 * (0.33333334f +
	                                   u2 * (0.2f + u2 * (0.14285714f + u2 * 0.11111111f))));
}
} // namespace beau_std

#define std beau_std
#include "nt_voice.hpp"
#undef std
#include "cello_body.hpp"

namespace {

constexpr int kMaxVoices = 16;

constexpr beau::Model kBeauModel = {
#include "model.inc"
};

inline float finiteOrZero(float v) noexcept {
	return std::isfinite(v) ? v : 0.f;
}

inline float noteHz(float note) noexcept {
	return 440.f * std::exp(((note - 69.f) / 12.f) * 0.6931471805599453f);
}

inline uint32_t voiceSeed(uint32_t base, int idx) noexcept {
	if (idx <= 0)
		return base;
	uint32_t s = base ^ (0x9e3779b9u * uint32_t(idx));
	return s ? s : 1u;
}

inline bool bodyIsSilent(const beau::CelloBody& b) noexcept {
	if (b.amount == 0.f)
		return true;
	if (b.fade > 0)
		return false;
	const auto& bank = b.banks[b.active];
	float energy = 0.f;
	for (int i = 0; i < 4; ++i) {
		energy += bank.states[i].s1 * bank.states[i].s1 +
		          bank.states[i].s2 * bank.states[i].s2;
	}
	return energy < 1e-12f;
}

inline float softLimitBus(float y, bool& limited) noexcept {
	const float ay = std::abs(y);
	if (ay <= 4.f)
		return y;
	limited = true;
	const float excess = ay - 4.f;
	const float out = 4.f + excess / (1.f + excess);
	return y < 0.f ? -out : out;
}

// 120 ms phase-locked brush noise on nonzero Attack, matching vendor/beau/nt/beau.cpp.
struct BowContact {
	static constexpr int frames = int(.120f * beau::fs);
	uint32_t rng = 0x915a4b37u;
	float from = 0.f, to = 0.f, position = 0.f;

	float randomLevel() noexcept {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return float(int32_t(rng)) * (1.f / 2147483648.f);
	}

	float sample(int frame, const beau::Voice& voice) noexcept {
		if (frame == 0) {
			from = randomLevel();
			to = randomLevel();
			position = 0.f;
		}
		const float texture = beau::mix(from, to, beau::smooth(position));
		position += .5f / voice.period;
		if (position >= 1.f) {
			position -= 1.f;
			from = to;
			to = randomLevel();
		}
		const float envelope =
			beau::smooth(frame / (.020f * beau::fs)) * (1.f - beau::smooth(float(frame) / frames));
		const float level = .004f * beau::bound(voice.period * (1000.f / beau::fs), 0.f, 1.f);
		return level * envelope * texture * std::sin(2.f * beau::pi * voice.phase);
	}
};

struct VoiceSlot {
	static constexpr float heldEnvelope = 4.f;
	static constexpr int sustainFrame = int(beau::fs * heldEnvelope / 2.f);

	beau::Voice voice;
	beau::Voice::Delay delay;
	BowContact brush;
	beau::CelloBody bodyColor;
	beau::Controls c{};

	int voiceIndex = 0;
	bool active = false;
	bool wanted = false;
	bool change = false;
	bool fastDrop = false;
	bool gateHigh = false;
	bool turnHigh = false;
	bool turn = false;
	int lastGateDir = -1;
	bool sleeping = true;

	float gain = 0.f;
	float smoothedPlayer = 1.f;
	float smoothedLevel = 0.f;
	float velocity = 100.f / 127.f;
	float base = 0.f;
	float lastNote = -1.f;
	float clock = 0.f;
	beau::CelloBody::Sample old{};
	beau::CelloBody::Sample next{};
	float stereo = -1.f;
	float width = 0.f;

	int attackFrames = 0;
	int noteFrame = 0;
	int vibratoFrame = 0;
	int duration = 0;
	float turnFlash = 0.f;
	uint32_t squeeRng = 0x243f6a88u;

	void resetVoiceDsp() noexcept {
		new (&voice) beau::Voice{};
		voice.rng = voiceSeed(314159u, voiceIndex);
	}

	void reset(int idx) noexcept {
		voiceIndex = idx;
		resetVoiceDsp();
		brush = BowContact{};
		brush.rng = voiceSeed(0x915a4b37u, idx);
		bodyColor = beau::CelloBody{};
		c = beau::Controls{};
		active = false;
		wanted = false;
		change = false;
		fastDrop = false;
		gateHigh = false;
		turnHigh = false;
		turn = false;
		lastGateDir = -1;
		sleeping = true;
		gain = 0.f;
		smoothedPlayer = 1.f;
		smoothedLevel = 0.f;
		velocity = 100.f / 127.f;
		base = 0.f;
		lastNote = -1.f;
		clock = 0.f;
		old = {};
		next = {};
		stereo = -1.f;
		width = 0.f;
		attackFrames = 0;
		noteFrame = 0;
		vibratoFrame = 0;
		duration = 0;
		turnFlash = 0.f;
		squeeRng = voiceSeed(0x243f6a88u, idx);
	}

	void updateGate(float volts, bool strokeMode) noexcept {
		if (!gateHigh && volts >= 1.f) {
			gateHigh = true;
			wanted = true;
			change = true;
			fastDrop = false;
			sleeping = false;
		} else if (gateHigh && volts <= .5f) {
			gateHigh = false;
			wanted = false;
			turn = false;
			// Keep the sounding bow untouched through the fade and DSP rebuild.
			if (active)
				lastGateDir = strokeMode ? -1 : voice.dir;
		}
	}

	void updateTurn(float volts, bool buttonEdge) noexcept {
		const bool cvEdge = !turnHigh && volts >= 1.f;
		if ((buttonEdge || cvEdge) && active && wanted && !change)
			turn = true;
		if (cvEdge) {
			turnHigh = true;
		} else if (turnHigh && volts <= .5f) {
			turnHigh = false;
		}
	}

	void begin(int ms, bool joined, int attackMs, float vel) noexcept {
		if (!joined) {
			// Voice::start negates dir. Stroke keeps its default positive attack.
			if (!ms)
				voice.dir = lastGateDir;
			attackFrames = 48 * attackMs;
			noteFrame = 0;
			active = true;
			velocity = vel;
		} else {
			turnFlash = 1.f;
		}
		if (voice.event > 10000)
			voice.event = 0;
		voice.start(joined);
		vibratoFrame = 0;
		turn = false;
		change = false;
		duration = 48 * ms;
		c.seconds = duration ? duration / beau::fs : heldEnvelope;
		c.join = true;
	}

	float tick(int ms, int attackMs, float cv, float levelExpr, float baseMidi, float volts,
	           float vibratoDepth, float vibratoDelay, float vibratoFade,
	           float pressure, float point, float targetVel, float squee) noexcept {
		const bool fading = !wanted || change;
		if (active && fading) {
			const float stepDown = (!wanted && !fastDrop) ? (1.f / 1920.f) : (1.f / 288.f);
			gain = beau::bound(gain - stepDown, 0.f, 1.f);
			if (gain == 0.f) {
				active = false;
				resetVoiceDsp();
			}
		}
		if (!active) {
			if (!wanted)
				return 0.f;
			begin(ms, false, attackMs, targetVel);
			smoothedPlayer = cv;
		} else if (!fading && (turn || (ms && voice.frame >= duration))) {
			begin(ms, true, attackMs, targetVel);
		}

		if (!ms) {
			duration = 0;
			c.seconds = heldEnvelope;
			if (voice.frame >= sustainFrame + 16) {
				voice.frame = sustainFrame;
				if (voice.hand.tick >= 300)
					voice.hand.tick = 150 + voice.hand.tick % 150;
			}
		}

		if (wanted && !change)
			gain = beau::bound(gain + 1.f / 240.f, 0.f, 1.f);

		smoothedPlayer += (cv - smoothedPlayer) * .004f;
		smoothedLevel += (levelExpr - smoothedLevel) * .004f;
		if (velocity != targetVel) {
			const float diff = targetVel - velocity;
			velocity = std::abs(diff) < 1e-6f ? targetVel : velocity + diff * .004f;
		}

		if (!(voice.frame & 15)) {
			float squeeSemitones = 0.f;
			if (squee > 0.f) {
				squeeRng ^= squeeRng << 13;
				squeeRng ^= squeeRng >> 17;
				squeeRng ^= squeeRng << 5;
				const float u = float(int32_t(squeeRng)) * (1.f / 2147483648.f);
				squeeSemitones = (squee * squee) * 1.5f * u;
			}
			const float note = beau::bound(baseMidi + 12.f * volts + squeeSemitones, 0.f, 127.f);
			if (wanted && !change && note != lastNote) {
				lastNote = note;
				base = noteHz(note);
			}
			c.hz = base;
			c.level = .51f + .45f * velocity;
			c.beta = (base > 240.f && base < 250.f ? .115f : base >= 190.f ? .109f : .106f) +
			         .014f * point;
			c.speed = .17f;
			c.weight = (base < 140.f ? .871f : base >= 190.f ? .74f : .65f) *
			           (1.f + .26f * pressure);
			c.player = smoothedPlayer;
			c.contact = noteFrame < attackFrames
			                ? beau::smooth((noteFrame + 8.f) / float(attackFrames))
			                : 1.f;
			const float elapsed = (vibratoFrame + 8) / beau::fs - vibratoDelay;
			c.vibratoOnset =
				vibratoFade > 0.f ? beau::smooth(elapsed / vibratoFade) : float(elapsed >= 0.f);
			c.vibrato = vibratoDepth;
			if (vibratoFrame < 4 * int(beau::fs))
				vibratoFrame += 16;
		}

		float string = voice.sample(kBeauModel, c, delay);
		if (attackFrames && noteFrame < BowContact::frames)
			string += brush.sample(noteFrame, voice);
		if (noteFrame < attackFrames || noteFrame < BowContact::frames)
			++noteFrame;

		float y = string * (gain * smoothedLevel * (.25f + .75f * velocity));
		return beau::bound(y * 5.f, -5.f, 5.f);
	}
};

// ---------------------------------------------------------------------------
// Module
// ---------------------------------------------------------------------------

struct BeauModule : Module {
	enum ParamId {
		PARAM_PLAYER,
		PARAM_STROKE,
		PARAM_ATTACK,
		PARAM_STROKE_TYPE,
		PARAM_TURN,
		PARAM_PRESSURE,
		PARAM_POINT,
		PARAM_VELOCITY,
		PARAM_VIBRATO,
		PARAM_SQUEE,
		PARAM_BODY,
		PARAM_BODY_TUNE,
		PARAM_BODY_Q,
		PARAM_WIDTH,
		PARAM_LEVEL,
		PARAM_PLAYBACK,
		PARAMS_LEN
	};

	enum InputId {
		INPUT_VOCT,
		INPUT_GATE,
		INPUT_TURN,
		INPUT_PLAYER,
		INPUT_VIBRATO,
		INPUT_BODY,
		INPUT_SQUEE,
		INPUT_PRESSURE,
		INPUT_POINT,
		INPUT_VELOCITY,
		INPUT_EXPRESSION,
		INPUTS_LEN
	};

	enum OutputId {
		OUTPUT_A,
		OUTPUT_B,
		OUTPUTS_LEN
	};

	enum LightId {
		LIGHT_LIMITER,
		LIGHTS_LEN
	};

	static constexpr float kMinSampleRate = 4000.f;
	static constexpr int kMaxTicksPerSample = 16;

	static_assert(std::atomic<bool>::is_always_lock_free, "atomic<bool> must be lock-free");
	static_assert(std::atomic<int>::is_always_lock_free, "atomic<int> must be lock-free");
	static_assert(std::atomic<float>::is_always_lock_free, "atomic<float> must be lock-free");

	// Heap-allocated once in constructor (~552 KiB) — zero audio-thread allocations.
	std::unique_ptr<VoiceSlot[]> voices;

	// Context-menu settings (persisted in JSON; atomic for safe UI/audio access)
	std::atomic<bool> polyOutput{true};
	std::atomic<bool> voctRefC3{false};
	std::atomic<float> vibratoDelayMs{105.f};
	std::atomic<float> vibratoFadeMs{230.f};
	std::atomic<int> bodyBalance[4];
	std::atomic<bool> panicRequested{false};

	// Audio-thread runtime state
	int prevChannels = 1;
	bool prevPolyOutput = true;
	bool turnButtonHigh = false;
	float cachedSampleRate = beau::fs;
	float cachedRatio = 1.f;
	int cachedMaxTicks = 1;
	bool exact48k = true;
	float cachedFlashDecay = 0.f;
	float cachedLimDecay = 0.f;
	float sumScaleSmoothed = 1.f;
	float limLed = 0.f;

	// Lock-free UI display telemetry
	std::atomic<float> bowLevel[kMaxVoices];
	std::atomic<float> bowFlash[kMaxVoices];
	std::atomic<int> activeChannelCount{1};

	BeauModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		configParam(PARAM_PLAYER, 0.f, 1.f, 1.f, "Player", "%", 0.f, 100.f);
		configParam(PARAM_STROKE, 350.f, 5000.f, 4000.f, "Stroke", " ms");
		configParam(PARAM_ATTACK, 0.f, 2000.f, 0.f, "Attack", " ms");
		configSwitch(PARAM_STROKE_TYPE, 0.f, 1.f, 1.f, "Bow Mode", {"Gate", "Stroke"});
		configButton(PARAM_TURN, "Bow Turn");

		configParam(PARAM_PRESSURE, -1.f, 1.f, 0.f, "Bow Pressure", "%", 0.f, 100.f);
		configParam(PARAM_POINT, -1.f, 1.f, 0.f, "Contact Point", "%", 0.f, 100.f);
		configParam(PARAM_VELOCITY, 0.f, 1.f, 100.f / 127.f, "Velocity", "%", 0.f, 100.f);
		configParam(PARAM_VIBRATO, 0.f, 2.f, 1.f, "Vibrato", "%", 0.f, 50.f);
		configParam(PARAM_SQUEE, 0.f, 1.f, 0.f, "Squee", "%", 0.f, 100.f);

		configParam(PARAM_BODY, 0.f, 8.f, 0.f, "Body Resonance", "%", 0.f, 12.5f);
		configParam(PARAM_BODY_TUNE, 75.f, 125.f, 100.f, "Body Tuning", "%");
		configParam(PARAM_BODY_Q, 50.f, 150.f, 50.f, "Body Q", "%");
		configParam(PARAM_WIDTH, 0.f, 1.f, 0.33f, "Stereo Width", "%", 0.f, 100.f);
		configParam(PARAM_LEVEL, 0.f, 1.f, 0.80f, "Level", "%", 0.f, 100.f);
		configSwitch(PARAM_PLAYBACK, 0.f, 1.f, 1.f, "Output Mode", {"Separate", "Stereo"});

		configInput(INPUT_VOCT, "V/OCT (poly)");
		configInput(INPUT_GATE, "Gate (poly)");
		configInput(INPUT_TURN, "Bow Turn Trigger (poly)");
		configInput(INPUT_PLAYER, "Player CV (poly)");
		configInput(INPUT_VIBRATO, "Vibrato CV (poly)");
		configInput(INPUT_BODY, "Body CV (poly)");
		configInput(INPUT_SQUEE, "Squee CV (poly)");
		configInput(INPUT_PRESSURE, "Pressure CV (poly)");
		configInput(INPUT_POINT, "Contact Point CV (poly)");
		configInput(INPUT_VELOCITY, "Velocity CV (0-10 V, poly)");
		configInput(INPUT_EXPRESSION, "Expression CV (0-10 V, poly)");

		configOutput(OUTPUT_A, "Left / String");
		configOutput(OUTPUT_B, "Right / Body");
		configLight(LIGHT_LIMITER, "Limiter");

		for (int i = 0; i < 4; ++i)
			bodyBalance[i].store(100, std::memory_order_relaxed);
		voices.reset(new VoiceSlot[kMaxVoices]);
		resetAllVoices();
		updateSampleRateCache(beau::fs);
	}

	void updateSampleRateCache(float sr) noexcept {
		const float hostSr = (std::isfinite(sr) && sr > 0.f) ? sr : beau::fs;
		cachedSampleRate = hostSr;
		const float effectiveSr = std::max(hostSr, kMinSampleRate);
		exact48k = std::abs(effectiveSr - beau::fs) < 0.5f;
		cachedRatio = exact48k ? 1.f : (beau::fs / effectiveSr);
		const int neededTicks = int(std::ceil(cachedRatio)) + 1;
		cachedMaxTicks = neededTicks < 1 ? 1
		               : neededTicks > kMaxTicksPerSample ? kMaxTicksPerSample
		                                                  : neededTicks;
		cachedFlashDecay = float(std::exp(-1.0 / (double(effectiveSr) * 0.12)));
		cachedLimDecay = float(std::exp(-1.0 / (double(effectiveSr) * 0.08)));
	}

	void resetAllVoices() noexcept {
		for (int c = 0; c < kMaxVoices; ++c) {
			voices[c].reset(c);
			bowLevel[c].store(0.f, std::memory_order_relaxed);
			bowFlash[c].store(0.f, std::memory_order_relaxed);
		}
		prevChannels = 1;
		prevPolyOutput = polyOutput.load(std::memory_order_relaxed);
		turnButtonHigh = false;
		sumScaleSmoothed = 1.f;
		limLed = 0.f;
		activeChannelCount.store(1, std::memory_order_relaxed);
		outputs[OUTPUT_A].setChannels(1);
		outputs[OUTPUT_B].setChannels(1);
		outputs[OUTPUT_A].setVoltage(0.f, 0);
		outputs[OUTPUT_B].setVoltage(0.f, 0);
		lights[LIGHT_LIMITER].setBrightness(0.f);
	}

	// Safe to invoke from the UI thread: executes resetAllVoices() on the audio thread.
	void panic() noexcept {
		panicRequested.store(true, std::memory_order_release);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		polyOutput.store(true, std::memory_order_relaxed);
		voctRefC3.store(false, std::memory_order_relaxed);
		vibratoDelayMs.store(105.f, std::memory_order_relaxed);
		vibratoFadeMs.store(230.f, std::memory_order_relaxed);
		for (int i = 0; i < 4; ++i)
			bodyBalance[i].store(100, std::memory_order_relaxed);
		panicRequested.store(false, std::memory_order_relaxed);
		resetAllVoices();
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		Module::onSampleRateChange(e);
		updateSampleRateCache(e.sampleRate);
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "polyOutput", json_boolean(polyOutput.load(std::memory_order_relaxed)));
		json_object_set_new(root, "voctRefC3", json_boolean(voctRefC3.load(std::memory_order_relaxed)));
		json_object_set_new(root, "vibratoDelayMs", json_real(vibratoDelayMs.load(std::memory_order_relaxed)));
		json_object_set_new(root, "vibratoFadeMs", json_real(vibratoFadeMs.load(std::memory_order_relaxed)));
		json_t* bal = json_array();
		for (int i = 0; i < 4; ++i)
			json_array_append_new(bal, json_integer(bodyBalance[i].load(std::memory_order_relaxed)));
		json_object_set_new(root, "bodyBalance", bal);
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (!root)
			return;
		if (json_t* v = json_object_get(root, "polyOutput"))
			polyOutput.store(json_boolean_value(v), std::memory_order_relaxed);
		if (json_t* v = json_object_get(root, "voctRefC3"))
			voctRefC3.store(json_boolean_value(v), std::memory_order_relaxed);
		if (json_t* v = json_object_get(root, "vibratoDelayMs")) {
			const float val = float(json_number_value(v));
			vibratoDelayMs.store(beau::bound(std::isfinite(val) ? val : 105.f, 0.f, 2000.f),
			                     std::memory_order_relaxed);
		}
		if (json_t* v = json_object_get(root, "vibratoFadeMs")) {
			const float val = float(json_number_value(v));
			vibratoFadeMs.store(beau::bound(std::isfinite(val) ? val : 230.f, 0.f, 2000.f),
			                    std::memory_order_relaxed);
		}
		if (json_t* bal = json_object_get(root, "bodyBalance"); json_is_array(bal)) {
			for (int i = 0; i < 4; ++i) {
				if (json_t* item = json_array_get(bal, i)) {
					int val = int(json_integer_value(item));
					val = val < 0 ? 0 : val > 150 ? 150 : val;
					bodyBalance[i].store(val, std::memory_order_relaxed);
				}
			}
		}
	}

	void process(const ProcessArgs& args) override {
		if (panicRequested.exchange(false, std::memory_order_acq_rel)) {
			resetAllVoices();
			return;
		}

		const float hostSr = (std::isfinite(args.sampleRate) && args.sampleRate > 0.f)
		                         ? args.sampleRate
		                         : beau::fs;
		if (hostSr != cachedSampleRate)
			updateSampleRateCache(hostSr);

		const bool usePolyOutput = polyOutput.load(std::memory_order_relaxed);
		const bool useVoctRefC3 = voctRefC3.load(std::memory_order_relaxed);
		const float vibDelaySec = vibratoDelayMs.load(std::memory_order_relaxed) / 1000.f;
		const float vibFadeSec = vibratoFadeMs.load(std::memory_order_relaxed) / 1000.f;

		const int chVoct = inputs[INPUT_VOCT].getChannels();
		const int chGate = inputs[INPUT_GATE].getChannels();
		int N = std::max(chVoct, chGate);
		if (N < 1)
			N = 1;
		else if (N > kMaxVoices)
			N = kMaxVoices;

		if (usePolyOutput != prevPolyOutput) {
			if (usePolyOutput) {
				for (int c = N; c < kMaxVoices; ++c) {
					if (!voices[c].sleeping) {
						voices[c].reset(c);
						bowLevel[c].store(0.f, std::memory_order_relaxed);
						bowFlash[c].store(0.f, std::memory_order_relaxed);
					}
				}
			} else {
				sumScaleSmoothed = 1.f / std::sqrt(float(N));
			}
			prevPolyOutput = usePolyOutput;
		}

		// Handle channel-count transitions cleanly
		if (N > prevChannels) {
			for (int c = prevChannels; c < N; ++c) {
				voices[c].reset(c);
				bowLevel[c].store(0.f, std::memory_order_relaxed);
				bowFlash[c].store(0.f, std::memory_order_relaxed);
			}
		} else if (N < prevChannels) {
			for (int c = N; c < prevChannels; ++c) {
				voices[c].gateHigh = false;
				voices[c].wanted = false;
				if (usePolyOutput) {
					voices[c].reset(c);
					bowLevel[c].store(0.f, std::memory_order_relaxed);
					bowFlash[c].store(0.f, std::memory_order_relaxed);
				} else {
					voices[c].fastDrop = true;
				}
			}
		}
		prevChannels = N;
		activeChannelCount.store(N, std::memory_order_relaxed);

		// Global panel controls
		const float paramPlayer = beau::bound(params[PARAM_PLAYER].getValue(), 0.f, 1.f);
		const int strokeMs = int(std::round(beau::bound(params[PARAM_STROKE].getValue(), 350.f, 5000.f)));
		const int attackMs = int(std::round(beau::bound(params[PARAM_ATTACK].getValue(), 0.f, 2000.f)));
		const bool strokeMode = params[PARAM_STROKE_TYPE].getValue() >= 0.5f;
		const int ms = strokeMode ? strokeMs : 0;

		const bool btnPressed = params[PARAM_TURN].getValue() >= 0.5f;
		const bool globalTurnEdge = btnPressed && !turnButtonHigh;
		turnButtonHigh = btnPressed;

		const float paramPress = beau::bound(params[PARAM_PRESSURE].getValue(), -1.f, 1.f);
		const float paramPoint = beau::bound(params[PARAM_POINT].getValue(), -1.f, 1.f);
		const float paramVel = beau::bound(params[PARAM_VELOCITY].getValue(), 0.f, 1.f);
		const float paramVib = beau::bound(params[PARAM_VIBRATO].getValue(), 0.f, 2.f);
		const float paramSquee = beau::bound(params[PARAM_SQUEE].getValue(), 0.f, 1.f);
		const float paramBody = beau::bound(params[PARAM_BODY].getValue(), 0.f, 8.f);
		const int bodyTune = int(std::round(beau::bound(params[PARAM_BODY_TUNE].getValue(), 75.f, 125.f)));
		const int bodyQ = int(std::round(beau::bound(params[PARAM_BODY_Q].getValue(), 50.f, 150.f)));
		const float targetWidth = beau::bound(params[PARAM_WIDTH].getValue(), 0.f, 1.f);
		const float level = beau::bound(params[PARAM_LEVEL].getValue(), 0.f, 1.f);
		const float targetStereo = params[PARAM_PLAYBACK].getValue() >= 0.5f ? 1.f : 0.f;

		const beau::CelloBody::Settings bodySettings = {
			bodyTune,
			bodyQ,
			{bodyBalance[0].load(std::memory_order_relaxed),
			 bodyBalance[1].load(std::memory_order_relaxed),
			 bodyBalance[2].load(std::memory_order_relaxed),
			 bodyBalance[3].load(std::memory_order_relaxed)}
		};

		const float baseMidi = useVoctRefC3 ? 48.f : 60.f;

		const bool pair = outputs[OUTPUT_B].isConnected();
		const bool velConnected = inputs[INPUT_VELOCITY].isConnected();
		const bool exprConnected = inputs[INPUT_EXPRESSION].isConnected();
		const bool turnCvConnected = inputs[INPUT_TURN].isConnected();
		const bool playerCvConnected = inputs[INPUT_PLAYER].isConnected();
		const bool vibCvConnected = inputs[INPUT_VIBRATO].isConnected();
		const bool bodyCvConnected = inputs[INPUT_BODY].isConnected();
		const bool squeeCvConnected = inputs[INPUT_SQUEE].isConnected();
		const bool pressCvConnected = inputs[INPUT_PRESSURE].isConnected();
		const bool pointCvConnected = inputs[INPUT_POINT].isConnected();
		const bool voctConnected = inputs[INPUT_VOCT].isConnected();
		const bool gateConnected = inputs[INPUT_GATE].isConnected();

		const float ratio = cachedRatio;
		const int maxTicks = cachedMaxTicks;
		const float flashDecay = cachedFlashDecay;
		const float limDecay = cachedLimDecay;

		const int outCh = usePolyOutput ? N : 1;
		outputs[OUTPUT_A].setChannels(outCh);
		outputs[OUTPUT_B].setChannels(outCh);

		float sumA = 0.f;
		float sumB = 0.f;
		bool anyLimited = false;

		const int loopEnd = usePolyOutput ? N : kMaxVoices;

		for (int c = 0; c < loopEnd; ++c) {
			VoiceSlot& slot = voices[c];
			const bool isActiveSlot = (c < N);

			if (isActiveSlot) {
				const float gateVolts = gateConnected ? finiteOrZero(inputs[INPUT_GATE].getPolyVoltage(c)) : 0.f;
				slot.updateGate(gateVolts, strokeMode);
				const float turnVolts = turnCvConnected ? finiteOrZero(inputs[INPUT_TURN].getPolyVoltage(c)) : 0.f;
				slot.updateTurn(turnVolts, globalTurnEdge);
			} else {
				// Dropped tail voice in Summed mode: skip immediately once asleep
				if (slot.sleeping)
					continue;
			}

			if (slot.sleeping && !slot.wanted) {
				if (usePolyOutput && isActiveSlot) {
					outputs[OUTPUT_A].setVoltage(0.f, c);
					outputs[OUTPUT_B].setVoltage(0.f, c);
				}
				bowLevel[c].store(0.f, std::memory_order_relaxed);
				bowFlash[c].store(0.f, std::memory_order_relaxed);
				continue;
			}

			const float volts = (isActiveSlot && voctConnected)
			                        ? finiteOrZero(inputs[INPUT_VOCT].getPolyVoltage(c))
			                        : 0.f;
			const float pCv = (isActiveSlot && playerCvConnected)
			                      ? finiteOrZero(inputs[INPUT_PLAYER].getPolyVoltage(c))
			                      : 0.f;
			const float playerAmt = beau::bound(paramPlayer + .2f * pCv, 0.f, 1.f);

			const float vCv = (isActiveSlot && vibCvConnected)
			                      ? finiteOrZero(inputs[INPUT_VIBRATO].getPolyVoltage(c))
			                      : 0.f;
			const float vibrato = beau::bound(paramVib + .4f * vCv, 0.f, 2.f);

			const float bCv = (isActiveSlot && bodyCvConnected)
			                      ? finiteOrZero(inputs[INPUT_BODY].getPolyVoltage(c))
			                      : 0.f;
			const float bodyMix = beau::bound(paramBody + 1.6f * bCv, 0.f, 8.f);

			const float sCv = (isActiveSlot && squeeCvConnected)
			                      ? finiteOrZero(inputs[INPUT_SQUEE].getPolyVoltage(c))
			                      : 0.f;
			const float squee = beau::bound(paramSquee + .2f * sCv, 0.f, 1.f);

			const float prCv = (isActiveSlot && pressCvConnected)
			                       ? finiteOrZero(inputs[INPUT_PRESSURE].getPolyVoltage(c))
			                       : 0.f;
			const float pressure = beau::bound(paramPress + .2f * prCv, -1.f, 1.f);

			const float ptCv = (isActiveSlot && pointCvConnected)
			                       ? finiteOrZero(inputs[INPUT_POINT].getPolyVoltage(c))
			                       : 0.f;
			const float point = beau::bound(paramPoint + .2f * ptCv, -1.f, 1.f);

			const float targetVel = (isActiveSlot && velConnected)
			                            ? beau::bound(finiteOrZero(inputs[INPUT_VELOCITY].getPolyVoltage(c)) * 0.1f, 0.f, 1.f)
			                            : paramVel;

			const float expr = (isActiveSlot && exprConnected)
			                       ? beau::bound(finiteOrZero(inputs[INPUT_EXPRESSION].getPolyVoltage(c)) * 0.1f, 0.f, 1.f)
			                       : 1.f;
			const float levelExpr = level * expr;

			if (slot.stereo < 0.f || !pair) {
				slot.stereo = targetStereo;
				slot.width = targetWidth;
			}

			if (exact48k) {
				slot.old = slot.next;
				const float dry = slot.tick(ms, attackMs, playerAmt, levelExpr, baseMidi, volts,
				                            vibrato, vibDelaySec, vibFadeSec, pressure, point,
				                            targetVel, squee);
				slot.next = slot.bodyColor.step(dry, bodyMix, bodySettings);
				slot.clock = 0.f;
			} else {
				slot.clock += ratio;
				for (int j = 0; j < maxTicks && slot.clock >= 1.f; ++j) {
					slot.old = slot.next;
					const float dry = slot.tick(ms, attackMs, playerAmt, levelExpr, baseMidi, volts,
					                            vibrato, vibDelaySec, vibFadeSec, pressure, point,
					                            targetVel, squee);
					slot.next = slot.bodyColor.step(dry, bodyMix, bodySettings);
					slot.clock -= 1.f;
				}
				if (slot.clock >= 1.f)
					slot.clock = 0.f;
			}

			// Detect CelloBody peak-limiter activity
			if (slot.bodyColor.amount > 1.f) {
				const float headroom = slot.bodyColor.amount >= 4.f
				                           ? 1.f
				                           : (slot.bodyColor.amount - 1.f) / 3.f;
				const float knee = 5.f - headroom;
				if (std::abs(slot.next.mixed) > knee || std::abs(slot.next.body) > knee)
					anyLimited = true;
			} else if (std::abs(slot.next.mixed) >= 4.999f) {
				anyLimited = true;
			}

			float outA = 0.f;
			float outB = 0.f;
			if (!pair) {
				outA = exact48k ? slot.old.mixed : beau::mix(slot.old.mixed, slot.next.mixed, slot.clock);
				outB = 0.f;
			} else {
				const float str = exact48k ? slot.old.dry : beau::mix(slot.old.dry, slot.next.dry, slot.clock);
				const float res = exact48k ? slot.old.body : beau::mix(slot.old.body, slot.next.body, slot.clock);
				const float sideRaw = exact48k ? slot.old.side : beau::mix(slot.old.side, slot.next.side, slot.clock);
				slot.stereo = beau::CelloBody::ramp(slot.stereo, targetStereo, ratio / 256.f);
				slot.width = beau::CelloBody::ramp(slot.width, targetWidth, ratio / 256.f);
				const float mid = .5f * (str + res);
				const float room = 5.f - std::abs(mid);
				const float side = beau::bound(slot.width * sideRaw, -room, room);
				outA = (1.f - slot.stereo) * str + slot.stereo * (mid + side);
				outB = (1.f - slot.stereo) * res + slot.stereo * (mid - side);
			}

			// Guard finite bounded output [-5 V, +5 V]
			outA = beau::bound(finiteOrZero(outA), -5.f, 5.f);
			outB = beau::bound(finiteOrZero(outB), -5.f, 5.f);

			// Sleep voice once fully silent (zero active voice, zero body tail, zero interpolated sample)
			if (!slot.active && !slot.wanted && slot.gain == 0.f && bodyIsSilent(slot.bodyColor) &&
			    std::abs(slot.old.mixed) < 1e-7f && std::abs(slot.next.mixed) < 1e-7f &&
			    std::abs(slot.old.body) < 1e-7f && std::abs(slot.next.body) < 1e-7f) {
				slot.old = {};
				slot.next = {};
				if (slot.fastDrop) {
					slot.reset(c);
				} else {
					slot.sleeping = true;
				}
				outA = 0.f;
				outB = 0.f;
			}

			if (usePolyOutput) {
				outputs[OUTPUT_A].setVoltage(outA, c);
				outputs[OUTPUT_B].setVoltage(outB, c);
			} else {
				sumA += outA;
				sumB += outB;
			}

			// Update lock-free Poly-Bow display telemetry
			slot.turnFlash *= flashDecay;
			if (slot.turnFlash < 1e-4f)
				slot.turnFlash = 0.f;
			if (isActiveSlot) {
				const float energy = slot.active
				                         ? beau::bound(slot.gain * (0.25f + 0.75f * slot.smoothedLevel) *
				                                           (0.35f + 0.65f * std::min(1.f, std::abs(slot.voice.amp) * 1.6f)),
				                                       0.f, 1.f)
				                         : 0.f;
				const float signedBow = float(slot.voice.dir) * energy;
				bowLevel[c].store(signedBow, std::memory_order_relaxed);
				bowFlash[c].store(slot.turnFlash, std::memory_order_relaxed);
			} else {
				bowLevel[c].store(0.f, std::memory_order_relaxed);
				bowFlash[c].store(0.f, std::memory_order_relaxed);
			}
		}

		if (!usePolyOutput) {
			const float targetScale = 1.f / std::sqrt(float(N));
			const float sumAlpha = std::min(1.f, 0.005f * ratio);
			sumScaleSmoothed += (targetScale - sumScaleSmoothed) * sumAlpha;
			if (std::abs(targetScale - sumScaleSmoothed) < 1e-6f)
				sumScaleSmoothed = targetScale;
			bool busLimA = false;
			bool busLimB = false;
			const float finalA = beau::bound(softLimitBus(sumA * sumScaleSmoothed, busLimA), -5.f, 5.f);
			const float finalB = pair ? beau::bound(softLimitBus(sumB * sumScaleSmoothed, busLimB), -5.f, 5.f) : 0.f;
			if (busLimA || busLimB)
				anyLimited = true;
			outputs[OUTPUT_A].setVoltage(finalA, 0);
			outputs[OUTPUT_B].setVoltage(finalB, 0);
		}

		if (anyLimited)
			limLed = 1.f;
		else
			limLed *= limDecay;
		if (limLed < 1e-4f)
			limLed = 0.f;
		lights[LIGHT_LIMITER].setBrightness(limLed);
	}
};

// ---------------------------------------------------------------------------
// Hyperplane-styled Custom Widgets (exact verified 20 HP dimensions)
// ---------------------------------------------------------------------------

inline float mmToPxScalar(float mm) {
	return mm2px(Vec(mm, 0.f)).x;
}

inline void fillCircle(NVGcontext* vg, float x, float y, float r, NVGcolor col) {
	nvgBeginPath(vg);
	nvgCircle(vg, x, y, r);
	nvgFillColor(vg, col);
	nvgFill(vg);
}

template <int DiameterX100, bool AccentRim = false>
struct BeauKnob : app::Knob {
	BeauKnob() {
		constexpr float d = DiameterX100 * 0.01f;
		box.size = mm2px(Vec(d, d));
		minAngle = -0.75f * float(M_PI);
		maxAngle = 0.75f * float(M_PI);
		smooth = false; // BEAU DSP handles all internal smoothing
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		const Vec c = box.size.div(2.f);
		const float r = c.x;

		// Outer matte body + Hyperplane rim stroke
		fillCircle(vg, c.x, c.y, r, nvgRGB(0x15, 0x14, 0x1a));
		fillCircle(vg, c.x, c.y, r * 0.84f, nvgRGB(0x1c, 0x19, 0x22));

		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, r - mmToPxScalar(0.16f));
		nvgStrokeColor(vg, AccentRim ? nvgRGB(0xcc, 0xec, 0x43) : nvgRGB(0x78, 0x67, 0x89));
		nvgStrokeWidth(vg, mmToPxScalar(AccentRim ? 0.34f : 0.32f));
		nvgStroke(vg);

		auto* pq = getParamQuantity();
		const float val = pq ? pq->getScaledValue() : 0.5f;
		const float angle = minAngle + val * (maxAngle - minAngle);

		nvgSave(vg);
		nvgTranslate(vg, c.x, c.y);
		nvgRotate(vg, angle);
		nvgBeginPath(vg);
		nvgMoveTo(vg, 0.f, -r * 0.35f);
		nvgLineTo(vg, 0.f, -r * 0.86f);
		nvgStrokeColor(vg, nvgRGB(0xcc, 0xec, 0x43));
		nvgStrokeWidth(vg, mmToPxScalar(0.62f));
		nvgLineCap(vg, NVG_ROUND);
		nvgStroke(vg);
		nvgRestore(vg);
	}
};

using BeauLargeKnob = BeauKnob<1219, false>;
using BeauMedKnob = BeauKnob<960, false>;
using BeauSqueeKnob = BeauKnob<960, true>;
using BeauSmallKnob = BeauKnob<768, false>;

struct BeauPort : app::PortWidget {
	BeauPort() {
		box.size = mm2px(Vec(7.80f, 7.80f));
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		const Vec c = box.size.div(2.f);
		fillCircle(vg, c.x, c.y, c.x, nvgRGB(0x58, 0x53, 0x5d));
		fillCircle(vg, c.x, c.y, c.x - mmToPxScalar(0.25f), nvgRGB(0xb6, 0xb4, 0xb0));
		fillCircle(vg, c.x, c.y, mmToPxScalar(2.90f), nvgRGB(0xd9, 0xd6, 0xcb));
		fillCircle(vg, c.x, c.y, mmToPxScalar(2.05f), nvgRGB(0x24, 0x21, 0x29));
		fillCircle(vg, c.x, c.y, mmToPxScalar(1.30f), nvgRGB(0x08, 0x09, 0x0a));
		app::PortWidget::draw(args);
	}
};

struct BeauToggle : app::Switch {
	BeauToggle() {
		box.size = mm2px(Vec(4.74f, 6.99f));
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		const float w = box.size.x;
		const float h = box.size.y;
		const float rx = mmToPxScalar(0.60f);

		nvgBeginPath(vg);
		nvgRoundedRect(vg, 0.f, 0.f, w, h, rx);
		nvgFillColor(vg, nvgRGB(0x17, 0x15, 0x1c));
		nvgFill(vg);
		nvgStrokeColor(vg, nvgRGB(0xb6, 0xb4, 0xb0));
		nvgStrokeWidth(vg, mmToPxScalar(0.28f));
		nvgStroke(vg);

		auto* pq = getParamQuantity();
		const bool up = !pq || pq->getValue() >= 0.5f;
		const float padX = mmToPxScalar(0.81f);
		const float padY = mmToPxScalar(0.84f);
		const float swW = w - 2.f * padX;
		const float swH = mmToPxScalar(2.66f);
		const float swY = up ? padY : (h - padY - swH);

		nvgBeginPath(vg);
		nvgRoundedRect(vg, padX, swY, swW, swH, mmToPxScalar(0.35f));
		nvgFillColor(vg, nvgRGB(0xcc, 0xec, 0x43));
		nvgFill(vg);
	}
};

struct BeauButton : app::Switch {
	BeauButton() {
		momentary = true;
		box.size = mm2px(Vec(6.10f, 6.10f));
	}

	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		const Vec c = box.size.div(2.f);
		auto* pq = getParamQuantity();
		const bool down = pq && pq->getValue() >= 0.5f;

		fillCircle(vg, c.x, c.y, c.x, nvgRGB(0xb6, 0xb4, 0xb0));
		fillCircle(vg, c.x, c.y, mmToPxScalar(2.56f), nvgRGB(0xe7, 0xe2, 0xd5));
		const float innerR = mmToPxScalar(down ? 2.00f : 2.19f);
		fillCircle(vg, c.x, c.y, innerR, down ? nvgRGB(0x32, 0x1e, 0x43) : nvgRGB(0x17, 0x15, 0x1c));
		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, innerR);
		nvgStrokeColor(vg, nvgRGB(0xcc, 0xec, 0x43));
		nvgStrokeWidth(vg, mmToPxScalar(0.22f));
		nvgStroke(vg);
	}
};

// 16-voice bipolar Poly-Bow Display Strip (86.00 x 8.40 mm at top-left 7.80, 11.20 mm)
struct BeauBowDisplay : LedDisplay {
	BeauModule* module = nullptr;

	BeauBowDisplay() {
		box.size = mm2px(Vec(86.00f, 8.40f));
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1) {
			LedDisplay::drawLayer(args, layer);
			return;
		}
		NVGcontext* vg = args.vg;
		const float w = box.size.x;
		const float h = box.size.y;
		const float mid = h * 0.5f;
		const float padX = mmToPxScalar(2.20f);
		const float slotTop = mmToPxScalar(0.90f);
		const float slotH = h - 2.f * slotTop;
		const float maxBarH = slotH * 0.5f - mmToPxScalar(0.10f);
		const float pitch = (w - 2.f * padX) / float(kMaxVoices);
		const float bw = pitch * 0.68f;
		const float rx = mmToPxScalar(0.35f);

		// Center reference axis
		nvgBeginPath(vg);
		nvgMoveTo(vg, mmToPxScalar(1.50f), mid);
		nvgLineTo(vg, w - mmToPxScalar(1.50f), mid);
		nvgStrokeColor(vg, nvgRGBA(0xf3, 0xf0, 0xdf, 72));
		nvgStrokeWidth(vg, mmToPxScalar(0.14f));
		nvgStroke(vg);

		// Signature 6-voice chord preview when module == nullptr (module browser)
		static constexpr float kPreview[kMaxVoices] = {
			0.82f, -0.68f, 0.90f, -0.54f, 0.45f, -0.76f,
			0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f
		};
		const int activeN = module ? module->activeChannelCount.load(std::memory_order_relaxed) : 6;

		for (int i = 0; i < kMaxVoices; ++i) {
			const float bx = padX + i * pitch + (pitch - bw) * 0.5f;

			// Slot well
			nvgBeginPath(vg);
			nvgRoundedRect(vg, bx, slotTop, bw, slotH, rx);
			nvgFillColor(vg, i < activeN ? nvgRGBA(0x27, 0x17, 0x38, 210) : nvgRGBA(0x27, 0x17, 0x38, 120));
			nvgFill(vg);

			const float v = module ? module->bowLevel[i].load(std::memory_order_relaxed) : kPreview[i];
			const float flash = module ? module->bowFlash[i].load(std::memory_order_relaxed) : 0.f;

			if (std::abs(v) > 0.02f) {
				const float bh = std::min(1.f, std::abs(v)) * maxBarH;
				const float by = (v > 0.f) ? (mid - bh) : mid;
				nvgBeginPath(vg);
				nvgRoundedRect(vg, bx, by, bw, bh, rx);
				if (v > 0.f)
					nvgFillColor(vg, nvgRGB(0xcc, 0xec, 0x43)); // Up-bow: electric lime
				else
					nvgFillColor(vg, nvgRGB(0xf3, 0xf0, 0xdf)); // Down-bow: warm cream
				nvgFill(vg);
			}
			if (flash > 0.05f) {
				nvgBeginPath(vg);
				nvgRoundedRect(vg, bx, slotTop, bw, slotH, rx);
				nvgStrokeColor(vg, nvgRGBA(0xcc, 0xec, 0x43, int(flash * 220.f)));
				nvgStrokeWidth(vg, mmToPxScalar(0.25f));
				nvgStroke(vg);
			}
		}

		LedDisplay::drawLayer(args, layer);
	}
};

// ---------------------------------------------------------------------------
// Context-Menu Slider Quantities
// ---------------------------------------------------------------------------

struct FloatMenuQuantity : Quantity {
	std::atomic<float>* ptr;
	float minVal, maxVal, defVal;
	std::string label;
	std::string unit;

	FloatMenuQuantity(std::atomic<float>* p, float mn, float mx, float df, std::string l, std::string u)
		: ptr(p), minVal(mn), maxVal(mx), defVal(df), label(std::move(l)), unit(std::move(u)) {}

	void setValue(float v) override {
		ptr->store(beau::bound(std::isfinite(v) ? v : defVal, minVal, maxVal),
		           std::memory_order_relaxed);
	}
	float getValue() override { return ptr->load(std::memory_order_relaxed); }
	float getMinValue() override { return minVal; }
	float getMaxValue() override { return maxVal; }
	float getDefaultValue() override { return defVal; }
	std::string getLabel() override { return label; }
	std::string getUnit() override { return unit; }
};

struct IntMenuQuantity : Quantity {
	std::atomic<int>* ptr;
	int minVal, maxVal, defVal;
	std::string label;
	std::string unit;

	IntMenuQuantity(std::atomic<int>* p, int mn, int mx, int df, std::string l, std::string u)
		: ptr(p), minVal(mn), maxVal(mx), defVal(df), label(std::move(l)), unit(std::move(u)) {}

	void setValue(float v) override {
		const int iv = std::isfinite(v) ? int(std::round(v)) : defVal;
		ptr->store(iv < minVal ? minVal : iv > maxVal ? maxVal : iv, std::memory_order_relaxed);
	}
	float getValue() override { return float(ptr->load(std::memory_order_relaxed)); }
	float getMinValue() override { return float(minVal); }
	float getMaxValue() override { return float(maxVal); }
	float getDefaultValue() override { return float(defVal); }
	int getDisplayPrecision() override { return 3; }
	std::string getLabel() override { return label; }
	std::string getUnit() override { return unit; }
};

struct MenuSlider : ui::Slider {
	explicit MenuSlider(Quantity* q) {
		quantity = q;
		box.size.x = 200.f;
	}
	~MenuSlider() override {
		delete quantity;
	}
};

// ---------------------------------------------------------------------------
// Module Widget (Exact 20 HP Hyperplane Coordinate Layout)
// ---------------------------------------------------------------------------

struct BeauWidget : ModuleWidget {
	explicit BeauWidget(BeauModule* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/Beau.svg")));

		// Screws (1 HP inset, centers at x = 7.62, 93.98 mm; y = 2.54, 125.96 mm)
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		// 16-voice Poly-Bow Display Strip (86.00 x 8.40 mm, top-left 7.80, 11.20 mm)
		{
			auto* display = createWidget<BeauBowDisplay>(mm2px(Vec(7.80f, 11.20f)));
			display->module = module;
			addChild(display);
		}

		// Row A (y = 32.60 mm) — symmetric 5-column grid (18.40 mm pitch centered at 50.80 mm)
		addParam(createParamCentered<BeauLargeKnob>(mm2px(Vec(14.00f, 32.60f)), module, BeauModule::PARAM_PLAYER));
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(32.40f, 32.60f)), module, BeauModule::PARAM_STROKE));
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(50.80f, 32.60f)), module, BeauModule::PARAM_ATTACK));
		addParam(createParamCentered<BeauToggle>(mm2px(Vec(69.20f, 32.60f)), module, BeauModule::PARAM_STROKE_TYPE));
		addParam(createParamCentered<BeauButton>(mm2px(Vec(87.60f, 32.60f)), module, BeauModule::PARAM_TURN));

		// Row B (y = 53.00 mm)
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(14.00f, 53.00f)), module, BeauModule::PARAM_PRESSURE));
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(32.40f, 53.00f)), module, BeauModule::PARAM_POINT));
		addParam(createParamCentered<BeauSmallKnob>(mm2px(Vec(50.80f, 53.00f)), module, BeauModule::PARAM_VELOCITY));
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(69.20f, 53.00f)), module, BeauModule::PARAM_VIBRATO));
		addParam(createParamCentered<BeauSqueeKnob>(mm2px(Vec(87.60f, 53.00f)), module, BeauModule::PARAM_SQUEE));

		// Row C (y = 73.60 mm)
		addParam(createParamCentered<BeauLargeKnob>(mm2px(Vec(14.00f, 73.60f)), module, BeauModule::PARAM_BODY));
		addParam(createParamCentered<BeauSmallKnob>(mm2px(Vec(32.40f, 73.60f)), module, BeauModule::PARAM_BODY_TUNE));
		addParam(createParamCentered<BeauSmallKnob>(mm2px(Vec(50.80f, 73.60f)), module, BeauModule::PARAM_BODY_Q));
		addParam(createParamCentered<BeauSmallKnob>(mm2px(Vec(69.20f, 73.60f)), module, BeauModule::PARAM_WIDTH));
		addParam(createParamCentered<BeauMedKnob>(mm2px(Vec(87.60f, 73.60f)), module, BeauModule::PARAM_LEVEL));

		// Jack Row 1 (y = 95.00 mm, lime band)
		addInput(createInputCentered<BeauPort>(mm2px(Vec(10.30f, 95.00f)), module, BeauModule::INPUT_VOCT));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(23.80f, 95.00f)), module, BeauModule::INPUT_GATE));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(37.30f, 95.00f)), module, BeauModule::INPUT_TURN));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(50.80f, 95.00f)), module, BeauModule::INPUT_PLAYER));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(64.30f, 95.00f)), module, BeauModule::INPUT_VIBRATO));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(77.80f, 95.00f)), module, BeauModule::INPUT_BODY));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(91.30f, 95.00f)), module, BeauModule::INPUT_SQUEE));

		// Jack Row 2 (y = 112.20 mm, lime band + purple output inset)
		addInput(createInputCentered<BeauPort>(mm2px(Vec(10.30f, 112.20f)), module, BeauModule::INPUT_PRESSURE));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(23.80f, 112.20f)), module, BeauModule::INPUT_POINT));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(37.30f, 112.20f)), module, BeauModule::INPUT_VELOCITY));
		addInput(createInputCentered<BeauPort>(mm2px(Vec(50.80f, 112.20f)), module, BeauModule::INPUT_EXPRESSION));
		addParam(createParamCentered<BeauToggle>(mm2px(Vec(63.80f, 112.20f)), module, BeauModule::PARAM_PLAYBACK));
		addOutput(createOutputCentered<BeauPort>(mm2px(Vec(77.80f, 112.20f)), module, BeauModule::OUTPUT_A));
		addOutput(createOutputCentered<BeauPort>(mm2px(Vec(91.30f, 112.20f)), module, BeauModule::OUTPUT_B));

		// Limiter LED (y = 117.40 mm, centered between outputs in purple inset)
		addChild(createLightCentered<SmallSimpleLight<GreenLight>>(mm2px(Vec(84.55f, 117.40f)), module, BeauModule::LIGHT_LIMITER));
	}

	void appendContextMenu(Menu* menu) override {
		auto* module = dynamic_cast<BeauModule*>(this->module);
		if (!module)
			return;

		menu->addChild(new MenuSeparator);

		menu->addChild(createSubmenuItem("Output Routing", "", [=](Menu* sub) {
			sub->addChild(createCheckMenuItem(
				"Polyphonic (N ch)", "",
				[=]() { return module->polyOutput.load(std::memory_order_relaxed); },
				[=]() { module->polyOutput.store(true, std::memory_order_relaxed); }));
			sub->addChild(createCheckMenuItem(
				"Summed (1 ch)", "",
				[=]() { return !module->polyOutput.load(std::memory_order_relaxed); },
				[=]() { module->polyOutput.store(false, std::memory_order_relaxed); }));
		}));

		menu->addChild(createSubmenuItem("V/OCT Reference", "", [=](Menu* sub) {
			sub->addChild(createCheckMenuItem(
				"C4 (VCV Standard, 0 V = MIDI 60)", "",
				[=]() { return !module->voctRefC3.load(std::memory_order_relaxed); },
				[=]() { module->voctRefC3.store(false, std::memory_order_relaxed); }));
			sub->addChild(createCheckMenuItem(
				"C3 (disting NT, 0 V = MIDI 48)", "",
				[=]() { return module->voctRefC3.load(std::memory_order_relaxed); },
				[=]() { module->voctRefC3.store(true, std::memory_order_relaxed); }));
		}));

		menu->addChild(createSubmenuItem("Vibrato Timing", "", [=](Menu* sub) {
			sub->addChild(new MenuSlider(new FloatMenuQuantity(
				&module->vibratoDelayMs, 0.f, 2000.f, 105.f, "Vibrato Delay", " ms")));
			sub->addChild(new MenuSlider(new FloatMenuQuantity(
				&module->vibratoFadeMs, 0.f, 2000.f, 230.f, "Vibrato Fade", " ms")));
		}));

		menu->addChild(createSubmenuItem("Body Mode Balances", "", [=](Menu* sub) {
			static const char* kModeNames[4] = {"99 Hz Mode", "157 Hz Mode", "181 Hz Mode", "211 Hz Mode"};
			for (int i = 0; i < 4; ++i) {
				sub->addChild(new MenuSlider(new IntMenuQuantity(
					&module->bodyBalance[i], 0, 150, 100, kModeNames[i], "%")));
			}
		}));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Panic / Reset Voices", "", [=]() {
			module->panic();
		}));
	}
};

} // namespace

Model* modelBEAU = createModel<BeauModule, BeauWidget>("BEAU");

#endif // !METAMODULE
