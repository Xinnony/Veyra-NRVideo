// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The audio kept for cloning a character's voice, on disk so that closing
// Veyra loses none of it: one folder per named character under root, one
// 16 kHz mono 16-bit WAV per clip, named after the time it was kept (oldest
// sort first). The whole store stays under maxBytes: past it, the oldest clips
// go first, whoever they belong to.
#include <QString>
#include <QStringList>
#include <cstdint>
#include <utility>
#include <vector>

namespace veyra::ui {

class CloneAudioStore {
public:
    struct Clip {
        QString file;
        std::vector<int16_t> pcm;
    };
    CloneAudioStore(QString root, qint64 maxBytes);

    const QString& root() const { return root_; }
    qint64 maxBytes() const { return maxBytes_; }
    // The character's folder ("" for a name without letters or digits). "JASON",
    // "Jason" and "Jason." share one.
    QString folder(const QString& name) const;
    // Writes a clip of this character and returns its file ("" when it could not
    // be written). evicted: the files removed to keep the store under maxBytes.
    QString add(const QString& name, const std::vector<int16_t>& pcm, QStringList* evicted = nullptr);
    // The character's clips, oldest first; files that are not such a clip are skipped.
    std::vector<Clip> load(const QString& name) const;
    void remove(const QString& file);
    // Removes every clip of this character.
    void clear(const QString& name);
    // Moves the character's clips to another name, next to that name's own.
    // Returns each moved file with its new path.
    std::vector<std::pair<QString, QString>> rename(const QString& from, const QString& to);
    // Size of every clip in the store (bytes).
    qint64 bytes();

    static QByteArray wav(const std::vector<int16_t>& pcm);
    // The samples of a 16 kHz mono 16-bit PCM WAV; empty for anything else.
    static std::vector<int16_t> readWav(const QByteArray& data);

private:
    bool inside(const QString& path) const;
    void trim(const QString& keep, QStringList* evicted);
    QString root_;
    qint64 maxBytes_;
    qint64 bytes_ = -1; // total of the clips, -1 until counted
    int counter_ = 0;
};

}
