#pragma once

#include "note-source.hpp"

namespace spp {

// Continuous MIDI note of a frequency (A4 = 440 Hz = 69)
float hz_to_midi(float hz);

// Nearest allowed note to the continuous note m; -1 when the mask is empty. Ties go to the lower note.
int nearest_allowed(float m, NoteMask mask);

// Picks the target note for each pitch estimate. Hysteresis ("flicker"): a new note wins only when it is
// closer than the held one by at least `hysteresis_st`. 0 lets the target flip freely between neighbours.
class NoteQuantizer {
public:
	void reset() { note_ = -1; }

	// Returns the target note, or -1 when the mask is empty
	int process(float m, NoteMask mask, float hysteresis_st);

	int note() const { return note_; }

private:
	int note_ = -1;
};

} // namespace spp
