#include "kadoka/memo/memo_explorer.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::memo {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::RepetitionStatus;

/* {"責務": "outcomeFor: 局面列の末尾が終局なら、指定した側から見た結果を返す", "引数": {"history": "局面列", "agent": "自分側", "moves": "末尾の合法手"}, "戻り値": "終局でなければ Unknown", "副作用": "なし"} */
Outcome outcomeFor(const std::vector<Position>& history, Color agent, const std::vector<std::string>& moves) {
    if (moves.empty()) {
        return history.back().side_to_move() == agent ? Outcome::Loss : Outcome::Win;
    }
    switch (kadoka::shogi::adjudicate_repetition(history).status) {
    case RepetitionStatus::Draw:
        return Outcome::Draw;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return agent == Color::Black ? Outcome::Loss : Outcome::Win;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return agent == Color::White ? Outcome::Loss : Outcome::Win;
    case RepetitionStatus::None:
        break;
    }
    return Outcome::Unknown;
}

/* {"責務": "untried: 合法手のうち台帳に無い手の数を返す（未踏の応答の判定）", "引数": {"ledger": "台帳", "key": "完全な履歴鍵", "moves": "合法手"}, "戻り値": "未試行の数", "副作用": "なし"} */
std::uint32_t untried(const ExplorationLedger& ledger, const std::string& key, const std::vector<std::string>& moves) {
    const auto it = ledger.tried.find(key);
    if (it == ledger.tried.end()) {
        return static_cast<std::uint32_t>(moves.size());
    }
    return static_cast<std::uint32_t>(
        std::count_if(moves.begin(), moves.end(), [&](const std::string& m) { return !it->second.contains(m); }));
}

/* {"責務": "makeRecord: 再生状態から代表の候補を作る。費用は再生に要る手数", "引数": {"state": "状態", "config": "設定", "outcome": "結果", "novelty": "新規性", "frontier": "未試行の数"}, "戻り値": "代表", "副作用": "なし"} */
CellRecord makeRecord(const ReplayedState& state, const ExplorationConfig& config, Outcome outcome, double novelty,
                      std::uint32_t frontier) {
    CellRecord record;
    record.coarse_key = coarseKeyOf(state.history.back());
    record.exact_history_key = state.key;
    record.trajectory = state.moves;
    record.novelty = novelty;
    record.cost = static_cast<double>(state.moves.size());
    record.outcome = outcome;
    record.opponent_policy_version = config.opponent_policy_version;
    record.frontier_count = frontier;
    record.source = config.source;
    record.provenance = config.provenance;
    return record;
}

/* {"責務": "cellHash: 親 cell を指す、処理系に依存しない粗い鍵のハッシュ（FNV-1a）を返す", "引数": {"key": "粗い鍵"}, "戻り値": "64bit値", "副作用": "なし"} */
std::uint64_t cellHash(const CoarseCellKey& key) {
    std::uint64_t h = 0xCBF29CE484222325ULL;
    const auto mix = [&h](std::uint32_t value) { h = (h ^ value) * 0x100000001B3ULL; };
    mix(key.abstraction_version);
    for (const std::uint32_t feature : key.features) {
        mix(feature);
    }
    return h;
}

/* {"責務": "selectRecord: 方式に応じて再訪する代表を選ぶ", "引数": {"archive": "archive", "config": "設定", "rng": "乱数"}, "戻り値": "選んだ代表", "エラー": "対象が無ければ std::logic_error", "副作用": "rng を進める"} */
CellRecord selectRecord(const Archive& archive, const ExplorationConfig& config, Rng& rng) {
    std::vector<CellRecord> records = archive.allRecords(config.source);
    if (records.empty()) {
        throw std::logic_error("再訪する代表がありません");
    }
    if (config.mode == ExplorationMode::UniformReturn) {
        return records[rng.below(records.size())];
    }
    if (config.mode == ExplorationMode::NoveltyOnly) {
        return *std::max_element(records.begin(), records.end(), [](const CellRecord& a, const CellRecord& b) {
            // 訪問回数で割り、同じ代表だけを選び続けないようにする。
            return a.novelty / static_cast<double>(a.visits + 1) < b.novelty / static_cast<double>(b.visits + 1);
        });
    }
    double total = 0.0;
    for (const auto& record : records) {
        total += revisitWeight(record);
    }
    double target = static_cast<double>(rng.next() >> 11) / 9007199254740992.0 * total;
    for (const auto& record : records) {
        target -= revisitWeight(record);
        if (target < 0.0) {
            return record;
        }
    }
    return records.back();
}

} // namespace

std::uint64_t Rng::next() {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

std::size_t Rng::below(std::size_t bound) {
    return static_cast<std::size_t>(next() % bound);
}

Policy uniformPolicy() {
    return [](const Position&, const std::vector<std::string>& moves, Rng& rng) { return rng.below(moves.size()); };
}

Policy capturePolicy() {
    return [](const Position& position, const std::vector<std::string>& moves, Rng& rng) {
        std::vector<std::size_t> captures;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const auto move = kadoka::shogi::move_from_usi(position, moves[i]);
            if (move.has_value() && !position.at(move->to).empty()) {
                captures.push_back(i);
            }
        }
        return captures.empty() ? rng.below(moves.size()) : captures[rng.below(captures.size())];
    };
}

std::vector<std::string> legalUsiMoves(const Position& position) {
    std::vector<std::string> moves;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        moves.push_back(kadoka::shogi::move_to_usi(move));
    }
    std::sort(moves.begin(), moves.end());
    return moves;
}

double revisitWeight(const CellRecord& record) {
    const double frontier = static_cast<double>(record.frontier_count) + 1.0;
    const double visits = std::sqrt(static_cast<double>(record.visits) + 1.0);
    // 到達難度は再訪の失敗率（未試行は 1/2 と扱い、到達不能とはしない）。
    const double difficulty = 1.0 + static_cast<double>(record.return_attempts - record.return_success + 1) /
                                        static_cast<double>(record.return_attempts + 2);
    const double outcome = 1.0 + 0.25 * static_cast<double>(outcomeValue(record.outcome) + 1); // 仮の値（#441）
    return frontier / visits * difficulty * (1.0 + record.novelty) * outcome /
           (1.0 + record.cost / 16.0); // 仮の値（#441）
}

ExplorationReport runExploration(Archive& archive, ExplorationLedger& ledger, const ExplorationConfig& config,
                                 const Policy& agent, const Policy& opponent, const std::function<bool()>& cancelled) {
    if (config.rollout_depth == 0) {
        throw std::invalid_argument("rollout_depth は 1 以上である必要があります");
    }
    const ReplayedState root = replayTrajectory(config.initial_sfen, {});
    const Color agent_color = root.history.back().side_to_move();
    ExplorationReport report;
    const std::vector<std::string> root_moves = legalUsiMoves(root.history.back());
    if (root_moves.empty()) {
        report.stop_reason = StopReason::NoLegalMoves;
        return report;
    }
    std::set<std::pair<std::uint32_t, std::vector<std::uint32_t>>> discovered;
    const auto discover = [&discovered](const CoarseCellKey& key) {
        discovered.emplace(key.abstraction_version, key.features);
    };
    const CellRecord root_record =
        makeRecord(root, config, Outcome::Unknown, 1.0, untried(ledger, root.key.identity, root_moves));
    discover(root_record.coarse_key);
    archive.insert(root_record);

    Rng rng{config.seed};
    ReplayedState current = root;
    std::uint64_t used = 0;
    while (used < config.move_budget) {
        if (cancelled && cancelled()) {
            report.stop_reason = StopReason::Cancelled;
            break;
        }
        CellRecord origin;
        const bool returns = config.mode != ExplorationMode::NoArchive && config.mode != ExplorationMode::NoReturn;
        if (returns) {
            origin = selectRecord(archive, config, rng);
            archive.recordVisit(config.source, origin.coarse_key, origin.exact_history_key);
            ++report.return_attempts;
            // 再生の費用も予算に含める。予算に収まらない再生は打切りとして扱う。
            if (used + origin.trajectory.size() >= config.move_budget) {
                ledger.failures.push_back({FailureKind::BudgetCutoff, origin.trajectory});
                --report.return_attempts;
                break;
            }
            // 再生は1回だけ行い、完全な履歴鍵と粗い鍵を記録と照合する。
            bool verified = false;
            try {
                current = replayTrajectory(config.initial_sfen, origin.trajectory);
                verified = current.key.identity == origin.exact_history_key.identity &&
                           sameCoarseCell(coarseKeyOf(current.history.back()), origin.coarse_key);
            } catch (const std::invalid_argument&) {
                verified = false;
            }
            archive.recordReturn(config.source, origin.coarse_key, origin.exact_history_key, verified);
            used += origin.trajectory.size();
            report.replay_moves += origin.trajectory.size();
            if (!verified) {
                ledger.failures.push_back({FailureKind::ReplayMismatch, origin.trajectory});
                ++used; // 照合に失敗し続けても停止するように1手分を数える。
                continue;
            }
            ++report.return_successes;
        } else if (config.mode == ExplorationMode::NoArchive) {
            current = root;
        }
        ++report.rollouts;
        report.trace.push_back("return depth=" + std::to_string(current.moves.size()));

        std::uint32_t step = 0;
        for (; step < config.rollout_depth && used < config.move_budget; ++step) {
            const Position position = current.history.back();
            const std::vector<std::string> moves = legalUsiMoves(position);
            if (moves.empty() || outcomeFor(current.history, agent_color, moves) != Outcome::Unknown) {
                break;
            }
            const Policy& policy = position.side_to_move() == agent_color ? agent : opponent;
            std::size_t index = policy(position, moves, rng);
            if (index >= moves.size()) {
                throw std::invalid_argument("方策の添字が範囲外です");
            }
            // 再訪先の最初の1手は、未試行の応答があればそちらを優先する。
            auto& tried = ledger.tried[current.key.identity];
            if (step == 0 && returns && tried.contains(moves[index])) {
                std::vector<std::size_t> fresh;
                for (std::size_t i = 0; i < moves.size(); ++i) {
                    if (!tried.contains(moves[i])) {
                        fresh.push_back(i);
                    }
                }
                if (!fresh.empty()) {
                    index = fresh[rng.below(fresh.size())];
                }
            }
            tried.insert(moves[index]);
            const std::uint32_t left = untried(ledger, current.key.identity, moves);
            const CoarseCellKey parent_key = coarseKeyOf(position);
            archive.recordFrontier(config.source, parent_key, current.key, left);

            current = advanceState(current, moves[index]);
            ++used;
            ++report.explore_moves;

            const std::vector<std::string> replies = legalUsiMoves(current.history.back());
            const Outcome outcome = outcomeFor(current.history, agent_color, replies);
            const CoarseCellKey key = coarseKeyOf(current.history.back());
            const auto existing = archive.representatives(config.source, key);
            std::uint64_t visits = 0;
            for (const auto& record : existing) {
                visits += record.visits;
            }
            discover(key);
            const double novelty = existing.empty() ? 1.0 : 1.0 / std::sqrt(static_cast<double>(visits) + 2.0);
            if (config.mode != ExplorationMode::NoArchive) {
                CellRecord found =
                    makeRecord(current, config, outcome, novelty, untried(ledger, current.key.identity, replies));
                found.parent = cellHash(parent_key);
                const InsertStatus status = archive.insert(found);
                const bool stored = status == InsertStatus::Added || status == InsertStatus::Replaced;
                report.new_cells += stored && existing.empty() ? 1 : 0;
                report.improved += stored && !existing.empty() ? 1 : 0;
                report.duplicates += status == InsertStatus::RejectedDominated ? 1 : 0;
            }
            if (outcome == Outcome::Loss) {
                ledger.failures.push_back({FailureKind::LowOutcome, current.moves});
            }
        }
        if (config.mode == ExplorationMode::NoReturn &&
            (step < config.rollout_depth || legalUsiMoves(current.history.back()).empty())) {
            current = root;
        }
        if (step == 0 && !returns) {
            ++used; // 進めない状態が続いても停止する。
        } else if (step == 0 && returns && origin.trajectory.empty()) {
            ++used;
        } else if (step == 0 && returns) {
            // 終局した代表は未試行の応答を 0 にして、選ばれにくくする。
            archive.recordFrontier(config.source, origin.coarse_key, origin.exact_history_key, 0);
        }
    }
    report.discovered_cells = discovered.size();
    return report;
}

std::size_t countReachable(const std::string& initial_sfen, const std::vector<CellRecord>& revisit_set) {
    return static_cast<std::size_t>(std::count_if(revisit_set.begin(), revisit_set.end(),
                                                  [&](const CellRecord& r) { return verifyReplay(initial_sfen, r); }));
}

} // namespace kadoka::memo
