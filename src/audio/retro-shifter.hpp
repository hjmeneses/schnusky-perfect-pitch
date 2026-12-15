#pragma once

#include <array>
#include <cstddef>

namespace spp {

// Retro engine (spec, Hito 1): resamples the input history at `ratio` and keeps the read pointer between
// two margins by jumping one pitch period back or forward with a crossfade. Pitch and formants move
// together, like late-90s hard pitch correction. The pointer never stops, so an instant ratio change does
// not click. Latency varies between the margins; max_latency() is what the UI reports.
// Fixed-size storage: no allocation after prepare().
class RetroShifter {
public:
	static constexpr int kRing = 8192; // input history, power of two (50 Hz at 96 kHz fits)
	static constexpr int kMask = kRing - 1;
	// Ratios outside this range are clamped (±6 semitones: the widest gap of a one-note custom scale)
	static constexpr float kMinRatio = 0.7071f;
	static constexpr float kMaxRatio = 1.4143f;

	struct Margins {
		int t_max, fade_min, d_min, d_max, unvoiced_jump, max_latency;
	};
	// Margins for a sample rate and lowest F0 (also used to show the latency before it applies)
	static Margins margins(double sample_rate, double f0_min_hz);

	void prepare(double sample_rate, double f0_min_hz);
	void reset();

	// 1) store the next input sample
	void write(float in);
	// 2) produce the next output sample. period: current pitch period in samples, 0 when unvoiced.
	float read_next(float ratio, float period);

	// Input history shared with the pitch detector
	const float *ring() const { return ring_.data(); }
	long long pos() const { return n_; } // index of the last written sample

	// Distance of the read pointer behind the input right now, in samples
	int delay() const { return static_cast<int>(static_cast<double>(n_) - r_); }
	int min_margin() const { return d_min_; }
	int max_margin() const { return d_max_; }
	int max_latency() const { return max_latency_; }
	int center_delay() const { return (d_min_ + d_max_) / 2; }

	// Input sample `delay` samples ago (zeros before the start)
	float tap(int delay) const { return ring_[static_cast<std::size_t>((n_ - delay) & kMask)]; }

	int jumps() const { return jumps_; } // splices made since reset (tests)

private:
	float read(double pos) const;
	void start_jump(int dir, double d, float period);
	int best_jump(int dir, int lo, int hi) const;

	double sample_rate_ = 48000.0;
	int t_max_ = 686;    // longest period (samples)
	int fade_min_ = 240; // 5 ms
	int d_min_ = 312;    // smallest distance before jumping back
	int d_max_ = 1070;   // largest distance before jumping forward
	int unvoiced_jump_ = 480;
	int max_latency_ = 1300;

	std::array<float, kRing> ring_{};
	long long n_ = -1;
	double r_ = 0.0; // read position of the main stream

	bool fading_ = false;
	double r_old_ = 0.0; // the stream being faded out
	int fade_pos_ = 0, fade_len_ = 1;
	int jumps_ = 0;
};

} // namespace spp
