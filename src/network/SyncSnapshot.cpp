#include "SyncSnapshot.h"

#include "SyncCrypto.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <limits>

namespace synapsys::network {

namespace {
    const QByteArray kRecordsOpen = QByteArrayLiteral(",\"r\":[");
    const QByteArray kRecordsClose = QByteArrayLiteral("]}");

    void setError(QString* error, const QString& why) {
        if (error) *error = why;
    }

    QString b64(const QByteArray& bytes) { return QString::fromLatin1(bytes.toBase64()); }

    std::optional<quint64> strictInteger(const QJsonValue& value, quint64 max) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < 0 || v > static_cast<double>(max) || v != static_cast<double>(static_cast<quint64>(v)))
            return std::nullopt;
        return static_cast<quint64>(v);
    }

    std::optional<QByteArray> strictHash(const QJsonValue& value) {
        if (!value.isString()) return std::nullopt;
        const auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() != SyncEntry::kHashBytes) return std::nullopt;
        return decoded.decoded;
    }

    bool isCompactionId(const QString& id) { return model::ids::isDeviceId(id); }

    /** @brief One record as it goes into a page: [key, ms, n, d, value]. */
    QByteArray recordBytes(const QString& key, const SyncSnapshot::Record& record) {
        const QJsonValue value = record.value.isUndefined() ? QJsonValue(QJsonValue::Null) : record.value;
        const QJsonArray a{ key, static_cast<double>(record.t.ms), static_cast<double>(record.t.n), record.t.d, value };
        return QJsonDocument(a).toJson(QJsonDocument::Compact);
    }

    /** @brief The header with its records: the header's closing brace replaced by ,"r":[...]}. */
    QByteArray renderPage(const QByteArray& header, const QList<QByteArray>& records) {
        QByteArray page = header.left(header.size() - 1);
        page += kRecordsOpen;
        for (int i = 0; i < records.size(); ++i) {
            if (i > 0) page += ',';
            page += records.at(i);
        }
        page += kRecordsClose;
        return page;
    }

    /** @brief The fold order: messages oldest first, then items by key, then edits, then deletions. */
    QStringList foldOrder(const SyncSnapshot::State& state) {
        QStringList ranks[4];
        for (auto it = state.records.constBegin(); it != state.records.constEnd(); ++it)
            ranks[SyncSnapshot::foldRank(it.key())].append(it.key());

        std::stable_sort(ranks[0].begin(), ranks[0].end(), [&state](const QString& a, const QString& b) {
            return state.records.value(a).t < state.records.value(b).t;
        });
        return ranks[0] + ranks[1] + ranks[2] + ranks[3];
    }

    /** @brief At most SyncSnapshot::kMaxRuns runs in all, the lowest of each device first. */
    QMap<QString, QList<SyncSnapshot::Run>> cappedRuns(const QMap<QString, QList<SyncSnapshot::Run>>& runs) {
        QMap<QString, QList<SyncSnapshot::Run>> out;
        int left = SyncSnapshot::kMaxRuns;
        for (auto it = runs.constBegin(); it != runs.constEnd() && left > 0; ++it) {
            if (it->isEmpty()) continue;
            const QList<SyncSnapshot::Run> taken = it->mid(0, left);
            left -= static_cast<int>(taken.size());
            out.insert(it.key(), taken);
        }
        return out;
    }
}

// --- Writer -----------------------------------------------------------------------

SyncSnapshot::Writer::Writer(const State& head) {
    head_.heads = head.heads;
    head_.runs = cappedRuns(head.runs);
    head_.fromSeq = head.fromSeq;
    head_.uptoSeq = head.uptoSeq;
    head_.compactionId = head.compactionId;

    if (!isCompactionId(head_.compactionId)) {
        error_ = QStringLiteral("malformed compaction id");
        return;
    }
    if (head_.heads.size() > kMaxHeads) {
        error_ = QStringLiteral("too many heads");
        return;
    }
    for (auto it = head_.heads.constBegin(); it != head_.heads.constEnd(); ++it) {
        if (!model::ids::isDeviceId(it.key()) || it->c < 1 || it->hash.size() != SyncEntry::kHashBytes) {
            error_ = QStringLiteral("malformed head");
            return;
        }
    }
    for (auto it = head_.runs.constBegin(); it != head_.runs.constEnd(); ++it) {
        if (!model::ids::isDeviceId(it.key())) {
            error_ = QStringLiteral("malformed run");
            return;
        }
    }

    // Room for records per page, with the widest index and count a header could hold.
    const qint64 frame = kRecordsOpen.size() + kRecordsClose.size() - 1;   // less the header's own brace
    firstHeader_ = header(0, false);
    firstRoom_ = SyncCrypto::kMaxPlainBytes - header(0, true).size() - frame - 16;
    otherRoom_ = SyncCrypto::kMaxPlainBytes - header(kMaxPages, true).size() - frame - 16;
    if (firstRoom_ <= 0) error_ = QStringLiteral("page 0 too large");
}

QByteArray SyncSnapshot::Writer::header(int index, bool last) const {
    QJsonObject h;
    h["v"] = kVersion;
    h["c"] = head_.compactionId;
    h["i"] = index;
    if (last) h["n"] = std::max(index + 1, kMaxPages);
    if (index == 0) {
        QJsonObject heads;
        const auto deviceOf = [&heads](const QString& device) { return heads.value(device).toObject(); };
        for (auto it = head_.heads.constBegin(); it != head_.heads.constEnd(); ++it)
            heads[it.key()] = QJsonObject{ { "c", static_cast<double>(it->c) }, { "h", b64(it->hash) } };
        for (auto it = head_.runs.constBegin(); it != head_.runs.constEnd(); ++it) {
            QJsonObject d = deviceOf(it.key());
            if (d.isEmpty()) d = QJsonObject{ { "c", 0 }, { "h", QString() } };
            QJsonArray runs;
            for (const Run& run : *it)
                runs.append(QJsonArray{ static_cast<double>(run.from), static_cast<double>(run.to), b64(run.firstPrev),
                                        b64(run.lastHash) });
            d["r"] = runs;
            heads[it.key()] = d;
        }
        h["h"] = heads;
        h["f"] = static_cast<double>(head_.fromSeq);
        h["u"] = static_cast<double>(head_.uptoSeq);
    }
    return QJsonDocument(h).toJson(QJsonDocument::Compact);
}

void SyncSnapshot::Writer::closePage(bool last) {
    QByteArray h = made_ == 0 && !last ? firstHeader_ : header(made_, false);
    if (last) {
        // The count goes in now that it is known.
        QJsonObject obj = QJsonDocument::fromJson(h).object();
        obj["n"] = made_ + 1;
        h = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    }
    ready_.append(renderPage(h, current_));
    current_.clear();
    used_ = 0;
    ++made_;
}

bool SyncSnapshot::Writer::add(const QString& key, const Record& record) {
    if (failed() || finished_) return false;
    if (!SyncKeys::isValid(key) || !record.t.isValid()) {
        error_ = QStringLiteral("malformed record %1").arg(key);
        return false;
    }

    const QByteArray bytes = recordBytes(key, record);
    const qint64 room = made_ == 0 ? firstRoom_ : otherRoom_;
    const qint64 need = bytes.size() + (current_.isEmpty() ? 0 : 1);
    if (used_ + need > room) {
        if (bytes.size() > otherRoom_) {
            error_ = QStringLiteral("record %1 does not fit a page").arg(key);
            return false;
        }
        closePage(false);
        if (made_ >= kMaxPages) {
            error_ = QStringLiteral("too many pages");
            return false;
        }
    }
    used_ += bytes.size() + (current_.isEmpty() ? 0 : 1);
    current_.append(bytes);
    return true;
}

QList<QByteArray> SyncSnapshot::Writer::takePages() {
    return std::exchange(ready_, {});
}

bool SyncSnapshot::Writer::finish() {
    if (failed() || finished_) return false;
    closePage(true);
    finished_ = true;
    return true;
}

qint64 SyncSnapshot::Writer::readyBytes() const {
    qint64 total = 0;
    for (const QByteArray& page : ready_) total += page.size();
    return total;
}

// --- Fold and unfold ----------------------------------------------------------------

bool SyncSnapshot::put(State& state, const QString& key, const Record& record) {
    if (!SyncKeys::isValid(key) || !record.t.isValid()) return false;

    const auto it = state.records.constFind(key);
    if (it != state.records.constEnd() && !SyncEntry::wins(record.t, it->t)) return false;
    state.records.insert(key, record);
    return true;
}

int SyncSnapshot::foldRank(const QString& key) {
    const std::optional<SyncKeys::Family> family = SyncKeys::family(key);
    if (family == SyncKeys::Family::Msg) return 0;
    if (family == SyncKeys::Family::Edit) return 2;
    if (family == SyncKeys::Family::Del) return 3;
    return 1;
}

std::optional<QList<QByteArray>> SyncSnapshot::fold(const State& state, QString* error) {
    State head = state;
    if (head.compactionId.isEmpty()) head.compactionId = QString(32, QLatin1Char('0'));

    Writer writer(head);
    QList<QByteArray> out;
    for (const QString& key : foldOrder(state)) {
        if (!writer.add(key, state.records[key])) break;
        out += writer.takePages();
    }
    if (!writer.finish()) {
        setError(error, writer.error());
        return std::nullopt;
    }
    out += writer.takePages();
    return out;
}

std::optional<SyncSnapshot::Page> SyncSnapshot::readPage(const QByteArray& bytes, QString* error) {
    if (bytes.size() > SyncCrypto::kMaxPlainBytes) {
        setError(error, QStringLiteral("page too large"));
        return std::nullopt;
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        setError(error, QStringLiteral("page is not JSON"));
        return std::nullopt;
    }
    const QJsonObject obj = doc.object();

    // Version, id and index; the count only on the last page.
    Page page;
    const std::optional<quint64> index = strictInteger(obj.value("i"), kMaxPages - 1);
    page.compactionId = obj.value("c").toString();
    if (obj.value("v").toInt(-1) != kVersion || !index || !isCompactionId(page.compactionId) || !obj.value("r").isArray()) {
        setError(error, QStringLiteral("malformed page"));
        return std::nullopt;
    }
    page.index = static_cast<int>(*index);
    if (obj.contains("n")) {
        const std::optional<quint64> n = strictInteger(obj.value("n"), kMaxPages);
        if (!n || *n != *index + 1) {
            setError(error, QStringLiteral("malformed count"));
            return std::nullopt;
        }
        page.count = static_cast<int>(*n);
    }

    // Page 0: the heads, the runs past holes, and the folded range.
    if (page.index == 0) {
        const std::optional<quint64> from = strictInteger(obj.value("f"), SyncEntry::kMaxCounter);
        const std::optional<quint64> upto = strictInteger(obj.value("u"), SyncEntry::kMaxCounter);
        const QJsonObject heads = obj.value("h").toObject();
        if (!from || !upto || *from > *upto || !obj.value("h").isObject() || heads.size() > kMaxHeads) {
            setError(error, QStringLiteral("malformed first page"));
            return std::nullopt;
        }
        page.fromSeq = *from;
        page.uptoSeq = *upto;

        int runsLeft = kMaxRuns;
        for (auto it = heads.begin(); it != heads.end(); ++it) {
            const QJsonObject d = it.value().toObject();
            const std::optional<quint64> c = strictInteger(d.value("c"), SyncEntry::kMaxCounter);
            if (!model::ids::isDeviceId(it.key()) || !c) {
                setError(error, QStringLiteral("malformed head"));
                return std::nullopt;
            }
            if (*c > 0) {
                const std::optional<QByteArray> hash = strictHash(d.value("h"));
                if (!hash) {
                    setError(error, QStringLiteral("malformed head"));
                    return std::nullopt;
                }
                page.heads.insert(it.key(), { *c, *hash });
            } else if (!d.value("r").isArray()) {
                setError(error, QStringLiteral("a device with neither head nor runs"));
                return std::nullopt;
            }

            // Runs: sorted, disjoint, all past the head.
            quint64 floor = *c + 1;
            QList<Run> runs;
            for (const QJsonValue& rv : d.value("r").toArray()) {
                const QJsonArray r = rv.toArray();
                const std::optional<quint64> a = r.size() == 4 ? strictInteger(r.at(0), SyncEntry::kMaxCounter) : std::nullopt;
                const std::optional<quint64> b = r.size() == 4 ? strictInteger(r.at(1), SyncEntry::kMaxCounter) : std::nullopt;
                const std::optional<QByteArray> fp = r.size() == 4 ? strictHash(r.at(2)) : std::nullopt;
                const std::optional<QByteArray> lh = r.size() == 4 ? strictHash(r.at(3)) : std::nullopt;
                if (!a || !b || !fp || !lh || *a > *b || *a <= floor || --runsLeft < 0) {
                    setError(error, QStringLiteral("malformed run"));
                    return std::nullopt;
                }
                runs.append(Run{ *a, *b, *fp, *lh });
                floor = *b + 1;
            }
            if (!runs.isEmpty()) page.runs.insert(it.key(), runs);
        }
    }

    // The records, in page order.
    const QJsonArray records = obj.value("r").toArray();
    page.records.reserve(records.size());
    for (const QJsonValue& rv : records) {
        const QJsonArray r = rv.toArray();
        if (!rv.isArray() || r.size() != 5 || !r.at(0).isString() || !r.at(3).isString()) {
            setError(error, QStringLiteral("malformed record"));
            return std::nullopt;
        }
        const std::optional<quint64> ms = strictInteger(r.at(1), SyncEntry::kMaxCounter);
        const std::optional<quint64> cn = strictInteger(r.at(2), std::numeric_limits<quint32>::max());
        Record record;
        record.t.ms = ms ? static_cast<qint64>(*ms) : -1;
        record.t.n = cn ? static_cast<quint32>(*cn) : 0;
        record.t.d = r.at(3).toString();
        record.value = r.at(4);
        const QString key = r.at(0).toString();
        if (!ms || !cn || !record.t.isValid() || !SyncKeys::isValid(key)) {
            setError(error, QStringLiteral("malformed record"));
            return std::nullopt;
        }
        page.records.append({ key, record });
    }
    return page;
}

std::optional<SyncSnapshot::State> SyncSnapshot::unfold(const QList<QByteArray>& pages, QString* error) {
    if (pages.isEmpty() || pages.size() > kMaxPages) {
        setError(error, QStringLiteral("no pages or too many"));
        return std::nullopt;
    }

    State state;
    QSet<int> seen;
    int count = 0;
    for (const QByteArray& bytes : pages) {
        const std::optional<Page> page = readPage(bytes, error);
        if (!page) return std::nullopt;

        // One compaction, each index once, one last page.
        if ((!state.compactionId.isEmpty() && page->compactionId != state.compactionId) || seen.contains(page->index)
            || (page->count > 0 && count > 0)) {
            setError(error, QStringLiteral("pages disagree"));
            return std::nullopt;
        }
        state.compactionId = page->compactionId;
        seen.insert(page->index);
        if (page->count > 0) count = page->count;

        if (page->index == 0) {
            state.heads = page->heads;
            state.runs = page->runs;
            state.fromSeq = page->fromSeq;
            state.uptoSeq = page->uptoSeq;
        }

        // One key on two pages settles by its clock.
        for (const auto& [key, record] : page->records) put(state, key, record);
    }

    if (count == 0 || seen.size() != count) {
        setError(error, QStringLiteral("a page is missing"));
        return std::nullopt;
    }
    for (int i = 0; i < count; ++i) {
        if (!seen.contains(i)) {
            setError(error, QStringLiteral("a page is missing"));
            return std::nullopt;
        }
    }
    return state;
}

qint64 SyncSnapshot::sealedBytes(const QList<QByteArray>& pages) {
    qint64 total = 0;
    for (const QByteArray& page : pages) total += SyncCrypto::sealedSize(page.size());
    return total;
}

QString SyncSnapshot::messageKeyOf(const QString& key) {
    const std::optional<SyncKeys::MessageRef> ref = SyncKeys::messageRef(key);
    if (!ref || ref->family == SyncKeys::Family::Msg) return {};
    return SyncKeys::msg(ref->peerUserId, ref->messageId);
}

QStringList SyncSnapshot::dropDeleted(State& state) {
    QStringList dropped;
    QSet<QString> deleted;
    for (auto it = state.records.constBegin(); it != state.records.constEnd(); ++it)
        if (SyncKeys::family(it.key()) == SyncKeys::Family::Del) deleted.insert(messageKeyOf(it.key()));

    for (auto it = state.records.begin(); it != state.records.end();) {
        const std::optional<SyncKeys::Family> family = SyncKeys::family(it.key());
        const bool gone = (family == SyncKeys::Family::Msg && deleted.contains(it.key()))
                       || (family == SyncKeys::Family::Edit && deleted.contains(messageKeyOf(it.key())));
        if (!gone) {
            ++it;
            continue;
        }
        if (family == SyncKeys::Family::Msg) dropped.append(it.key());
        it = state.records.erase(it);
    }
    return dropped;
}

QStringList SyncSnapshot::dropOldestMessages(State& state, qint64 budgetBytes) {
    // Whole messages: msg and edit of one conversation and id (a deletion stays).
    struct Group {
        Hlc age;
        bool hasMsg = false;
        QStringList keys;
        qint64 bytes = 0;
    };
    QMap<QString, Group> byId;
    for (auto it = state.records.constBegin(); it != state.records.constEnd(); ++it) {
        const std::optional<SyncKeys::MessageRef> ref = SyncKeys::messageRef(it.key());
        if (!ref || ref->family == SyncKeys::Family::Del) continue;

        Group& g = byId[ref->peerUserId + QLatin1Char('\n') + ref->messageId];
        const bool isMsg = ref->family == SyncKeys::Family::Msg;
        if (g.keys.isEmpty() || (isMsg && !g.hasMsg) || (!g.hasMsg && it->t < g.age)) g.age = it->t;
        g.hasMsg = g.hasMsg || isMsg;
        g.keys.append(it.key());
        g.bytes += recordBytes(it.key(), it.value()).size() + 1;
    }

    QList<Group> groups = byId.values();
    std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.age < b.age; });

    // Fold, measure, drop about the excess, again until it fits or only items are left.
    QStringList dropped;
    int next = 0;
    while (true) {
        const std::optional<QList<QByteArray>> pages = fold(state);
        if (!pages) return dropped;
        const qint64 excess = sealedBytes(*pages) - budgetBytes;
        if (excess <= 0 || next >= groups.size()) return dropped;

        qint64 freed = 0;
        while (next < groups.size() && (freed < excess || freed == 0)) {
            const Group& g = groups.at(next++);
            for (const QString& key : g.keys) {
                state.records.remove(key);
                dropped.append(key);
            }
            freed += g.bytes;
        }
    }
}

} // namespace synapsys::network
