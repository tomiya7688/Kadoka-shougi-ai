#include "kadoka/last_maiden/last_maiden_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::last_maiden {

namespace {

// 時間上限を確かめる間隔（ノード数）。時刻の取得を毎ノードではしない（既定値 #350）
constexpr std::uint64_t kClockCheckInterval = 256;

// 未踏の子孫を数える手数の下限。0 だと割合が定義できないため 1 にする（#350）
constexpr unsigned kMinHorizonPlies = 1;

// {
//   責務: [Budget: 再解析のノード・時間・中断の予算を保持する],
//   フィールド: [node_limit: ノード上限] [nodes: 使ったノード数] [deadline: 時間上限（空なら無し）] [exhausted: 打ち切ったか] [cancel: 中断旗]
// }
struct Budget {
    std::uint64_t node_limit{0};
    std::uint64_t nodes{0};
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted{false};
    const std::atomic<bool>* cancel{nullptr};
};

// {
//   責務: [negamax: 固定深さの minimax で局面の手番側の評価を求める（最善応手を想定する）],
//   処理: [1: 打ち切り済みなら戻る] [2: 中断・ノード上限・時間を確かめ、ノードを数える] [3: 合法手が無ければ詰み点]
//   [4: 深さ0なら評価関数] [5: 子の最大を返す],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数] [budget: 予算],
//   戻り値: [score: 手番側の評価値。予算切れの時は値を使わず budget.exhausted を見る],
//   副作用: [budget を書き換える],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            Budget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.cancel != nullptr && budget.cancel->load()) {
        budget.exhausted = true;
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }
    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

// {
//   責務: [position_key: 局面キーを作る（SFEN の手数を除く先頭3欄）],
//   引数: [position: 局面],
//   戻り値: [key: 盤面・持ち駒・手番の文字列。手数は含めない],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    std::size_t fields = 0;
    std::size_t end = sfen.size();
    for (std::size_t i = 0; i < sfen.size(); ++i) {
        if (sfen[i] == ' ') {
            ++fields;
            if (fields == 3) {
                end = i;
                break;
            }
        }
    }
    return sfen.substr(0, end);
}

// {
//   責務: [context_key: 手の種類の文脈キーを作る（駒種・成り・打ちだけで、升目は含めない）],
//   引数: [position: 着手前の局面] [move: 合法手],
//   戻り値: [key: 文脈キー],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string context_key(const Position& position, const Move& move) {
    if (move.is_drop()) {
        return "drop:" + std::to_string(static_cast<int>(move.drop_piece));
    }
    const PieceType type = position.at(*move.from).type;
    return "move:" + std::to_string(static_cast<int>(type)) + (move.promote ? "+" : "");
}

// {
//   責務: [opponent_expected_rarity: 相手の応手の期待希少度を頻度表から求める（未観測は一様の事前）],
//   処理: [1: 局面の標本が足りなければ log(合法手数)] [2: 観測の確率で各手の -log(p) を重み付けして和を取る],
//   引数: [child: 着手後の局面] [table: 頻度表] [config: 閾値] [legal_count: 着手後の合法手数],
//   戻り値: [rarity: 期待希少度（0 以上）],
//   副作用: [なし],
//   エラー: [なし]
// }
double opponent_expected_rarity(const Position& child, const FrequencyTable& table, const RarityConfig& config,
                                std::size_t legal_count) {
    const std::string key = position_key(child);
    const auto* moves = table.moves_at(key);
    const std::uint64_t total = table.position_total(key);
    if (moves == nullptr || total < config.min_samples) {
        return std::log(static_cast<double>(legal_count));
    }
    double expected = 0.0;
    for (const auto& [move, count] : *moves) {
        const double p = static_cast<double>(count.assigned + count.self) / static_cast<double>(total);
        expected += p * -std::log(p + config.epsilon);
    }
    return expected;
}

// {
//   責務: [walk_novelty: 頻度表の最頻手をたどり、未踏に入るまでの手数と未踏の割合を求める（NoveltyHorizon と DownstreamNovelty）],
//   処理: [1: 局面の標本が足りなければ止める] [2: 最頻手を合法手から探して進める] [3: 上限まで繰り返す]
//   [4: 止まった手数を horizon とし、未踏の割合 = (上限 - horizon) / 上限 を返す],
//   引数: [child: 着手後の局面] [table: 頻度表] [config: 閾値] [max_plies: 上限手数],
//   戻り値: [result: horizon（手数）と downstream（未踏の割合）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::pair<double, double> walk_novelty(const Position& child, const FrequencyTable& table, const RarityConfig& config,
                                       unsigned max_plies) {
    const unsigned limit = std::max(max_plies, kMinHorizonPlies);
    Position current = child;
    unsigned horizon = limit;
    for (unsigned ply = 0; ply < limit; ++ply) {
        const std::string key = position_key(current);
        if (table.position_total(key) < config.min_samples) {
            horizon = ply;
            break;
        }
        const std::optional<std::string> common = table.most_common_move(key);
        if (!common) {
            horizon = ply;
            break;
        }
        std::optional<Move> next;
        for (const Move& move : generate_legal_moves(current)) {
            if (move_to_usi(move) == *common) {
                next = move;
                break;
            }
        }
        if (!next) {
            horizon = ply;
            break;
        }
        current = current.after_move(*next);
    }
    const double downstream = static_cast<double>(limit - horizon) / static_cast<double>(limit);
    return {static_cast<double>(horizon), downstream};
}

// {
//   責務: [make_info: 探索の結果を1行の説明にする],
//   引数: [options: 設定] [run: 解析結果] [stop: 停止理由] [chosen: 選んだ分類名],
//   戻り値: [info: 1行の説明],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string make_info(const LastMaidenOptions& options, const AnalysisRun& run, const std::string& stop,
                      const char* chosen) {
    std::size_t evaluated = 0;
    for (const RootAnalysis& root : run.roots) {
        if (root.candidate.evaluated) {
            ++evaluated;
        }
    }
    return std::string("last_maiden preset=") + preset_name(options.preset) + " seed=" + std::to_string(options.seed) +
           " reanalysis_depth=" + std::to_string(options.reanalysis_depth) +
           " candidates=" + std::to_string(run.roots.size()) + " evaluated=" + std::to_string(evaluated) +
           " class=" + chosen + " stop=" + stop;
}

} // namespace

// {
//   責務: [validate_options: 設定の値が探索を成り立たせるかを確かめる],
//   処理: [reanalysis_depth・default_node_limit・horizon_max_plies が 1 未満なら拒否] [prior_alpha が 0 以下なら拒否],
//   引数: [options: 設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 上の条件に当たる]
// }
void validate_options(const LastMaidenOptions& options) {
    if (options.reanalysis_depth < 1) {
        throw std::invalid_argument("reanalysis_depth must be at least 1");
    }
    if (options.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options.horizon_max_plies < 1) {
        throw std::invalid_argument("horizon_max_plies must be at least 1");
    }
    if (!(options.rarity.prior_alpha > 0.0)) {
        throw std::invalid_argument("prior_alpha must be positive");
    }
}

// {
//   責務: [LastMaidenEngine: 設定と頻度表を受けて Engine を作る],
//   引数: [options: 設定] [table: 割当データの頻度表（空でもよい）],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [設定が不正、または table が空なら invalid_argument]
// }
LastMaidenEngine::LastMaidenEngine(LastMaidenOptions options, std::shared_ptr<const FrequencyTable> table)
    : options_(std::move(options)), table_(std::move(table)) {
    validate_options(options_);
    if (!table_) {
        throw std::invalid_argument("frequency table must not be null");
    }
}

// {
//   責務: [name: Engine の表示名（Registry ID）を返す],
//   戻り値: [name: "last_maiden"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string LastMaidenEngine::name() const {
    return kLastMaidenRegistryId;
}

// {
//   責務: [history_aware: 千日手判定に履歴を使うため true を返す],
//   戻り値: [aware: true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool LastMaidenEngine::history_aware() const {
    return true;
}

// {
//   責務: [options: 設定を返す],
//   戻り値: [options: 設定への参照],
//   副作用: [なし],
//   エラー: [なし]
// }
const LastMaidenOptions& LastMaidenEngine::options() const noexcept {
    return options_;
}

// {
//   責務: [table: 割当データの頻度表を返す],
//   戻り値: [table: 頻度表への参照],
//   副作用: [なし],
//   エラー: [なし]
// }
const FrequencyTable& LastMaidenEngine::table() const noexcept {
    return *table_;
}

// {
//   責務: [request_cancel: 実行中または次の探索へ中断を要求する],
//   副作用: [cancel_ が true になる],
//   エラー: [なし]
// }
void LastMaidenEngine::request_cancel() noexcept {
    cancel_.store(true);
}

// {
//   責務: [clear_cancel: 中断要求を取り消す],
//   副作用: [cancel_ が false になる],
//   エラー: [なし]
// }
void LastMaidenEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

// {
//   責務: [analyze: 根手ごとの判定事実を予算内で求める],
//   処理: [
//     "合法手を列挙し、各手を固定深さの minimax で再解析する（相手は最善応手を指す）",
//     "履歴があれば着手後の千日手を Core で判定する（引き分けは0、根の側の反則連続王手は致命的損失）",
//     "頻度表から希少度・被覆状態・未踏の子孫・相手応手の期待希少度を推定する",
//     "予算が尽きた手は未評価として残す",
//     "評価済みの手について、候補集合 C の所属と分類を決める"
//   ],
//   引数: [position: 根局面] [limits: 予算] [history: 千日手判定用の履歴（空なら判定しない）],
//   戻り値: [run: 根手の解析結果と予算の使用状況],
//   副作用: [なし],
//   エラー: [なし]
// }
AnalysisRun LastMaidenEngine::analyze(const Position& position, const SearchLimits& limits,
                                      const std::vector<Position>& history) const {
    AnalysisRun run;
    const std::vector<Move> legal = generate_legal_moves(position);
    const std::string root_key = position_key(position);
    const RarityConfig& config = options_.rarity;

    Budget budget;
    budget.node_limit = limits.node_limit ? *limits.node_limit : options_.default_node_limit;
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    budget.cancel = &cancel_;
    const alpha_beta::MaterialEvaluator evaluator;
    const int depth = static_cast<int>(options_.reanalysis_depth);

    run.roots.reserve(legal.size());
    for (const Move& move : legal) {
        RootAnalysis root;
        root.move = move;
        root.candidate.move_key = move_to_usi(move);
        run.roots.push_back(root);
    }

    for (RootAnalysis& root : run.roots) {
        if (budget.exhausted) {
            root.candidate.evaluated = false;
            continue;
        }
        const Position child = position.after_move(root.move);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            root.candidate.evaluated = false;
            continue;
        }
        Candidate& candidate = root.candidate;
        candidate.score_cp = value;
        candidate.mate_loss = value <= -alpha_beta::kMateScore / 2;

        if (!history.empty()) {
            std::vector<Position> extended = history;
            extended.push_back(child);
            const RepetitionResult repetition = adjudicate_repetition(extended);
            if (repetition.status == RepetitionStatus::Draw) {
                candidate.score_cp = 0;
                candidate.mate_loss = false;
            } else if ((repetition.status == RepetitionStatus::BlackLosesPerpetualCheck &&
                        position.side_to_move() == Color::Black) ||
                       (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck &&
                        position.side_to_move() == Color::White)) {
                candidate.mate_loss = true;
            }
        }

        const std::string move_text = candidate.move_key;
        const std::string ctx = context_key(position, root.move);
        const RarityEstimate estimate = estimate_rarity(*table_, config, root_key, move_text, ctx, legal.size());
        double rarity = estimate.rarity;
        if (discovery_eligible(estimate.self_count, config)) {
            rarity += config.discovery_bonus;
        }
        const std::string child_key = position_key(child);
        const bool child_unobserved = table_->position_total(child_key) < config.min_samples;
        candidate.rarity = rarity;
        candidate.probability = estimate.probability;
        candidate.coverage = classify_coverage(estimate, child_unobserved, config);

        const auto [horizon, downstream] = walk_novelty(child, *table_, config, options_.horizon_max_plies);
        candidate.novelty_horizon = horizon;
        candidate.downstream_novelty = downstream;

        const std::vector<Move> child_legal = generate_legal_moves(child);
        candidate.opponent_response_rarity =
            opponent_expected_rarity(child, *table_, config, child_legal.empty() ? 1 : child_legal.size());
    }
    run.nodes = budget.nodes;
    run.exhausted = budget.exhausted;

    // 候補集合 C の所属と分類は、評価済みの全体が決まってから付ける
    const PresetParams params = preset_params(options_.preset);
    std::vector<Candidate> facts;
    facts.reserve(run.roots.size());
    for (const RootAnalysis& root : run.roots) {
        facts.push_back(root.candidate);
    }
    const std::optional<int> best = best_score(facts);
    if (best) {
        for (RootAnalysis& root : run.roots) {
            if (!root.candidate.evaluated) {
                continue;
            }
            bool in_set = false;
            if (passes_quality_floor(root.candidate, *best, params)) {
                double max_win = 0.0;
                for (const RootAnalysis& other : run.roots) {
                    if (other.candidate.evaluated && passes_quality_floor(other.candidate, *best, params)) {
                        max_win = std::max(max_win, win_probability(other.candidate.score_cp));
                    }
                }
                in_set = win_probability(root.candidate.score_cp) >= max_win - params.epsilon_win;
            }
            root.classification = classify_candidate(root.candidate, *best, in_set, params, config);
        }
    }
    return run;
}

// {
//   責務: [search_with_history: 局面・上限・履歴から選択までを行う],
//   処理: [
//     "根が終端なら指さずに終える",
//     "analyze で根手を解析し、select_rare_strong で希少手を選ぶ",
//     "選べなければ評価の最大、評価が無ければ合法手の先頭を返す（合法 fallback）"
//   ],
//   引数: [position: 根局面] [limits: 上限] [history: 千日手判定用の履歴],
//   戻り値: [result: 探索結果],
//   副作用: [なし],
//   エラー: [なし]
// }
SearchResult LastMaidenEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                   const std::vector<Position>& history) const {
    SearchResult out;
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "last_maiden terminal";
        return out;
    }

    const AnalysisRun run = analyze(position, limits, history);
    out.nodes = run.nodes;
    out.depth = options_.reanalysis_depth;
    const std::string stop = run.exhausted ? "budget_exhausted" : "complete";

    std::vector<Candidate> facts;
    facts.reserve(run.roots.size());
    for (const RootAnalysis& root : run.roots) {
        facts.push_back(root.candidate);
    }
    const std::uint64_t seed = options_.seed;
    if (const auto chosen = select_rare_strong(facts, options_.preset, seed)) {
        const RootAnalysis& root = run.roots[*chosen];
        out.best_move = root.move;
        out.score_cp = root.candidate.score_cp;
        out.info = make_info(options_, run, stop, classification_name(root.classification));
        return out;
    }

    // 床を通る手が無い、または評価が無い時は、評価の最大（無ければ合法手の先頭）を返す
    const std::optional<std::size_t> fallback = [&]() -> std::optional<std::size_t> {
        std::optional<std::size_t> index;
        for (std::size_t i = 0; i < run.roots.size(); ++i) {
            const Candidate& candidate = run.roots[i].candidate;
            if (!candidate.evaluated) {
                continue;
            }
            if (!index || candidate.score_cp > run.roots[*index].candidate.score_cp) {
                index = i;
            }
        }
        return index;
    }();
    if (fallback) {
        out.best_move = run.roots[*fallback].move;
        out.score_cp = run.roots[*fallback].candidate.score_cp;
        out.info = make_info(options_, run, stop + ":fallback", "fallback");
    } else {
        out.best_move = run.roots.front().move;
        out.score_cp = 0;
        out.info = make_info(options_, run, stop + ":first_legal", "fallback");
    }
    return out;
}

// {
//   責務: [search: 希少手を選ぶ（履歴なし）],
//   処理: [search_with_history を履歴なしで呼ぶ],
//   引数: [position: 探索対象の局面], [limits: 上限（time_limit・node_limit）],
//   戻り値: [result: 探索結果],
//   副作用: [なし],
//   エラー: [なし]
// }
SearchResult LastMaidenEngine::search(const Position& position, const SearchLimits& limits) {
    return search_with_history(position, limits, {});
}

// {
//   責務: [search: 履歴つきの要求を処理する。根手の千日手を Core で判定する],
//   処理: [履歴が空、または末尾が局面と一致しなければ拒否する] [search_with_history を履歴つきで呼ぶ],
//   引数: [request: 局面・上限・履歴],
//   戻り値: [result: 探索結果],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 履歴が空、または末尾が局面と一致しない]
// }
SearchResult LastMaidenEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (request.history.positions.back().to_sfen() != request.position.to_sfen()) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    const std::vector<Position> history(request.history.positions.begin(), request.history.positions.end());
    return search_with_history(request.position, request.limits, history);
}

} // namespace kadoka::shogi::last_maiden
