#include "LineDiff.h"

#include <QHash>

#include <algorithm>
#include <vector>

namespace synapsys::utils::diff {

namespace {
    /** @brief How far the search for a stretch's middle goes before giving that stretch up as rewritten. */
    constexpr int kMaxEdits = 4096;

    /** @brief A stretch still to compare: lines [aLo, aHi) of the one, [bLo, bHi) of the other. */
    struct Range {
        int aLo, aHi, bLo, bHi;
    };

    class Differ {
    public:
        Differ(const std::vector<int>& a, const std::vector<int>& b) : a_(a), b_(b) {}

        /** @return One op per line, in order: 0 kept (a and b), -1 taken from a, +1 added from b. */
        std::vector<int> run() {
            // Worked as a stack, the left half always before the right, so ops come out in order.
            std::vector<Range> todo{ Range{ 0, int(a_.size()), 0, int(b_.size()) } };

            while (!todo.empty()) {
                Range r = todo.back();
                todo.pop_back();

                // What both start and end with is kept, and not searched.
                while (r.aLo < r.aHi && r.bLo < r.bHi && a_[r.aLo] == b_[r.bLo]) {
                    ops_.push_back(0);
                    ++r.aLo;
                    ++r.bLo;
                }

                int tail = 0;
                while (r.aLo < r.aHi - tail && r.bLo < r.bHi - tail && a_[r.aHi - 1 - tail] == b_[r.bHi - 1 - tail]) ++tail;

                const Range middle{ r.aLo, r.aHi - tail, r.bLo, r.bHi - tail };
                if (tail > 0) todo.push_back(Range{ middle.aHi, r.aHi, middle.bHi, r.bHi });   // all kept; comes after

                if (middle.aLo == middle.aHi || middle.bLo == middle.bHi) {
                    emitRewrite(middle);
                    continue;
                }

                // A split that leaves either half the whole stretch would never end.
                int x = 0, y = 0;
                const bool found = split(middle, &x, &y);
                const bool progress = (x > middle.aLo || y > middle.bLo) && (x < middle.aHi || y < middle.bHi);
                if (!found || !progress) {
                    emitRewrite(middle);
                    continue;
                }

                todo.push_back(Range{ x, middle.aHi, y, middle.bHi });
                todo.push_back(Range{ middle.aLo, x, middle.bLo, y });
            }

            return std::move(ops_);
        }

    private:
        /** @brief A stretch with nothing in common: all of it taken away, then all of it added. */
        void emitRewrite(const Range& r) {
            ops_.insert(ops_.end(), size_t(r.aHi - r.aLo), -1);
            ops_.insert(ops_.end(), size_t(r.bHi - r.bLo), +1);
        }

        /**
         * @brief Finds where the shortest script through @p r crosses its middle, searching from both ends.
         * @return false past kMaxEdits, or with nothing in common.
         */
        bool split(const Range& r, int* splitA, int* splitB) {
            const int n = r.aHi - r.aLo;
            const int m = r.bHi - r.bLo;
            const int maxD = std::min((n + m + 1) / 2, kMaxEdits);
            const int offset = maxD + 1;
            const int length = 2 * offset + 1;

            std::vector<int> forward(size_t(length), -1), backward(size_t(length), -1);
            forward[size_t(offset + 1)] = 0;
            backward[size_t(offset + 1)] = 0;

            const int delta = n - m;
            const bool odd = (delta % 2) != 0;
            int k1start = 0, k1end = 0, k2start = 0, k2end = 0;

            for (int d = 0; d < maxD; ++d) {
                for (int k1 = -d + k1start; k1 <= d - k1end; k1 += 2) {
                    const int i = offset + k1;
                    int x1 = (k1 == -d || (k1 != d && forward[size_t(i - 1)] < forward[size_t(i + 1)]))
                           ? forward[size_t(i + 1)] : forward[size_t(i - 1)] + 1;
                    int y1 = x1 - k1;
                    while (x1 < n && y1 < m && a_[size_t(r.aLo + x1)] == b_[size_t(r.bLo + y1)]) {
                        ++x1;
                        ++y1;
                    }
                    forward[size_t(i)] = x1;

                    if (x1 > n) {
                        k1end += 2;
                    } else if (y1 > m) {
                        k1start += 2;
                    } else if (odd) {
                        const int j = offset + delta - k1;
                        if (j >= 0 && j < length && backward[size_t(j)] != -1 && x1 >= n - backward[size_t(j)]) {
                            *splitA = r.aLo + x1;
                            *splitB = r.bLo + y1;
                            return true;
                        }
                    }
                }

                for (int k2 = -d + k2start; k2 <= d - k2end; k2 += 2) {
                    const int i = offset + k2;
                    int x2 = (k2 == -d || (k2 != d && backward[size_t(i - 1)] < backward[size_t(i + 1)]))
                           ? backward[size_t(i + 1)] : backward[size_t(i - 1)] + 1;
                    int y2 = x2 - k2;
                    while (x2 < n && y2 < m && a_[size_t(r.aLo + n - x2 - 1)] == b_[size_t(r.bLo + m - y2 - 1)]) {
                        ++x2;
                        ++y2;
                    }
                    backward[size_t(i)] = x2;

                    if (x2 > n) {
                        k2end += 2;
                    } else if (y2 > m) {
                        k2start += 2;
                    } else if (!odd) {
                        const int j = offset + delta - k2;
                        if (j >= 0 && j < length && forward[size_t(j)] != -1) {
                            const int x1 = forward[size_t(j)];
                            const int y1 = x1 - (j - offset);
                            if (x1 >= n - x2) {
                                *splitA = r.aLo + x1;
                                *splitB = r.bLo + y1;
                                return true;
                            }
                        }
                    }
                }
            }

            return false;
        }

        const std::vector<int>& a_;
        const std::vector<int>& b_;
        std::vector<int> ops_;
    };
}

QVector<Line> lines(const QString& before, const QString& after) {
    const QStringList a = before.split(QLatin1Char('\n'));
    const QStringList b = after.split(QLatin1Char('\n'));

    // Each distinct line a number.
    QHash<QString, int> numbers;
    auto number = [&numbers](const QStringList& text) {
        std::vector<int> out;
        out.reserve(size_t(text.size()));
        for (const QString& line : text) {
            auto it = numbers.constFind(line);
            if (it == numbers.constEnd()) it = numbers.insert(line, int(numbers.size()));
            out.push_back(it.value());
        }
        return out;
    };
    const std::vector<int> na = number(a);
    const std::vector<int> nb = number(b);

    const std::vector<int> ops = Differ(na, nb).run();

    QVector<Line> out;
    out.reserve(qsizetype(ops.size()));
    int i = 0, j = 0;
    for (int op : ops) {
        if (op == 0) {
            out.append(Line{ Line::Kind::Same, a[i] });
            ++i;
            ++j;
        } else if (op < 0) {
            out.append(Line{ Line::Kind::Removed, a[i] });
            ++i;
        } else {
            out.append(Line{ Line::Kind::Added, b[j] });
            ++j;
        }
    }
    return out;
}

}
