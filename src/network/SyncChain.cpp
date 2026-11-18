#include "SyncChain.h"

#include <QJsonArray>

#include <algorithm>

namespace synapsys::network {

namespace {
    using Head = SyncEntry::Head;

    /** @brief The p the entry after @p head must carry. */
    QByteArray expectedPrev(const Head& head) {
        return head.c == 0 ? QByteArray(SyncEntry::kHashBytes, 0) : head.hash;
    }

    bool isHash(const QByteArray& bytes) {
        return bytes.size() == SyncEntry::kHashBytes;
    }

    std::optional<quint64> strictCounter(const QJsonValue& value, quint64 min) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < static_cast<double>(min) || v > static_cast<double>(SyncEntry::kMaxCounter)
            || v != static_cast<double>(static_cast<quint64>(v)))
            return std::nullopt;
        return static_cast<quint64>(v);
    }

    std::optional<QByteArray> strictHash(const QJsonValue& value) {
        if (!value.isString()) return std::nullopt;
        const auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(),
                                                            QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || !isHash(decoded.decoded)) return std::nullopt;
        return decoded.decoded;
    }

    QString b64(const QByteArray& bytes) {
        return QString::fromLatin1(bytes.toBase64());
    }

    /** @brief A head as it arrives from elsewhere: c from 1 with a 32-byte hash. */
    bool isHeardHead(const Head& head) {
        return head.c >= 1 && head.c <= SyncEntry::kMaxCounter && isHash(head.hash);
    }
}

quint64 SyncChain::lastKnown(const Chain& chain) {
    return chain.runs.isEmpty() ? chain.head.c : std::max(chain.head.c, chain.runs.last().to);
}

void SyncChain::connectRuns(Chain& chain) {
    while (!chain.runs.isEmpty() && chain.runs.first().from <= chain.head.c + 1) {
        const Run run = chain.runs.takeFirst();

        // Covered already (a snapshot head past it).
        if (run.to <= chain.head.c) continue;

        // Right after the head: joins only when its first p is the head's hash.
        if (run.from == chain.head.c + 1) {
            if (run.firstPrev != expectedPrev(chain.head)) {
                chain.forked = true;   // two different entries of one counter: the run's counters stay missing
                continue;
            }
            chain.head = { run.to, run.lastHash };
            continue;
        }

        // Straddling a snapshot head: the snapshot vouches for what is below it.
        chain.head = { run.to, run.lastHash };
    }
}

void SyncChain::settleHeard(Chain& chain) {
    if (chain.heard.c == 0 || lastKnown(chain) < chain.heard.c) return;

    // Read up to what the device said: the hash there must be the one it said.
    if (chain.head.c == chain.heard.c && chain.head.hash != chain.heard.hash) chain.forked = true;
    for (const Run& run : chain.runs)
        if (run.to == chain.heard.c && run.lastHash != chain.heard.hash) chain.forked = true;
    chain.heard = {};
}

SyncChain::Result SyncChain::apply(const QString& device, quint64 counter, const QByteArray& prev,
                                   const QByteArray& hash) {
    if (!model::ids::isDeviceId(device) || counter < 1 || counter > SyncEntry::kMaxCounter || !isHash(prev)
        || !isHash(hash))
        return Result::Rejected;
    if (!chains_.contains(device) && chains_.size() >= kMaxDevices) return Result::Rejected;

    Chain& chain = chains_[device];
    if (counter <= chain.head.c) return Result::Duplicate;

    // In order: the head moves on, over any runs that now connect.
    if (counter == chain.head.c + 1) {
        if (prev != expectedPrev(chain.head)) return Result::Rejected;
        chain.head = { counter, hash };
        connectRuns(chain);
        settleHeard(chain);
        return Result::Applied;
    }

    // Past a hole: read already, or next to a run (and then it must fit it), or a run of its own.
    int left = -1;
    int right = -1;
    int insertAt = static_cast<int>(chain.runs.size());
    for (int i = 0; i < chain.runs.size(); ++i) {
        const Run& run = chain.runs.at(i);
        if (counter >= run.from && counter <= run.to) return Result::Duplicate;
        if (run.to + 1 == counter) left = i;
        if (run.from == counter + 1) right = i;
        if (run.from > counter && insertAt == chain.runs.size()) insertAt = i;
    }
    if (left >= 0 && chain.runs.at(left).lastHash != prev) return Result::Rejected;
    if (right >= 0 && chain.runs.at(right).firstPrev != hash) return Result::Rejected;

    if (left >= 0 && right >= 0) {
        chain.runs[left].to = chain.runs.at(right).to;
        chain.runs[left].lastHash = chain.runs.at(right).lastHash;
        chain.runs.removeAt(right);
    } else if (left >= 0) {
        chain.runs[left].to = counter;
        chain.runs[left].lastHash = hash;
    } else if (right >= 0) {
        chain.runs[right].from = counter;
        chain.runs[right].firstPrev = prev;
    } else if (chain.runs.size() < kMaxRuns) {
        chain.runs.insert(insertAt, Run{ counter, counter, prev, hash });
    }
    settleHeard(chain);
    return Result::Gap;
}

SyncChain::Result SyncChain::apply(const SyncEntry& entry, const QByteArray& plaintext) {
    if (!entry.isValid()) return Result::Rejected;
    return apply(entry.device, entry.counter, entry.prev, SyncEntry::hash(plaintext));
}

SyncChain::Head SyncChain::head(const QString& device) const {
    return chains_.value(device).head;
}

SyncChain::Head SyncChain::highest(const QString& device) const {
    const auto it = chains_.constFind(device);
    if (it == chains_.constEnd()) return {};

    // Runs are sorted and all past the head: the last one ends highest.
    if (!it->runs.isEmpty() && it->runs.last().to > it->head.c) return { it->runs.last().to, it->runs.last().lastHash };
    return it->head;
}

QMap<QString, SyncChain::Head> SyncChain::heads() const {
    QMap<QString, Head> out;
    for (auto it = chains_.constBegin(); it != chains_.constEnd(); ++it)
        if (it->head.c > 0) out.insert(it.key(), it->head);
    return out;
}

QList<SyncChain::Range> SyncChain::missing(const QString& device) const {
    QList<Range> out;
    const auto it = chains_.constFind(device);
    if (it == chains_.constEnd()) return out;

    // The holes between the head and the runs, then up to what the device said it has.
    quint64 next = it->head.c + 1;
    for (const Run& run : it->runs) {
        if (run.from > next) out.append({ next, run.from - 1 });
        next = run.to + 1;
    }
    if (it->heard.c >= next) out.append({ next, it->heard.c });
    return out;
}

QMap<QString, QList<SyncChain::Range>> SyncChain::gaps() const {
    QMap<QString, QList<Range>> out;
    for (auto it = chains_.constBegin(); it != chains_.constEnd(); ++it) {
        const QList<Range> m = missing(it.key());
        if (!m.isEmpty()) out.insert(it.key(), m);
    }
    return out;
}

bool SyncChain::hasGaps() const {
    for (auto it = chains_.constBegin(); it != chains_.constEnd(); ++it)
        if (!it->runs.isEmpty() || it->heard.c > it->head.c) return true;
    return false;
}

bool SyncChain::learnHead(const QString& device, const Head& heard) {
    if (!model::ids::isDeviceId(device) || !isHeardHead(heard)) return false;
    if (!chains_.contains(device) && chains_.size() >= kMaxDevices) return false;

    Chain& chain = chains_[device];

    // At the head already read: it must be the same entry.
    if (heard.c == chain.head.c) {
        if (heard.hash != chain.head.hash) chain.forked = true;
        return false;
    }

    // Beyond everything read and heard: a withheld tail until it comes.
    if (heard.c > lastKnown(chain) && heard.c > chain.heard.c) {
        chain.heard = heard;
        return true;
    }
    return false;
}

bool SyncChain::learnHeads(const QMap<QString, Head>& heard) {
    bool changed = false;
    for (auto it = heard.constBegin(); it != heard.constEnd(); ++it)
        changed = learnHead(it.key(), it.value()) || changed;
    return changed;
}

bool SyncChain::adoptSnapshotHeads(const QMap<QString, Head>& snapshotHeads) {
    bool changed = false;
    for (auto it = snapshotHeads.constBegin(); it != snapshotHeads.constEnd(); ++it) {
        if (!model::ids::isDeviceId(it.key()) || !isHeardHead(it.value())) continue;
        if (!chains_.contains(it.key()) && chains_.size() >= kMaxDevices) continue;

        Chain& chain = chains_[it.key()];
        if (it->c == chain.head.c) {
            if (it->hash != chain.head.hash) chain.forked = true;
            continue;
        }
        if (it->c < chain.head.c) continue;

        // Up to the snapshot's head; what it covers is no longer missing.
        chain.head = it.value();
        connectRuns(chain);
        settleHeard(chain);
        changed = true;
    }
    return changed;
}

bool SyncChain::adoptSnapshot(const QMap<QString, Head>& snapshotHeads, const QMap<QString, QList<Run>>& snapshotRuns) {
    bool changed = adoptSnapshotHeads(snapshotHeads);

    for (auto it = snapshotRuns.constBegin(); it != snapshotRuns.constEnd(); ++it) {
        if (!model::ids::isDeviceId(it.key())) continue;
        if (!chains_.contains(it.key()) && chains_.size() >= kMaxDevices) continue;
        Chain& chain = chains_[it.key()];

        // Each run the reader lacks, kept as read; one that overlaps what is held adds nothing new.
        for (const Run& run : it.value()) {
            if (run.from < 1 || run.from > run.to || run.to > SyncEntry::kMaxCounter || !isHash(run.firstPrev)
                || !isHash(run.lastHash) || run.to <= chain.head.c)
                continue;

            bool overlaps = false;
            int insertAt = static_cast<int>(chain.runs.size());
            for (int i = 0; i < chain.runs.size(); ++i) {
                const Run& held = chain.runs.at(i);
                if (run.from <= held.to && held.from <= run.to) overlaps = true;
                if (held.from > run.to && insertAt == chain.runs.size()) insertAt = i;
            }
            if (overlaps || chain.runs.size() >= kMaxRuns) continue;
            chain.runs.insert(insertAt, run);
            changed = true;
        }
        connectRuns(chain);
        settleHeard(chain);
    }
    return changed;
}

QList<SyncChain::Run> SyncChain::runs(const QString& device) const {
    return chains_.value(device).runs;
}

QMap<QString, SyncChain::Range> SyncChain::aheadOf(const QMap<QString, Head>& peerHeads) const {
    QMap<QString, Range> out;
    for (auto it = chains_.constBegin(); it != chains_.constEnd(); ++it) {
        const quint64 theirs = peerHeads.value(it.key()).c;
        const quint64 mine = lastKnown(it.value());
        if (mine > theirs) out.insert(it.key(), { theirs + 1, mine });
    }
    return out;
}

bool SyncChain::forked(const QString& device) const {
    return chains_.value(device).forked;
}

void SyncChain::forget(const QString& device) {
    chains_.remove(device);
}

QJsonObject SyncChain::toJson() const {
    QJsonObject devices;
    for (auto it = chains_.constBegin(); it != chains_.constEnd(); ++it) {
        const Chain& chain = it.value();
        QJsonObject d;
        d["c"] = static_cast<double>(chain.head.c);
        d["h"] = b64(chain.head.hash);
        if (!chain.runs.isEmpty()) {
            QJsonArray runs;
            for (const Run& run : chain.runs)
                runs.append(QJsonArray{ static_cast<double>(run.from), static_cast<double>(run.to),
                                        b64(run.firstPrev), b64(run.lastHash) });
            d["r"] = runs;
        }
        if (chain.heard.c > 0) d["a"] = QJsonArray{ static_cast<double>(chain.heard.c), b64(chain.heard.hash) };
        if (chain.forked) d["f"] = true;
        devices[it.key()] = d;
    }

    QJsonObject obj;
    obj["v"] = kVersion;
    obj["devices"] = devices;
    return obj;
}

std::optional<SyncChain> SyncChain::fromJson(const QJsonObject& obj) {
    if (obj.value("v").toInt(-1) != kVersion || !obj.value("devices").isObject()) return std::nullopt;
    const QJsonObject devices = obj.value("devices").toObject();
    if (devices.size() > kMaxDevices) return std::nullopt;

    SyncChain out;
    for (auto it = devices.begin(); it != devices.end(); ++it) {
        if (!model::ids::isDeviceId(it.key()) || !it.value().isObject()) return std::nullopt;
        const QJsonObject d = it.value().toObject();

        // The head: {0, ""} or {c, 32-byte hash}.
        Chain chain;
        const std::optional<quint64> c = strictCounter(d.value("c"), 0);
        if (!c) return std::nullopt;
        chain.head.c = *c;
        if (*c > 0) {
            const std::optional<QByteArray> h = strictHash(d.value("h"));
            if (!h) return std::nullopt;
            chain.head.hash = *h;
        } else if (d.value("h").toString() != QString()) {
            return std::nullopt;
        }

        // The runs: sorted, disjoint, not touching, all past head + 1.
        quint64 floor = chain.head.c + 1;
        const QJsonArray runs = d.value("r").toArray();
        if (runs.size() > kMaxRuns) return std::nullopt;
        for (const QJsonValue& rv : runs) {
            const QJsonArray r = rv.toArray();
            if (r.size() != 4) return std::nullopt;
            const std::optional<quint64> from = strictCounter(r.at(0), 1);
            const std::optional<quint64> to = strictCounter(r.at(1), 1);
            const std::optional<QByteArray> firstPrev = strictHash(r.at(2));
            const std::optional<QByteArray> lastHash = strictHash(r.at(3));
            if (!from || !to || !firstPrev || !lastHash || *from > *to || *from <= floor) return std::nullopt;
            chain.runs.append(Run{ *from, *to, *firstPrev, *lastHash });
            floor = *to + 1;
        }

        // What the device said it has, beyond everything read.
        if (d.contains("a")) {
            const QJsonArray a = d.value("a").toArray();
            if (a.size() != 2) return std::nullopt;
            const std::optional<quint64> hc = strictCounter(a.at(0), 1);
            const std::optional<QByteArray> hh = strictHash(a.at(1));
            if (!hc || !hh || *hc <= lastKnown(chain)) return std::nullopt;
            chain.heard = { *hc, *hh };
        }
        chain.forked = d.value("f").toBool(false);
        out.chains_.insert(it.key(), chain);
    }
    return out;
}

} // namespace synapsys::network
