#include <cmath>

#include "vod_progress.h"

namespace {
    // Local Media: a file's position is kept under its resume id (localmedia::resumeId, the console's local section
    // of the store); typed addresses and .strm links have none and are never remembered
    bool remembered(const screens::VodItem &it) {
        return !it.localMedia || LibraryStore::isLocalId(it.id);
    }
}

double VodProgress::begin(const screens::VodItem &item, bool resumeWanted, double now) {
    current = item;
    knownDuration = item.durationHint > 0 ? item.durationHint : 0;
    hadFrame = false;
    completed = false;
    pendingTarget = -1;
    settleTarget = -1;
    lastMemory = now;
    lastDisk = now;
    start = 0;
    if (!remembered(item)) {
        lastPosition = 0;
        return 0;   // a typed address or a .strm link: nothing is remembered or resumed
    }
    const HistoryEntry *p = store.progressOf(item.type, item.id);
    if (resumeWanted && p != nullptr && progress::inProgress(*p)) {
        start = p->position;   // exactly where playback stopped
        if (knownDuration <= 0 && p->duration > 0) {
            knownDuration = p->duration;
        }
    }
    lastPosition = start;
    return start;
}

void VodProgress::observe(double position, double duration, bool started, double now) {
    if (duration > 0) {
        knownDuration = duration;
    }
    if (!started) {
        return;
    }
    hadFrame = true;
    if (pendingTarget >= 0 || position < 0 || (position <= 0 && lastPosition > 1)) {
        return;   // seeking, unknown, or the not yet polled 0 right after a resumed start
    }
    if (settleTarget >= 0) {
        // mpv may report the old position until the seek is done
        if (std::fabs(position - settleTarget) > 2.5 && now < settleUntil) {
            return;
        }
        settleTarget = -1;
    }
    lastPosition = position;
}

void VodProgress::seekPending(double target) {
    pendingTarget = target < 0 ? 0 : target;
}

void VodProgress::seekCommitted(double target, double now) {
    pendingTarget = -1;
    settleTarget = target < 0 ? 0 : target;
    settleUntil = now + SEEK_SETTLE;
    lastPosition = settleTarget;
}

VodProgress::Due VodProgress::due(double now) const {
    if (!hadFrame || !remembered(current)) {
        return Due::None;
    }
    if (now - lastDisk >= DISK_EVERY) {
        return Due::Disk;
    }
    return now - lastMemory >= MEMORY_EVERY ? Due::Memory : Due::None;
}

double VodProgress::position() const {
    return pendingTarget >= 0 ? pendingTarget : lastPosition;
}

bool VodProgress::record(double now, double finalPosition, bool atEnd) {
    // The disk timer restarts only with a record the caller writes to disk (Disk was due, or a final one). While a film
    // plays, Disk comes due every DISK_EVERY s and writes only small files in the background
    // (App::saveLibraryInBackground(true)): a Local Media film's local-resume.json (FIX1), a source's movie or episode
    // its playing.json (next cycle §6.3; 1.0.0 wrote nothing until stop / pause / end / exit, because serializing
    // history.json runs on the main thread: ~150 ms on the console, drops in 4K, build/v7-sync-eng/fix1/RESULTS.md).
    // history.json itself is still written at stop, pause, end and exit.
    const bool toDisk = now - lastDisk >= DISK_EVERY || finalPosition >= 0 || atEnd;
    lastMemory = now;
    if (toDisk) {
        lastDisk = now;
    }
    if (!remembered(current)) {
        return false;   // never in the progress store, history or Continue Watching
    }
    double pos;
    if (atEnd) {
        pos = knownDuration > 0 ? knownDuration : lastPosition;
    } else if (pendingTarget >= 0) {
        pos = pendingTarget;                 // the user asked for this position
    } else if (finalPosition >= 0 && hadFrame
               && (settleTarget < 0 || std::fabs(finalPosition - settleTarget) <= 2.5 || now >= settleUntil)) {
        pos = finalPosition;                 // queried from the player right now
    } else {
        pos = lastPosition;
    }
    if (!atEnd && pos < 1) {
        return false;   // never got going: keep whatever was saved before
    }
    if (finalPosition >= 0 && hadFrame) {
        lastPosition = pos;
    }
    const screens::VodItem &it = current;
    bool episode = it.type == iptv::ContentType::Series;
    HistoryEntry h;
    h.type = episode ? iptv::ContentType::Series : iptv::ContentType::Movie;
    h.id = it.id;
    h.name = it.title;   // an untitled episode stays "" (the UI shows "Episode N" in its language)
    h.icon = it.image;
    h.extension = it.extension;
    h.seriesId = it.seriesId;
    h.seriesName = it.seriesName;
    h.season = it.season;
    h.episode = it.episode;
    h.position = pos;
    h.duration = knownDuration;
    h.watched = atEnd || completed || progress::isWatched(pos, knownDuration, h.type);
    h.watchedAt = wallClock ? wallClock() : 0;
    store.updateProgress(h);
    return true;
}
