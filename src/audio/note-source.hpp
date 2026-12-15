#pragma once

#include <atomic>
#include <cstdint>

namespace spp {

// Pitch classes as a 12-bit mask: bit k = pitch class k (C = 0, C# = 1 ... B = 11)
using NoteMask = uint16_t;
inline constexpr NoteMask kAllNotes = 0x0FFF;

enum class Scale : int {
	Major,
	NaturalMinor,
	HarmonicMinor,
	PentatonicMajor,
	PentatonicMinor,
	Chromatic,
	Custom,
};
inline constexpr int kScaleCount = 7;

// Mask of a scale built on `key` (0 = C). Custom ignores the key: `custom` already holds absolute notes.
inline NoteMask scale_mask(int key, Scale scale, NoteMask custom)
{
	NoteMask intervals = 0;
	switch (scale) {
	case Scale::Major:
		intervals = 0b101010110101; // 0 2 4 5 7 9 11
		break;
	case Scale::NaturalMinor:
		intervals = 0b010110101101; // 0 2 3 5 7 8 10
		break;
	case Scale::HarmonicMinor:
		intervals = 0b100110101101; // 0 2 3 5 7 8 11
		break;
	case Scale::PentatonicMajor:
		intervals = 0b001010010101; // 0 2 4 7 9
		break;
	case Scale::PentatonicMinor:
		intervals = 0b010010101001; // 0 3 5 7 10
		break;
	case Scale::Chromatic:
		return kAllNotes;
	case Scale::Custom:
		return custom & kAllNotes;
	}
	key = ((key % 12) + 12) % 12;
	const unsigned rotated = (unsigned(intervals) << key) | (unsigned(intervals) >> (12 - key));
	return NoteMask(rotated & kAllNotes);
}

// Where the allowed notes come from (spec, "Futuro"): the quantizer asks this interface, never the
// properties, so a MIDI source can plug in later without touching the engines.
class NoteSource {
public:
	virtual ~NoteSource() = default;
	// Allowed pitch classes for input sample n (absolute count since reset). 0 = do not correct.
	virtual NoteMask allowed_at(long long n) const = 0;
};

// The scale chosen in the properties, the same for the whole song (Hito 1)
class ScaleSource final : public NoteSource {
public:
	void set(NoteMask mask) { mask_.store(mask, std::memory_order_relaxed); }
	NoteMask allowed_at(long long) const override { return mask_.load(std::memory_order_relaxed); }

private:
	std::atomic<NoteMask> mask_{kAllNotes};
};

} // namespace spp
