#include "correction-engine.hpp"

#include <algorithm>
#include <cmath>

namespace spp {

namespace {
constexpr float kOctaveGuardSt = 9.0f;
constexpr int kOctaveGuardEstimates = 3;
constexpr int kForgetPitchEstimates = 20; // ~100 ms unvoiced: the next pitch is a new phrase
constexpr float kMaxCorrectionSt = 6.0f;
constexpr float kMixSmoothing = 0.999f; // ~20 ms at 48 kHz
} // namespace

CorrectionEngine::CorrectionEngine()
{
	scale_.set(scale_mask(0, Scale::Major, kAllNotes));
}

void CorrectionEngine::prepare(double sample_rate)
{
	sample_rate_ = sample_rate;
	voicing_.prepare(sample_rate);
	configure(a_f0_min_.load(std::memory_order_relaxed), a_f0_max_.load(std::memory_order_relaxed));
	refresh();
	mix_now_ = mix_;
}

void CorrectionEngine::configure(float f0_min, float f0_max)
{
	f0_min_ = f0_min;
	f0_max_ = f0_max;
	yin_.prepare(sample_rate_, f0_min, f0_max);
	shifter_.prepare(sample_rate_, f0_min);
	t_max_ = static_cast<int>(std::ceil(sample_rate_ / f0_min));
	reset();
}

void CorrectionEngine::reset()
{
	shifter_.reset();
	yin_.reset();
	voicing_.reset();
	quantizer_.reset();
	have_target_ = false;
	target_st_ = 0.0f;
	corr_st_ = 0.0f;
	sound_ = Sound::Silence;
	have_m_ = false;
	pending_ = 0;
	unvoiced_estimates_ = 0;
	estimate_count_ = 0;
}

double CorrectionEngine::latency_ms_for(double f0_min_hz) const
{
	const double f0 = std::clamp(f0_min_hz, 50.0, 150.0);
	return 1000.0 * RetroShifter::margins(sample_rate_, f0).max_latency / sample_rate_;
}

void CorrectionEngine::set_params(const CorrectionParams &p)
{
	a_key_.store(p.key, std::memory_order_relaxed);
	a_scale_.store(static_cast<int>(p.scale), std::memory_order_relaxed);
	a_custom_.store(p.custom, std::memory_order_relaxed);
	a_retune_.store(p.retune_ms, std::memory_order_relaxed);
	a_flicker_.store(p.flicker_cents, std::memory_order_relaxed);
	a_mix_.store(p.mix, std::memory_order_relaxed);
	a_f0_min_.store(std::clamp(p.f0_min_hz, 50.0f, 150.0f), std::memory_order_relaxed);
	a_f0_max_.store(std::clamp(p.f0_max_hz, 300.0f, 1500.0f), std::memory_order_relaxed);
	a_bypass_.store(p.bypass_correction, std::memory_order_relaxed);
	a_bypass_aware_.store(p.bypass_awareness, std::memory_order_relaxed);
	// The scale source is atomic too: safe from any thread
	scale_.set(scale_mask(p.key, p.scale, static_cast<NoteMask>(p.custom)));
}

void CorrectionEngine::refresh()
{
	const float f0_min = a_f0_min_.load(std::memory_order_relaxed);
	const float f0_max = a_f0_max_.load(std::memory_order_relaxed);
	if (f0_min != f0_min_ || f0_max != f0_max_)
		configure(f0_min, f0_max); // fixed-size buffers: no allocation, only a reset

	const float retune = std::max(kMinRetuneMs, a_retune_.load(std::memory_order_relaxed));
	coef_ = static_cast<float>(std::exp(-1.0 / (sample_rate_ * retune * 0.001)));
	hysteresis_st_ = std::max(0.0f, a_flicker_.load(std::memory_order_relaxed)) * 0.01f;
	mix_ = std::clamp(a_mix_.load(std::memory_order_relaxed), 0.0f, 1.0f);
	bypass_ = a_bypass_.load(std::memory_order_relaxed);
	aware_ = !a_bypass_aware_.load(std::memory_order_relaxed);
}

void CorrectionEngine::on_estimate()
{
	Estimate e;
	const float period = yin_.period();
	if (!yin_.voiced()) {
		pending_ = 0;
		if (++unvoiced_estimates_ >= kForgetPitchEstimates)
			have_m_ = false;
		e.center = shifter_.pos() - t_max_;
	} else {
		unvoiced_estimates_ = 0;
		// YIN's span for lag T runs from 2 longest periods back to T after that: its middle is
		// 1.5 longest periods minus half of T behind the newest sample
		e.center = shifter_.pos() - static_cast<long long>(1.5f * static_cast<float>(t_max_) - 0.5f * period);
		const float m = hz_to_midi(yin_.f0_hz());
		if (have_m_ && std::fabs(m - last_m_) > kOctaveGuardSt && ++pending_ < kOctaveGuardEstimates) {
			e.m = last_m_; // keep the previous pitch until the jump proves real
		} else {
			pending_ = 0;
			last_m_ = m;
			have_m_ = true;
			e.m = m;
		}
		e.voiced = true;
	}
	estimates_[static_cast<size_t>(estimate_count_ % kEstimates)] = e;
	++estimate_count_;
}

bool CorrectionEngine::pitch_at(double t, float &m) const
{
	if (estimate_count_ == 0)
		return false;
	// Newest estimate whose middle is at or before t (estimates arrive every ~5 ms: a few steps back)
	const long long newest = estimate_count_ - 1;
	const long long oldest = std::max(0LL, estimate_count_ - kEstimates);
	long long i = newest;
	while (i > oldest && static_cast<double>(estimates_[static_cast<size_t>(i % kEstimates)].center) > t)
		--i;
	const Estimate &a = estimates_[static_cast<size_t>(i % kEstimates)];
	if (i == newest || static_cast<double>(a.center) > t) {
		// Past the newest middle (or before the oldest): hold the nearest one
		if (!a.voiced)
			return false;
		m = a.m;
		return true;
	}
	const Estimate &b = estimates_[static_cast<size_t>((i + 1) % kEstimates)];
	if (!a.voiced && !b.voiced)
		return false;
	if (!a.voiced || !b.voiced) {
		// Voicing edge: take the voiced side only if t is in its half
		const double mid = 0.5 * static_cast<double>(a.center + b.center);
		const Estimate &v = a.voiced ? a : b;
		if ((a.voiced && t > mid) || (b.voiced && t < mid))
			return false;
		m = v.m;
		return true;
	}
	const double span = static_cast<double>(b.center - a.center);
	const float w = span > 0.0 ? static_cast<float>((t - static_cast<double>(a.center)) / span) : 1.0f;
	m = a.m + std::clamp(w, 0.0f, 1.0f) * (b.m - a.m);
	return true;
}

float CorrectionEngine::process(float in)
{
	shifter_.write(in);
	if (yin_.push(in, shifter_.ring(), RetroShifter::kMask, shifter_.pos()))
		on_estimate();
	voicing_.push(in, yin_.voiced());

	// Kind of sound and pitch of the sample the output is reading right now
	const int delay = std::clamp(shifter_.delay(), voicing_.min_delay(), voicing_.max_delay());
	sound_ = voicing_.at(delay);
	const bool correctable = !aware_ || sound_ == Sound::Vowel || sound_ == Sound::Nasal;

	float m = 0.0f;
	have_target_ = false;
	if (pitch_at(static_cast<double>(shifter_.pos() - shifter_.delay()), m)) {
		const int note = quantizer_.process(m, source_->allowed_at(shifter_.pos()), hysteresis_st_);
		if (note >= 0) {
			target_st_ = std::clamp(static_cast<float>(note) - m, -kMaxCorrectionSt, kMaxCorrectionSt);
			have_target_ = true;
		}
	}

	const float target = (!bypass_ && correctable && have_target_) ? target_st_ : 0.0f;
	corr_st_ = target + (corr_st_ - target) * coef_;
	const float ratio = std::exp2(corr_st_ / 12.0f);
	const float period = yin_.voiced() ? yin_.period() : 0.0f;
	const float wet = shifter_.read_next(ratio, period);

	mix_now_ = mix_ + (mix_now_ - mix_) * kMixSmoothing;
	if (mix_now_ >= 0.9999f)
		return wet;
	// Dry at the middle of the Retro engine's range: within half a period of the corrected stream
	const float dry = shifter_.tap(shifter_.center_delay());
	return dry + mix_now_ * (wet - dry);
}

void CorrectionEngine::process(float *buf, int frames)
{
	refresh();
	for (int i = 0; i < frames; ++i)
		buf[i] = process(buf[i]);
}

} // namespace spp
