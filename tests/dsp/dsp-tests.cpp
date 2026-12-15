// DSP tests for Schnusky Perfect Pitch (no OBS needed). Spec, Hito 1 exit criteria.

#include "correction-engine.hpp"
#include "note-quantizer.hpp"
#include "note-source.hpp"
#include "pitch-detector-yin.hpp"
#include "retro-shifter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using namespace spp;

namespace {

int failures = 0;

void check(bool ok, const char *what)
{
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		++failures;
}

constexpr double kFs = 48000.0;
constexpr double kPi = 3.14159265358979323846;

// Voice-like test tone: 12 harmonics with a gentle tilt, the phase following a frequency curve
std::vector<float> harmonic_tone(const std::vector<double> &freq_hz, float level = 0.3f)
{
	std::vector<float> out(freq_hz.size());
	double phase = 0.0;
	for (size_t i = 0; i < out.size(); ++i) {
		phase += 2.0 * kPi * freq_hz[i] / kFs;
		double s = 0.0;
		for (int k = 1; k <= 12; ++k)
			s += std::sin(k * phase) / (k * 0.8 + 0.2);
		out[i] = static_cast<float>(level * s / 3.0);
	}
	return out;
}

std::vector<float> run(CorrectionEngine &e, const std::vector<float> &in)
{
	std::vector<float> out(in);
	for (size_t i = 0; i < out.size(); i += 480)
		e.process(out.data() + i, static_cast<int>(std::min<size_t>(480, out.size() - i)));
	return out;
}

// F0 of every YIN estimate (Hz, 0 = unvoiced), skipping the first `skip` samples
std::vector<float> track(const std::vector<float> &x, size_t skip)
{
	PitchDetectorYin yin;
	yin.prepare(kFs, 70.0, 1000.0);
	std::vector<float> ring(8192, 0.0f);
	std::vector<float> f0;
	for (size_t i = 0; i < x.size(); ++i) {
		ring[i & 8191] = x[i];
		if (yin.push(x[i], ring.data(), 8191, static_cast<long long>(i)) && i >= skip)
			f0.push_back(yin.voiced() ? yin.f0_hz() : 0.0f);
	}
	return f0;
}

float cents_to_nearest(float hz, NoteMask mask)
{
	const float m = hz_to_midi(hz);
	return 100.0f * std::fabs(m - static_cast<float>(nearest_allowed(m, mask)));
}

float median(std::vector<float> v)
{
	if (v.empty())
		return 0.0f;
	std::sort(v.begin(), v.end());
	return v[v.size() / 2];
}

void test_scales()
{
	check(scale_mask(9, Scale::NaturalMinor, 0) == scale_mask(0, Scale::Major, 0),
	      "A minor has the notes of C major");
	check(scale_mask(0, Scale::Chromatic, 0) == kAllNotes, "chromatic = every note");
	check(scale_mask(5, Scale::Custom, 0b000000010001) == 0b000000010001, "custom ignores the key");
	check(scale_mask(7, Scale::Major, 0) == scale_mask(4, Scale::NaturalMinor, 0), "G major = E minor");
	check(((scale_mask(7, Scale::Major, 0) >> 6) & 1) && !((scale_mask(7, Scale::Major, 0) >> 5) & 1),
	      "G major has F#, not F");
	const NoteMask pm = scale_mask(0, Scale::PentatonicMajor, 0);
	int count = 0;
	for (int k = 0; k < 12; ++k)
		count += (pm >> k) & 1;
	check(count == 5, "pentatonic has 5 notes");
}

void test_quantizer()
{
	const NoteMask c_major = scale_mask(0, Scale::Major, 0);
	check(nearest_allowed(60.3f, c_major) == 60, "60.3 -> C4");
	check(nearest_allowed(60.8f, c_major) == 60, "C#4-20 in C major -> C4 (closer than D4)");
	check(nearest_allowed(61.6f, c_major) == 62, "C#4+60 in C major -> D4");
	check(nearest_allowed(61.0f, c_major) == 60, "tie goes to the lower note");
	check(nearest_allowed(61.0f, 0) == -1, "empty mask -> no note");

	NoteQuantizer q;
	q.process(60.0f, kAllNotes, 0.10f);
	check(q.process(60.55f, kAllNotes, 0.10f) == 60, "hysteresis holds C4 at +55 cents");
	check(q.process(60.65f, kAllNotes, 0.10f) == 61, "and lets go at +65 cents");
	NoteQuantizer free_q;
	free_q.process(60.0f, kAllNotes, 0.0f);
	check(free_q.process(60.51f, kAllNotes, 0.0f) == 61, "flicker 0: switches right past the midpoint");
}

CorrectionParams retro(NoteMask custom_or_scale_c_major = 0)
{
	CorrectionParams p;
	p.key = 0;
	p.scale = custom_or_scale_c_major ? Scale::Custom : Scale::Major;
	p.custom = custom_or_scale_c_major;
	p.retune_ms = 0.0f;
	p.flicker_cents = 10.0f;
	return p;
}

void test_detuned_note()
{
	// A3 + 40 cents, sustained 2 s, in C major: the output should sit on A3 (220 Hz)
	const double f = 220.0 * std::pow(2.0, 0.40 / 12.0);
	const std::vector<float> in = harmonic_tone(std::vector<double>(size_t(2.0 * kFs), f));
	CorrectionEngine e;
	e.set_params(retro());
	e.prepare(kFs);
	const std::vector<float> out = run(e, in);

	std::vector<float> f0 = track(out, size_t(0.4 * kFs));
	std::vector<float> cents;
	for (float h : f0)
		if (h > 0)
			cents.push_back(1200.0f * std::log2(h / 220.0f));
	const float med = median(cents);
	std::printf("      detuned +40 c: output median %+.2f cents from A3 (%zu estimates), %d splices\n", med,
		    cents.size(), e.shifter().jumps());
	check(!cents.empty() && std::fabs(med) < 5.0f, "A3+40c comes out within 5 cents of A3");
	check(e.shifter().jumps() > 0, "the Retro engine spliced cycles to keep up");
	check(e.sound() == Sound::Vowel || e.sound() == Sound::Nasal, "the test tone reads as a vowel");
}

// Largest sample-to-sample step relative to the signal's own, to catch clicks at the splices
float click_ratio(const std::vector<float> &x, size_t skip, float ref_step)
{
	float worst = 0.0f;
	for (size_t i = skip + 1; i < x.size(); ++i)
		worst = std::max(worst, std::fabs(x[i] - x[i - 1]));
	return worst / ref_step;
}

void test_glide_staircase()
{
	// Slow glissando 196 -> 330 Hz over 4 s (G3 -> E4), C major, Retune 0: the output must step
	const size_t n = size_t(4.0 * kFs);
	std::vector<double> freq(n);
	for (size_t i = 0; i < n; ++i)
		freq[i] = 196.0 * std::pow(330.0 / 196.0, double(i) / double(n));
	const std::vector<float> in = harmonic_tone(freq);
	CorrectionEngine e;
	e.set_params(retro());
	e.prepare(kFs);

	std::vector<float> out(in);
	int min_delay = 1 << 30, max_delay = 0;
	for (size_t i = 0; i < out.size(); ++i) {
		if (i % 480 == 0)
			e.refresh();
		out[i] = e.process(out[i]);
		if (i > size_t(0.2 * kFs)) {
			min_delay = std::min(min_delay, e.shifter().delay());
			max_delay = std::max(max_delay, e.shifter().delay());
		}
	}

	const NoteMask c_major = scale_mask(0, Scale::Major, 0);
	auto on_note = [&](const std::vector<float> &x) {
		int on = 0, voiced = 0;
		for (float h : track(x, size_t(0.3 * kFs)))
			if (h > 0) {
				++voiced;
				on += cents_to_nearest(h, c_major) < 15.0f;
			}
		return voiced ? float(on) / float(voiced) : 0.0f;
	};
	const float in_on = on_note(in), out_on = on_note(out);
	std::printf("      glide: estimates within 15 c of a scale note: input %.0f %%, output %.0f %%; %d splices\n",
		    100 * in_on, 100 * out_on, e.shifter().jumps());
	check(out_on > 0.85f, "the glide comes out as a staircase (>85 % on scale notes)");

	// Reference: the biggest step of the input itself, scaled by the largest ratio used (+/- 1 st)
	float in_step = 0.0f;
	for (size_t i = 1; i < in.size(); ++i)
		in_step = std::max(in_step, std::fabs(in[i] - in[i - 1]));
	const float clicks = click_ratio(out, size_t(0.3 * kFs), in_step * 1.06f);
	std::printf("      glide: largest step %.2f x the input's\n", clicks);
	check(clicks < 1.3f, "no clicks at the splices (largest step < 1.3x the input's)");

	const RetroShifter &s = e.shifter();
	std::printf("      glide: delay %d..%d samples (margins %d..%d, max latency %d = %.2f ms)\n", min_delay,
		    max_delay, s.min_margin(), s.max_margin(), s.max_latency(), e.latency_ms());
	check(min_delay >= 2 && max_delay <= s.max_latency(), "the read pointer stays within the latency bound");
	check(e.latency_ms() <= 30.0, "max latency <= 30 ms at 48 kHz with F0 min 70 Hz");
}

void test_moving_pitch()
{
	// Pitch wandering +-2.8 st around 150 Hz (fast, like expressive singing), chromatic scale
	const size_t n = size_t(6.0 * kFs);
	std::vector<double> freq(n);
	for (size_t i = 0; i < n; ++i) {
		const double t = double(i) / kFs;
		const double st = 2.0 * std::sin(2.0 * kPi * 0.7 * t) + 0.8 * std::sin(2.0 * kPi * 2.3 * t + 1.0);
		freq[i] = 150.0 * std::pow(2.0, st / 12.0);
	}
	const std::vector<float> in = harmonic_tone(freq);
	CorrectionParams p = retro();
	p.scale = Scale::Chromatic;
	CorrectionEngine e;
	e.set_params(p);
	e.prepare(kFs);
	const std::vector<float> out = run(e, in);
	std::vector<float> in_c, out_c;
	for (float h : track(in, size_t(0.3 * kFs)))
		if (h > 0)
			in_c.push_back(cents_to_nearest(h, kAllNotes));
	for (float h : track(out, size_t(0.3 * kFs)))
		if (h > 0)
			out_c.push_back(cents_to_nearest(h, kAllNotes));
	std::printf("      moving pitch: median cents from a note, input %.1f, output %.1f\n", median(in_c),
		    median(out_c));
	check(median(out_c) < 5.0f, "a fast-moving pitch lands on notes (median < 5 cents)");
}

void test_unvoiced_passes()
{
	// White noise is never corrected: the output is the input delayed by a constant amount
	std::mt19937 rng(7);
	std::normal_distribution<float> g(0.0f, 0.1f);
	std::vector<float> in(static_cast<size_t>(kFs));
	for (float &v : in)
		v = g(rng);
	CorrectionEngine e;
	e.set_params(retro());
	e.prepare(kFs);
	const std::vector<float> out = run(e, in);
	const int d = e.shifter().center_delay();
	double err = 0.0, ref = 0.0;
	for (size_t i = size_t(0.1 * kFs); i < in.size(); ++i) {
		err += std::pow(out[i] - in[i - d], 2.0);
		ref += std::pow(in[i - d], 2.0);
	}
	const double db = 10.0 * std::log10(err / ref + 1e-20);
	std::printf("      noise: output - delayed input = %.1f dB, %d splices\n", db, e.shifter().jumps());
	check(db < -60.0 && e.shifter().jumps() == 0, "noise passes untouched (delayed by the center margin)");
}

void test_bypass_and_mix()
{
	const double f = 220.0 * std::pow(2.0, 0.40 / 12.0);
	const std::vector<float> in = harmonic_tone(std::vector<double>(size_t(1.0 * kFs), f));
	CorrectionParams p = retro();
	p.bypass_correction = true;
	CorrectionEngine e;
	e.set_params(p);
	e.prepare(kFs);
	const std::vector<float> out = run(e, in);
	const float med = median(track(out, size_t(0.3 * kFs)));
	check(std::fabs(1200.0f * std::log2(med / float(f))) < 3.0f, "bypass keeps the pitch");

	bool finite = true;
	for (float v : out)
		finite = finite && std::isfinite(v);
	check(finite, "no NaN or inf");
}

void test_one_note_scale()
{
	// A one-note custom scale pulls everything to that note: E3 sung, only A allowed -> A (5 st up or 7 down)
	const std::vector<float> in = harmonic_tone(std::vector<double>(size_t(1.5 * kFs), 164.81));
	CorrectionEngine e;
	e.set_params(retro(NoteMask(1u << 9)));
	e.prepare(kFs);
	const std::vector<float> out = run(e, in);
	const float med = median(track(out, size_t(0.5 * kFs)));
	const float st = 12.0f * std::log2(med / 164.81f);
	std::printf("      one-note scale: E3 -> %.1f Hz (%+.2f st)\n", med, st);
	check(std::fabs(st - 5.0f) < 0.1f, "E3 with only A allowed goes up 5 st to A3");
}

} // namespace

int main()
{
	test_scales();
	test_quantizer();
	test_detuned_note();
	test_glide_staircase();
	test_moving_pitch();
	test_unvoiced_passes();
	test_bypass_and_mix();
	test_one_note_scale();
	std::printf("\n%s (%d failures)\n", failures ? "FAILED" : "all passed", failures);
	return failures ? 1 : 0;
}
