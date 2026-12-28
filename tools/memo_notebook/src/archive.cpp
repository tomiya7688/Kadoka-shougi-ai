#include "internal.hpp"

#include <sstream>

namespace kadoka::memo {

namespace detail {

std::string real_text(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

} // namespace detail

namespace {

/*
{
  "責務": { "value_of": "結果を代表比較の値にする" },
  "引数": { "outcome": "結果" },
  "戻り値": { "value": "勝ち1、負け0、他0.5" }
}
*/
double value_of(Outcome outcome) {
    return outcome == Outcome::win ? 1.0 : outcome == Outcome::loss ? 0.0 : 0.5;
}

/*
{
  "責務": { "return_rate": "再訪成功率。未試行は到達不能としないので1にする" },
  "引数": { "record": "記録" },
  "戻り値": { "rate": "0以上1以下" }
}
*/
double return_rate(const CellRecord& record) {
    return record.return_attempts == 0
               ? 1.0
               : static_cast<double>(record.return_successes) / static_cast<double>(record.return_attempts);
}

/*
{
  "責務": { "dominates": "同じ分岐の中で、a が b を短さ・結果・再訪成功率のすべてで劣らず、どれかで勝るか" },
  "引数": { "a": "比較元", "b": "比較先" },
  "戻り値": { "dominates": "Pareto 優越なら true" }
}
*/
bool dominates(const CellRecord& a, const CellRecord& b) {
    // 出所・探索側の色・初手が違う経路は比べず、戦略の分岐と seed の区別を残す
    if (a.source != b.source || a.explorer_black != b.explorer_black || a.moves_usi.empty() != b.moves_usi.empty() ||
        (!a.moves_usi.empty() && a.moves_usi.front() != b.moves_usi.front())) {
        return false;
    }
    const bool no_worse = a.moves_usi.size() <= b.moves_usi.size() && value_of(a.outcome) >= value_of(b.outcome) &&
                          return_rate(a) >= return_rate(b);
    const bool better = a.moves_usi.size() < b.moves_usi.size() || value_of(a.outcome) > value_of(b.outcome) ||
                        return_rate(a) > return_rate(b);
    return no_worse && better;
}

/*
{
  "責務": { "similarity": "2経路の共通の先頭手の割合" },
  "引数": { "a": "経路", "b": "経路" },
  "戻り値": { "similarity": "0以上1以下" }
}
*/
double similarity(const CellRecord& a, const CellRecord& b) {
    std::size_t common = 0;
    const std::size_t limit = std::min(a.moves_usi.size(), b.moves_usi.size());
    while (common < limit && a.moves_usi[common] == b.moves_usi[common]) {
        ++common;
    }
    const std::size_t longest = std::max<std::size_t>({a.moves_usi.size(), b.moves_usi.size(), 1});
    return static_cast<double>(common) / static_cast<double>(longest);
}

} // namespace

std::string CellKey::text() const {
    std::string out = "v" + std::to_string(abstraction_version) + ":";
    for (std::size_t i = 0; i < features.size(); ++i) {
        out += (i == 0 ? "" : ".") + std::to_string(features[i]);
    }
    return out;
}

CellKey make_cell_key(const shogi::Position& position) {
    CellKey key;
    auto& f = key.features;
    std::array<shogi::Square, 2> kings{};
    // 1回目の走査で区域ごとの駒数、玉の区域、飛車の筋、敵陣の駒数を数える
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at({file, rank});
            if (piece.empty()) {
                continue;
            }
            const auto color = static_cast<std::size_t>(piece.color);
            // 自分から見た段（1が敵陣側）にそろえる
            const int relative = piece.color == shogi::Color::Black ? rank : 10 - rank;
            const auto zone = static_cast<std::size_t>((relative - 1) / 3);
            if (piece.type == shogi::PieceType::King) {
                kings[color] = {file, rank};
                f[6 + color] = static_cast<std::uint8_t>(1 + (file - 1) / 3 * 3 + (rank - 1) / 3);
                continue;
            }
            // 駒数は4枚単位に丸める
            ++f[color * 3 + zone];
            if (piece.type == shogi::PieceType::Rook || piece.type == shogi::PieceType::Dragon) {
                f[11 + color] = static_cast<std::uint8_t>(1 + (file - 1) / 3);
            }
            if (zone == 0) {
                ++f[15 + color];
            }
        }
    }
    for (std::size_t i = 0; i < 6; ++i) {
        f[i] = static_cast<std::uint8_t>((f[i] + 3) / 4); // 仮の値（#441）
    }
    for (std::size_t color = 0; color < 2; ++color) {
        if (!kings[color].valid()) {
            continue;
        }
        for (int df = -1; df <= 1; ++df) {
            for (int dr = -1; dr <= 1; ++dr) {
                const shogi::Square s{static_cast<std::uint8_t>(kings[color].file + df),
                                      static_cast<std::uint8_t>(kings[color].rank + dr)};
                if ((df != 0 || dr != 0) && s.valid() && !position.at(s).empty() &&
                    static_cast<std::size_t>(position.at(s).color) == color) {
                    ++f[13 + color];
                }
            }
        }
    }
    for (std::size_t i = 0; i < 7; ++i) {
        f[8] = static_cast<std::uint8_t>(f[8] | (position.hands().black[i] > 0 ? 1U << i : 0U));
        f[9] = static_cast<std::uint8_t>(f[9] | (position.hands().white[i] > 0 ? 1U << i : 0U));
    }
    f[10] = position.ply() < 30 ? 0 : position.ply() < 80 ? 1 : 2; // 仮の値（#441）
    return key;
}

Replay replay_moves(const std::string& initial_sfen, const std::vector<std::string>& moves_usi) {
    Replay replay;
    replay.positions.push_back(detail::start_position(initial_sfen));
    shogi::ai_package::FullMovePathHistory history{replay.positions.back().to_sfen()};
    for (const std::string& text : moves_usi) {
        const auto move = shogi::move_from_usi(replay.positions.back(), text);
        if (!move) {
            throw std::invalid_argument("memo: illegal move in trajectory: " + text);
        }
        replay.positions.push_back(replay.positions.back().after_move(*move));
        history.record(text, replay.positions.back().to_sfen());
    }
    replay.exact_history_key = history.identity();
    return replay;
}

Replay restore_record(const CellRecord& record) {
    Replay replay = replay_moves(record.initial_sfen, record.moves_usi);
    if (replay.exact_history_key != record.exact_history_key) {
        throw std::runtime_error("memo: history mismatch on restore");
    }
    if (replay.positions.back().to_sfen() != record.snapshot_sfen) {
        throw std::runtime_error("memo: snapshot mismatch on restore");
    }
    return replay;
}

MemoArchive::MemoArchive(ArchiveLimits limits) : limits_(limits) {
    if (limits_.max_cells < 2 || limits_.max_representatives < 1) {
        throw std::invalid_argument("memo: archive limits are too small");
    }
}

Cell* MemoArchive::find(const std::string& coarse_key) {
    const auto it = cells_.find(coarse_key);
    return it == cells_.end() ? nullptr : &it->second;
}

bool MemoArchive::add(CellRecord record) {
    if (cells_.empty()) {
        root_key_ = record.coarse_key;
    }
    const std::string key = record.coarse_key;
    const std::string history = record.exact_history_key;
    Cell& cell = cells_[key];
    ++cell.visits;
    auto& reps = cell.representatives;
    for (const CellRecord& existing : reps) {
        if (existing.exact_history_key == history || dominates(existing, record)) {
            return false;
        }
    }
    std::erase_if(reps, [&](const CellRecord& existing) { return dominates(record, existing); });
    reps.push_back(std::move(record));
    bool kept = true;
    if (reps.size() > limits_.max_representatives) {
        // 他の代表と最も似ている代表を外し、多様性を残す
        std::size_t worst = 0;
        double worst_score = -1.0;
        for (std::size_t i = 0; i < reps.size(); ++i) {
            double score = 0.0;
            for (std::size_t j = 0; j < reps.size(); ++j) {
                score += i == j ? 0.0 : similarity(reps[i], reps[j]);
            }
            // 類似度が同じなら、結果が悪く経路が長い代表を外す
            const bool weaker = i > 0 && (value_of(reps[i].outcome) < value_of(reps[worst].outcome) ||
                                          (value_of(reps[i].outcome) == value_of(reps[worst].outcome) &&
                                           reps[i].moves_usi.size() >= reps[worst].moves_usi.size()));
            if (score > worst_score || (score == worst_score && weaker)) {
                worst_score = score;
                worst = i;
            }
        }
        kept = reps[worst].exact_history_key != history;
        reps.erase(reps.begin() + static_cast<std::ptrdiff_t>(worst));
    }
    if (cells_.size() > limits_.max_cells) {
        std::string victim;
        double lowest = 0.0;
        for (const auto& [name, candidate] : cells_) {
            if (name == root_key_ || name == key) {
                continue;
            }
            // 訪問が少ないほど再訪価値が高く、経路が長いほど再生成が高い
            const double score = 1.0 / std::sqrt(1.0 + static_cast<double>(candidate.visits)) +
                                 0.01 * static_cast<double>(candidate.representatives.front().moves_usi.size());
            if (victim.empty() || score < lowest) {
                victim = name;
                lowest = score;
            }
        }
        cells_.erase(victim);
        ++evicted_;
    }
    return kept;
}

std::string MemoArchive::serialize() const {
    std::string out;
    detail::put(out, "kadoka.memo_archive.v1");
    for (std::uint64_t value : {std::uint64_t{limits_.max_cells}, std::uint64_t{limits_.max_representatives}, evicted_,
                                std::uint64_t{cells_.size()}}) {
        detail::put(out, std::to_string(value));
    }
    detail::put(out, root_key_);
    for (const auto& [key, cell] : cells_) {
        detail::put(out, key);
        detail::put(out, std::to_string(cell.visits));
        detail::put(out, std::to_string(cell.representatives.size()));
        for (const CellRecord& r : cell.representatives) {
            for (const std::string* text : {&r.exact_history_key, &r.initial_sfen, &r.snapshot_sfen, &r.parent,
                                            &r.opponent_policy_version, &r.provenance}) {
                detail::put(out, *text);
            }
            for (std::uint64_t value :
                 {std::uint64_t{r.explorer_black}, r.visits, r.return_attempts, r.return_successes, r.frontier_count,
                  r.cost, static_cast<std::uint64_t>(r.source), static_cast<std::uint64_t>(r.reach_class),
                  static_cast<std::uint64_t>(r.outcome), std::uint64_t{r.moves_usi.size()}}) {
                detail::put(out, std::to_string(value));
            }
            detail::put(out, detail::real_text(r.novelty));
            detail::put(out, detail::real_text(r.robustness));
            for (const std::string& move : r.moves_usi) {
                detail::put(out, move);
            }
        }
    }
    return out;
}

MemoArchive MemoArchive::deserialize(std::string_view bytes) {
    detail::Reader in{bytes};
    if (in.text() != "kadoka.memo_archive.v1") {
        throw std::invalid_argument("memo: unsupported archive format");
    }
    ArchiveLimits limits;
    limits.max_cells = in.number();
    limits.max_representatives = in.number();
    MemoArchive archive{limits};
    archive.evicted_ = in.number();
    const std::uint64_t cells = in.number();
    archive.root_key_ = in.text();
    for (std::uint64_t c = 0; c < cells; ++c) {
        const std::string key = in.text();
        Cell& cell = archive.cells_[key];
        cell.visits = in.number();
        const std::uint64_t count = in.number();
        for (std::uint64_t i = 0; i < count; ++i) {
            CellRecord r;
            r.coarse_key = key;
            for (std::string* text : {&r.exact_history_key, &r.initial_sfen, &r.snapshot_sfen, &r.parent,
                                      &r.opponent_policy_version, &r.provenance}) {
                *text = in.text();
            }
            r.explorer_black = in.number() != 0;
            r.visits = in.number();
            r.return_attempts = in.number();
            r.return_successes = in.number();
            r.frontier_count = in.number();
            r.cost = in.number();
            r.source = static_cast<Source>(in.number());
            r.reach_class = static_cast<ReachClass>(in.number());
            r.outcome = static_cast<Outcome>(in.number());
            const std::uint64_t moves = in.number();
            r.novelty = in.real();
            r.robustness = in.real();
            for (std::uint64_t m = 0; m < moves; ++m) {
                r.moves_usi.push_back(in.text());
            }
            cell.representatives.push_back(std::move(r));
        }
    }
    if (!in.rest.empty()) {
        throw std::invalid_argument("memo: trailing data in archive");
    }
    return archive;
}

} // namespace kadoka::memo
