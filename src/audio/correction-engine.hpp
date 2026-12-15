#pragma once

#include "note-quantizer.hpp"
#include "note-source.hpp"
#include "pitch-detector-yin.hpp"
#include "retro-shifter.hpp"
#include "voicing-detector.hpp"

#include <array>
#include <atomic>

namespace spp {

// Controls. Written by the UI thread, read by the audio thread.
struct CorrectionParams {
	int key = 0; // 0 = C ... 11 = B
	Scale scale = Scale::Major;
	NoteMask custom = kAllNotes; // notes of the custom scale (absolute)
	float retune_ms = 0.0f;      // 0 = instant jump between notes
	float flicker_cents = 10.0f; // hysteresis between neighbouring notes
	float mix = 1.0f;            // 0 = dry, 1 = corrected

	// Advanced
	float f0_min_hz = 70.0f;
	float f0_max_hz = 1000.0f;
	bool bypass_correction = false; // the engine still runs (same latency), the ratio stays at 1
	bool bypass_awareness = false;  // correct every sound, not only vowels and nasals
};

// Shortest smoothing of the correction, even at Retune 0: the estimate is refreshed every ~5 ms and a
// step that short reads as a zipper. 1.5 ms is still an instant jump to the ear.
inline constexpr float kMinRetuneMs = 1.5f;

// YIN + sound classifier + note quantizer + Retro engine (spec, Hito 1). Mono in, mono out.
// prepare() is the only place that may be slow; process() never allocates, locks or does I/O.
class CorrectionEngine {
public:
	CorrectionEngine();

	void prepare(double sample_rate);
	void reset();

	// Any thread
	void set_params(const CorrectionParams &p);
	// Where the notes come from (the scale of the properties by default). Set before audio starts.
	void set_note_source(const NoteSource *source) { source_ = source ? source : &scale_; }

	// Audio thread: call refresh() once per block, then process() per sample
	void refresh();
	float process(float in);
	void process(float *buf, int frames);

	double sample_rate() const { return sample_rate_; }
	// Worst-case latency of the Retro engine, which is what to compensate in OBS
	int latency_samples() const { return shifter_.max_latency(); }
	double latency_ms() const { return 1000.0 * latency_samples() / sample_rate_; }
	// Latency the engine would have with this F0 minimum (to show it before the audio thread applies it)
	double latency_ms_for(double f0_min_hz) const;

	// State for tests and tools (audio thread)
	float f0_hz() const { return yin_.f0_hz(); }
	int target_note() const { return have_target_ ? quantizer_.note() : -1; }
	float correction_st() const { return corr_st_; } // applied right now
	Sound sound() const { return sound_; }
	const RetroShifter &shifter() const { return shifter_; }

private:
	void on_estimate();
	void configure(float f0_min, float f0_max);
	// Pitch (continuous MIDI note) of input sample t, interpolated between the estimates around it
	bool pitch_at(double t, float &m) const;

	// Each YIN estimate describes the span it analyzed, not the moment it was made. Kept with the input
	// sample at the middle of that span, so the correction for the sample the Retro engine reads (6-22 ms
	// back, and moving) uses the pitch of that very sample, not the newest one.
	struct Estimate {
		long long center = 0;
		float m = 0.0f;
		bool voiced = false;
	};
	static constexpr int kEstimates = 32; // ~160 ms of estimates, far more than the engine's latency
	std::array<Estimate, kEstimates> estimates_{};
	long long estimate_count_ = 0;
	int t_max_ = 686; // longest period, full rate

	std::atomic<int> a_key_{0}, a_scale_{0};
	std::atomic<unsigned> a_custom_{kAllNotes};
	std::atomic<float> a_retune_{0.0f}, a_flicker_{10.0f}, a_mix_{1.0f};
	std::atomic<float> a_f0_min_{70.0f}, a_f0_max_{1000.0f};
	std::atomic<bool> a_bypass_{false}, a_bypass_aware_{false};

	double sample_rate_ = 48000.0;
	float f0_min_ = 70.0f, f0_max_ = 1000.0f; // applied

	ScaleSource scale_;
	const NoteSource *source_ = &scale_;

	RetroShifter shifter_;
	PitchDetectorYin yin_;
	VoicingDetector voicing_;
	NoteQuantizer quantizer_;

	// Read once per block
	float coef_ = 0.0f; // correction smoothing per sample
	float hysteresis_st_ = 0.1f;
	float mix_ = 1.0f;
	bool bypass_ = false, aware_ = true;

	// Correction
	bool have_target_ = false;
	float target_st_ = 0.0f;
	float corr_st_ = 0.0f;
	float mix_now_ = 1.0f;
	Sound sound_ = Sound::Silence;

	// Octave guard: a jump of more than 9 st must repeat for 3 estimates (~15 ms) before it is believed
	bool have_m_ = false;
	float last_m_ = 0.0f;
	int pending_ = 0;
	int unvoiced_estimates_ = 0;
};

} // namespace spp
