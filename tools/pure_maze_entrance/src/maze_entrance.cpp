#include "kadoka/maze/maze_entrance.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::maze {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// 千日手の判定を行う最小の履歴長。同一局面4回には少なくとも13局面が要る（Core の判定と同じ前提）
constexpr std::size_t kRepetitionMinHistory = 13;

/*
{
  "責務": {
    "SearchBudget": "1回の探索で使うノード数・時間・中断の状態を保持する"
  },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "cancel": "中断の旗（null なら無し）",
    "exhausted": "上限・時間・中断で止まったか",
    "cancelled": "中断の旗で止まったか"
  }
}
*/
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel = nullptr;
    bool exhausted = false;
    bool cancelled = false;
};

/*
{
  "責務": {
    "charge": "ノードを1つ使ってよいかを確かめ、使うなら数える"
  },
  "処理": [
    "1: 止まっていれば false",
    "2: 中断の旗が立っていれば止める",
    "3: ノード上限に達していれば止める",
    "4: 数える",
    "5: 時間上限を確認する間隔なら時刻を見る"
  ],
  "引数": {
    "budget": "探索の予算"
  },
  "戻り値": {
    "ok": "使ってよければ true"
  },
  "副作用": {
    "budget.nodes と budget.exhausted と budget.cancelled を書き換える": true
  },
  "エラー": {
    "なし": true
  }
}
*/
bool charge(SearchBudget& budget) {
    if (budget.exhausted) {
        return false;
    }
    if (budget.cancel != nullptr && budget.cancel->load()) {
        budget.exhausted = true;
        budget.cancelled = true;
        return false;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return false;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return false;
    }
    return true;
}

/*
{
  "責務": {
    "negamax": "固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）"
  },
  "処理": [
    "1: ノードを1つ使う",
    "2: 合法手が無ければ詰み点",
    "3: 深さ0なら評価関数の値",
    "4: 子の値の最大を返す"
  ],
  "引数": {
    "position": "局面",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数",
    "budget": "探索の予算"
  },
  "戻り値": {
    "score": "手番側の視点の評価値。予算切れの時は budget.exhausted を見る"
  },
  "副作用": {
    "budget を書き換える": true
  },
  "エラー": {
    "なし": true
  }
}
*/
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (!charge(budget)) {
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
        const int score = -negamax(position.after_move(move), depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

/*
{
  "責務": {
    "memory_key": "局面の Maze Memory の鍵を作る（手数を除いた SFEN）"
  },
  "引数": {
    "position": "局面"
  },
  "戻り値": {
    "key": "鍵"
  },
  "副作用": {
    "なし": true
  },
  "エラー": {
    "なし": true
  }
}
*/
std::string memory_key(const shogi::Position& position) {
    std::string sfen = position.to_sfen();
    const std::size_t last_space = sfen.rfind(' ');
    if (last_space != std::string::npos) {
        sfen.erase(last_space);
    }
    return sfen;
}

/*
{
  "責務": {
    "root_repetition": "根の子局面に千日手の判定を Core で行い、根の手番側の評価と負けの確定を求める"
  },
  "処理": [
    "1: 履歴が短ければ判定しない",
    "2: 子局面を履歴に足して Core で判定する",
    "3: 引き分けは0、負けは根の側の視点にする"
  ],
  "引数": {
    "history": "履歴（末尾は根の局面）",
    "child": "根手の後の局面",
    "root": "根の手番",
    "score": "結果の評価（判定した時だけ書く）",
    "forced": "根の負けが確定したか"
  },
  "戻り値": {
    "judged": "千日手の判定に当たったら true"
  },
  "副作用": {
    "score と forced を書き換える（判定した時だけ）": true
  },
  "エラー": {
    "なし": true
  }
}
*/
bool root_repetition(std::span<const shogi::Position> history, const shogi::Position& child, shogi::Color root,
                     int& score, bool& forced) {
    if (history.size() + 1 < kRepetitionMinHistory) {
        return false;
    }
    std::vector<shogi::Position> sequence(history.begin(), history.end());
    sequence.push_back(child);
    const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(sequence);
    switch (repetition.status) {
    case shogi::RepetitionStatus::None:
        return false;
    case shogi::RepetitionStatus::Draw:
        score = 0;
        forced = false;
        return true;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck: {
        const bool black_loses = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
        const bool root_loses = black_loses == (root == shogi::Color::Black);
        // 負けは根の側の視点にし、勝ちは反対にする（手数の項は使わない）
        score = root_loses ? -alpha_beta::kMateScore + 1 : alpha_beta::kMateScore - 1;
        forced = root_loses;
        return true;
    }
    }
    return false;
}

/*
{
  "責務": {
    "analyse_child": "根手の後の局面を相手の側から分析し、有力応手・戦術・評価の揺れを求める"
  },
  "処理": [
    "1: 相手の合法応手ごとに、応手の後の評価を相手の視点にする（1ノードずつ使う）",
    "2: 最善から許容幅以内の応手を有力とする",
    "3: 有力応手の評価の標準偏差を求める",
    "4: 駒取りと王手を数える"
  ],
  "引数": {
    "child": "根手の後の局面",
    "tolerance_cp": "有力応手の許容幅",
    "evaluator": "評価関数",
    "budget": "探索の予算",
    "out": "分析結果"
  },
  "戻り値": {
    "ok": "予算内に終わったら true"
  },
  "副作用": {
    "budget を書き換える。out を書き換える（ok の時）": true
  },
  "エラー": {
    "なし": true
  }
}
*/
bool analyse_child(const shogi::Position& child, int tolerance_cp, const alpha_beta::Evaluator& evaluator,
                   SearchBudget& budget, ChildAnalysis& out) {
    const auto replies = shogi::generate_legal_moves(child);
    std::vector<int> views;
    views.reserve(replies.size());
    std::uint32_t tactical = 0;
    for (const auto& reply : replies) {
        if (!charge(budget)) {
            return false;
        }
        const shogi::Position after = child.after_move(reply);
        // after の手番は根の側なので、評価は根の視点。相手の視点へ反転する
        views.push_back(-evaluator.evaluate(after));
        if (!child.at(reply.to).empty()) {
            ++tactical;
        }
        if (shogi::is_in_check(after, after.side_to_move())) {
            ++tactical;
        }
    }
    out = ChildAnalysis{};
    out.replies = static_cast<std::uint32_t>(replies.size());
    out.tactical = tactical;
    if (views.empty()) {
        return true;
    }
    const int best = *std::max_element(views.begin(), views.end());
    double sum = 0.0;
    std::size_t count = 0;
    for (const int view : views) {
        if (view >= best - tolerance_cp) {
            sum += view;
            ++count;
        }
    }
    out.plausible = static_cast<std::uint32_t>(count);
    const double mean = sum / static_cast<double>(count);
    double variance = 0.0;
    for (const int view : views) {
        if (view >= best - tolerance_cp) {
            const double diff = view - mean;
            variance += diff * diff;
        }
    }
    out.reply_stddev = std::sqrt(variance / static_cast<double>(count));
    return true;
}

/*
{
  "責務": {
    "argmax_done": "完了した根手の中で評価が最大の添字を返す（同点は先頭）"
  },
  "引数": {
    "scores": "根手の評価",
    "done": "完了の一覧"
  },
  "戻り値": {
    "index": "添字。完了が無ければ空"
  },
  "副作用": {
    "なし": true
  },
  "エラー": {
    "なし": true
  }
}
*/
std::optional<std::size_t> argmax_done(const std::vector<int>& scores, const std::vector<bool>& done) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (!done[i]) {
            continue;
        }
        if (!best || scores[i] > scores[*best]) {
            best = i;
        }
    }
    return best;
}

/*
{
  "責務": {
    "make_info": "探索の結果を人間向けの1行の説明にする"
  },
  "引数": {
    "variant": "変種",
    "budget": "予算",
    "stop": "停止理由",
    "telemetry": "計量",
    "asymmetric": "選んだ根手の非対称な複雑性（空なら未計算）"
  },
  "戻り値": {
    "info": "1行の説明"
  }
}
*/
std::string make_info(MazeVariant variant, const MazeTelemetry& telemetry, const std::optional<double>& asymmetric) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << std::string(variant_registry_id(variant)) << " budget=" << static_cast<int>(telemetry.budget)
        << " stop=" << telemetry.stop << " self_nodes=" << telemetry.self_nodes
        << " analysis_nodes=" << telemetry.analysis_nodes << " cache=" << telemetry.cache_hits << "/"
        << telemetry.cache_lookups << " opponent_cost=" << telemetry.opponent_cost_proxy;
    if (asymmetric) {
        out << " asymmetric=" << *asymmetric;
    }
    if (telemetry.compute_exchange_rate) {
        out << " exchange=" << *telemetry.compute_exchange_rate;
    }
    return out.str();
}

/*
{
  "責務": {
    "run_maze_search": "合法手から迷宮の入口の根手を選ぶ本体。中断・予算切れでも合法手を返す"
  },
  "処理": [
    "1: 合法手が無ければ詰み点、1つならそれを返す",
    "2: 根手ごとに固定深さの評価を求める（千日手は Core で判定）",
    "3: 別手法との不一致を数える",
    "4: 根手ごとに相手の応手を分析する（Maze Memory を使う）",
    "5: 安全帯の中で変種の目的を最大にする根手を選ぶ",
    "6: 途中で止まったら、完了した評価の最大を返す"
  ],
  "引数": {
    "options": "設定",
    "memory": "Maze Memory",
    "telemetry": "計量の書き込み先",
    "cancel": "中断の旗",
    "position": "局面",
    "history": "履歴（空可）",
    "limits": "制限"
  },
  "戻り値": {
    "result": "合法手・評価値・ノード数・深さ・説明"
  },
  "副作用": {
    "memory と telemetry を書き換える": true
  },
  "エラー": {
    "なし": true
  }
}
*/
shogi::SearchResult run_maze_search(const MazeOptions& options, MazeMemory& memory, MazeTelemetry& telemetry,
                                    const std::atomic<bool>& cancel, const shogi::Position& position,
                                    std::span<const shogi::Position> history, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    telemetry = MazeTelemetry{};
    // 関数の終わり（どの戻り値でも）に自分の実時間を telemetry へ書く。計測のみで、手の選択には使わない
    /*
    {
      "責務": { "ElapsedRecorder": "探索全体の実時間を計測し、終了時に telemetry の self_elapsed_ms へ書く" },
      "処理": ["構築時の時刻を保持し、破棄時（関数の終わり）に経過時間をミリ秒で書く"],
      "フィールド": { "start_": "計測の開始時刻", "telemetry_": "書き込み先の計量" },
      "副作用": { "telemetry の self_elapsed_ms を書き換える": true },
      "補足": ["時間は計測のみに使い、探索の結果や停止理由には影響させない"]
    }
    */
    struct ElapsedRecorder {
        /*
        {
          "責務": { "ElapsedRecorder": "計測を開始し、書き込み先を覚える" },
          "引数": { "telemetry": "書き込み先の計量" }
        }
        */
        explicit ElapsedRecorder(MazeTelemetry& telemetry)
            : start_(std::chrono::steady_clock::now()), telemetry_(telemetry) {}
        /*
        {
          "責務": { "ElapsedRecorder": "経過時間を telemetry へ書く" },
          "副作用": { "telemetry の self_elapsed_ms を書き換える": true }
        }
        */
        ~ElapsedRecorder() {
            const auto elapsed = std::chrono::steady_clock::now() - start_;
            telemetry_.self_elapsed_ms = std::chrono::duration<double, std::milli>(elapsed).count();
        }
        ElapsedRecorder(const ElapsedRecorder&) = delete;
        ElapsedRecorder& operator=(const ElapsedRecorder&) = delete;
    private:
        std::chrono::steady_clock::time_point start_;
        MazeTelemetry& telemetry_;
    };
    const ElapsedRecorder elapsed_recorder(telemetry);
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "maze_entrance no_legal_moves";
        telemetry.stop = "no_legal_moves";
        return out;
    }
    if (root_moves.size() == 1) {
        out.best_move = root_moves.front();
        out.info = "maze_entrance single_candidate";
        telemetry.stop = "single_candidate";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options.minimax_depth;
    SearchBudget budget;
    budget.node_limit = limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    budget.cancel = &cancel;
    const alpha_beta::MaterialEvaluator evaluator;
    const shogi::Color root = position.side_to_move();

    const std::size_t count = root_moves.size();
    std::vector<shogi::Position> children;
    children.reserve(count);
    for (const auto& move : root_moves) {
        children.push_back(position.after_move(move));
    }

    // 途中で止まった時の共通の戻り値。完了した評価の最大を返し、無ければ合法手の先頭を返す（合法fallback）
    std::vector<int> scores(count, 0);
    std::vector<bool> done(count, false);
    std::vector<bool> forced(count, false);
    const auto interrupted = [&]() {
        const auto best = argmax_done(scores, done);
        const std::size_t index = best ? *best : 0;
        telemetry.self_nodes = budget.nodes;
        telemetry.budget = MazeBudget::Equal;
        telemetry.stop = budget.cancelled ? "cancelled" : "budget_exhausted";
        out.best_move = root_moves[index];
        out.score_cp = best ? scores[index] : 0;
        out.nodes = budget.nodes;
        out.depth = static_cast<unsigned>(depth);
        out.info = make_info(options.variant, telemetry, std::nullopt);
        return out;
    };

    // 1. 根手ごとの固定深さの評価（千日手は根の子局面で Core が判定する）
    for (std::size_t i = 0; i < count; ++i) {
        if (!charge(budget)) {
            break;
        }
        int score = -negamax(children[i], depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            break;
        }
        bool is_forced = false;
        int repetition_score = 0;
        if (root_repetition(history, children[i], root, repetition_score, is_forced)) {
            score = repetition_score;
        }
        scores[i] = score;
        forced[i] = is_forced;
        done[i] = true;
    }
    if (budget.exhausted) {
        return interrupted();
    }

    // 2. 別手法（1段浅い探索と1手読み）との不一致を数える
    std::vector<int> probe_shallow(count, 0);
    std::vector<int> probe_greedy(count, 0);
    for (std::size_t i = 0; i < count; ++i) {
        probe_shallow[i] = -negamax(children[i], depth - 2, 1, evaluator, budget);
        if (budget.exhausted) {
            return interrupted();
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!charge(budget)) {
            return interrupted();
        }
        probe_greedy[i] = -evaluator.evaluate(children[i]);
    }
    const std::size_t shallow_best = *argmax_done(probe_shallow, done);
    const std::size_t greedy_best = *argmax_done(probe_greedy, done);

    // 3. 根手ごとに相手の応手を分析する（Maze Memory に分析済みがあれば再分析しない）
    std::vector<RootCandidateSample> samples(count);
    std::uint64_t analysis_nodes = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string key = memory_key(children[i]);
        ++telemetry.cache_lookups;
        ChildAnalysis analysis;
        const auto cached = memory.find(key);
        if (cached) {
            ++telemetry.cache_hits;
            analysis = *cached;
            samples[i].cached = true;
        } else {
            const std::uint64_t start = budget.nodes;
            if (!analyse_child(children[i], options.reply_tolerance_cp, evaluator, budget, analysis)) {
                telemetry.analysis_nodes = analysis_nodes + (budget.nodes - start);
                return interrupted();
            }
            analysis_nodes += budget.nodes - start;
            memory.store(key, analysis);
        }
        const shogi::Move& move = root_moves[i];
        std::uint32_t root_tactical = 0;
        if (!position.at(move.to).empty()) {
            ++root_tactical;
        }
        if (move.promote) {
            ++root_tactical;
        }
        if (move.is_drop()) {
            ++root_tactical;
        }
        if (shogi::is_in_check(children[i], children[i].side_to_move())) {
            ++root_tactical;
        }
        samples[i].score_cp = scores[i];
        samples[i].forced_loss = forced[i];
        samples[i].opponent_replies = analysis.replies;
        samples[i].opponent_plausible = analysis.plausible;
        samples[i].tactical = analysis.tactical + root_tactical;
        samples[i].reply_score_stddev = analysis.reply_stddev;
        samples[i].method_disagreement = (i != shallow_best ? 1U : 0U) + (i != greedy_best ? 1U : 0U);
    }
    telemetry.analysis_nodes = analysis_nodes;

    // 4. 安全帯と勝ち帯の中で変種の目的を最大にする根手を選ぶ
    int best_score = scores.front();
    for (std::size_t i = 0; i < count; ++i) {
        if (done[i] && scores[i] > best_score) {
            best_score = scores[i];
        }
    }
    const MazeBudget budget_kind = budget_for_score(best_score, options.safety);
    std::vector<bool> mask;
    if (options.variant == MazeVariant::PureComplexityMaximizer) {
        // 比較用の最大化は安全帯を使わず、負けが確定した根手だけを除く
        mask.assign(count, false);
        bool any = false;
        for (std::size_t i = 0; i < count; ++i) {
            mask[i] = !samples[i].forced_loss;
            any = any || mask[i];
        }
        if (!any) {
            mask.assign(count, true);
        }
    } else {
        mask = safety_mask(samples, budget_kind, options.safety);
    }
    const std::size_t chosen = choose_candidate(samples, mask, options.variant, best_score, options.weights);

    telemetry.self_nodes = budget.nodes;
    telemetry.budget = budget_kind;
    telemetry.opponent_cost_proxy = samples[chosen].opponent_replies;
    telemetry.compute_exchange_rate = compute_exchange_rate(static_cast<double>(telemetry.opponent_cost_proxy),
                                                            static_cast<double>(telemetry.analysis_nodes));
    telemetry.stop = "completed";
    out.best_move = root_moves[chosen];
    out.score_cp = scores[chosen];
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    out.info = make_info(options.variant, telemetry, complexity_of(samples[chosen], options.weights).asymmetric);
    return out;
}

} // namespace

/*
{
  "責務": {
    "MazeMemory": "保持件数の上限を決めて空の記憶を作る"
  },
  "引数": {
    "capacity": "保持できる件数の上限（1以上）"
  },
  "エラー": {
    "capacity が0なら std": ":invalid_argument"
  }
}
*/
MazeMemory::MazeMemory(std::size_t capacity) : capacity_(capacity) {
    if (capacity_ == 0) {
        throw std::invalid_argument("memory capacity must be at least 1");
    }
}

/*
{
  "責務": {
    "find": "鍵に対応する分析結果を返す"
  },
  "引数": {
    "key": "局面の鍵"
  },
  "戻り値": {
    "analysis": "保存されていれば分析結果、無ければ空"
  }
}
*/
std::optional<ChildAnalysis> MazeMemory::find(const std::string& key) const {
    const auto found = entries_.find(key);
    if (found == entries_.end()) {
        return std::nullopt;
    }
    return found->second;
}

/*
{
  "責務": {
    "store": "分析結果を保存する"
  },
  "処理": [
    "1: 上限に達していて新しい鍵なら全て捨てる",
    "2: 鍵と分析結果を保存する"
  ],
  "引数": {
    "key": "局面の鍵",
    "analysis": "分析結果"
  },
  "副作用": {
    "保存内容を書き換える": true
  }
}
*/
void MazeMemory::store(const std::string& key, const ChildAnalysis& analysis) {
    if (entries_.size() >= capacity_ && entries_.find(key) == entries_.end()) {
        entries_.clear();
    }
    entries_[key] = analysis;
}

/*
{
  "責務": {
    "size": "保存件数を返す"
  },
  "戻り値": {
    "count": "保存件数"
  }
}
*/
std::size_t MazeMemory::size() const noexcept {
    return entries_.size();
}

/*
{
  "責務": {
    "MazeEntranceEngine": "設定を保持して探索器を作る"
  },
  "引数": {
    "options": "探索の設定"
  },
  "戻り値": {
    "engine": "作った探索器"
  },
  "エラー": {
    "minimax_depth が1未満、default_node_limit が1未満、memory_capacity が0、reply_tolerance_cp が負なら std": ":invalid_argument"
  }
}
*/
MazeEntranceEngine::MazeEntranceEngine(MazeOptions options) : options_(options), memory_(options.memory_capacity) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options_.reply_tolerance_cp < 0) {
        throw std::invalid_argument("reply_tolerance_cp must not be negative");
    }
}

/*
{
  "責務": {
    "name": "Engineの表示名（Registry ID）を返す"
  },
  "戻り値": {
    "name": "変種の Registry ID"
  }
}
*/
std::string MazeEntranceEngine::name() const {
    return std::string(variant_registry_id(options_.variant));
}

/*
{
  "責務": {
    "search": "履歴なしで根手を選ぶ"
  },
  "処理": [
    "1: 履歴を空として本体へ渡す"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限"
  },
  "戻り値": {
    "result": "合法手・評価値・ノード数・深さ・説明"
  }
}
*/
shogi::SearchResult MazeEntranceEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return run_maze_search(options_, memory_, telemetry_, cancel_, position, std::span<const shogi::Position>{},
                           limits);
}

/*
{
  "責務": {
    "history_aware": "履歴つき探索を実装しているかを返す"
  },
  "戻り値": {
    "aware": "true"
  }
}
*/
bool MazeEntranceEngine::history_aware() const {
    return true;
}

/*
{
  "責務": {
    "search": "履歴つきの要求で根手を選ぶ（千日手の判定に履歴を使う）"
  },
  "処理": [
    "1: 履歴が空でなければ末尾が局面と一致するかを確かめる",
    "2: 本体へ渡す"
  ],
  "引数": {
    "request": "局面・制限・履歴"
  },
  "戻り値": {
    "result": "合法手・評価値・ノード数・深さ・説明"
  },
  "エラー": {
    "履歴が空でなく末尾が局面と一致しない時は std": ":invalid_argument"
  }
}
*/
shogi::SearchResult MazeEntranceEngine::search(const shogi::SearchRequest& request) {
    if (!request.history.positions.empty() &&
        !shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("history must end with the searched position");
    }
    return run_maze_search(options_, memory_, telemetry_, cancel_, request.position, request.history.positions,
                           request.limits);
}

/*
{
  "責務": {
    "request_cancel": "進行中と次の探索を中断する（合法手は返す）"
  },
  "処理": [
    "1: 中断の旗を立てる"
  ]
}
*/
void MazeEntranceEngine::request_cancel() noexcept {
    cancel_.store(true);
}

/*
{
  "責務": {
    "clear_cancel": "中断の旗を下ろす"
  }
}
*/
void MazeEntranceEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

/*
{
  "責務": {
    "last_telemetry": "直近の探索の計量を返す"
  },
  "戻り値": {
    "telemetry": "直近の計量（探索前は既定値）"
  }
}
*/
const MazeTelemetry& MazeEntranceEngine::last_telemetry() const noexcept {
    return telemetry_;
}

/*
{
  "責務": {
    "memory": "Maze Memory を読み取り専用で返す"
  },
  "戻り値": {
    "memory": "読み取り専用の Maze Memory"
  }
}
*/
const MazeMemory& MazeEntranceEngine::memory() const noexcept {
    return memory_;
}

} // namespace kadoka::maze
