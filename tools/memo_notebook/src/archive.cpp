#include "kadoka/memo/archive.hpp"

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace kadoka::memo {
namespace {

/* {"責務": "代表aがbをPareto支配するか判定する（短い経路・高い成果・高い新規度が良い）", "引数": {"a": "比較元", "b": "比較先"}, "戻り値": "支配すればtrue"} */
bool dominates(const CellRecord& a, const CellRecord& b) {
    const bool no_worse =
        a.trajectory.size() <= b.trajectory.size() && a.outcome >= b.outcome && a.novelty >= b.novelty;
    const bool better = a.trajectory.size() < b.trajectory.size() || a.outcome > b.outcome || a.novelty > b.novelty;
    return no_worse && better;
}

/* {"責務": "非支配の代表が上限を超えた時の優先順（成果、新規度、短さ）", "引数": {"a": "左", "b": "右"}, "戻り値": "aを優先するならtrue"} */
bool preferred(const CellRecord& a, const CellRecord& b) {
    return std::make_tuple(-a.outcome, -a.novelty, a.trajectory.size()) <
           std::make_tuple(-b.outcome, -b.novelty, b.trajectory.size());
}

} // namespace

CellKey make_cell_key(const shogi::Position& position) {
    using shogi::PieceType;
    int king[2]{}, rook_file[2]{}, pieces[2]{}, promoted[2]{}, invaded[2]{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at({file, rank});
            if (piece.empty())
                continue;
            const int side = static_cast<int>(piece.color);
            ++pieces[side];
            if (piece.type >= PieceType::ProPawn)
                ++promoted[side];
            if (side == 0 ? rank <= 3 : rank >= 7)
                ++invaded[side];
            if (piece.type == PieceType::King)
                king[side] = (file - 1) / 3 * 3 + (rank - 1) / 3;
            if (piece.type == PieceType::Rook)
                rook_file[side] = (file - 1) / 3 + 1;
        }
    }
    const auto in_hand = [](const std::array<std::uint8_t, 7>& hand) {
        int bits = 0;
        for (std::size_t index = 0; index < hand.size(); ++index)
            bits |= hand[index] != 0 ? 1 << index : 0;
        return bits;
    };
    CellKey key;
    key.features = {static_cast<int>(position.side_to_move()),
                    king[0],
                    king[1],
                    rook_file[0],
                    rook_file[1],
                    pieces[0] / 4, // 駒数の区分幅は仮の値 (#441)
                    pieces[1] / 4, // 駒数の区分幅は仮の値 (#441)
                    promoted[0],
                    promoted[1],
                    invaded[0],
                    invaded[1],
                    in_hand(position.hands().black),
                    in_hand(position.hands().white),
                    static_cast<int>(std::min<std::uint32_t>(position.ply() / 8, 16))}; // 進行度の段階は仮の値 (#441)
    return key;
}

std::string position_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

ReplayResult replay(const std::string& initial_sfen, const std::vector<std::string>& moves) {
    ReplayResult result;
    result.positions.push_back(shogi::Position::from_sfen(initial_sfen));
    shogi::ai_package::FullMovePathHistory history(result.positions.front().to_sfen());
    for (const auto& text : moves) {
        if (shogi::adjudicate_repetition(result.positions).status != shogi::RepetitionStatus::None)
            throw std::invalid_argument("move after repetition");
        const auto& current = result.positions.back();
        const auto legal = shogi::generate_legal_moves(current);
        const auto found = std::find_if(legal.begin(), legal.end(),
                                        [&](const shogi::Move& move) { return shogi::move_to_usi(move) == text; });
        if (found == legal.end())
            throw std::invalid_argument("illegal move in trajectory: " + text);
        auto next = current.after_move(*found);
        history.record(text, next.to_sfen());
        result.positions.push_back(std::move(next));
        result.moves.push_back(text);
    }
    result.exact_history_key = history.identity();
    return result;
}

bool verify_snapshot(const std::string& snapshot_sfen, const ReplayResult& replayed) {
    return !replayed.positions.empty() &&
           position_key(shogi::Position::from_sfen(snapshot_sfen)) == position_key(replayed.positions.back());
}

std::uint64_t fingerprint(std::string_view text) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

MemoArchive::MemoArchive(ArchiveLimits limits) : limits_(limits) {
    if (limits.max_cells == 0 || limits.max_representatives == 0)
        throw std::invalid_argument("archive limits must be positive");
}

bool MemoArchive::insert(CellRecord record) {
    const Key key{record.source, record.coarse_key};
    const std::string exact = record.exact_history_key;
    auto& representatives = cells_[key];
    for (const auto& existing : representatives) {
        if (existing.exact_history_key == exact || dominates(existing, record))
            return false;
    }
    std::erase_if(representatives, [&](const CellRecord& existing) { return dominates(record, existing); });
    representatives.push_back(std::move(record));
    std::stable_sort(representatives.begin(), representatives.end(), preferred);
    if (representatives.size() > limits_.max_representatives)
        representatives.pop_back();
    while (cells_.size() > limits_.max_cells) {
        // 再訪価値が低い（訪問が多い）cellのうち、再生成費用が小さいものから退避する。
        const auto victim = std::max_element(cells_.begin(), cells_.end(), [](const auto& a, const auto& b) {
            const auto& left = a.second.front();
            const auto& right = b.second.front();
            return std::make_tuple(left.visits, right.cost) < std::make_tuple(right.visits, left.cost);
        });
        cells_.erase(victim);
    }
    const auto cell = cells_.find(key);
    return cell != cells_.end() && std::any_of(cell->second.begin(), cell->second.end(),
                                               [&](const CellRecord& item) { return item.exact_history_key == exact; });
}

CellRecord* MemoArchive::select(std::mt19937_64& random, bool novelty_only) {
    std::vector<CellRecord*> candidates;
    std::vector<double> weights;
    for (auto& [key, representatives] : cells_) {
        std::uint64_t visits = 0;
        for (const auto& item : representatives)
            visits += item.visits;
        for (auto& item : representatives) {
            double weight = item.novelty + 0.01;
            if (!novelty_only) {
                const double frontier = item.frontier_count > 0 ? 1.0 : 0.1;
                weight = (1.0 + item.novelty + 0.5 * std::max(item.outcome, 0)) * frontier /
                         std::sqrt(1.0 + static_cast<double>(visits)) / (1.0 + 0.01 * item.trajectory.size());
            }
            candidates.push_back(&item);
            weights.push_back(weight / static_cast<double>(representatives.size()));
        }
    }
    if (candidates.empty())
        return nullptr;
    std::discrete_distribution<std::size_t> distribution(weights.begin(), weights.end());
    CellRecord* chosen = candidates[distribution(random)];
    ++chosen->visits;
    return chosen;
}

std::string MemoArchive::serialize() const {
    std::ostringstream out;
    out << "kadoka.memo_archive 1 " << limits_.max_cells << ' ' << limits_.max_representatives << '\n'
        << std::setprecision(17);
    for (const auto& [key, representatives] : cells_) {
        for (const auto& item : representatives) {
            out << item.coarse_key.version << ' ' << item.coarse_key.features.size();
            for (const int feature : item.coarse_key.features)
                out << ' ' << feature;
            out << ' ' << item.trajectory.size();
            for (const auto& move : item.trajectory)
                out << ' ' << move;
            // 経路鍵はバイナリなので持たず、復元時に再生して作り直す。
            out << ' ' << item.parent << ' ' << item.visits << ' ' << item.return_attempts << ' '
                << item.return_successes << ' ' << item.novelty << ' ' << item.outcome << ' ' << item.frontier_count
                << ' ' << item.cost << ' ' << static_cast<int>(item.source) << ' ' << static_cast<int>(item.path_kind)
                << ' ' << std::quoted(item.opponent_policy_version) << ' ' << std::quoted(item.provenance) << ' '
                << std::quoted(item.snapshot_sfen) << ' ' << std::quoted(item.initial_sfen) << '\n';
        }
    }
    return out.str();
}

MemoArchive MemoArchive::deserialize(std::string_view data) {
    std::istringstream in{std::string(data)};
    std::string magic;
    int format = 0;
    ArchiveLimits limits;
    if (!(in >> magic >> format >> limits.max_cells >> limits.max_representatives) || magic != "kadoka.memo_archive" ||
        format != 1)
        throw std::invalid_argument("unknown memo archive format");
    MemoArchive archive(limits);
    CellRecord item;
    while (in >> item.coarse_key.version) {
        std::size_t count = 0;
        if (!(in >> count) || count > 64)
            throw std::invalid_argument("broken memo archive");
        item.coarse_key.features.assign(count, 0);
        for (int& feature : item.coarse_key.features)
            in >> feature;
        if (!(in >> count) || count > 100000)
            throw std::invalid_argument("broken memo archive");
        item.trajectory.assign(count, {});
        for (auto& move : item.trajectory)
            in >> move;
        int source = 0;
        int kind = 0;
        std::string origin;
        in >> item.parent >> item.visits >> item.return_attempts >> item.return_successes >> item.novelty >>
            item.outcome >> item.frontier_count >> item.cost >> source >> kind >>
            std::quoted(item.opponent_policy_version) >> std::quoted(item.provenance) >>
            std::quoted(item.snapshot_sfen) >> std::quoted(origin);
        if (!in || source < 0 || source > 1 || kind < 0 || kind > 1)
            throw std::invalid_argument("broken memo archive");
        item.source = static_cast<Source>(source);
        item.path_kind = static_cast<PathKind>(kind);
        item.initial_sfen = origin;
        item.exact_history_key = replay(origin, item.trajectory).exact_history_key;
        archive.cells_[{item.source, item.coarse_key}].push_back(item);
    }
    if (!in.eof())
        throw std::invalid_argument("broken memo archive");
    return archive;
}

} // namespace kadoka::memo
