// SPDX-License-Identifier: GPL-3.0-only
#include "ScreenLineMemory.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace veyra::ui {
namespace {

struct Sentence {
    QString text, letters;
};

// "Bouge ! On y va." -> "Bouge !", "On y va.". A piece of under three letters
// ("M." of "M. Dupont", "Oh !") stays with the next one.
std::vector<Sentence> sentences(const QString& text) {
    static const QString ends = QStringLiteral(".!?") + QChar(0x2026) + QChar(0x3002) + QChar(0xFF01) + QChar(0xFF1F);
    static const QString closing = QStringLiteral("\"')") + QChar(0x201D) + QChar(0x00BB) + QChar(0x2019);
    std::vector<Sentence> out;
    qsizetype from = 0;
    const auto add = [&](qsizetype to) {
        const auto piece = text.mid(from, to - from).trimmed();
        from = to;
        if (piece.isEmpty()) return;
        const auto letters = ScreenLineMemory::letters(piece);
        if (!out.empty() && (letters.isEmpty() || out.back().letters.size() < 3)) {
            out.back().text += u' ' + piece;
            out.back().letters += letters;
        } else if (!letters.isEmpty()) {
            out.push_back({piece, letters});
        }
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (!ends.contains(text[i])) continue;
        qsizetype end = i + 1;
        while (end < text.size() && (ends.contains(text[end]) || closing.contains(text[end]))) ++end;
        if (end < text.size() && !text[end].isSpace()) continue; // "12.30", "a.b"
        add(end);
        i = end;
    }
    add(text.size());
    return out;
}

// What follows the first n letters of text, from its next letter on.
QString afterLetters(const QString& text, qsizetype n) {
    qsizetype at = 0;
    for (qsizetype seen = 0; at < text.size() && seen < n; ++at)
        if (text[at].isLetterOrNumber()) ++seen;
    while (at < text.size() && !text[at].isLetterOrNumber()) ++at;
    return text.mid(at).trimmed();
}

qsizetype editDistance(const QString& a, const QString& b) {
    std::vector<qsizetype> row(size_t(b.size()) + 1);
    for (qsizetype j = 0; j <= b.size(); ++j) row[size_t(j)] = j;
    for (qsizetype i = 1; i <= a.size(); ++i) {
        qsizetype diagonal = row[0];
        row[0] = i;
        for (qsizetype j = 1; j <= b.size(); ++j) {
            const qsizetype above = row[size_t(j)];
            row[size_t(j)] = std::min({above + 1, row[size_t(j - 1)] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return row[size_t(b.size())];
}

} // namespace

QString ScreenLineMemory::letters(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text)
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

bool ScreenLineMemory::similar(const QString& a, const QString& b) {
    if (a == b) return true;
    const qsizetype longest = std::max(a.size(), b.size());
    // Short words differ by one letter ("oui"/"qui"): only the same letters count.
    if (longest < 6) return false;
    if (std::abs(a.size() - b.size()) * 100 > longest * 15) return false;
    return editDistance(a, b) * 100 <= longest * 15;
}

void ScreenLineMemory::gone(qint64 nowMs) {
    for (auto& said : said_)
        if (said.goneAt < 0) said.goneAt = nowMs;
}

ScreenLineMemory::Result ScreenLineMemory::read(const std::vector<CharacterVoices::SpokenPart>& parts, qint64 nowMs,
                                                const IsName& isName) {
    std::erase_if(said_, [nowMs](const Said& s) { return s.goneAt >= 0 && nowMs - s.goneAt > forgetMs; });
    const size_t known = said_.size(); // what was said before this reading
    std::vector<bool> seen(known, false);
    std::vector<bool> partHadOld(parts.size(), false);
    struct Found { size_t part; QString text; bool fresh; };
    std::vector<Found> found;
    for (size_t p = 0; p < parts.size(); ++p) {
        bool first = true;
        const auto speaker = letters(parts[p].speaker);
        for (const auto& sentence : sentences(parts[p].text)) {
            const auto& s = sentence.letters;
            // A character's name caught on its own (before its line, or the
            // colon after it missed): not something they say.
            if (isName && isName(s)) continue;
            int same = -1, grew = -1;
            for (size_t i = 0; i < said_.size(); ++i) {
                const auto& e = said_[i].letters;
                // Another character saying the same words. A line whose name
                // the reader missed this time may still be the same one.
                if (!speaker.isEmpty() && !said_[i].speaker.isEmpty() && speaker != said_[i].speaker) continue;
                // The same sentence, or a part of one already said (a shorter
                // reading of a long line, two lines read as one before).
                if (similar(s, e) || (s.size() >= 6 && e.startsWith(s)) || (s.size() >= 8 && e.contains(s))) {
                    same = int(i);
                    break;
                }
                // A line typed out word by word: its start was said.
                if (grew < 0 && s.size() > e.size() && (s.startsWith(e) || similar(s.left(e.size()), e))) grew = int(i);
            }
            if (same >= 0 || grew >= 0) {
                auto& entry = said_[size_t(same >= 0 ? same : grew)];
                if (entry.speaker.isEmpty()) entry.speaker = speaker;
            }
            if (same >= 0) {
                if (size_t(same) < known) { seen[size_t(same)] = true; partHadOld[p] = true; }
                if (similar(s, said_[size_t(same)].letters) && s.size() > said_[size_t(same)].letters.size())
                    said_[size_t(same)].letters = s;
            } else if (grew >= 0) {
                const auto rest = afterLetters(sentence.text, said_[size_t(grew)].letters.size());
                if (size_t(grew) < known) { seen[size_t(grew)] = true; partHadOld[p] = true; }
                said_[size_t(grew)].letters = s;
                if (!letters(rest).isEmpty()) found.push_back({p, rest, false});
            } else {
                said_.push_back({s, speaker, -1});
                found.push_back({p, sentence.text, first});
            }
            first = false;
        }
    }
    Result result;
    result.newLine = std::ranges::none_of(partHadOld, [](bool b) { return b; });
    for (size_t i = 0; i < known; ++i) {
        if (seen[i]) said_[i].goneAt = -1;
        else if (said_[i].goneAt < 0) said_[i].goneAt = nowMs;
    }
    // Bounded: the oldest lines that left the screen go first.
    while (said_.size() > 64) {
        const auto oldest = std::ranges::min_element(said_, [](const Said& a, const Said& b) {
            return (a.goneAt < 0 ? INT64_MAX : a.goneAt) < (b.goneAt < 0 ? INT64_MAX : b.goneAt);
        });
        said_.erase(oldest);
    }
    // One piece per part: its new sentences, in order.
    size_t lastPart = parts.size();
    for (const auto& f : found) {
        const auto& part = parts[f.part];
        if (std::exchange(lastPart, f.part) == f.part && !result.pieces.empty()) {
            result.pieces.back().text += u' ' + f.text;
            continue;
        }
        Piece piece;
        piece.speaker = part.speaker;
        piece.text = f.text;
        piece.line = part.text;
        piece.fresh = f.fresh;
        for (size_t q = 0; q < parts.size(); ++q)
            if (q != f.part && partHadOld[q]) piece.together = true;
        result.pieces.push_back(std::move(piece));
    }
    return result;
}

} // namespace veyra::ui
