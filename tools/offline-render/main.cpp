// offline-render: WAV in -> WAV out through the same engine OBS runs, to iterate on the DSP and make
// A/B files without opening OBS.
//
//   offline-render in.wav out.wav [--key C|C#|D|...|B] [--scale major|minor|harmonic|pentmaj|pentmin|chromatic]
//                  [--retune ms] [--flicker cents] [--mix 0..100] [--f0-min Hz] [--f0-max Hz]
//                  [--no-aware] (correct every sound, not only vowels and nasals)
//                  [--bypass]   (no correction: only the engine's delay, to line up an A/B pair)
//
// Prints how far the voiced estimates of the input and of the output are from the nearest note of the
// scale, in cents: the correction should bring the output's median close to 0.

#include "../../src/audio/correction-engine.hpp"
#include "../../src/audio/note-quantizer.hpp"
#include "../../src/audio/pitch-detector-yin.hpp"
#include "wav.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

struct Stats {
	size_t voiced = 0;
	float median = 0.0f, p90 = 0.0f, within10 = 0.0f;
};

Stats cents_from_scale(const std::vector<float> &x, double fs, float f0_min, float f0_max, spp::NoteMask mask)
{
	spp::PitchDetectorYin yin;
	yin.prepare(fs, f0_min, f0_max);
	std::vector<float> ring(8192, 0.0f), cents;
	for (size_t i = 0; i < x.size(); ++i) {
		ring[i & 8191] = x[i];
		if (yin.push(x[i], ring.data(), 8191, static_cast<long long>(i)) && yin.voiced()) {
			const float m = spp::hz_to_midi(yin.f0_hz());
			cents.push_back(100.0f * std::fabs(m - static_cast<float>(spp::nearest_allowed(m, mask))));
		}
	}
	Stats s;
	s.voiced = cents.size();
	if (cents.empty())
		return s;
	std::sort(cents.begin(), cents.end());
	s.median = cents[cents.size() / 2];
	s.p90 = cents[cents.size() * 9 / 10];
	s.within10 = 100.0f * float(std::lower_bound(cents.begin(), cents.end(), 10.0f) - cents.begin()) /
		     float(cents.size());
	return s;
}

int parse_key(const std::string &k)
{
	static const char *names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
	for (int i = 0; i < 12; ++i)
		if (k == names[i])
			return i;
	return std::atoi(k.c_str()) % 12;
}

bool parse_scale(const std::string &s, spp::Scale &out)
{
	const struct {
		const char *id;
		spp::Scale scale;
	} table[] = {{"major", spp::Scale::Major},
		     {"minor", spp::Scale::NaturalMinor},
		     {"harmonic", spp::Scale::HarmonicMinor},
		     {"pentmaj", spp::Scale::PentatonicMajor},
		     {"pentmin", spp::Scale::PentatonicMinor},
		     {"chromatic", spp::Scale::Chromatic}};
	for (const auto &t : table)
		if (s == t.id) {
			out = t.scale;
			return true;
		}
	return false;
}

} // namespace

int main(int argc, char **argv)
{
	if (argc < 3) {
		std::fprintf(stderr,
			     "usage: offline-render in.wav out.wav [--key K] [--scale name] [--retune ms] "
			     "[--flicker cents] [--mix N] [--f0-min Hz] [--f0-max Hz] [--no-aware] [--bypass]\n");
		return 2;
	}

	spp::CorrectionParams p; // Retro 1998 defaults: Retune 0, flicker 10 cents, mix 100 %
	for (int i = 3; i < argc; ++i) {
		const std::string a = argv[i];
		auto next = [&]() -> float {
			return i + 1 < argc ? std::strtof(argv[++i], nullptr) : 0.0f;
		};
		if (a == "--key" && i + 1 < argc)
			p.key = parse_key(argv[++i]);
		else if (a == "--scale" && i + 1 < argc) {
			if (!parse_scale(argv[++i], p.scale)) {
				std::fprintf(stderr, "unknown scale %s\n", argv[i]);
				return 2;
			}
		} else if (a == "--retune")
			p.retune_ms = next();
		else if (a == "--flicker")
			p.flicker_cents = next();
		else if (a == "--mix")
			p.mix = next() / 100.0f;
		else if (a == "--f0-min")
			p.f0_min_hz = next();
		else if (a == "--f0-max")
			p.f0_max_hz = next();
		else if (a == "--no-aware")
			p.bypass_awareness = true;
		else if (a == "--bypass")
			p.bypass_correction = true;
		else {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 2;
		}
	}

	wav::Audio in;
	std::string err;
	if (!wav::read(argv[1], in, err)) {
		std::fprintf(stderr, "%s\n", err.c_str());
		return 1;
	}

	// Mono downmix, like the filter
	std::vector<float> mono(in.frames(), 0.0f);
	for (int c = 0; c < in.channels; ++c)
		for (size_t i = 0; i < mono.size(); ++i)
			mono[i] += in.data[c][i] / float(in.channels);

	spp::CorrectionEngine engine;
	engine.set_params(p);
	engine.prepare(double(in.sample_rate));

	std::vector<float> out(mono);
	const auto t0 = std::chrono::steady_clock::now();
	for (size_t i = 0; i < out.size(); i += 480)
		engine.process(out.data() + i, static_cast<int>(std::min<size_t>(480, out.size() - i)));
	const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

	wav::Audio result;
	result.sample_rate = in.sample_rate;
	result.channels = in.channels;
	result.data.assign(in.channels, out);
	if (!wav::write(argv[2], result)) {
		std::fprintf(stderr, "cannot write %s\n", argv[2]);
		return 1;
	}

	const spp::NoteMask mask = spp::scale_mask(p.key, p.scale, p.custom);
	const Stats a = cents_from_scale(mono, in.sample_rate, p.f0_min_hz, p.f0_max_hz, mask);
	const Stats b = cents_from_scale(out, in.sample_rate, p.f0_min_hz, p.f0_max_hz, mask);
	const double dur = double(mono.size()) / in.sample_rate;
	std::printf("%s: %.2f s, %d Hz, max latency %.2f ms, %d splices, %.1fx real time\n", argv[2], dur,
		    in.sample_rate, engine.latency_ms(), engine.shifter().jumps(), secs > 0 ? dur / secs : 0.0);
	std::printf("cents from the nearest scale note (voiced estimates):\n");
	std::printf("  input : median %5.1f  p90 %5.1f  within 10 c %5.1f %%  (%zu)\n", a.median, a.p90, a.within10,
		    a.voiced);
	std::printf("  output: median %5.1f  p90 %5.1f  within 10 c %5.1f %%  (%zu)\n", b.median, b.p90, b.within10,
		    b.voiced);
	return 0;
}
