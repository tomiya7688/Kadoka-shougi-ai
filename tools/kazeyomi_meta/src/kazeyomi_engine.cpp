#include "kadoka/kazeyomi/kazeyomi_engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::kazeyomi {

namespace {

/*
{
  "責務": { "kScoreScaleCp": "logit の差 1 を評価値 100 cp に写す倍率（暫定、#558）" }
}
*/
constexpr double kScoreScaleCp = 100.0;

/*
{
  "責務": { "kProbabilityFloor": "対数の計算で 0 に近づく確率を下から止める値（数値の安定のため、#558）" }
}
*/
constexpr double kProbabilityFloor = 1e-300;

/*
{
  "責務": { "ScoredMoves": "合法手ごとの特徴・logit・softmax の確率をまとめる" },
  "フィールド": {
    "features": "合法手ごとの特徴ベクトル。合法手の並びと同じ順",
    "logits": "合法手ごとの重みによる logit",
    "probs": "合法手ごとの softmax の確率"
  }
}
*/
struct ScoredMoves {
    std::vector<FeatureVector> features;
    std::vector<double> logits;
    std::vector<double> probs;
};

/*
{
  "責務": { "piece_value": "駒の種類から捕獲の価値を返す（駒の価値は 10 で割った値）" },
  "引数": { "type": "捕獲された駒の種類" },
  "戻り値": { "value": "正規化した駒の価値。空は 0" },
  "補足": [
    "仮の値。#558 で測定して決める（値は暫定。確定まで変えない）",
    "根拠: 歩 1、香・桂 3、銀 5、金 6、角 8、飛 10、成駒 6、馬 9、龍 12 は暫定の設定。既存の駒価値（tools/alpha_beta/src/alpha_beta_search.cpp、歩100 基準）とは桂（3 対 4）と馬（9 対 10）が異なる（#558）"
  ]
}
*/
// 仮の値。#558 で測定して決める（下の値は暫定で、根拠は上の補足を参照）
double piece_value(PieceType type) {
    switch (type) {
    case PieceType::None:
    case PieceType::King:
        return 0.0;
    case PieceType::Pawn:
        return 1.0;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3.0;
    case PieceType::Silver:
        return 5.0;
    case PieceType::Gold:
        return 6.0;
    case PieceType::Bishop:
        return 8.0;
    case PieceType::Rook:
        return 10.0;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6.0;
    case PieceType::Horse:
        return 9.0;
    case PieceType::Dragon:
        return 12.0;
    }
    return 0.0;
}

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "index_of_move": "合法手の列から指定の手の位置を探す" },
  "引数": { "moves": "合法手の列", "move": "探す手" },
  "戻り値": { "index": "見つかれば位置。無ければ空" }
}
*/
std::optional<std::size_t> index_of_move(const std::vector<Move>& moves, const Move& move) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (same_move(moves[i], move)) {
            return i;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "dot": "2つの特徴ベクトルの内積を返す" },
  "引数": { "a": "一方のベクトル", "b": "もう一方のベクトル" },
  "戻り値": { "value": "内積" }
}
*/
double dot(const FeatureVector& a, const FeatureVector& b) {
    double sum = 0.0;
    for (std::size_t k = 0; k < kFeatureCount; ++k) {
        sum += a[k] * b[k];
    }
    return sum;
}

/*
{
  "責務": { "score_moves": "合法手を特徴にし、重みの線形 softmax で確率を求める" },
  "処理": [
    "合法手ごとに特徴と logit を求める",
    "最大の logit を引いてから指数を取り、和で割って確率にする"
  ],
  "引数": {
    "position": "指す前の局面",
    "moves": "position の合法手",
    "theta": "評価する重み"
  },
  "戻り値": { "scored": "特徴・logit・確率" },
  "補足": ["合法手が空なら空の結果を返す"]
}
*/
ScoredMoves score_moves(const Position& position, const std::vector<Move>& moves, const FeatureVector& theta) {
    ScoredMoves scored;
    scored.features.reserve(moves.size());
    scored.logits.reserve(moves.size());
    double max_logit = 0.0;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        FeatureVector features = move_features(position, moves[i]);
        const double logit = dot(theta, features);
        if (i == 0 || logit > max_logit) {
            max_logit = logit;
        }
        scored.features.push_back(features);
        scored.logits.push_back(logit);
    }
    double total = 0.0;
    scored.probs.reserve(moves.size());
    for (const double logit : scored.logits) {
        const double weight = std::exp(logit - max_logit);
        scored.probs.push_back(weight);
        total += weight;
    }
    for (double& prob : scored.probs) {
        prob /= total;
    }
    return scored;
}

/*
{
  "責務": { "find_move_between": "局面から、指すと次の局面になる合法手を探す" },
  "処理": ["before の合法手を順に指し、after と盤面・持ち駒・手番が一致する手を返す"],
  "引数": {
    "before": "指す前の局面",
    "after": "指した後の局面"
  },
  "戻り値": { "move": "見つかれば合法手。無ければ空" }
}
*/
std::optional<Move> find_move_between(const Position& before, const Position& after) {
    for (const Move& move : generate_legal_moves(before)) {
        if (detail::same_position(before.after_move(move), after)) {
            return move;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "distance_from_theta0": "重みがメタ初期化からどれだけ離れたかを L2 距離で返す（過適応の目安）" },
  "引数": { "theta": "適応後の重み", "theta0": "メタ初期化の重み" },
  "戻り値": { "distance": "L2 距離" }
}
*/
double distance_from_theta0(const FeatureVector& theta, const FeatureVector& theta0) {
    double sum = 0.0;
    for (std::size_t k = 0; k < kFeatureCount; ++k) {
        const double diff = theta[k] - theta0[k];
        sum += diff * diff;
    }
    return std::sqrt(sum);
}

/*
{
  "責務": { "elapsed_over": "期限を過ぎたかを判定する" },
  "引数": { "deadline": "時刻の上限。空なら上限なし" },
  "戻り値": { "over": "上限があり、現在時刻が上限以上なら true" }
}
*/
bool elapsed_over(const std::optional<std::chrono::steady_clock::time_point>& deadline) {
    return deadline && std::chrono::steady_clock::now() >= *deadline;
}

/*
{
  "責務": { "GradientSum": "観測の集合から求めた平均勾配と、使った観測数・評価数をまとめる" },
  "フィールド": {
    "mean": "使えた観測の負の対数尤度の勾配の平均（E_p[φ] - φ(観測の手)）",
    "used": "合法手に観測の手が含まれ、勾配に入った観測の数",
    "evaluations": "評価した局面と手の数の合計（使った観測だけ数える）"
  }
}
*/
struct GradientSum {
    FeatureVector mean{};
    std::size_t used{0};
    std::uint64_t evaluations{0};
};

/*
{
  "責務": { "mean_nll_gradient": "観測の集合について、重み theta での負の対数尤度の平均勾配を求める" },
  "処理": [
    "各観測で合法手を列挙し、観測の手が無ければ飛ばす",
    "E_p[φ] - φ(観測の手) を集めて、使えた観測の数で割る"
  ],
  "引数": {
    "theta": "評価する重み",
    "observations": "観測の列"
  },
  "戻り値": { "sum": "平均勾配と使えた観測数、評価数" },
  "補足": ["使えた観測が 0 件なら mean は零ベクトル。呼び出し側で更新を省く（#558）"]
}
*/
GradientSum mean_nll_gradient(const FeatureVector& theta, std::span<const Observation> observations) {
    GradientSum sum;
    FeatureVector total{};
    for (const Observation& observation : observations) {
        const std::vector<Move> moves = generate_legal_moves(observation.position);
        const std::optional<std::size_t> index = index_of_move(moves, observation.move);
        if (!index) {
            continue;
        }
        const ScoredMoves scored = score_moves(observation.position, moves, theta);
        sum.evaluations += moves.size();
        FeatureVector expected{};
        for (std::size_t i = 0; i < moves.size(); ++i) {
            for (std::size_t k = 0; k < kFeatureCount; ++k) {
                expected[k] += scored.probs[i] * scored.features[i][k];
            }
        }
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            total[k] += expected[k] - scored.features[*index][k];
        }
        ++sum.used;
    }
    if (sum.used > 0) {
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            sum.mean[k] = total[k] / static_cast<double>(sum.used);
        }
    }
    return sum;
}

/*
{
  "責務": { "task_deadline": "task の時間予算と全体の時間上限の、早い方の時刻を返す" },
  "引数": { "time_budget_ms": "task の時間予算（ミリ秒）", "deadline": "全体の時間上限。空なら上限なし" },
  "戻り値": { "time": "適応の時間上限の時刻" }
}
*/
std::chrono::steady_clock::time_point
task_deadline(std::uint32_t time_budget_ms, const std::optional<std::chrono::steady_clock::time_point>& deadline) {
    const auto budget = std::chrono::steady_clock::now() + std::chrono::milliseconds(time_budget_ms);
    return deadline ? std::min(*deadline, budget) : budget;
}

/*
{
  "責務": { "NllSum": "観測の集合の負の対数尤度の合計と、使った観測数をまとめる" },
  "フィールド": { "nll": "負の対数尤度の合計", "used": "合法手に観測の手が含まれた観測の数" }
}
*/
struct NllSum {
    double nll{0.0};
    std::size_t used{0};
};

/*
{
  "責務": { "sum_nll": "観測の集合について、重み theta での負の対数尤度の合計を求める" },
  "引数": { "theta": "評価する重み", "observations": "観測の列" },
  "戻り値": { "sum": "合計と使えた観測数。合法手に無い観測の手は飛ばす" }
}
*/
NllSum sum_nll(const FeatureVector& theta, std::span<const Observation> observations) {
    NllSum sum;
    for (const Observation& observation : observations) {
        const std::vector<Move> moves = generate_legal_moves(observation.position);
        const std::optional<std::size_t> index = index_of_move(moves, observation.move);
        if (!index) {
            continue;
        }
        const ScoredMoves scored = score_moves(observation.position, moves, theta);
        sum.nll -= std::log(std::max(scored.probs[*index], kProbabilityFloor));
        ++sum.used;
    }
    return sum;
}

} // namespace

/*
{
  "責務": { "move_features": "指し手を、その手を指す側の視点の特徴ベクトルにする" },
  "処理": [
    "手番側の視点で捕獲の価値（駒の価値を10で割った値）を求める",
    "成りと駒打ちを 0 か 1 で求める",
    "前進量を、手番側の前進方向に沿って 8 で割って求める。駒打ちは 0",
    "着地が 3 から 7 の筋と段なら中央の着地を 1 とする"
  ],
  "引数": {
    "position": "指す前の局面。手番がこの手を指す側",
    "move": "合法手の1つ"
  },
  "戻り値": { "features": "特徴ベクトル。先後を入れ替えた局面でも、同じ視点なら同じ値になる" },
  "補足": ["盤面と手番だけを使い、独自の合法手生成をしない"]
}
*/
FeatureVector move_features(const Position& position, const Move& move) {
    FeatureVector features{};
    const Color mover = position.side_to_move();
    // 捕獲は相手の駒が着地点にあるときだけ価値を持つ
    if (!move.is_drop()) {
        const Piece& target = position.at(move.to);
        if (!target.empty() && target.color != mover) {
            features[0] = piece_value(target.type) / 10.0;
        }
    }
    features[1] = move.promote ? 1.0 : 0.0;
    features[2] = move.is_drop() ? 1.0 : 0.0;
    // 前進は手番側の進行方向（先手は段が減る向き）に沿って測る
    if (move.from) {
        const double forward = mover == Color::Black ? static_cast<double>(move.from->rank) - move.to.rank
                                                     : static_cast<double>(move.to.rank) - move.from->rank;
        features[3] = forward / 8.0;
    }
    const bool central = move.to.file >= 3 && move.to.file <= 7 && move.to.rank >= 3 && move.to.rank <= 7;
    features[4] = central ? 1.0 : 0.0;
    return features;
}

/*
{
  "責務": { "collect_support": "履歴から、相手が指した手の観測を新しい順に最大 max_count 件集める" },
  "処理": [
    "履歴の連続する2局面 (p_i-1, p_i) を、末尾から順に調べる",
    "p_i-1 の手番が root と同じ組は自分の手として読み飛ばす",
    "p_i-1 の合法手のうち、指すと p_i になる手を相手の手として観測にする",
    "max_count 件に達したら止める"
  ],
  "引数": {
    "history": "局面履歴。末尾は探索対象の局面",
    "root": "探索を依頼された側の手番。これと一致する手番の着手は観測にしない",
    "max_count": "観測の上限"
  },
  "戻り値": { "observations": "新しい順の観測" },
  "補足": ["履歴に相手の手が無いときは空を返す。その場合は適応を行わない"]
}
*/
std::vector<Observation> collect_support(std::span<const Position> history, Color root, std::size_t max_count) {
    std::vector<Observation> observations;
    for (std::size_t i = history.size(); i > 1 && observations.size() < max_count; --i) {
        const Position& before = history[i - 2];
        if (before.side_to_move() == root) {
            continue;
        }
        if (std::optional<Move> move = find_move_between(before, history[i - 1])) {
            observations.push_back(Observation{before, *move});
        }
    }
    return observations;
}

/*
{
  "責務": { "support_nll": "支持集合の観測について、重みのもとでの相手の手の負の対数尤度の合計を返す" },
  "処理": [
    "各観測の局面で合法手を列挙し、重みの線形 softmax の確率を求める",
    "観測された手の確率の対数を足し、符号を反転する"
  ],
  "引数": {
    "theta": "評価する重み",
    "support": "観測の列"
  },
  "戻り値": { "nll": "負の対数尤度の合計。観測が無ければ 0" },
  "補足": ["適応が損失を下げたかを単体試験で確かめるために公開する"]
}
*/
double support_nll(const FeatureVector& theta, std::span<const Observation> support) {
    return sum_nll(theta, support).nll;
}

/*
{
  "責務": { "adapt_weights": "内側ループとして、支持集合の負の対数尤度と L2 項の勾配で重みを適応させる" },
  "処理": [
    "ステップごとに中断旗と時間上限を確かめ、立っていれば途中の重みを返す",
    "各観測で E_p[φ] から観測の手の φ を引いたものを集めて平均する",
    "theta から学習率倍の平均勾配と L2 項（theta - theta0）を引く",
    "adapt_steps に達するか、使える観測が無ければ終える"
  ],
  "引数": {
    "support": "観測の列",
    "config": "適応の設定",
    "cancel": "中断旗",
    "deadline": "時間上限の時刻。空なら上限なし"
  },
  "戻り値": { "result": "適応後の重みと費用" },
  "副作用": { "状態": "なし。呼び出しごとに theta0 から始める" },
  "補足": ["adapt_steps が 0 なら theta0 をそのまま返す（ablation、#558）"]
}
*/
AdaptResult adapt_weights(std::span<const Observation> support, const KazeyomiConfig& config,
                          const std::atomic<bool>& cancel,
                          std::optional<std::chrono::steady_clock::time_point> deadline) {
    AdaptResult result;
    result.theta = config.theta0;
    for (std::uint32_t step = 0; step < config.adapt_steps; ++step) {
        // 各ステップの前に中断旗と時間上限を確かめる。途中の重みは返す
        if (cancel.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            break;
        }
        if (elapsed_over(deadline)) {
            result.timed_out = true;
            break;
        }
        const GradientSum gradient = mean_nll_gradient(result.theta, support);
        result.evaluations += gradient.evaluations;
        // 使える観測が無ければ、重みは変えずに終える
        if (gradient.used == 0) {
            break;
        }
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            const double regularized = gradient.mean[k] + config.l2_reg * (result.theta[k] - config.theta0[k]);
            result.theta[k] -= config.inner_lr * regularized;
        }
        ++result.steps;
    }
    return result;
}

/*
{
  "責務": { "split_support_query": "履歴から相手の手を新しい順に集め、新しい方を支持集合、続く古い方を問い合わせ集合に分ける" },
  "処理": [
    "collect_support で support_size + query_size 件まで集める",
    "新しい support_size 件を支持集合、残りを問い合わせ集合にする"
  ],
  "引数": {
    "history": "局面履歴。末尾は探索対象の局面",
    "root": "探索を依頼された側の手番",
    "support_size": "支持集合の件数の上限",
    "query_size": "問い合わせ集合の件数の上限"
  },
  "戻り値": { "split": "支持集合と問い合わせ集合。どちらも重ならない" },
  "補足": ["履歴の相手の手が足りなければ、問い合わせ集合が空になりうる"]
}
*/
SupportQuerySplit split_support_query(std::span<const Position> history, Color root, std::size_t support_size,
                                      std::size_t query_size) {
    std::vector<Observation> all = collect_support(history, root, support_size + query_size);
    SupportQuerySplit split;
    const std::size_t support_count = std::min(support_size, all.size());
    split.support.assign(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(support_count));
    split.query.assign(all.begin() + static_cast<std::ptrdiff_t>(support_count), all.end());
    return split;
}

/*
{
  "責務": { "outer_update": "各 task で支持集合に内側ループ適応し、問い合わせ集合の勾配の平均で theta0 を動かす（一次近似の外側ループ、#558）" },
  "処理": [
    "反復ごとに、各 task を現在の theta0 から adapt_weights で適応させる（task の時間上限を使う）",
    "適応後の重みで問い合わせ集合の平均勾配を求め、使えた task で平均する",
    "平均勾配に outer_lr を掛けて theta0 から引く",
    "中断旗または全体の時間上限に当たった反復は、その反復の更新を捨てて止まる"
  ],
  "引数": {
    "tasks": "外側ループに使う task の列",
    "config": "内側ループの設定。theta0 を出発点にする",
    "outer": "外側ループの反復回数と学習率",
    "cancel": "中断旗",
    "deadline": "全体の時間上限の時刻。空なら上限なし"
  },
  "戻り値": { "result": "更新後の theta0 と費用" },
  "副作用": { "状態": "なし。引数の設定を変えず、結果として新しい theta0 を返す" },
  "補足": [
    "一次近似（FOMAML 型）。内側の適応を通した二次の項は使わない（#558）",
    "task が空、または問い合わせ集合が空の反復は theta0 を変えない",
    "乱数は使わない。時間上限に当たる場合は結果が時間に依存する"
  ]
}
*/
OuterResult outer_update(std::span<const KazeyomiTask> tasks, const KazeyomiConfig& config, const OuterConfig& outer,
                         const std::atomic<bool>& cancel,
                         std::optional<std::chrono::steady_clock::time_point> deadline) {
    OuterResult result;
    result.theta0 = config.theta0;
    for (std::uint32_t step = 0; step < outer.outer_steps; ++step) {
        // 反復の前に中断旗と全体の時間上限を確かめる
        if (cancel.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            break;
        }
        if (elapsed_over(deadline)) {
            result.timed_out = true;
            break;
        }
        KazeyomiConfig step_config = config;
        step_config.theta0 = result.theta0;
        FeatureVector meta_gradient{};
        std::size_t used_tasks = 0;
        std::uint64_t step_evaluations = 0;
        bool interrupted = false;
        for (const KazeyomiTask& task : tasks) {
            if (cancel.load(std::memory_order_relaxed)) {
                result.cancelled = true;
                interrupted = true;
                break;
            }
            if (elapsed_over(deadline)) {
                result.timed_out = true;
                interrupted = true;
                break;
            }
            // task の時間上限は適応だけに使う。上限に当たった適応は、それまでの重みで問い合わせを採点する
            const AdaptResult adapted =
                adapt_weights(task.support, step_config, cancel, task_deadline(task.time_budget_ms, deadline));
            step_evaluations += adapted.evaluations;
            const GradientSum query = mean_nll_gradient(adapted.theta, task.query);
            step_evaluations += query.evaluations;
            if (query.used == 0) {
                continue;
            }
            for (std::size_t k = 0; k < kFeatureCount; ++k) {
                meta_gradient[k] += query.mean[k];
            }
            ++used_tasks;
        }
        // 最後の task の適応の後にも中断と時間上限を確かめ、止まった反復は更新を捨てる（theta0 は完了した反復だけで決まる）
        if (!interrupted && cancel.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            interrupted = true;
        } else if (!interrupted && elapsed_over(deadline)) {
            result.timed_out = true;
            interrupted = true;
        }
        if (interrupted) {
            break;
        }
        result.evaluations += step_evaluations;
        if (used_tasks == 0) {
            // 使える task が無い反復は theta0 を変えず、反復として数える
            ++result.steps;
            continue;
        }
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            result.theta0[k] -= outer.outer_lr * meta_gradient[k] / static_cast<double>(used_tasks);
        }
        result.tasks_used += used_tasks;
        ++result.steps;
    }
    return result;
}

/*
{
  "責務": { "build_tasks": "対局記録を1局1 task に分割し、支持か問い合わせが空の局は除外して数える（#558）" },
  "引数": { "games": "対局記録の列", "support_size": "支持集合の上限", "query_size": "問い合わせ集合の上限" },
  "戻り値": { "result": "task の列と除外数" }
}
*/
TaskBuildResult build_tasks(std::span<const KazeyomiGameRecord> games, std::size_t support_size,
                            std::size_t query_size) {
    TaskBuildResult result;
    for (const KazeyomiGameRecord& game : games) {
        SupportQuerySplit split = split_support_query(game.history, game.self, support_size, query_size);
        if (split.support.empty() || split.query.empty()) {
            ++result.skipped;
            continue;
        }
        result.tasks.push_back(KazeyomiTask{game.id, game.opponent, game.style, game.time_budget_ms,
                                            std::move(split.support), std::move(split.query)});
    }
    return result;
}

/*
{
  "責務": { "partition_tasks": "相手・戦型・時間予算のどれかが未見の指定に当たる task を未見側に分ける（#558）" },
  "引数": { "tasks": "分ける task の列", "holdout": "未見の指定" },
  "戻り値": { "partition": "学習側と未見側" }
}
*/
TaskPartition partition_tasks(std::span<const KazeyomiTask> tasks, const TaskHoldout& holdout) {
    TaskPartition partition;
    for (const KazeyomiTask& task : tasks) {
        const bool held_out =
            std::ranges::find(holdout.opponents, task.opponent) != holdout.opponents.end() ||
            std::ranges::find(holdout.styles, task.style) != holdout.styles.end() ||
            std::ranges::find(holdout.time_budgets_ms, task.time_budget_ms) != holdout.time_budgets_ms.end();
        (held_out ? partition.unseen : partition.seen).push_back(task);
    }
    return partition;
}

/*
{
  "責務": { "evaluate_adaptation": "task ごとに適応の前後の負の対数尤度と費用を測り、task で平均する（#558）" },
  "引数": { "tasks": "task の列", "config": "適応の設定", "cancel": "中断旗", "deadline": "全体の時間上限" },
  "戻り値": { "evaluation": "平均した指標と費用" }
}
*/
AdaptEvaluation evaluate_adaptation(std::span<const KazeyomiTask> tasks, const KazeyomiConfig& config,
                                    const std::atomic<bool>& cancel,
                                    std::optional<std::chrono::steady_clock::time_point> deadline) {
    AdaptEvaluation evaluation;
    // 中断か全体の時間上限に当たったかを記録して返す
    const auto interrupted = [&]() {
        evaluation.cancelled = cancel.load(std::memory_order_relaxed);
        evaluation.timed_out = !evaluation.cancelled && elapsed_over(deadline);
        return evaluation.cancelled || evaluation.timed_out;
    };
    for (const KazeyomiTask& task : tasks) {
        if (interrupted()) {
            break;
        }
        const AdaptResult adapted =
            adapt_weights(task.support, config, cancel, task_deadline(task.time_budget_ms, deadline));
        const NllSum support_before = sum_nll(config.theta0, task.support);
        const NllSum support_after = sum_nll(adapted.theta, task.support);
        const NllSum query_before = sum_nll(config.theta0, task.query);
        const NllSum query_after = sum_nll(adapted.theta, task.query);
        // 採点の後にも確かめ、止まった task は平均に入れない
        if (interrupted()) {
            break;
        }
        if (support_before.used == 0 || query_before.used == 0) {
            continue;
        }
        const double support_count = static_cast<double>(support_before.used);
        const double query_count = static_cast<double>(query_before.used);
        evaluation.support_nll_before += support_before.nll / support_count;
        evaluation.support_nll_after += support_after.nll / support_count;
        evaluation.query_nll_before += query_before.nll / query_count;
        evaluation.query_nll_after += query_after.nll / query_count;
        evaluation.shift += distance_from_theta0(adapted.theta, config.theta0);
        evaluation.evaluations += adapted.evaluations;
        evaluation.timed_out_tasks += adapted.timed_out ? 1 : 0;
        ++evaluation.tasks;
    }
    if (evaluation.tasks > 0) {
        const double count = static_cast<double>(evaluation.tasks);
        evaluation.support_nll_before /= count;
        evaluation.support_nll_after /= count;
        evaluation.query_nll_before /= count;
        evaluation.query_nll_after /= count;
        evaluation.shift /= count;
        evaluation.overfit_gap = (evaluation.support_nll_before - evaluation.support_nll_after) -
                                 (evaluation.query_nll_before - evaluation.query_nll_after);
    }
    return evaluation;
}

/*
{
  "責務": { "KazeyomiMetaEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "適応と予算の設定" }
}
*/
KazeyomiMetaEngine::KazeyomiMetaEngine(KazeyomiConfig config) : config_(config) {}

/*
{
  "責務": { "name": "個体名を返す" },
  "戻り値": { "name": "kazeyomi_meta_learning" }
}
*/
std::string KazeyomiMetaEngine::name() const {
    return "kazeyomi_meta_learning";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult KazeyomiMetaEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool KazeyomiMetaEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、相手の手の観測に実対局の履歴を使う" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult KazeyomiMetaEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで適応は打ち切られる" }
}
*/
void KazeyomiMetaEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void KazeyomiMetaEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool KazeyomiMetaEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "相手の手の支持集合で重みを適応させ、適応後の方策で最大の合法手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "履歴から相手の手の支持集合を集め、内側ループで重みを適応させる",
    "中断されていれば fallback を返す。そうでなければ適応後の logit が最大の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。time_limit は適応の時間上限、node_limit は使わない",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "探索結果。info に停止理由・支持数・ステップ数・重みのずれを書く" },
  "補足": [
    "nodes は適応と採点で評価した局面と手の数の合計（適応費用）",
    "時間上限で止まった適応は、それまでの重みで採点する（途中結果を使う）"
  ]
}
*/
SearchResult KazeyomiMetaEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                     std::span<const Position> history) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "kazeyomi_meta_learning model=v" + std::to_string(kModelVersion) + " stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "kazeyomi_meta_learning model=v" + std::to_string(kModelVersion) + " stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = 1;
    const Color root = position.side_to_move();
    std::optional<std::chrono::steady_clock::time_point> deadline;
    if (limits.time_limit) {
        deadline = started + *limits.time_limit;
    }
    const std::vector<Observation> support = collect_support(history, root, config_.support_size);
    const AdaptResult adapted = adapt_weights(support, config_, cancel_, deadline);
    result.nodes = adapted.evaluations;
    if (adapted.cancelled || cancel_requested()) {
        result.info = "kazeyomi_meta_learning model=v" + std::to_string(kModelVersion) +
                      " stop=cancel support=" + std::to_string(support.size());
        return result;
    }
    const ScoredMoves scored = score_moves(position, moves, adapted.theta);
    std::size_t best = 0;
    double mean_logit = 0.0;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        mean_logit += scored.logits[i];
        if (scored.logits[i] > scored.logits[best]) {
            best = i;
        }
    }
    mean_logit /= static_cast<double>(moves.size());
    result.best_move = moves[best];
    result.score_cp = static_cast<std::int32_t>(std::lround((scored.logits[best] - mean_logit) * kScoreScaleCp));
    result.nodes += moves.size();
    const std::string stop = adapted.timed_out ? "time_limit" : "done";
    result.info = "kazeyomi_meta_learning model=v" + std::to_string(kModelVersion) + " stop=" + stop +
                  " support=" + std::to_string(support.size()) + " adapt_steps=" + std::to_string(adapted.steps) +
                  " shift=" + std::to_string(distance_from_theta0(adapted.theta, config_.theta0));
    return result;
}

} // namespace kadoka::shogi::kazeyomi
