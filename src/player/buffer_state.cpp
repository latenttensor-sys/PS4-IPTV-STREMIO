#include "buffer_state.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <mpv/client.h>

namespace bufferstate {

    namespace {

        bool real(const mpv_node &n, double &out) {
            if (n.format == MPV_FORMAT_DOUBLE && std::isfinite(n.u.double_)) {
                out = n.u.double_;
                return true;
            }
            if (n.format == MPV_FORMAT_INT64) {
                out = (double) n.u.int64;
                return true;
            }
            return false;
        }

        bool whole(const mpv_node &n, int64_t &out) {
            if (n.format == MPV_FORMAT_INT64) {
                out = n.u.int64;
                return true;
            }
            return false;
        }

        bool flag(const mpv_node &n, bool &out) {
            if (n.format == MPV_FORMAT_FLAG) {
                out = n.u.flag != 0;
                return true;
            }
            return false;
        }
    }

    bool fromNode(const mpv_node &node, CacheState &out) {
        if (node.format != MPV_FORMAT_NODE_MAP || node.u.list == nullptr) {
            return false;
        }
        CacheState s;
        s.known = true;
        const mpv_node_list &m = *node.u.list;
        for (int i = 0; i < m.num; i++) {
            const char *k = m.keys != nullptr ? m.keys[i] : nullptr;
            if (k == nullptr) {
                continue;
            }
            const mpv_node &v = m.values[i];
            if (!std::strcmp(k, "cache-end")) {
                real(v, s.cacheEnd);
            } else if (!std::strcmp(k, "reader-pts")) {
                real(v, s.readerPts);
            } else if (!std::strcmp(k, "cache-duration")) {
                real(v, s.cacheDuration);
            } else if (!std::strcmp(k, "fw-bytes")) {
                whole(v, s.fwBytes);
            } else if (!std::strcmp(k, "total-bytes")) {
                whole(v, s.totalBytes);
            } else if (!std::strcmp(k, "raw-input-rate")) {
                whole(v, s.inputRate);
            } else if (!std::strcmp(k, "underrun")) {
                flag(v, s.underrun);
            } else if (!std::strcmp(k, "idle")) {
                flag(v, s.idle);
            } else if (!std::strcmp(k, "eof")) {
                flag(v, s.eof);
            } else if (!std::strcmp(k, "eof-cached")) {
                flag(v, s.eofCached);
            } else if (!std::strcmp(k, "bof-cached")) {
                flag(v, s.bofCached);
            } else if (!std::strcmp(k, "seekable-ranges") && v.format == MPV_FORMAT_NODE_ARRAY && v.u.list != nullptr) {
                const mpv_node_list &a = *v.u.list;
                for (int j = 0; j < a.num && s.ranges.size() < 64; j++) {
                    const mpv_node &r = a.values[j];
                    if (r.format != MPV_FORMAT_NODE_MAP || r.u.list == nullptr) {
                        continue;
                    }
                    Range range;
                    bool hasStart = false, hasEnd = false;
                    for (int q = 0; q < r.u.list->num; q++) {
                        const char *rk = r.u.list->keys != nullptr ? r.u.list->keys[q] : nullptr;
                        if (rk != nullptr && !std::strcmp(rk, "start")) {
                            hasStart = real(r.u.list->values[q], range.start);
                        } else if (rk != nullptr && !std::strcmp(rk, "end")) {
                            hasEnd = real(r.u.list->values[q], range.end);
                        }
                    }
                    if (hasStart && hasEnd && range.end > range.start) {
                        s.ranges.push_back(range);
                    }
                }
            }
        }
        out = std::move(s);
        return true;
    }

    std::vector<Range> barRanges(const CacheState &s, double duration, double position, double joinSeconds) {
        std::vector<Range> out;
        if (!s.known || !(duration > 0) || !std::isfinite(duration)) {
            return out;
        }
        std::vector<Range> r;
        for (const Range &x: s.ranges) {
            Range c{std::max(0.0, x.start), std::min(duration, x.end)};
            if (std::isfinite(c.start) && std::isfinite(c.end) && c.end > c.start) {
                r.push_back(c);
            }
        }
        std::sort(r.begin(), r.end(), [](const Range &a, const Range &b) { return a.start < b.start; });
        for (const Range &x: r) {
            if (!out.empty() && x.start <= out.back().end + joinSeconds) {
                out.back().end = std::max(out.back().end, x.end);
            } else {
                out.push_back(x);
            }
        }
        // too many: keep those nearest the position (the one around it first)
        if ((int) out.size() > MAX_BAR_RANGES) {
            auto distance = [position](const Range &x) {
                return position < x.start ? x.start - position : position > x.end ? position - x.end : 0.0;
            };
            std::stable_sort(out.begin(), out.end(), [&](const Range &a, const Range &b) {
                return distance(a) < distance(b);
            });
            out.resize(MAX_BAR_RANGES);
            std::sort(out.begin(), out.end(), [](const Range &a, const Range &b) { return a.start < b.start; });
        }
        for (Range &x: out) {
            x.start /= duration;
            x.end /= duration;
        }
        return out;
    }

    double aheadOf(const CacheState &s, double position, double tolerance) {
        if (!s.known || !std::isfinite(position)) {
            return 0;
        }
        double best = 0;
        for (const Range &x: s.ranges) {
            if (position >= x.start - tolerance && position <= x.end) {
                best = std::max(best, x.end - position);
            }
        }
        return best;
    }
}
