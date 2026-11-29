// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Guesses whether a character is a man or a woman, to give them a matching
// voice. Three weak clues, added up over the lines a character says:
//   - the name: a common first name or a title ("Lucia", "Madame Roux",
//     "Officier Brown" stays unknown, "Policière" is a woman);
//   - French agreement in the character's own words ("je suis prête",
//     "je me suis trompé");
//   - with Veyra audio, the pitch of the line's voice.
// None of them is sure on its own; the user can always set it by hand.
#include <QString>
#include <cstddef>

namespace veyra::ui::gender {
enum Gender { Unknown = 0, Male = 1, Female = 2 };

// From a character name (subtitle tag or user-given name).
Gender ofName(const QString& name);

// French self-agreement in a line said by the character: how many times the
// line speaks of its speaker as a man and as a woman.
struct Evidence { double male = 0, female = 0; };
Evidence ofLine(const QString& line);

// Median voice pitch of a mono clip in Hz; 0 when too little of it is voiced.
double pitchHz(const float* pcm, size_t samples, int sampleRate);
// The pitch as evidence: low voices count as male, high ones as female.
Evidence ofPitch(double hz);
}
