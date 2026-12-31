#include "kadoka/random_family/random_family.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::random_family {

namespace {

/* {"責務": "kRngVersion: 乱数の版。seed の作り方と抽選の仕組みの組を表し、記録が再現できるかの判定に使う", "補足": "seed は splitmix64 で混ぜ、抽選は mt19937_64 の出力を使う。正規分布は Box-Muller（対数と余弦の実装に依存する点は文書に記す）"} */
constexpr std::string_view kRngVersion = "splitmix64-seed+mt19937_64/v1";

/* {"責務": "kMaxSearchDepth: 探索の深さの上限（64）。1手の探索時間が際限なく伸びないよう、深さをこの値以下に抑える", "補足": "not_minus と同じ上限"} */
constexpr int kMaxSearchDepth = 64;

/* {"責務": "kSpecWeightScale: Dirichlet の割合を評価項目の整数の重みにする倍率（初期値、#352）", "補足": "重みは make_evaluator_from_spec の整数表記に合わせる。実測後に決める"} */
constexpr double kSpecWeightScale = 100.0;

/* {"責務": "kComponentMove: 手の抽選に使う構成要素の番号", "補足": "derive_seed の component_id。方式の乱数（予算・重み・人格・序盤）とは別の番号にする"} */
constexpr std::uint64_t kComponentMove = 1;
/* {"責務": "kComponentBudget: 探索量（深さ）の乱数の構成要素の番号", "補足": "局面ごとの seed を使う"} */
constexpr std::uint64_t kComponentBudget = 2;
/* {"責務": "kComponentPersona: 人格を選ぶ乱数の構成要素の番号", "補足": "対局開始時（手数0）の seed を使う"} */
constexpr std::uint64_t kComponentPersona = 3;
/* {"責務": "kComponentOpening: 序盤の手数を決める乱数の構成要素の番号", "補足": "対局開始時（手数0）の seed を使う"} */
constexpr std::uint64_t kComponentOpening = 4;

/* {"責務": "kComponentEvaluator: 対局ごとの評価項目の重みの乱数の構成要素の番号", "補足": "対局開始時（手数0）の seed を使う"} */
constexpr std::uint64_t kComponentEvaluator = 5;

/* {"責務": "CancelledSignal: 停止要求を select まで伝える内部の型", "補足": "外には出さず、select が stop_reason に変える"} */
struct CancelledSignal {};

/* {"責務": "kTermNames: 評価項目の ID（make_evaluator_from_spec の名前）。Dirichlet の成分と同じ順", "補足": "alpha_beta の評価項目6種と同じ名前"} */
constexpr std::array<std::string_view, 6> kTermNames = {"material",     "king_safety",  "mobility",
                                                        "piece_square", "pawn_advance", "hanging_piece"};

/* {"責務": "kDefaultEvalSpec: 既定の評価関数の spec（従来の KingSafetyEvaluator と同じ）", "補足": "alpha_beta の kDefaultEvalSpec を使う"} */
const std::string kDefaultSpec(alpha_beta::kDefaultEvalSpec);

/* {"責務": "PersonaSpec: 人格の名前と評価項目の spec（重み付き）を保持する", "フィールド": {"name": "人格の機械名", "spec": "評価項目の spec", "note": "初期値である旨と未実装の補足（#352）"}} */
struct PersonaSpec {
    std::string_view name;
    std::string_view spec;
    std::string_view note;
};

/* {"責務": "kPersonas: 人格の候補（Issue #352 の R10 の9種）。重みは初期値（#352）", "補足": "rare_move は希少手の選好を評価関数で表せないため、素材評価と同じ重みにする（希少性項は未実装、#352）"} */
constexpr std::array<PersonaSpec, 9> kPersonas = {{
    {"aggressive", "material=1,mobility=2,pawn_advance=1", "初期の重み（#352）"},
    {"defensive", "material=1,king_safety=3,hanging_piece=2", "初期の重み（#352）"},
    {"materialist", "material=3,king_safety=0,mobility=0,piece_square=0,pawn_advance=0,hanging_piece=0",
     "初期の重み（#352）"},
    {"king_safety", "material=1,king_safety=3", "初期の重み（#352）"},
    {"simplifier", "material=2,mobility=-1", "初期の重み（#352）"},
    {"complexity", "material=1,mobility=2,piece_square=2", "初期の重み（#352）"},
    {"fast_win", "material=2,pawn_advance=2", "初期の重み（#352）"},
    {"long_win", "material=1,piece_square=2,king_safety=1", "初期の重み（#352）"},
    {"rare_move", "material=1", "希少手の選好は未実装（#352）。素材評価のみ"},
}};

/* {"責務": "mix64: 64bit 値を splitmix64 の仕上げで混ぜる（小さな差も全ビットに広げる）", "処理": ["1: 定数を足す", "2: xor-shift と乗算を2段かける"], "引数": {"value": "混ぜる値"}, "戻り値": {"mixed": "混ぜた値"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/* {"責務": "next_unit: 乱数から [0, 1) の一様な実数を作る（53bit）", "処理": ["1: 上位53bitを 2^-53 倍する"], "引数": {"rng": "乱数生成器（進む）"}, "戻り値": {"unit": "[0,1) の値"}, "副作用": "rng が1つ進む", "エラー": "なし"} */
double next_unit(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/* {"責務": "next_positive_unit: 乱数から (0, 1] の一様な実数を作る（log に渡せる値）", "処理": ["1: [0,1) の値を 1 から引く"], "引数": {"rng": "乱数生成器（進む）"}, "戻り値": {"unit": "(0,1] の値"}, "副作用": "rng が1つ進む", "エラー": "なし"} */
double next_positive_unit(std::mt19937_64& rng) {
    return 1.0 - next_unit(rng);
}

/* {"責務": "next_normal: 標準正規分布の乱数を Box-Muller で作る", "処理": ["1: 2つの一様な実数を作る", "2: 対数と余弦で正規乱数を作る"], "引数": {"rng": "乱数生成器（進む）"}, "戻り値": {"value": "標準正規分布に従う値"}, "副作用": "rng が2つ進む", "エラー": "なし"} */
double next_normal(std::mt19937_64& rng) {
    const double u1 = next_positive_unit(rng);
    const double u2 = next_unit(rng);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * 3.14159265358979323846 * u2);
}

/* {"責務": "next_gamma: 形状 shape のガンマ乱数を Marsaglia-Tsang の方法で作る", "処理": ["1: shape が1未満なら shape+1 から作り、一様な累乗を掛ける", "2: 棄却法で正規乱数と一様乱数から作る"], "引数": {"rng": "乱数生成器（進む）", "shape": "形状（0より大きい）"}, "戻り値": {"value": "ガンマ分布に従う値（0以上）"}, "副作用": "rng が進む", "エラー": "なし"} */
double next_gamma(std::mt19937_64& rng, double shape) {
    if (shape < 1.0)
        return next_gamma(rng, shape + 1.0) * std::pow(next_positive_unit(rng), 1.0 / shape);
    const double d = shape - 1.0 / 3.0;
    const double c = 1.0 / std::sqrt(9.0 * d);
    for (;;) {
        const double x = next_normal(rng);
        double v = 1.0 + c * x;
        if (v <= 0.0)
            continue;
        v = v * v * v;
        const double u = next_unit(rng);
        if (u < 1.0 - 0.0331 * x * x * x * x)
            return d * v;
        if (u > 0.0 && std::log(u) < 0.5 * x * x + d * (1.0 - v + std::log(v)))
            return d * v;
    }
}

/* {"責務": "sample_dirichlet: Dirichlet 分布から重みの組（和が1）をサンプルする", "処理": ["1: 各 alpha についてガンマ乱数を作る", "2: 和で割って正規化する（和が0なら一様）"], "引数": {"rng": "乱数生成器（進む）", "alpha": "各成分のパラメータ（0より大きい）"}, "戻り値": {"weights": "成分ごとの重み（和は1）"}, "副作用": "rng が進む", "エラー": "なし"} */
std::vector<double> sample_dirichlet(std::mt19937_64& rng, const std::array<double, 6>& alpha) {
    std::vector<double> weights(alpha.size());
    double total = 0.0;
    for (std::size_t i = 0; i < alpha.size(); ++i) {
        weights[i] = next_gamma(rng, alpha[i]);
        total += weights[i];
    }
    if (total <= 0.0) {
        std::fill(weights.begin(), weights.end(), 1.0 / static_cast<double>(alpha.size()));
        return weights;
    }
    for (double& weight : weights)
        weight /= total;
    return weights;
}

/* {"責務": "sample_index: 確率分布と一様な実数から添字を1つ選ぶ（累積和で探す）", "処理": ["1: 確率を先頭から足し、u が累積を下回った添字を選ぶ", "2: 丸め誤差で届かなければ、正の確率の最後の添字を選ぶ"], "引数": {"probabilities": "確率分布（和が1）", "u": "[0,1) の一様な実数"}, "戻り値": {"index": "選んだ添字"}, "副作用": "なし", "エラー": "正の確率が1つも無ければ logic_error"} */
std::size_t sample_index(std::span<const double> probabilities, double u) {
    double cumulative = 0.0;
    std::size_t last_positive = probabilities.size();
    for (std::size_t i = 0; i < probabilities.size(); ++i) {
        if (probabilities[i] <= 0.0)
            continue;
        last_positive = i;
        cumulative += probabilities[i];
        if (u < cumulative)
            return i;
    }
    if (last_positive == probabilities.size())
        throw std::logic_error("probability distribution has no positive entry");
    return last_positive;
}

/* {"責務": "uniform_over: 真の候補だけに均等な確率を割り当てる", "処理": ["1: 真の数を数える", "2: 真の候補に 1/件数 を割り当てる"], "引数": {"mask": "候補ごとの対象の有無", "size": "全候補の数"}, "戻り値": {"probabilities": "全候補の長さの確率（対象が無ければ全て0）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> uniform_over(const std::vector<bool>& mask) {
    const auto count = static_cast<double>(std::count(mask.begin(), mask.end(), true));
    std::vector<double> probabilities(mask.size(), 0.0);
    if (count <= 0.0)
        return probabilities;
    for (std::size_t i = 0; i < mask.size(); ++i)
        if (mask[i])
            probabilities[i] = 1.0 / count;
    return probabilities;
}

/* {"責務": "mix_epsilon: 一様な抽選と基の分布を確率 epsilon で混ぜる（epsilon-greedy の形）", "処理": ["1: 全候補の一様分布に epsilon を掛ける", "2: 基の分布に 1-epsilon を掛けて足す"], "引数": {"base": "基の分布", "epsilon": "一様に抽選する確率（0以上1以下）"}, "戻り値": {"probabilities": "混ぜた分布"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> mix_epsilon(const std::vector<double>& base, double epsilon) {
    const auto n = static_cast<double>(base.size());
    std::vector<double> mixed(base.size());
    for (std::size_t i = 0; i < base.size(); ++i)
        mixed[i] = epsilon / n + (1.0 - epsilon) * base[i];
    return mixed;
}

/* {"責務": "validate_config: 設定の値が範囲内かを検査する", "処理": ["1: 探索の深さ・ノード上限・確率・温度・重みなどを範囲と照合する", "2: 範囲外があれば理由つきで例外にする"], "引数": {"config": "検査する設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外なら invalid_argument"} */
void validate_config(const RandomFamilyConfig& config) {
    const auto fail = [](const char* message) { throw std::invalid_argument(message); };
    const auto in_unit = [](double value) { return std::isfinite(value) && value >= 0.0 && value <= 1.0; };
    if (config.child_depth < 1 || config.child_depth > kMaxSearchDepth)
        fail("child_depth must be 1 or more and 64 or less");
    if (config.node_limit < 1)
        fail("node_limit must be 1 or more");
    if (!std::isfinite(config.softmax_temperature) || config.softmax_temperature < 0.0)
        fail("softmax_temperature must be 0 or more");
    if (config.top_k < 1)
        fail("top_k must be 1 or more");
    if (config.adaptive_margin < 0)
        fail("adaptive_margin must be 0 or more");
    if (!in_unit(config.epsilon))
        fail("epsilon must be 0 or more and 1 or less");
    if (!std::isfinite(config.rank_lambda) || config.rank_lambda < 0.0)
        fail("rank_lambda must be 0 or more");
    if (!std::isfinite(config.confidence_scale) || config.confidence_scale <= 0.0)
        fail("confidence_scale must be greater than 0");
    if (!in_unit(config.confidence_max_epsilon))
        fail("confidence_max_epsilon must be 0 or more and 1 or less");
    for (const double value : config.phase_epsilon)
        if (!in_unit(value))
            fail("phase_epsilon must be 0 or more and 1 or less");
    if (config.opening_plies_end < 0 || config.endgame_start_ply < 0)
        fail("phase boundaries must be 0 or more");
    if (config.budget_min_depth < 1 || config.budget_max_depth > kMaxSearchDepth ||
        config.budget_min_depth > config.budget_max_depth)
        fail("budget depths must satisfy 1 <= min <= max <= 64");
    for (const double value : config.evaluator_alpha)
        if (!std::isfinite(value) || value <= 0.0)
            fail("evaluator_alpha must be greater than 0");
    if (config.opening_min_plies < 0 || config.opening_max_plies < config.opening_min_plies)
        fail("opening plies must satisfy 0 <= min <= max");
    for (const int ply : config.branch_plies)
        if (ply < 0)
            fail("branch_plies must be 0 or more");
    if (!std::isfinite(config.decay_half_games) || config.decay_half_games <= 0.0)
        fail("decay_half_games must be greater than 0");
    if (!in_unit(config.confidence_disagreement_weight))
        fail("confidence_disagreement_weight must be 0 or more and 1 or less");
    for (const std::string& spec : config.confidence_disagreement_specs) {
        if (spec.find(';') != std::string::npos)
            fail("confidence_disagreement_specs must not contain ';'");
        (void)alpha_beta::make_evaluator_from_spec(spec);
    }
    if (config.rare_move_bonus < 0)
        fail("rare_move_bonus must be 0 or more");
    if (config.opening_temperature &&
        (!std::isfinite(*config.opening_temperature) || *config.opening_temperature < 0.0))
        fail("opening_temperature must be 0 or more");
}

/* {"責務": "phase_of: 手数から局面の段階を決める", "処理": ["1: 手数が序盤の終わりより小さければ序盤", "2: 終盤の始まり以上なら終盤", "3: それ以外は中盤"], "引数": {"config": "段階の境界を持つ設定", "ply": "手数"}, "戻り値": {"phase": "段階"}, "副作用": "なし", "エラー": "なし"} */
GamePhase phase_of(const RandomFamilyConfig& config, int ply) {
    if (ply < config.opening_plies_end)
        return GamePhase::Opening;
    if (ply >= config.endgame_start_ply)
        return GamePhase::Endgame;
    return GamePhase::Middlegame;
}

/* {"責務": "phase_name: 段階の英小文字の名前を返す（記録用）", "処理": ["1: 段階を名前へ変換する"], "引数": {"phase": "段階"}, "戻り値": {"name": "名前"}, "副作用": "なし", "エラー": "なし"} */
std::string_view phase_name(GamePhase phase) {
    switch (phase) {
    case GamePhase::Opening:
        return "opening";
    case GamePhase::Middlegame:
        return "middlegame";
    case GamePhase::Endgame:
        return "endgame";
    }
    return "unknown";
}

/* {"責務": "location_name: 乱数の場所の英小文字の名前を返す（記録と対応表用）", "処理": ["1: 場所を名前へ変換する"], "引数": {"location": "乱数の場所"}, "戻り値": {"name": "名前"}, "副作用": "なし", "エラー": "なし"} */
std::string_view location_name(RandomnessLocation location) {
    switch (location) {
    case RandomnessLocation::LegalMove:
        return "legal_move";
    case RandomnessLocation::FilteredCandidate:
        return "filtered_candidate";
    case RandomnessLocation::ScoreToProbability:
        return "score_to_probability";
    case RandomnessLocation::CandidateRank:
        return "candidate_rank";
    case RandomnessLocation::UncertaintyResponse:
        return "uncertainty_response";
    case RandomnessLocation::GamePhase:
        return "game_phase";
    case RandomnessLocation::SearchCompute:
        return "search_compute";
    case RandomnessLocation::EvaluatorWeights:
        return "evaluator_weights";
    case RandomnessLocation::Objective:
        return "objective";
    case RandomnessLocation::Opening:
        return "opening";
    case RandomnessLocation::BranchPoint:
        return "branch_point";
    }
    return "unknown";
}

/* {"責務": "Scored: 候補ごとの評価値（手番側の視点）と確定の有無、使った探索ノード数を保持する", "フィールド": {"score": "候補ごとの評価値（未確定は0）", "complete": "候補ごとに評価が確定したか", "nodes": "使った探索ノード数の合計"}} */
struct Scored {
    std::vector<int> score{};
    std::vector<bool> complete{};
    std::uint64_t nodes = 0;
};

/* {"責務": "score_candidates: 各合法手を着手後の局面で depth の αβ探索し、手番側の視点の評価値を求める（not_minus と同じ規則）", "処理": ["1: 相手に合法手が無ければ詰みの評価値として確定する", "2: 指定の深さまで探索できた時だけ確定し、評価値の符号を反転する"], "引数": {"position": "根の局面", "moves": "評価する合法手", "evaluator": "評価関数", "depth": "子局面の探索深さ", "node_limit": "探索ノード数の上限", "control": "停止要求"}, "戻り値": {"scored": "候補ごとの評価と確定の有無、探索ノード数"}, "副作用": "なし", "エラー": "停止要求があれば CancelledSignal"} */
Scored score_candidates(const shogi::Position& position, const std::vector<shogi::Move>& moves,
                        const alpha_beta::Evaluator& evaluator, int depth, std::int64_t node_limit,
                        const SelectionControl& control) {
    Scored scored;
    scored.score.resize(moves.size(), 0);
    scored.complete.resize(moves.size(), false);
    const alpha_beta::AlphaBetaSearch searcher(evaluator);
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (control.should_stop && control.should_stop())
            throw CancelledSignal{};
        const shogi::Position child = position.after_move(moves[i]);
        /* 相手に合法手が無い時は、この着手で詰んでいるため評価は確定している。 */
        if (shogi::generate_legal_moves(child).empty()) {
            scored.score[i] = alpha_beta::kMateScore;
            scored.complete[i] = true;
            continue;
        }
        alpha_beta::SearchOptions options;
        options.max_depth = depth;
        options.node_limit = node_limit;
        const alpha_beta::SearchResult found = searcher.search(child, options);
        scored.nodes += found.nodes;
        /* 指定の深さまで完了した時だけ確定させる。ノード上限で切れた値は確定しない。 */
        if (found.depth_reached == depth) {
            scored.score[i] = -found.score;
            scored.complete[i] = true;
        }
    }
    return scored;
}

/* {"責務": "greedy_distribution: 確定した候補の最大評価の手に均等な確率を割り当てる（同点は均等）", "処理": ["1: 確定した候補の最大評価を求める", "2: 最大評価の候補に均等な確率を割り当てる", "3: 確定した候補が無ければ全候補の一様分布にし、fallback を true にする"], "引数": {"scored": "候補の評価", "fallback": "代わりの分布を使ったかを返す"}, "戻り値": {"probabilities": "全候補の長さの確率"}, "副作用": "fallback に結果を書く", "エラー": "なし"} */
std::vector<double> greedy_distribution(const Scored& scored, bool& fallback) {
    std::optional<int> best;
    for (std::size_t i = 0; i < scored.score.size(); ++i)
        if (scored.complete[i] && (!best || scored.score[i] > *best))
            best = scored.score[i];
    if (!best) {
        fallback = true;
        return std::vector<double>(scored.score.size(), 1.0 / static_cast<double>(scored.score.size()));
    }
    std::vector<bool> mask(scored.score.size(), false);
    for (std::size_t i = 0; i < scored.score.size(); ++i)
        mask[i] = scored.complete[i] && scored.score[i] == *best;
    return uniform_over(mask);
}

/* {"責務": "complete_subset: 確定した候補の評価値と添字を、生成順のまま集める", "処理": ["1: 確定した候補を順に取り出す"], "引数": {"scored": "候補の評価"}, "戻り値": {"values": "評価値の列", "indices": "元の添字の列"}, "副作用": "なし", "エラー": "なし"} */
std::pair<std::vector<int>, std::vector<std::size_t>> complete_subset(const Scored& scored) {
    std::vector<int> values;
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < scored.score.size(); ++i) {
        if (!scored.complete[i])
            continue;
        values.push_back(scored.score[i]);
        indices.push_back(i);
    }
    return {values, indices};
}

/* {"責務": "best_gap: 確定した候補の最善と次善の評価差を返す", "処理": ["1: 評価を大きい順に並べて先頭2件の差を取る"], "引数": {"scored": "候補の評価"}, "戻り値": {"gap": "差（確定が1件以下なら0）"}, "副作用": "なし", "エラー": "なし"} */
double best_gap(const Scored& scored) {
    auto [values, indices] = complete_subset(scored);
    std::sort(values.begin(), values.end(), std::greater<int>());
    return values.size() >= 2 ? static_cast<double>(values[0] - values[1]) : 0.0;
}

/* {"責務": "expand_subset: 確定した候補の並びの確率を、全候補の長さの確率へ広げる", "処理": ["1: 全候補の長さの0の列を作る", "2: 添字の位置に対応する確率を入れる"], "引数": {"size": "全候補の数", "indices": "元の添字の列", "compact": "確定した候補の確率"}, "戻り値": {"probabilities": "全候補の長さの確率"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> expand_subset(std::size_t size, const std::vector<std::size_t>& indices,
                                  const std::vector<double>& compact) {
    std::vector<double> probabilities(size, 0.0);
    for (std::size_t i = 0; i < indices.size(); ++i)
        probabilities[indices[i]] = compact[i];
    return probabilities;
}

/* {"責務": "record_value: 方式がサンプルした値を記録に加える", "処理": ["1: 名前と値の組を末尾に足す"], "引数": {"trace": "記録（変更される）", "name": "値の名前", "value": "値"}, "戻り値": {}, "副作用": "trace の sampled_values が増える", "エラー": "なし"} */
void record_value(DecisionTrace& trace, std::string name, double value) {
    trace.sampled_values.emplace_back(std::move(name), value);
}

/* {"責務": "evaluate_recorded: 評価を行い、探索ノード数を記録に加える", "処理": ["1: score_candidates を呼ぶ", "2: 使ったノード数を trace.nodes に加える"], "引数": {"control": "停止要求", "trace": "記録（変更される）", "position": "根の局面", "evaluator": "評価関数", "depth": "探索の深さ", "node_limit": "ノード上限"}, "戻り値": {"scored": "候補の評価"}, "副作用": "trace.nodes が増える", "エラー": "なし"} */
Scored evaluate_recorded(const SelectionControl& control, DecisionTrace& trace, const shogi::Position& position,
                         const alpha_beta::Evaluator& evaluator, int depth, std::int64_t node_limit) {
    Scored scored = score_candidates(position, trace.candidates, evaluator, depth, node_limit, control);
    trace.nodes += scored.nodes;
    return scored;
}

/* {"責務": "spec_from_weights: Dirichlet の重みを評価項目の spec 文字列にする（#352）", "処理": ["1: 各重みを初期値の倍率で整数にする", "2: 項目名=重み の形でカンマ区切りにする"], "引数": {"weights": "項目ごとの割合（kTermNames と同じ順）"}, "戻り値": {"spec": "評価項目の spec"}, "副作用": "なし", "エラー": "なし"} */
std::string spec_from_weights(const std::vector<double>& weights) {
    std::string spec;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (i > 0)
            spec += ',';
        spec += std::string(kTermNames[i]) + "=" + std::to_string(std::llround(weights[i] * kSpecWeightScale));
    }
    return spec;
}

/* {"責務": "build_distribution: 方式ごとに候補の確率分布を作る。必要な乱数のサンプルと評価も行う", "処理": ["1: 方式ごとの評価と条件を行い、確率分布を作る", "2: 必要な値は trace の sampled_values に記録する", "3: 評価を行った時は scored に結果を入れる"], "引数": {"config": "設定", "position": "局面", "ply": "手数", "rng": "手の抽選に使う乱数（進む）", "trace": "記録（変更される）", "scored": "評価の結果（評価していなければ空のまま）", "control": "停止要求と手の出現数"}, "戻り値": {"probabilities": "候補ごとの確率（候補の生成順）"}, "副作用": "rng・trace・scored が変わる", "エラー": "なし"} */
std::vector<double> build_distribution(const RandomFamilyConfig& config, const shogi::Position& position, int ply,
                                       std::mt19937_64& rng, DecisionTrace& trace, Scored& scored,
                                       const SelectionControl& control) {
    const std::size_t n = trace.candidates.size();
    const auto default_evaluator = alpha_beta::make_evaluator_from_spec(kDefaultSpec);
    bool fallback = false;

    switch (config.family) {
    case Family::Uniform:
        return std::vector<double>(n, 1.0 / static_cast<double>(n));

    case Family::RandomAvoid: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        const int threshold = blunder_threshold(config.avoid_preset);
        record_value(trace, "blunder_threshold", threshold);
        std::vector<bool> mask(n, false);
        for (std::size_t i = 0; i < n; ++i)
            mask[i] = scored.complete[i] && scored.score[i] >= -threshold;
        if (std::none_of(mask.begin(), mask.end(), [](bool m) { return m; }))
            return greedy_distribution(scored, trace.fallback);
        return uniform_over(mask);
    }

    case Family::Softmax: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        record_value(trace, "temperature", config.softmax_temperature);
        const auto [values, indices] = complete_subset(scored);
        if (values.empty())
            return greedy_distribution(scored, trace.fallback);
        return expand_subset(n, indices, softmax_distribution(values, config.softmax_temperature));
    }

    case Family::TopK: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        const auto [values, indices] = complete_subset(scored);
        if (values.empty())
            return greedy_distribution(scored, trace.fallback);
        int k = config.top_k;
        if (config.adaptive_top_k) {
            /* 最善との差が adaptive_margin 以内の候補数を K にする（最低1）。 */
            const int best = *std::max_element(values.begin(), values.end());
            k = static_cast<int>(
                std::count_if(values.begin(), values.end(), [&](int v) { return v >= best - config.adaptive_margin; }));
            k = std::max(k, 1);
        }
        record_value(trace, "k", k);
        return expand_subset(n, indices, top_k_distribution(values, k));
    }

    case Family::EpsilonGreedy: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        double epsilon = config.epsilon;
        switch (config.schedule) {
        case ScheduleKind::Fixed:
            break;
        case ScheduleKind::Phase:
            epsilon = config.phase_epsilon[static_cast<std::size_t>(phase_of(config, ply))];
            break;
        case ScheduleKind::Confidence:
            epsilon =
                config.confidence_max_epsilon * config.confidence_scale / (config.confidence_scale + best_gap(scored));
            break;
        case ScheduleKind::Decay:
            epsilon = config.epsilon / (1.0 + static_cast<double>(config.completed_games) / config.decay_half_games);
            record_value(trace, "completed_games", static_cast<double>(config.completed_games));
            break;
        }
        record_value(trace, "epsilon", epsilon);
        return mix_epsilon(greedy_distribution(scored, trace.fallback), epsilon);
    }

    case Family::RankRandom: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        record_value(trace, "lambda", config.rank_lambda);
        const auto [values, indices] = complete_subset(scored);
        if (values.empty())
            return greedy_distribution(scored, trace.fallback);
        return expand_subset(n, indices, rank_distribution(values, config.rank_lambda));
    }

    case Family::ConfidenceRandom: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        // 最善と次善の差（gap）が小さいほど、また評価器の最善手が割れるほど、一様抽選の確率を上げる。
        const double gap = best_gap(scored);
        record_value(trace, "gap", gap);
        double uncertainty = config.confidence_scale / (config.confidence_scale + gap);
        if (!config.confidence_disagreement_specs.empty()) {
            std::vector<std::uint64_t> best_keys;
            for (const std::string& spec : config.confidence_disagreement_specs) {
                const auto evaluator = alpha_beta::make_evaluator_from_spec(spec);
                const Scored other =
                    evaluate_recorded(control, trace, position, *evaluator, config.child_depth, config.node_limit);
                // 確定した最善手（同点は生成順の先）を、その評価器の票とする。
                std::optional<std::size_t> best;
                for (std::size_t i = 0; i < n; ++i)
                    if (other.complete[i] && (!best || other.score[i] > other.score[*best]))
                        best = i;
                if (best)
                    best_keys.push_back(*best);
            }
            const double disagreement = disagreement_score(best_keys);
            record_value(trace, "disagreement", disagreement);
            uncertainty = (1.0 - config.confidence_disagreement_weight) * uncertainty +
                          config.confidence_disagreement_weight * disagreement;
        }
        const double epsilon = config.confidence_max_epsilon * uncertainty;
        record_value(trace, "epsilon", epsilon);
        return mix_epsilon(greedy_distribution(scored, trace.fallback), epsilon);
    }

    case Family::PhaseRandom: {
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        const auto index = static_cast<std::size_t>(phase_of(config, ply));
        const double epsilon = config.phase_epsilon[index];
        record_value(trace, "epsilon", epsilon);
        return mix_epsilon(greedy_distribution(scored, trace.fallback), epsilon);
    }

    case Family::SearchBudgetRandom: {
        /* 着手ごとに探索の深さを [min, max] から一様に決め、その深さの評価で最善を選ぶ。 */
        std::mt19937_64 budget_rng(derive_seed(config.global_seed, config.participant_id, config.game_id,
                                               static_cast<std::uint64_t>(ply), kComponentBudget));
        const int span = config.budget_max_depth - config.budget_min_depth + 1;
        const int offset = std::min(static_cast<int>(next_unit(budget_rng) * span), span - 1);
        const int depth = config.budget_min_depth + offset;
        record_value(trace, "depth", depth);
        scored = evaluate_recorded(control, trace, position, *default_evaluator, depth, config.node_limit);
        return greedy_distribution(scored, trace.fallback);
    }

    case Family::EvaluatorMix: {
        /* 評価項目の重みを Dirichlet からサンプルし、その重み付き和で最善を選ぶ（毎回の決定で重みが変わる）。 */
        // 対局ごとの指定なら、手数0の seed の専用乱数から重みを作る。
        std::mt19937_64 game_rng(
            derive_seed(config.global_seed, config.participant_id, config.game_id, 0, kComponentEvaluator));
        const std::vector<double> weights =
            sample_dirichlet(config.evaluator_sample_per_game ? game_rng : rng, config.evaluator_alpha);
        for (std::size_t i = 0; i < weights.size(); ++i)
            record_value(trace, "weight_" + std::string(kTermNames[i]), weights[i]);
        const std::string spec = spec_from_weights(weights);
        const auto evaluator = alpha_beta::make_evaluator_from_spec(spec);
        scored = evaluate_recorded(control, trace, position, *evaluator, config.child_depth, config.node_limit);
        return greedy_distribution(scored, trace.fallback);
    }

    case Family::Persona: {
        /* 対局開始時（手数0）の seed で人格を1つ選ぶ。対局中は同じ人格を使う。 */
        const std::uint64_t seed =
            derive_seed(config.global_seed, config.participant_id, config.game_id, 0, kComponentPersona);
        const std::size_t index = static_cast<std::size_t>(seed % kPersonas.size());
        record_value(trace, "persona_index", static_cast<double>(index));
        const auto evaluator = alpha_beta::make_evaluator_from_spec(std::string(kPersonas[index].spec));
        scored = evaluate_recorded(control, trace, position, *evaluator, config.child_depth, config.node_limit);
        if (kPersonas[index].name == "rare_move" && control.move_count) {
            // 抽選用の評価にだけ希少度の加点を足し、記録の評価（regret の基準）は変えない。
            std::vector<std::size_t> counts;
            for (const shogi::Move& move : trace.candidates)
                counts.push_back(control.move_count(move));
            const std::vector<double> rarity = move_rarity_scores(counts);
            Scored preferred = scored;
            for (std::size_t i = 0; i < n; ++i)
                preferred.score[i] += static_cast<int>(std::llround(rarity[i] * config.rare_move_bonus));
            record_value(trace, "rare_move_bonus", config.rare_move_bonus);
            return greedy_distribution(preferred, trace.fallback);
        }
        return greedy_distribution(scored, trace.fallback);
    }

    case Family::OpeningRandom: {
        /* 対局開始時（手数0）の seed で序盤の手数 N を決め、手数 N 未満は一様、以後は最善を選ぶ。 */
        std::mt19937_64 opening_rng(
            derive_seed(config.global_seed, config.participant_id, config.game_id, 0, kComponentOpening));
        const int span = config.opening_max_plies - config.opening_min_plies + 1;
        const int offset = std::min(static_cast<int>(next_unit(opening_rng) * span), span - 1);
        const int opening_plies = config.opening_min_plies + offset;
        record_value(trace, "opening_plies", opening_plies);
        if (ply < opening_plies) {
            if (!config.opening_temperature)
                return std::vector<double>(n, 1.0 / static_cast<double>(n));
            // 重み付きの序盤: 評価値の Softmax から抽選する。
            scored =
                evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
            record_value(trace, "temperature", *config.opening_temperature);
            const auto [values, indices] = complete_subset(scored);
            if (values.empty())
                return greedy_distribution(scored, trace.fallback);
            return expand_subset(n, indices, softmax_distribution(values, *config.opening_temperature));
        }
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        return greedy_distribution(scored, trace.fallback);
    }

    case Family::BranchRandom: {
        /* 指定の分岐手数だけ上位K手から一様に選び、それ以外は最善を選ぶ。定跡からの分岐検出は未実装（#352）。 */
        scored = evaluate_recorded(control, trace, position, *default_evaluator, config.child_depth, config.node_limit);
        const bool branch =
            std::find(config.branch_plies.begin(), config.branch_plies.end(), ply) != config.branch_plies.end();
        record_value(trace, "branch", branch ? 1.0 : 0.0);
        if (!branch)
            return greedy_distribution(scored, trace.fallback);
        const auto [values, indices] = complete_subset(scored);
        if (values.empty())
            return greedy_distribution(scored, trace.fallback);
        return expand_subset(n, indices, top_k_distribution(values, config.top_k));
    }
    }
    throw std::logic_error("unknown random family");
}

} /* namespace */

namespace {

/* {"責務": "kAvoidNames・kScheduleNames: 列挙値の保存名（列挙の定義順）", "補足": "config map の読み書きで使う"} */
constexpr std::array<std::string_view, 3> kAvoidNames = {"loose", "standard", "strict"};
constexpr std::array<std::string_view, 4> kScheduleNames = {"fixed", "phase", "confidence", "decay"};

/* {"責務": "number_text: 数値を往復で同じ値に戻る文字列にする", "引数": {"value": "数値"}, "戻り値": {"text": "文字列"}, "副作用": "なし", "エラー": "なし"} */
template <typename T> std::string number_text(T value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/* {"責務": "list_text: 列を区切り文字でつないだ文字列にする", "引数": {"values": "数値か文字列の列", "separator": "区切り文字"}, "戻り値": {"text": "文字列"}, "副作用": "なし", "エラー": "なし"} */
template <typename Container> std::string list_text(const Container& values, char separator) {
    std::string text;
    for (const auto& value : values) {
        if (!text.empty())
            text += separator;
        text += number_text(value);
    }
    return text;
}

/* {"責務": "split_text: 区切り文字で文字列を分ける", "引数": {"text": "文字列", "separator": "区切り文字"}, "戻り値": {"parts": "分けた列（空文字列なら空）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::string> split_text(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::istringstream in(text);
    for (std::string part; std::getline(in, part, separator);)
        parts.push_back(part);
    return parts;
}

/* {"責務": "parse_number: 文字列全体を数値にする", "引数": {"text": "文字列"}, "戻り値": {"value": "数値"}, "副作用": "なし", "エラー": "全体が数値でなければ invalid_argument"} */
template <typename T> T parse_number(const std::string& text) {
    T value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::invalid_argument("not a number: " + text);
    return value;
}

/* {"責務": "parse_bool: true か false を読む", "引数": {"text": "文字列"}, "戻り値": {"value": "真偽"}, "副作用": "なし", "エラー": "他の値は invalid_argument"} */
bool parse_bool(const std::string& text) {
    if (text != "true" && text != "false")
        throw std::invalid_argument("not a boolean: " + text);
    return text == "true";
}

/* {"責務": "parse_name: 名前の表から列挙値の番号を引く", "引数": {"names": "定義順の名前", "text": "名前"}, "戻り値": {"index": "番号"}, "副作用": "なし", "エラー": "表に無ければ invalid_argument"} */
template <std::size_t N> std::size_t parse_name(const std::array<std::string_view, N>& names, const std::string& text) {
    for (std::size_t i = 0; i < N; ++i)
        if (names[i] == text)
            return i;
    throw std::invalid_argument("unknown name: " + text);
}

/* {"責務": "parse_fixed: 固定長の実数の列をカンマ区切りから読む", "引数": {"text": "文字列", "target": "書き込み先"}, "戻り値": {}, "副作用": "target が変わる", "エラー": "件数違いは invalid_argument"} */
template <std::size_t N> void parse_fixed(const std::string& text, std::array<double, N>& target) {
    const auto parts = split_text(text, ',');
    if (parts.size() != N)
        throw std::invalid_argument("wrong number of values: " + text);
    for (std::size_t i = 0; i < N; ++i)
        target[i] = parse_number<double>(parts[i]);
}

} // namespace

/* {"責務": "phase_epsilon_preset: preset に対応する段階ごとの epsilon を返す", "引数": {"preset": "preset"}, "戻り値": {"epsilon": "序盤・中盤・終盤の epsilon（仮の値、#352）"}, "副作用": "なし", "エラー": "なし"} */
std::array<double, 3> phase_epsilon_preset(PhasePreset preset) {
    switch (preset) {
    case PhasePreset::ExploreOpening:
        return {0.3, 0.1, 0.0};
    case PhasePreset::ExploreEndgame:
        return {0.0, 0.1, 0.3};
    case PhasePreset::OpeningOnly:
        return {0.3, 0.0, 0.0};
    case PhasePreset::MiddlegameOnly:
        return {0.0, 0.3, 0.0};
    case PhasePreset::EndgameOnly:
        return {0.0, 0.0, 0.3};
    }
    return {0.0, 0.0, 0.0};
}

/* {"責務": "config_to_map: 再現に効く全設定を名前と値の map にする", "処理": ["1: 全項目を文字列にする", "2: 対局ごとの値は入れない"], "引数": {"config": "設定"}, "戻り値": {"map": "名前と値"}, "副作用": "なし", "エラー": "なし"} */
std::map<std::string, std::string> config_to_map(const RandomFamilyConfig& config) {
    return {
        {"family", std::string(family_name(config.family))},
        {"global_seed", number_text(config.global_seed)},
        {"child_depth", number_text(config.child_depth)},
        {"node_limit", number_text(config.node_limit)},
        {"avoid_preset", std::string(kAvoidNames[static_cast<std::size_t>(config.avoid_preset)])},
        {"softmax_temperature", number_text(config.softmax_temperature)},
        {"top_k", number_text(config.top_k)},
        {"adaptive_top_k", config.adaptive_top_k ? "true" : "false"},
        {"adaptive_margin", number_text(config.adaptive_margin)},
        {"epsilon", number_text(config.epsilon)},
        {"rank_lambda", number_text(config.rank_lambda)},
        {"confidence_scale", number_text(config.confidence_scale)},
        {"confidence_max_epsilon", number_text(config.confidence_max_epsilon)},
        {"phase_epsilon", list_text(config.phase_epsilon, ',')},
        {"opening_plies_end", number_text(config.opening_plies_end)},
        {"endgame_start_ply", number_text(config.endgame_start_ply)},
        {"budget_min_depth", number_text(config.budget_min_depth)},
        {"budget_max_depth", number_text(config.budget_max_depth)},
        {"evaluator_alpha", list_text(config.evaluator_alpha, ',')},
        {"opening_min_plies", number_text(config.opening_min_plies)},
        {"opening_max_plies", number_text(config.opening_max_plies)},
        {"branch_plies", list_text(config.branch_plies, ',')},
        {"schedule", std::string(kScheduleNames[static_cast<std::size_t>(config.schedule)])},
        {"decay_half_games", number_text(config.decay_half_games)},
        {"confidence_disagreement_specs", list_text(config.confidence_disagreement_specs, ';')},
        {"confidence_disagreement_weight", number_text(config.confidence_disagreement_weight)},
        {"evaluator_sample_per_game", config.evaluator_sample_per_game ? "true" : "false"},
        {"rare_move_bonus", number_text(config.rare_move_bonus)},
        {"opening_temperature", config.opening_temperature ? number_text(*config.opening_temperature) : ""},
    };
}

/* {"責務": "config_from_map: map から設定を組み立てて検証する", "処理": ["1: 既定値を上書きする", "2: validate_config で検査する"], "引数": {"values": "名前と値（一部でもよい）"}, "戻り値": {"config": "検証済みの設定"}, "副作用": "なし", "エラー": "未知の名前・値の誤り・範囲外は invalid_argument"} */
RandomFamilyConfig config_from_map(const std::map<std::string, std::string>& values) {
    RandomFamilyConfig config;
    for (const auto& [name, text] : values) {
        if (name == "family") {
            bool found = false;
            for (int i = 0; i <= static_cast<int>(Family::BranchRandom); ++i)
                if (family_name(static_cast<Family>(i)) == text) {
                    config.family = static_cast<Family>(i);
                    found = true;
                }
            if (!found)
                throw std::invalid_argument("unknown family: " + text);
        } else if (name == "global_seed")
            config.global_seed = parse_number<std::uint64_t>(text);
        else if (name == "child_depth")
            config.child_depth = parse_number<int>(text);
        else if (name == "node_limit")
            config.node_limit = parse_number<std::int64_t>(text);
        else if (name == "avoid_preset")
            config.avoid_preset = static_cast<AvoidPreset>(parse_name(kAvoidNames, text));
        else if (name == "softmax_temperature")
            config.softmax_temperature = parse_number<double>(text);
        else if (name == "top_k")
            config.top_k = parse_number<int>(text);
        else if (name == "adaptive_top_k")
            config.adaptive_top_k = parse_bool(text);
        else if (name == "adaptive_margin")
            config.adaptive_margin = parse_number<int>(text);
        else if (name == "epsilon")
            config.epsilon = parse_number<double>(text);
        else if (name == "rank_lambda")
            config.rank_lambda = parse_number<double>(text);
        else if (name == "confidence_scale")
            config.confidence_scale = parse_number<double>(text);
        else if (name == "confidence_max_epsilon")
            config.confidence_max_epsilon = parse_number<double>(text);
        else if (name == "phase_epsilon")
            parse_fixed(text, config.phase_epsilon);
        else if (name == "opening_plies_end")
            config.opening_plies_end = parse_number<int>(text);
        else if (name == "endgame_start_ply")
            config.endgame_start_ply = parse_number<int>(text);
        else if (name == "budget_min_depth")
            config.budget_min_depth = parse_number<int>(text);
        else if (name == "budget_max_depth")
            config.budget_max_depth = parse_number<int>(text);
        else if (name == "evaluator_alpha")
            parse_fixed(text, config.evaluator_alpha);
        else if (name == "opening_min_plies")
            config.opening_min_plies = parse_number<int>(text);
        else if (name == "opening_max_plies")
            config.opening_max_plies = parse_number<int>(text);
        else if (name == "branch_plies") {
            for (const std::string& part : split_text(text, ','))
                config.branch_plies.push_back(parse_number<int>(part));
        } else if (name == "schedule")
            config.schedule = static_cast<ScheduleKind>(parse_name(kScheduleNames, text));
        else if (name == "decay_half_games")
            config.decay_half_games = parse_number<double>(text);
        else if (name == "confidence_disagreement_specs")
            config.confidence_disagreement_specs = split_text(text, ';');
        else if (name == "confidence_disagreement_weight")
            config.confidence_disagreement_weight = parse_number<double>(text);
        else if (name == "evaluator_sample_per_game")
            config.evaluator_sample_per_game = parse_bool(text);
        else if (name == "rare_move_bonus")
            config.rare_move_bonus = parse_number<int>(text);
        else if (name == "opening_temperature") {
            if (!text.empty())
                config.opening_temperature = parse_number<double>(text);
        } else
            throw std::invalid_argument("unknown config key: " + name);
    }
    validate_config(config);
    return config;
}

/* {"責務": "RandomFamilySelector: 設定を検証して選択器を作る", "引数": {"config": "方式と全パラメータ"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "設定が範囲外なら invalid_argument"} */
RandomFamilySelector::RandomFamilySelector(RandomFamilyConfig config) : config_(std::move(config)) {
    validate_config(config_);
}

/* {"責務": "select: 局面と手数から、設定の方式で1手を選ぶ", "処理": ["1: 手数が負なら例外にする", "2: 合法手を生成する。無ければ空の結果を返す", "3: 方式に応じた確率分布を作る（評価は記録用にも行う）", "4: seedから作った乱数で1回抽選し、記録を埋める", "5: 停止要求なら手と確率を持たない記録を返す"], "引数": {"position": "局面（変更しない）", "ply": "手数（0以上）", "control": "停止要求と手の出現数"}, "戻り値": {"result": "選んだ手と記録"}, "副作用": "なし", "エラー": "手数が負なら invalid_argument"} */
SelectionResult RandomFamilySelector::select(const shogi::Position& position, int ply,
                                             const SelectionControl& control) const {
    if (ply < 0)
        throw std::invalid_argument("ply must be 0 or more");

    SelectionResult out;
    DecisionTrace& trace = out.trace;
    trace.family_name = std::string(family_name(config_.family));
    trace.location = primary_location(config_.family);
    trace.rng_version = std::string(kRngVersion);
    trace.ply = ply;
    trace.phase = phase_of(config_, ply);
    trace.seed = derive_seed(config_.global_seed, config_.participant_id, config_.game_id,
                             static_cast<std::uint64_t>(ply), kComponentMove);
    trace.candidates = shogi::generate_legal_moves(position);
    if (trace.candidates.empty()) {
        trace.stop_reason = StopReason::NoLegalMoves;
        return out;
    }
    // 取消は学習データを汚さないよう、代わりの手を返さない。
    if (control.should_stop && control.should_stop()) {
        trace.stop_reason = StopReason::Cancelled;
        return out;
    }

    const std::size_t n = trace.candidates.size();
    std::mt19937_64 rng(trace.seed);
    Scored scored;
    std::vector<double> probabilities;
    try {
        probabilities = build_distribution(config_, position, ply, rng, trace, scored, control);
        // 方式が評価しなかった時も、記録（regret・候補の評価）のため既定の評価で求める。
        if (scored.score.empty()) {
            const auto default_evaluator = alpha_beta::make_evaluator_from_spec(kDefaultSpec);
            scored = evaluate_recorded(control, trace, position, *default_evaluator, config_.child_depth,
                                       config_.node_limit);
        }
    } catch (const CancelledSignal&) {
        trace.stop_reason = StopReason::Cancelled;
        return out;
    }
    trace.scores = scored.score;
    trace.complete = scored.complete;

    const double u = next_unit(rng);
    record_value(trace, "unit_draw", u);
    const std::size_t index = sample_index(probabilities, u);
    trace.probabilities = probabilities;
    trace.selected_index = index;
    trace.selected = trace.candidates[index];
    out.move = trace.candidates[index];

    std::optional<int> best;
    for (std::size_t i = 0; i < n; ++i)
        if (trace.complete[i] && (!best || trace.scores[i] > *best))
            best = trace.scores[i];
    trace.best_score = best;
    if (best && trace.complete[index])
        trace.regret = *best - trace.scores[index];
    trace.stochastic = std::count_if(probabilities.begin(), probabilities.end(), [](double p) { return p > 0.0; }) > 1;
    return out;
}

/* {"責務": "config: 検証済みの設定を返す", "引数": {}, "戻り値": {"config": "設定の参照"}, "副作用": "なし", "エラー": "なし"} */
const RandomFamilyConfig& RandomFamilySelector::config() const noexcept {
    return config_;
}

/* {"責務": "derive_seed: 大域seed・参加者・対局・手数・構成要素から、1つの決定に使う seed を作る", "処理": ["1: 大域seedを splitmix64 で混ぜる", "2: 参加者・対局・手数・構成要素を順に混ぜ込む"], "引数": {"global_seed": "大域seed", "participant_id": "参加者番号", "game_id": "対局番号", "ply": "手数", "component_id": "構成要素の番号"}, "戻り値": {"seed": "決定に使う seed"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t derive_seed(std::uint64_t global_seed, std::uint64_t participant_id, std::uint64_t game_id,
                          std::uint64_t ply, std::uint64_t component_id) {
    /* 段ごとに混ぜるので、加算だと同じになる (参加者, 対局) の入れ替えも別の seed になる。 */
    std::uint64_t state = mix64(global_seed);
    state = mix64(state ^ participant_id);
    state = mix64(state ^ game_id);
    state = mix64(state ^ ply);
    return mix64(state ^ component_id);
}

/* {"責務": "family_name: 方式の機械名（Issue #352 の Pure 名）を返す", "処理": ["1: 方式を対応する機械名へ変換する"], "引数": {"family": "方式"}, "戻り値": {"name": "機械名"}, "副作用": "なし", "エラー": "なし"} */
std::string_view family_name(Family family) {
    switch (family) {
    case Family::Uniform:
        return "pure_uniform_random_v1";
    case Family::RandomAvoid:
        return "pure_random_avoid_v1";
    case Family::Softmax:
        return "pure_softmax_move_sampling_v1";
    case Family::TopK:
        return "pure_topk_random_v1";
    case Family::EpsilonGreedy:
        return "pure_epsilon_greedy_v1";
    case Family::RankRandom:
        return "pure_rank_sampling_v1";
    case Family::ConfidenceRandom:
        return "pure_uncertainty_random_v1";
    case Family::PhaseRandom:
        return "pure_phase_random_v1";
    case Family::SearchBudgetRandom:
        return "pure_random_search_budget_v1";
    case Family::EvaluatorMix:
        return "pure_random_evaluator_mix_v1";
    case Family::Persona:
        return "pure_random_persona_v1";
    case Family::OpeningRandom:
        return "pure_random_opening_then_strong_v1";
    case Family::BranchRandom:
        return "pure_random_branch_point_v1";
    }
    return "unknown";
}

/* {"責務": "primary_location: 方式の主な乱数の場所を返す", "処理": ["1: 方式を対応する場所へ変換する"], "引数": {"family": "方式"}, "戻り値": {"location": "主な乱数の場所"}, "副作用": "なし", "エラー": "なし"} */
RandomnessLocation primary_location(Family family) {
    switch (family) {
    case Family::Uniform:
    case Family::EpsilonGreedy:
        return RandomnessLocation::LegalMove;
    case Family::RandomAvoid:
    case Family::TopK:
        return RandomnessLocation::FilteredCandidate;
    case Family::Softmax:
        return RandomnessLocation::ScoreToProbability;
    case Family::RankRandom:
        return RandomnessLocation::CandidateRank;
    case Family::ConfidenceRandom:
        return RandomnessLocation::UncertaintyResponse;
    case Family::PhaseRandom:
        return RandomnessLocation::GamePhase;
    case Family::SearchBudgetRandom:
        return RandomnessLocation::SearchCompute;
    case Family::EvaluatorMix:
        return RandomnessLocation::EvaluatorWeights;
    case Family::Persona:
        return RandomnessLocation::Objective;
    case Family::OpeningRandom:
        return RandomnessLocation::Opening;
    case Family::BranchRandom:
        return RandomnessLocation::BranchPoint;
    }
    return RandomnessLocation::LegalMove;
}

/* {"責務": "blunder_threshold: 悪手回避の preset に対応する評価差の基準を返す", "処理": ["1: loose・standard・strict を基準へ変換する"], "引数": {"preset": "悪手回避の強さ"}, "戻り値": {"threshold": "悪手の基準（正の値。手番側の視点で -threshold 以下が悪手）"}, "副作用": "なし", "エラー": "なし"} */
int blunder_threshold(AvoidPreset preset) {
    /* 初期値（#352）。歩100換算で、loose は約10歩、standard は約5歩、strict は約2歩の損を悪手とみなす。実測後に決める。 */
    switch (preset) {
    case AvoidPreset::Loose:
        return 1000;
    case AvoidPreset::Standard:
        return 500;
    case AvoidPreset::Strict:
        return 200;
    }
    return 500;
}

/* {"責務": "softmax_distribution: 評価値を softmax で確率にする（P(a) = exp((s(a) - max) / T) を正規化）", "処理": ["1: T が0なら最善の手（同点は均等）の分布にする", "2: 最大値を引いてから exp を取り、和で割る"], "引数": {"scores": "評価値の列（確定したもの）", "temperature": "温度T（0以上）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> softmax_distribution(std::span<const int> scores, double temperature) {
    if (scores.empty())
        return {};
    const int best = *std::max_element(scores.begin(), scores.end());
    std::vector<double> probabilities(scores.size(), 0.0);
    if (temperature <= 0.0) {
        std::size_t count = 0;
        for (const int score : scores)
            count += score == best ? 1 : 0;
        for (std::size_t i = 0; i < scores.size(); ++i)
            probabilities[i] = scores[i] == best ? 1.0 / static_cast<double>(count) : 0.0;
        return probabilities;
    }
    double total = 0.0;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        probabilities[i] = std::exp(static_cast<double>(scores[i] - best) / temperature);
        total += probabilities[i];
    }
    for (double& p : probabilities)
        p /= total;
    return probabilities;
}

/* {"責務": "top_k_distribution: 評価上位K手を均等な確率にする（同点は添字の小さい順を優先する）", "処理": ["1: 評価の高い順（同点は添字の小さい順）に並べる", "2: 先頭 min(K, 件数) 手に 1/件数 を割り振る"], "引数": {"scores": "評価値の列（確定したもの）", "k": "K（1以上）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> top_k_distribution(std::span<const int> scores, int k) {
    std::vector<std::size_t> order(scores.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
    const std::size_t count = std::min(static_cast<std::size_t>(std::max(k, 1)), scores.size());
    std::vector<double> probabilities(scores.size(), 0.0);
    for (std::size_t i = 0; i < count; ++i)
        probabilities[order[i]] = 1.0 / static_cast<double>(count);
    return probabilities;
}

/* {"責務": "rank_distribution: 順位 r の手に exp(-lambda*r) の確率を割り当てる（評価値の絶対差を使わない）", "処理": ["1: 評価の高い順（同点は添字順）に順位 r を付ける", "2: exp(-lambda*r) を正規化して割り当てる"], "引数": {"scores": "評価値の列（確定したもの）", "lambda": "減衰の係数（0以上。0なら一様）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> rank_distribution(std::span<const int> scores, double lambda) {
    std::vector<std::size_t> order(scores.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
    std::vector<double> probabilities(scores.size(), 0.0);
    double total = 0.0;
    for (std::size_t rank = 0; rank < order.size(); ++rank) {
        probabilities[order[rank]] = std::exp(-lambda * static_cast<double>(rank));
        total += probabilities[order[rank]];
    }
    for (double& p : probabilities)
        p /= total;
    return probabilities;
}

/* {"責務": "entropy: 確率分布のShannon entropy（自然対数、nats）を返す", "処理": ["1: 正の確率だけについて -p log p を足す"], "引数": {"probabilities": "確率分布"}, "戻り値": {"entropy": "エントロピー（0以上）"}, "副作用": "なし", "エラー": "なし"} */
double entropy(std::span<const double> probabilities) {
    double sum = 0.0;
    for (const double p : probabilities)
        if (p > 0.0)
            sum -= p * std::log(p);
    return sum;
}

/* {"責務": "accumulate_budget: 1つの決定の記録を RandomnessBudget に加える", "処理": ["1: 決定数を1増やす", "2: エントロピーを足す", "3: 確率が正の手が2つ以上なら stochastic を増やす", "4: 後悔が定まっていれば足す", "5: 確定した最善手の確率の -log を足す（確率0なら無限大）"], "引数": {"budget": "加算先（変更される）", "trace": "1つの決定の記録"}, "戻り値": {}, "副作用": "budget が変わる", "エラー": "なし"} */
void accumulate_budget(RandomnessBudget& budget, const DecisionTrace& trace) {
    ++budget.decisions;
    budget.entropy_sum += entropy(trace.probabilities);
    const auto positive =
        std::count_if(trace.probabilities.begin(), trace.probabilities.end(), [](double p) { return p > 0.0; });
    if (positive > 1)
        ++budget.stochastic_decisions;
    if (trace.regret) {
        budget.regret_sum += static_cast<double>(*trace.regret);
        ++budget.regret_decisions;
    }
    /* 最善手（確定した最大評価の手）の確率を求め、その -log を足す。 */
    if (trace.best_score) {
        double greedy_probability = 0.0;
        for (std::size_t i = 0; i < trace.candidates.size(); ++i)
            if (trace.complete[i] && trace.scores[i] == *trace.best_score)
                greedy_probability += trace.probabilities[i];
        budget.greedy_divergence_sum +=
            greedy_probability > 0.0 ? -std::log(greedy_probability) : std::numeric_limits<double>::infinity();
    }
}

/* {"責務": "dataset_value: DatasetValue = CoverageGain + Novelty + RelabelUtility + Diversity - CorruptionCost を返す", "処理": ["1: 4項目を足す", "2: CorruptionCost を引く"], "引数": {"inputs": "各項目"}, "戻り値": {"value": "DatasetValue"}, "副作用": "なし", "エラー": "なし"} */
double dataset_value(const DatasetValueInputs& inputs) {
    return inputs.coverage_gain + inputs.novelty + inputs.relabel_utility + inputs.diversity - inputs.corruption_cost;
}

/* {"責務": "unit_ratio: 部分数の全体数に対する割合を 0 以上 1 以下で返す（DatasetValue の各項目の正規化の共通部分）", "処理": ["1: 全体数が0なら 0 を返す", "2: 部分数が全体数より大きければ invalid_argument にする", "3: 部分数 ÷ 全体数 を返す"], "引数": {"part": "部分の数（全体以下）", "whole": "全体の数"}, "戻り値": {"ratio": "0以上1以下の割合"}, "副作用": "なし", "エラー": "part が whole より大きい場合は invalid_argument"} */
double unit_ratio(std::size_t part, std::size_t whole) {
    if (whole == 0)
        return 0.0;
    if (part > whole)
        throw std::invalid_argument("part must not exceed whole");
    return static_cast<double>(part) / static_cast<double>(whole);
}

/* {"責務": "coverage_gain_score: CoverageGain の正規化。基準に無い新しい辺数 ÷ 一意な辺数（定義は仮。#352）", "処理": ["1: unit_ratio(new_edges, unique_edges) を返す"], "引数": {"new_edges": "基準に無い一意な辺数", "unique_edges": "一意な辺数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "new_edges が unique_edges より大きければ invalid_argument"} */
double coverage_gain_score(std::size_t new_edges, std::size_t unique_edges) {
    return unit_ratio(new_edges, unique_edges);
}

/* {"責務": "novelty_score: Novelty。基準に無い新しい局面の割合（定義は仮。#352）", "処理": ["1: unit_ratio(new_positions, unique_positions) を返す"], "引数": {"new_positions": "基準に無い一意な局面数", "unique_positions": "一意な局面数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "new_positions が unique_positions より大きければ invalid_argument"} */
double novelty_score(std::size_t new_positions, std::size_t unique_positions) {
    return unit_ratio(new_positions, unique_positions);
}

/* {"責務": "relabel_utility_score: RelabelUtility。再評価で最善手が変わった局面の割合（定義は仮。#352）", "処理": ["1: unit_ratio(changed_best_moves, relabeled_positions) を返す"], "引数": {"changed_best_moves": "再評価で最善手が変わった局面数", "relabeled_positions": "再評価した局面数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "changed_best_moves が relabeled_positions より大きければ invalid_argument"} */
double relabel_utility_score(std::size_t changed_best_moves, std::size_t relabeled_positions) {
    return unit_ratio(changed_best_moves, relabeled_positions);
}

/* {"責務": "diversity_score: Diversity。異なる手の数 ÷ 件数（定義は仮。#352）", "処理": ["1: unit_ratio(distinct_moves, total_moves) を返す"], "引数": {"distinct_moves": "異なる手の数", "total_moves": "件数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "distinct_moves が total_moves より大きければ invalid_argument"} */
double diversity_score(std::size_t distinct_moves, std::size_t total_moves) {
    return unit_ratio(distinct_moves, total_moves);
}

/* {"責務": "corruption_cost_score: CorruptionCost。不正と判定された件数 ÷ 件数（定義は仮。#352）", "処理": ["1: unit_ratio(corrupted_records, total_records) を返す"], "引数": {"corrupted_records": "不正と判定された件数", "total_records": "件数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "corrupted_records が total_records より大きければ invalid_argument"} */
double corruption_cost_score(std::size_t corrupted_records, std::size_t total_records) {
    return unit_ratio(corrupted_records, total_records);
}

/* {"責務": "weighted_dataset_value: 重み付きの DatasetValue = 重み × 各項目 の和から CorruptionCost の重み付き値を引く", "処理": ["1: 4項目を、それぞれの重みを掛けて足す", "2: CorruptionCost に重みを掛けて引く"], "引数": {"inputs": "各項目", "weights": "項目ごとの重み"}, "戻り値": {"value": "重み付きの DatasetValue"}, "副作用": "なし", "エラー": "なし"} */
double weighted_dataset_value(const DatasetValueInputs& inputs, const DatasetValueWeights& weights) {
    return weights.coverage_gain * inputs.coverage_gain + weights.novelty * inputs.novelty +
           weights.relabel_utility * inputs.relabel_utility + weights.diversity * inputs.diversity -
           weights.corruption_cost * inputs.corruption_cost;
}

/* {"責務": "disagreement_score: R6 の disagreement。複数の評価器の最善手の一致から 0 以上 1 以下を作る（既定: 最善手の多数派以外の割合。仮の定義、#352）", "処理": ["1: 評価器が0か1つなら 0 を返す", "2: 最善手ごとの件数を数え、最も多い件数を求める", "3: (評価器数 − 最多件数) ÷ 評価器数 を返す"], "引数": {"best_move_keys": "評価器ごとの最善手の鍵（変更しない）"}, "戻り値": {"score": "0以上1未満（全員一致なら0）"}, "副作用": "なし", "エラー": "なし"} */
double disagreement_score(std::span<const std::uint64_t> best_move_keys) {
    if (best_move_keys.size() <= 1)
        return 0.0;
    std::map<std::uint64_t, std::size_t> counts;
    for (const std::uint64_t key : best_move_keys)
        ++counts[key];
    std::size_t majority = 0;
    for (const auto& entry : counts)
        majority = std::max(majority, entry.second);
    return unit_ratio(best_move_keys.size() - majority, best_move_keys.size());
}

/* {"責務": "move_rarity_scores: R10 の希少手の選好に使う希少度を、手ごとの出現数から作る（既定: 1 − 出現数 ÷ 総出現数。仮の定義、#352）", "処理": ["1: 総出現数を求める", "2: 総出現数が0なら全て 0 にする", "3: 各手について 1 − 出現数 ÷ 総出現数 を求める"], "引数": {"move_counts": "手ごとの出現数（変更しない）"}, "戻り値": {"scores": "手の順に並んだ希少度（0以上1以下）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> move_rarity_scores(std::span<const std::size_t> move_counts) {
    const std::size_t total = std::accumulate(move_counts.begin(), move_counts.end(), std::size_t{0});
    std::vector<double> scores;
    scores.reserve(move_counts.size());
    for (const std::size_t count : move_counts)
        scores.push_back(total == 0 ? 0.0 : 1.0 - unit_ratio(count, total));
    return scores;
}

/* {"責務": "capped_sample_count: family cap を適用した有効なサンプル数を返す（Raw match store は変更しない）", "処理": ["1: 件数と上限の小さい方を返す"], "引数": {"count": "元の件数", "family_cap": "方式ごとの上限"}, "戻り値": {"effective": "有効な件数"}, "副作用": "なし（元の件数は変わらない）", "エラー": "なし"} */
std::size_t capped_sample_count(std::size_t count, std::size_t family_cap) {
    return std::min(count, family_cap);
}

/* {"責務": "measure_dataset_coverage: 学習データの局面数・辺数と、基準集合に無い新しい辺数を数える", "処理": ["1: records の局面鍵を集合にして一意な局面数を求める", "2: records の (局面鍵, 手鍵) の組を集合にして一意な辺数を求める", "3: reference の辺の集合に無い辺を数えて new_edges とする"], "引数": {"records": "学習データの各件", "reference": "基準の件（空なら全件が新規）"}, "戻り値": {"coverage": "数えた結果"}, "副作用": "なし", "エラー": "なし"} */
DatasetCoverage measure_dataset_coverage(std::span<const DatasetCoverageRecord> records,
                                         std::span<const DatasetCoverageRecord> reference) {
    std::set<std::uint64_t> positions;
    std::set<std::pair<std::uint64_t, std::uint64_t>> edges;
    for (const DatasetCoverageRecord& record : records) {
        positions.insert(record.position_key);
        edges.emplace(record.position_key, record.move_key);
    }
    std::set<std::pair<std::uint64_t, std::uint64_t>> reference_edges;
    for (const DatasetCoverageRecord& record : reference)
        reference_edges.emplace(record.position_key, record.move_key);

    DatasetCoverage coverage;
    coverage.unique_positions = positions.size();
    coverage.unique_edges = edges.size();
    for (const auto& edge : edges) {
        if (reference_edges.find(edge) == reference_edges.end())
            ++coverage.new_edges;
    }
    return coverage;
}

/* {"責務": "detect_branch_plies: 定跡の各手数で定跡手が2つ以上ある手数（分岐点）を昇順に返す。R12 の branch_plies を定跡から作る純粋部分（定跡の読み込みは含まない）", "処理": ["1: 手数0から順に、その手数の定跡手の数を見る", "2: 数が2以上の手数を集める（1手だけの手数は分岐ではない）"], "引数": {"book_move_counts": "手数0からの定跡手の数の列（各値は0以上）"}, "戻り値": {"plies": "分岐点の手数の列（昇順）"}, "副作用": "なし", "エラー": "負の定跡手数があれば invalid_argument"} */
std::vector<int> detect_branch_plies(std::span<const int> book_move_counts) {
    std::vector<int> plies;
    for (std::size_t ply = 0; ply < book_move_counts.size(); ++ply) {
        if (book_move_counts[ply] < 0)
            throw std::invalid_argument("book move count must not be negative");
        if (book_move_counts[ply] >= 2)
            plies.push_back(static_cast<int>(ply));
    }
    return plies;
}

/* {"責務": "trace_to_json: 選択の記録を provenance 用の1行のJSON文字列にする", "処理": ["1: seed・rng版・段階・方式・source_family を並べる", "2: サンプル値・候補・評価・確率・選んだ手を並べる"], "引数": {"trace": "選択の記録"}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string trace_to_json(const DecisionTrace& trace) {
    std::ostringstream out;
    out.precision(17);
    const auto optional_int = [](const std::optional<int>& value) {
        return value ? std::to_string(*value) : std::string("null");
    };
    out << "{\"family\":\"" << trace.family_name << "\",\"source_family\":\"" << trace.source_family << "\"";
    out << ",\"location\":\"" << location_name(trace.location) << "\",\"seed\":" << trace.seed;
    out << ",\"rng_version\":\"" << trace.rng_version << "\",\"ply\":" << trace.ply;
    out << ",\"phase\":\"" << phase_name(trace.phase) << "\",\"sampled\":[";
    for (std::size_t i = 0; i < trace.sampled_values.size(); ++i) {
        if (i > 0)
            out << ',';
        out << "{\"name\":\"" << trace.sampled_values[i].first << "\",\"value\":" << trace.sampled_values[i].second
            << '}';
    }
    out << "],\"candidates\":[";
    for (std::size_t i = 0; i < trace.candidates.size(); ++i)
        out << (i > 0 ? "," : "") << '"' << shogi::move_to_usi(trace.candidates[i]) << '"';
    out << "],\"scores\":[";
    for (std::size_t i = 0; i < trace.scores.size(); ++i)
        out << (i > 0 ? "," : "") << trace.scores[i];
    out << "],\"complete\":[";
    for (std::size_t i = 0; i < trace.complete.size(); ++i)
        out << (i > 0 ? "," : "") << (trace.complete[i] ? "true" : "false");
    out << "],\"probabilities\":[";
    for (std::size_t i = 0; i < trace.probabilities.size(); ++i)
        out << (i > 0 ? "," : "") << trace.probabilities[i];
    out << "],\"selected\":"
        << (trace.selected ? "\"" + shogi::move_to_usi(*trace.selected) + "\"" : std::string("null"));
    out << ",\"selected_index\":"
        << (trace.selected_index ? std::to_string(*trace.selected_index) : std::string("null"));
    out << ",\"best_score\":" << optional_int(trace.best_score) << ",\"regret\":" << optional_int(trace.regret);
    out << ",\"fallback\":" << (trace.fallback ? "true" : "false");
    out << ",\"stochastic\":" << (trace.stochastic ? "true" : "false") << ",\"nodes\":" << trace.nodes;
    out << ",\"stop_reason\":\""
        << (trace.stop_reason == StopReason::Completed      ? "completed"
            : trace.stop_reason == StopReason::NoLegalMoves ? "no_legal_moves"
                                                            : "cancelled")
        << "\"}";
    return out.str();
}

/* {"責務": "edge_record: 局面と手から被覆の鍵の組を作る", "処理": ["1: SFEN と USI を FNV-1a で鍵にする"], "引数": {"position": "局面", "move": "手"}, "戻り値": {"record": "鍵の組"}, "副作用": "なし", "エラー": "なし"} */
DatasetCoverageRecord edge_record(const shogi::Position& position, const Move& move) {
    const auto fnv1a = [](const std::string& text) {
        std::uint64_t hash = 0xCBF29CE484222325ULL;
        for (const char ch : text)
            hash = (hash ^ static_cast<unsigned char>(ch)) * 0x100000001B3ULL;
        return hash;
    };
    return {fnv1a(position.to_sfen()), fnv1a(shogi::move_to_usi(move))};
}

/* {"責務": "benchmark_families: 同じ局面列に各方式を適用し、強さと多様性の指標を求める（同じ seed の規則で再現する）", "処理": ["1: 各方式の選択器を作る", "2: 各局面（手数は局面の添字）で select し、後悔と確率分布を集める", "3: 確率分布のエントロピーの平均と、選んだ手の種類の割合を求める", "4: mark_pareto_frontier で非支配かを判定する"], "引数": {"configs": "方式ごとの設定", "positions": "局面の列（変更しない）", "reference": "CoverageGain の基準の辺"}, "戻り値": {"rows": "方式ごとの指標（configs と同じ順）"}, "副作用": "なし", "エラー": "設定が不正なら invalid_argument"} */
std::vector<FamilyBenchmarkRow> benchmark_families(std::span<const RandomFamilyConfig> configs,
                                                   std::span<const shogi::Position> positions,
                                                   std::span<const DatasetCoverageRecord> reference) {
    std::vector<FamilyBenchmarkRow> rows;
    for (const RandomFamilyConfig& config : configs) {
        const RandomFamilySelector selector(config);
        FamilyBenchmarkRow row;
        row.name = std::string(family_name(config.family));
        std::map<std::string, std::size_t> chosen;
        double regret_sum = 0.0;
        std::size_t regret_count = 0;
        double entropy_sum = 0.0;
        std::vector<DatasetCoverageRecord> edges;
        for (std::size_t index = 0; index < positions.size(); ++index) {
            const SelectionResult result = selector.select(positions[index], static_cast<int>(index));
            ++row.decisions;
            entropy_sum += entropy(result.trace.probabilities);
            if (result.move) {
                ++chosen[shogi::move_to_usi(*result.move)];
                edges.push_back(edge_record(positions[index], *result.move));
            }
            if (result.trace.regret) {
                regret_sum += static_cast<double>(*result.trace.regret);
                ++regret_count;
            }
        }
        if (regret_count > 0)
            row.mean_regret = regret_sum / static_cast<double>(regret_count);
        if (row.decisions > 0) {
            row.move_entropy = entropy_sum / static_cast<double>(row.decisions);
            row.distinct_ratio = static_cast<double>(chosen.size()) / static_cast<double>(row.decisions);
        }
        const DatasetCoverage coverage = measure_dataset_coverage(edges, reference);
        row.coverage_gain = coverage_gain_score(coverage.new_edges, coverage.unique_edges);
        rows.push_back(row);
    }
    mark_pareto_frontier(rows);
    return rows;
}

/* {"責務": "mark_pareto_frontier: 強さ（後悔の小ささ）と多様性（エントロピーの大きさ）の Pareto 前線を印す", "処理": ["1: 各行について、他の行が両方で劣らず片方で勝つかを調べる", "2: 支配されない行の pareto_optimal を true にする"], "引数": {"rows": "指標の行（変更される）"}, "戻り値": {}, "副作用": "rows の pareto_optimal が変わる", "エラー": "なし"} */
void mark_pareto_frontier(std::vector<FamilyBenchmarkRow>& rows) {
    for (FamilyBenchmarkRow& row : rows) {
        bool dominated = false;
        for (const FamilyBenchmarkRow& other : rows) {
            if (&other == &row)
                continue;
            const bool no_worse = other.mean_regret <= row.mean_regret && other.move_entropy >= row.move_entropy;
            const bool better = other.mean_regret < row.mean_regret || other.move_entropy > row.move_entropy;
            if (no_worse && better)
                dominated = true;
        }
        row.pareto_optimal = !dominated;
    }
}

/* {"責務": "component_catalog_json: 方式と乱数の場所の対応表を、AI creation tool が読む JSON 文字列にする", "処理": ["1: 全方式について、機械名・主な乱数の場所を並べる", "2: 乱数の場所の11分類を並べる"], "引数": {}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string component_catalog_json() {
    std::ostringstream out;
    out << "{\"families\":[";
    for (int i = 0; i <= static_cast<int>(Family::BranchRandom); ++i) {
        const auto family = static_cast<Family>(i);
        if (i > 0)
            out << ',';
        out << "{\"name\":\"" << family_name(family) << "\",\"location\":\"" << location_name(primary_location(family))
            << "\"}";
    }
    out << "],\"locations\":[";
    for (int i = 0; i <= static_cast<int>(RandomnessLocation::BranchPoint); ++i) {
        if (i > 0)
            out << ',';
        out << '"' << location_name(static_cast<RandomnessLocation>(i)) << '"';
    }
    // GUI が組み合わせる部品と、その設定の名前（config_from_map のキー）。
    out << "],\"components\":{\"RandomSelector\":[\"family\",\"top_k\",\"softmax_temperature\",\"rank_lambda\","
           "\"avoid_preset\"],\"RandomSchedule\":[\"schedule\",\"epsilon\",\"phase_epsilon\",\"decay_half_games\"],"
           "\"RandomizedCompute\":[\"budget_min_depth\",\"budget_max_depth\"],"
           "\"RandomizedEvaluator\":[\"evaluator_alpha\",\"evaluator_sample_per_game\"],"
           "\"RandomizedPersona\":[\"rare_move_bonus\"]}}";
    return out.str();
}

} /* namespace kadoka::random_family */
