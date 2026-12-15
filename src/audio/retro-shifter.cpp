#include "retro-shifter.hpp"

#include <algorithm>
#include <cmath>

namespace spp {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

RetroShifter::Margins RetroShifter::margins(double sample_rate, double f0_min_hz)
{
	Margins m{};
	m.t_max = static_cast<int>(std::ceil(sample_rate / f0_min_hz));
	m.fade_min = static_cast<int>(std::lround(sample_rate * 0.005));
	const int fade_max = std::max(m.fade_min, m.t_max);
	// While a fade runs no new jump can start, and the stream being faded out keeps moving at the ratio:
	// up to (1.414 - 1) of the fade toward the input on the way up, (1 - 0.707) away on the way down.
	m.d_min = 3 + static_cast<int>(std::ceil(0.45 * fade_max));
	m.d_max = m.d_min + static_cast<int>(std::ceil(1.1 * m.t_max)) + 2;
	m.unvoiced_jump = std::min(m.t_max, static_cast<int>(std::lround(sample_rate * 0.010)));
	m.max_latency = m.d_max + 1 + static_cast<int>(std::ceil(0.3 * fade_max));
	return m;
}

void RetroShifter::prepare(double sample_rate, double f0_min_hz)
{
	sample_rate_ = sample_rate;
	const Margins m = margins(sample_rate, f0_min_hz);
	t_max_ = m.t_max;
	fade_min_ = m.fade_min;
	d_min_ = m.d_min;
	d_max_ = m.d_max;
	unvoiced_jump_ = m.unvoiced_jump;
	max_latency_ = m.max_latency;
	reset();
}

void RetroShifter::reset()
{
	ring_.fill(0.0f);
	n_ = -1;
	// The first write moves n_ to 0, so the first read lands exactly center_delay() behind it
	r_ = static_cast<double>(n_ + 1 - center_delay());
	fading_ = false;
	fade_pos_ = 0;
	jumps_ = 0;
}

void RetroShifter::write(float in)
{
	++n_;
	ring_[static_cast<size_t>(n_ & kMask)] = in;
}

float RetroShifter::read(double pos) const
{
	// Catmull-Rom between x[i] and x[i + 1]
	const double fl = std::floor(pos);
	const long long i = static_cast<long long>(fl);
	const float t = static_cast<float>(pos - fl);
	const float a = ring_[static_cast<size_t>((i - 1) & kMask)], b = ring_[static_cast<size_t>(i & kMask)];
	const float c = ring_[static_cast<size_t>((i + 1) & kMask)], d = ring_[static_cast<size_t>((i + 2) & kMask)];
	return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}

// Jump length in [lo, hi] whose landing spot looks most like where the pointer is now: normalized
// correlation of the last period before both spots (the past is always in the ring).
int RetroShifter::best_jump(int dir, int lo, int hi) const
{
	const long long base = static_cast<long long>(std::floor(r_));
	const int len = std::clamp((lo + hi) / 2, 32, 1024);
	int best = (lo + hi) / 2;
	double best_score = -2.0;
	for (int j = lo; j <= hi; ++j) {
		const long long other = base + dir * j;
		double ab = 0.0, aa = 0.0, bb = 0.0;
		for (int k = 0; k < len; k += 2) {
			const float a = ring_[static_cast<size_t>((base - k) & kMask)];
			const float b = ring_[static_cast<size_t>((other - k) & kMask)];
			ab += double(a) * b;
			aa += double(a) * a;
			bb += double(b) * b;
		}
		const double score = ab / std::sqrt(aa * bb + 1e-12);
		if (score > best_score) {
			best_score = score;
			best = j;
		}
	}
	return best;
}

// dir = -1: back (the pointer caught up with the input, pitch going up); +1: forward (fell behind)
void RetroShifter::start_jump(int dir, double d, float period)
{
	// Landing must stay inside the margins: back adds j to the distance, forward takes it away
	const int room = dir < 0 ? static_cast<int>(std::floor(d_max_ - d)) : static_cast<int>(std::floor(d - d_min_));
	int jump;
	if (period > 0.0f) {
		const int lo = std::max(1, static_cast<int>(std::floor(0.9f * period)));
		const int hi = std::max(lo, std::min(room, static_cast<int>(std::ceil(1.1f * period))));
		jump = lo >= hi ? std::max(1, std::min(lo, room)) : best_jump(dir, lo, hi);
		fade_len_ = std::clamp(static_cast<int>(std::lround(period)), fade_min_, std::max(fade_min_, t_max_));
	} else {
		jump = std::max(1, std::min(unvoiced_jump_, room));
		fade_len_ = fade_min_;
	}
	r_old_ = r_;
	r_ += dir * jump;
	fading_ = true;
	fade_pos_ = 0;
	++jumps_;
}

float RetroShifter::read_next(float ratio, float period)
{
	ratio = std::clamp(ratio, kMinRatio, kMaxRatio);
	const double d = static_cast<double>(n_) - r_;
	if (!fading_) {
		if (d < d_min_)
			start_jump(-1, d, period);
		else if (d > d_max_)
			start_jump(+1, d, period);
	}

	float y;
	if (fading_) {
		const float w = static_cast<float>(0.5 - 0.5 * std::cos(kPi * (fade_pos_ + 0.5) / fade_len_));
		y = (1.0f - w) * read(r_old_) + w * read(r_);
		r_old_ += ratio;
		if (++fade_pos_ >= fade_len_)
			fading_ = false;
	} else {
		y = read(r_);
	}
	r_ += ratio;
	return y;
}

} // namespace spp
