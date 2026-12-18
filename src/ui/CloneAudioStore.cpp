// SPDX-License-Identifier: GPL-3.0-only
#include "CloneAudioStore.h"

#include "AsrModels.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>
#include <cstring>

namespace veyra::ui {
namespace {
// A clip is one line of dialogue; a file far larger is not one of ours.
constexpr qint64 maxClipFileBytes = 16 * 1024 * 1024;

// As the character list groups names: letters and digits, lower case.
QString keyOf(const QString& name) {
    QString key;
    for (const QChar c : name)
        if (c.isLetterOrNumber()) key += c.toLower();
    return key;
}

struct Entry {
    QString path, name;
    qint64 size = 0;
};

std::vector<Entry> clipsUnder(const QString& dir) {
    std::vector<Entry> out;
    QDirIterator it(dir, {QStringLiteral("*.wav")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const auto info = it.fileInfo();
        out.push_back({info.absoluteFilePath(), info.fileName(), info.size()});
    }
    return out;
}
} // namespace

CloneAudioStore::CloneAudioStore(QString root, qint64 maxBytes)
    : root_(QDir::cleanPath(QDir(root).absolutePath())), maxBytes_(std::max<qint64>(1, maxBytes)) {}

QString CloneAudioStore::folder(const QString& name) const {
    const auto key = keyOf(name);
    if (key.isEmpty()) return {};
    // Readable, and still one folder per name when two long names share their start.
    const auto hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
    return QDir(root_).filePath(key.left(32) + u'-' + QString::fromLatin1(hash));
}

bool CloneAudioStore::inside(const QString& path) const {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(root_ + u'/', Qt::CaseInsensitive);
}

QString CloneAudioStore::add(const QString& name, const std::vector<int16_t>& pcm, QStringList* evicted) {
    const auto dir = folder(name);
    if (dir.isEmpty() || pcm.empty() || !QDir().mkpath(dir)) return {};
    // The time it was kept, then a counter: the oldest sorts first, and no two are alike.
    QString path;
    do {
        path = QDir(dir).filePath(QStringLiteral("%1-%2.wav")
                                      .arg(QDateTime::currentMSecsSinceEpoch(), 13, 10, QChar(u'0'))
                                      .arg(++counter_ % 100000, 5, 10, QChar(u'0')));
    } while (QFile::exists(path));
    const auto data = wav(pcm);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) return {};
    if (bytes_ >= 0) bytes_ += data.size();
    trim(path, evicted);
    return path;
}

void CloneAudioStore::trim(const QString& keep, QStringList* evicted) {
    if (bytes() <= maxBytes_) return;
    auto all = clipsUnder(root_);
    std::ranges::sort(all, {}, &Entry::name); // oldest first
    qint64 total = 0;
    for (const auto& e : all) total += e.size;
    // Down to 90 %, so the next clips do not each go through the whole store again.
    const qint64 target = maxBytes_ / 10 * 9;
    const auto kept = QDir::cleanPath(keep);
    for (const auto& e : all) {
        if (total <= target) break;
        if (QDir::cleanPath(e.path) == kept) continue;
        if (!QFile::remove(e.path)) continue;
        total -= e.size;
        if (evicted) evicted->append(e.path);
        QDir().rmdir(QFileInfo(e.path).absolutePath()); // its character's folder, once empty
    }
    bytes_ = total;
}

std::vector<CloneAudioStore::Clip> CloneAudioStore::load(const QString& name) const {
    std::vector<Clip> out;
    const auto dir = folder(name);
    if (dir.isEmpty()) return out;
    for (const auto& info : QDir(dir).entryInfoList({QStringLiteral("*.wav")}, QDir::Files, QDir::Name)) {
        if (info.size() > maxClipFileBytes) continue;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly)) continue;
        auto pcm = readWav(file.readAll());
        if (!pcm.empty()) out.push_back({info.absoluteFilePath(), std::move(pcm)});
    }
    return out;
}

void CloneAudioStore::remove(const QString& file) {
    if (file.isEmpty() || !inside(file)) return;
    const auto size = QFileInfo(file).size();
    if (QFile::remove(file) && bytes_ >= 0) bytes_ = std::max<qint64>(0, bytes_ - size);
    QDir().rmdir(QFileInfo(file).absolutePath());
}

void CloneAudioStore::clear(const QString& name) {
    const auto dir = folder(name);
    if (dir.isEmpty() || !QFileInfo::exists(dir)) return;
    QDir(dir).removeRecursively();
    bytes_ = -1;
}

std::vector<std::pair<QString, QString>> CloneAudioStore::rename(const QString& from, const QString& to) {
    std::vector<std::pair<QString, QString>> moved;
    const auto source = folder(from), target = folder(to);
    if (source.isEmpty() || target.isEmpty() || source == target || !QFileInfo::exists(source)) return moved;
    if (!QDir().mkpath(target)) return moved;
    for (const auto& info : QDir(source).entryInfoList({QStringLiteral("*.wav")}, QDir::Files, QDir::Name)) {
        auto path = QDir(target).filePath(info.fileName());
        for (int n = 2; QFile::exists(path); ++n)
            path = QDir(target).filePath(info.completeBaseName() + QStringLiteral("-%1.wav").arg(n));
        if (QFile::rename(info.absoluteFilePath(), path)) moved.emplace_back(info.absoluteFilePath(), path);
    }
    QDir().rmdir(source);
    return moved;
}

qint64 CloneAudioStore::bytes() {
    if (bytes_ < 0) {
        bytes_ = 0;
        for (const auto& e : clipsUnder(root_)) bytes_ += e.size;
    }
    return bytes_;
}

QByteArray CloneAudioStore::wav(const std::vector<int16_t>& pcm) {
    const auto dataBytes = uint32_t(pcm.size() * sizeof(int16_t));
    QByteArray out;
    out.reserve(qsizetype(44 + dataBytes));
    const auto u32 = [&](uint32_t x) { for (int i = 0; i < 4; ++i) out.append(char((x >> (8 * i)) & 0xff)); };
    const auto u16 = [&](uint16_t x) { out.append(char(x & 0xff)); out.append(char(x >> 8)); };
    out.append("RIFF", 4); u32(36 + dataBytes); out.append("WAVE", 4);
    out.append("fmt ", 4); u32(16); u16(1); u16(1); u32(asr::sampleRate); u32(asr::sampleRate * 2); u16(2); u16(16);
    out.append("data", 4); u32(dataBytes);
    out.append(reinterpret_cast<const char*>(pcm.data()), qsizetype(dataBytes));
    return out;
}

std::vector<int16_t> CloneAudioStore::readWav(const QByteArray& data) {
    const auto* p = reinterpret_cast<const unsigned char*>(data.constData());
    const qsizetype n = data.size();
    const auto u32 = [&](qsizetype at) {
        return uint32_t(p[at]) | uint32_t(p[at + 1]) << 8 | uint32_t(p[at + 2]) << 16 | uint32_t(p[at + 3]) << 24;
    };
    const auto u16 = [&](qsizetype at) { return uint32_t(p[at]) | uint32_t(p[at + 1]) << 8; };
    if (n < 12 || std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) return {};
    bool pcm16 = false;
    for (qsizetype at = 12; at + 8 <= n;) {
        const auto size = qsizetype(u32(at + 4));
        const auto body = at + 8;
        if (body + size > n) return {};
        if (std::memcmp(p + at, "fmt ", 4) == 0) {
            pcm16 = size >= 16 && u16(body) == 1 && u16(body + 2) == 1 && u32(body + 4) == uint32_t(asr::sampleRate) &&
                    u16(body + 14) == 16;
            if (!pcm16) return {};
        } else if (std::memcmp(p + at, "data", 4) == 0) {
            if (!pcm16) return {};
            std::vector<int16_t> samples(size_t(size / 2));
            std::memcpy(samples.data(), p + body, samples.size() * sizeof(int16_t));
            return samples;
        }
        at = body + size + (size & 1);
    }
    return {};
}

}
