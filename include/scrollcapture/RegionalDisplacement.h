#pragma once

#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QHash>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace snaptray::scrollcapture::regional {

// Motion evidence only. A displacement is neither a verified seam nor proof
// that the target or document endpoints are correct.
struct RegionalMotion {
    enum class Status { Invalid, Insufficient, Conflict, PositionMismatch, Candidate };
    Status status = Status::Invalid;
    // Keep signed displacements ordered in replay diagnostics.
    // Points identify strong cells. An empty list can veto a shift but
    // cannot support a candidate.
    QMap<int, QVector<QPoint>> support;
};

inline QHash<quint64, int> uniqueRows(const QVector<quint64>& rows)
{
    QHash<quint64, int> index;
    index.reserve(rows.size());
    for (int y = 0; y < rows.size(); ++y) {
        auto it = index.find(rows[y]);
        if (it == index.end())
            index.insert(rows[y], y);
        else
            it.value() = -1;
    }
    return index;
}

enum class DuplicatePolicy { Veto, CheckExposedCopies };

inline RegionalMotion estimateRegionalMotion(const QImage& before, const QImage& after,
                                             std::optional<int> measuredPixels = {},
                                             DuplicatePolicy duplicates = DuplicatePolicy::Veto)
{
    constexpr int kColumns = 8; // Same widths as estimateVerticalShiftByBands.
    constexpr int kRows = 4;
    constexpr int kMinCells = 4;
    constexpr int kMinSpan = 2;
    const ShiftEstimatorOptions limits;
    const int minVotes = limits.minDistinctMatches;
    struct Votes {
        int total = 0;
        std::array<int, kRows> cells{};
        bool onlyExposedCopies = true;
    };
    const int height = before.height();
    const int step = measuredPixels.value_or(0);
    const bool checkCopies = duplicates == DuplicatePolicy::CheckExposedCopies
        && step != 0 && step > -height / 2 && step < height / 2
        && before.depth() == 32 && before.format() == after.format();
    RegionalMotion result;
    if (before.size() != after.size() || before.width() < kColumns || height < kRows * minVotes)
        return result;

    // Search the full source column so a scroll can cross grid boundaries.
    // The platform measurement must never hide independent movement.
    for (int x = 0; x < kColumns; ++x) {
        const int left = before.width() * x / kColumns;
        const int right = before.width() * (x + 1) / kColumns;
        const QRect column(left, 0, right - left, height);
        const auto rowsBefore = computeRowHashes(before.copy(column));
        const auto rowsAfter = computeRowHashes(after.copy(column));
        if (rowsBefore.size() != height || rowsAfter.size() != height) return {};
        const auto source = uniqueRows(rowsBefore);
        const auto target = uniqueRows(rowsAfter);
        QHash<int, Votes> votes;
        for (int to = 0; to < height; ++to) {
            const int from = source.value(rowsAfter[to], -1);
            if (from < 0 || from == to) continue;
            auto& count = votes[from - to];
            ++count.total;
            // Only for the two substeps of an already measured overlay join.
            // A repeated label beyond the overlap must also be present at
            // its aligned position. One unexplained vote retains the veto.
            if (checkCopies && from - to != step && count.onlyExposedCopies) {
                const int aligned = from - step;
                const auto* original = before.constScanLine(from) + left * sizeof(QRgb);
                const auto samePixels = [&](int row) {
                    const auto* copy = after.constScanLine(row) + left * sizeof(QRgb);
                    return std::memcmp(original, copy, (right - left) * sizeof(QRgb)) == 0;
                };
                count.onlyExposedCopies = (to + step < 0 || to + step >= height)
                    && aligned >= 0 && aligned < height && rowsAfter[aligned] == rowsBefore[from]
                    && samePixels(aligned) && samePixels(to);
            }
            // A duplicated destination row may indicate an insertion. It
            // can contradict a proposed shift but must never establish it.
            // Anchor cells at the top of the overlap, regardless of scroll
            // direction. The same document rows then share a vote on replay.
            const int row = (std::min)(from, to);
            if (target.value(rowsAfter[to]) == to) ++count.cells[row * kRows / height];
        }
        // Eight conflicting rows still matter if a cell boundary splits
        // them. Only concentrated evidence can positively support motion.
        for (auto it = votes.cbegin(); it != votes.cend(); ++it) {
            if (it->total < minVotes) continue;
            const int shift = it.key();
            if (checkCopies && shift != step && it->onlyExposedCopies) continue;
            auto& cells = result.support[shift];
            const int beforeStart = (std::max)(shift, 0);
            const int afterStart = (std::max)(-shift, 0);
            for (int row = 0; row < kRows; ++row) {
                const int matches = it->cells[row];
                if (matches < minVotes) continue;
                const int first = (row * height + kRows - 1) / kRows;
                const int end = (std::min)(((row + 1) * height + kRows - 1) / kRows,
                                         height - qAbs(shift));
                // Ignore repeated background only when neither side has a
                // unique row. Inserted or erased detail counts against the
                // score. Only exact, unique matches on both sides earn votes.
                int informative = 0;
                for (int y = first; y < end; ++y) {
                    if (source.value(rowsBefore[y + beforeStart]) >= 0
                        || target.value(rowsAfter[y + afterStart]) >= 0)
                        ++informative;
                }
                if (matches >= limits.minMatchRatio * informative)
                    cells.append(QPoint(x, row));
            }
        }
    }
    using Status = RegionalMotion::Status;
    result.status = Status::Insufficient;
    if (result.support.size() > 1) {
        result.status = Status::Conflict;
        return result;
    }
    if (result.support.isEmpty()) return result;
    const int shift = result.support.firstKey();
    const auto& cells = std::as_const(result.support).first();
    if (qAbs(shift) >= height / 2 || cells.size() < kMinCells) return result;
    QSet<int> columns, rows;
    for (const auto& cell : cells) {
        columns.insert(cell.x());
        rows.insert(cell.y());
    }
    if (columns.size() < kMinSpan || rows.size() < kMinSpan) return result;
    result.status = measuredPixels && *measuredPixels != shift
        ? Status::PositionMismatch : Status::Candidate;
    return result;
}

// A crop changes the grid boundaries. Check the original grid before
// narrowing, including both legs of the observed movement.
inline bool conflictsBeforeJoin(const QImage& first, const QImage& middle, const QImage& last,
                                int step, int intermediate, DuplicatePolicy policy)
{
    const auto veto = [policy](const QImage& a, const QImage& b, int shift) {
        using Status = RegionalMotion::Status;
        const auto status = estimateRegionalMotion(a, b, shift, policy).status;
        return status == Status::Conflict || status == Status::PositionMismatch || status == Status::Invalid;
    };
    return veto(first, last, step) || veto(first, middle, intermediate)
        || veto(middle, last, step - intermediate);
}

} // namespace snaptray::scrollcapture::regional
