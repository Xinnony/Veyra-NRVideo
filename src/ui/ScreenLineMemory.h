// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Reading game subtitles aloud: which sentences of a new reading of the
// subtitle area were not said yet.
//
// The area is read as one line. When a second subtitle joins the first one, the
// first one may move (up, down, or the second one takes its place when it goes
// away), and OCR reads the same words with small differences: every sentence
// is compared with the ones said while they were on screen, not only with the
// previous reading, so a line that moved is not said a second time.
#include "CharacterVoices.h"

#include <QString>
#include <functional>
#include <vector>

namespace veyra::ui {

class ScreenLineMemory {
public:
    struct Piece {
        QString speaker;   // the character's name, empty when the line has none
        QString text;      // what is new in the part
        QString line;      // all of the part's text (gender clues)
        bool fresh = false;    // starts where the character's line starts
        // A line said before is still on screen: two characters speak at the same time.
        bool together = false;
    };
    struct Result {
        std::vector<Piece> pieces;
        // Nothing of what was said before is on screen any more.
        bool newLine = true;
    };
    // True for the letters of a known character's name ("jason"): a name read
    // alone, before its line, is not said.
    using IsName = std::function<bool(const QString& letters)>;

    // One reading of the subtitle area, split by speaker, at nowMs.
    Result read(const std::vector<CharacterVoices::SpokenPart>& parts, qint64 nowMs, const IsName& isName = {});
    // Nothing on screen now.
    void gone(qint64 nowMs);
    void clear() { said_.clear(); }

    // Letters and digits only, lower case ("Bouge !" -> "bouge").
    static QString letters(const QString& text);
    // The same sentence read twice by OCR (at least 85 % alike).
    static bool similar(const QString& a, const QString& b);
    // A sentence said again this long after it left the screen is said again.
    static constexpr qint64 forgetMs = 4000;

private:
    struct Said {
        QString letters;
        QString speaker;    // letters of the name, empty when the line had none
        qint64 goneAt = -1; // < 0: still on screen
    };
    std::vector<Said> said_;
};

} // namespace veyra::ui
