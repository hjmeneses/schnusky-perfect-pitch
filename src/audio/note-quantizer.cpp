#include "note-quantizer.hpp"

#include <cmath>

namespace spp {

namespace {
bool allowed(int note, NoteMask mask)
{
	return (mask >> (((note % 12) + 12) % 12)) & 1;
}
} // namespace

float hz_to_midi(float hz)
{
	return 69.0f + 12.0f * std::log2(hz / 440.0f);
}

int nearest_allowed(float m, NoteMask mask)
{
	if (!(mask & kAllNotes))
		return -1;
	const int base = static_cast<int>(std::floor(m));
	int best = -1;
	float best_dist = 1e9f;
	// Any non-empty mask has an allowed note within 6 semitones on one side or the other
	for (int n = base - 6; n <= base + 7; ++n) {
		if (!allowed(n, mask))
			continue;
		const float dist = std::fabs(m - static_cast<float>(n));
		if (dist < best_dist) { // strict: on a tie the lower note, found first, stays
			best_dist = dist;
			best = n;
		}
	}
	return best;
}

int NoteQuantizer::process(float m, NoteMask mask, float hysteresis_st)
{
	const int nearest = nearest_allowed(m, mask);
	if (nearest < 0) {
		note_ = -1;
		return -1;
	}
	if (note_ < 0 || !allowed(note_, mask)) {
		note_ = nearest;
		return note_;
	}
	if (nearest != note_) {
		const float d_new = std::fabs(m - static_cast<float>(nearest));
		const float d_held = std::fabs(m - static_cast<float>(note_));
		if (d_new + hysteresis_st < d_held)
			note_ = nearest;
	}
	return note_;
}

} // namespace spp
