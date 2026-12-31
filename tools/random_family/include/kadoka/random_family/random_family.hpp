#pragma once

/* {"責務": "Random Family（Issue #352）の選択器を提供する。乱数を入れる場所（合法手・候補・確率変換・順位・不確かさ・局面・探索量・評価重み・人格・定跡・分岐）を分けたR0〜R12の方式を、同じ設定の形で選べるようにする。各選択は確率分布を先に作り、その分布から1回だけ抽選する", "依存": ["kadoka_shogi_core（合法手の生成と局面遷移）", "kadoka_shogi_alpha_beta（候補の評価・評価項目・重み付き評価関数）"], "補足": "設計は doc/ai/RANDOM_FAMILY_V1.md。登録（Registry）・GUI・MINOR比較は本ヘッダの範囲外（#351・#323・#352 の未達項目）"} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::random_family {

using shogi::Move;

/* {"責務": "Family: Random Family の方式（R0〜R12）を表す", "値": {"Uniform": "R0 全合法手から一様", "RandomAvoid": "R1 明らかな悪手を除いて一様（既存 #207 の位置づけ）", "Softmax": "R2 評価値を softmax で確率にする", "TopK": "R3 評価上位K手から一様", "EpsilonGreedy": "R4 確率 epsilon で一様、残りは最善", "RankRandom": "R5 順位に exp(-lambda*r) の確率", "ConfidenceRandom": "R6 候補差が小さいほど epsilon を増やす", "PhaseRandom": "R7 局面の段階ごとの epsilon", "SearchBudgetRandom": "R8 着手ごとに探索の深さを乱数化", "EvaluatorMix": "R9 評価項目の重みを Dirichlet からサンプル", "Persona": "R10 対局開始時に人格を1つ選ぶ", "OpeningRandom": "R11 序盤N手だけ一様、以後は最善", "BranchRandom": "R12 指定の分岐手数だけ上位K手から一様"}} */
enum class Family {
    Uniform,
    RandomAvoid,
    Softmax,
    TopK,
    EpsilonGreedy,
    RankRandom,
    ConfidenceRandom,
    PhaseRandom,
    SearchBudgetRandom,
    EvaluatorMix,
    Persona,
    OpeningRandom,
    BranchRandom,
};

/* {"責務": "RandomnessLocation: 乱数を入れる場所（Issue #352 の11分類）を表す", "値": {"LegalMove": "1 合法手の選択", "FilteredCandidate": "2 除外後の候補の選択", "ScoreToProbability": "3 評価値から確率への変換", "CandidateRank": "4 候補の順位", "UncertaintyResponse": "5 不確かさへの反応", "GamePhase": "6 局面の段階", "SearchCompute": "7 探索量", "EvaluatorWeights": "8 評価項目の重み", "Objective": "9 人格・目的", "Opening": "10 序盤", "BranchPoint": "11 分岐点"}} */
enum class RandomnessLocation {
    LegalMove,
    FilteredCandidate,
    ScoreToProbability,
    CandidateRank,
    UncertaintyResponse,
    GamePhase,
    SearchCompute,
    EvaluatorWeights,
    Objective,
    Opening,
    BranchPoint,
};

/* {"責務": "AvoidPreset: RandomAvoid の悪手回避の強さ（preset）を表す", "値": {"Loose": "悪手の基準を緩くする（除外が少ない）", "Standard": "標準", "Strict": "悪手の基準を厳しくする（除外が多い）"}} */
enum class AvoidPreset {
    Loose,
    Standard,
    Strict,
};

/* {"責務": "GamePhase: 局面の段階（手数で決める）を表す", "値": {"Opening": "序盤（手数が opening_plies_end 未満）", "Middlegame": "中盤", "Endgame": "終盤（手数が endgame_start_ply 以上）"}} */
enum class GamePhase {
    Opening,
    Middlegame,
    Endgame,
};

/* {"責務": "ScheduleKind: R4 Epsilon-Greedy の epsilon の決め方（RandomSchedule の部品）を表す", "値": {"Fixed": "epsilon をそのまま使う", "Phase": "局面の段階の phase_epsilon を使う", "Confidence": "最善と次善の差から求める（confidence_max_epsilon と confidence_scale）", "Decay": "epsilon を対局数で減衰させる（epsilon / (1 + 対局数 / decay_half_games)）"}} */
enum class ScheduleKind {
    Fixed,
    Phase,
    Confidence,
    Decay,
};

/* {"責務": "PhasePreset: R7 の段階ごとの epsilon の preset を表す（どの段階の乱数が効くかを比べるため）", "値": {"ExploreOpening": "序盤で多く、終盤は決定的", "ExploreEndgame": "上の逆順", "OpeningOnly": "序盤だけ乱数化", "MiddlegameOnly": "中盤だけ乱数化", "EndgameOnly": "終盤だけ乱数化"}} */
enum class PhasePreset {
    ExploreOpening,
    ExploreEndgame,
    OpeningOnly,
    MiddlegameOnly,
    EndgameOnly,
};

/* {"責務": "StopReason: 選択がどう終わったかを表す", "値": {"Completed": "手を選んだ", "NoLegalMoves": "合法手が無い（終局）", "Cancelled": "停止要求により手を選ばず終えた"}} */
enum class StopReason {
    Completed,
    NoLegalMoves,
    Cancelled,
};

/* {"責務": "SelectionControl: 1回の選択に呼び出し側が渡す、設定ではない入力（停止要求と手の出現数）を保持する", "フィールド": {"should_stop": "trueを返すと選択を取り消す（空なら取り消さない。候補の評価の前ごとに呼ぶ）", "move_count": "R10 の rare_move が使う、この局面で手が現れた回数（空なら希少度を使わない。定跡や対局記録の読み込みは呼び出し側）"}} */
struct SelectionControl {
    std::function<bool()> should_stop{};
    std::function<std::size_t(const Move&)> move_count{};
};

/* {"責務": "RandomFamilyConfig: Random Family の方式と全パラメータ（config schema）を保持する", "フィールド": {"family": "方式", "global_seed": "大域seed", "participant_id": "参加者番号", "game_id": "対局番号", "child_depth": "候補の着手後をαβ探索する深さ（1以上64以下、既定2）", "node_limit": "候補1手あたりの探索ノード上限（1以上）", "avoid_preset": "RandomAvoid の悪手回避の強さ", "softmax_temperature": "Softmax の温度T（0以上。0は最善の手の一様抽選）", "top_k": "Top-K の K（1以上）", "adaptive_top_k": "trueならKを最善との差が adaptive_margin 以内の候補数にする", "adaptive_margin": "adaptive_top_k の評価差（0以上）", "epsilon": "Epsilon-Greedy の確率（0以上1以下）", "rank_lambda": "Rank Random の lambda（0以上）", "confidence_scale": "Confidence Random の評価差の尺度（0より大きい）", "confidence_max_epsilon": "Confidence Random の epsilon の上限（0以上1以下）", "phase_epsilon": "段階ごとの epsilon（序盤・中盤・終盤の順、各0以上1以下）", "opening_plies_end": "序盤の終わりの手数（この手数未満が序盤）", "endgame_start_ply": "終盤の始まりの手数", "budget_min_depth": "探索量の下限の深さ（1以上）", "budget_max_depth": "探索量の上限の深さ（下限以上64以下）", "evaluator_alpha": "評価項目の重みの Dirichlet パラメータ（6項目、各0より大きい）", "opening_min_plies": "序盤ランダムの手数の下限", "opening_max_plies": "序盤ランダムの手数の上限（下限以上）", "branch_plies": "分岐点として乱数化する手数の列", "schedule": "R4 の epsilon の決め方", "decay_half_games": "Decay で epsilon が半分になる対局数（0より大きい）", "completed_games": "終えた対局数（Decay が使う。対局ごとの値で個体IDに含めない）", "confidence_disagreement_specs": "R6 が不一致を測る評価器の spec の列（空なら差 gap だけを使う）", "confidence_disagreement_weight": "R6 の不確かさに占める不一致の割合（0以上1以下）", "evaluator_sample_per_game": "trueなら R9 の重みを対局ごとに1回サンプルする（falseは着手ごと）", "rare_move_bonus": "R10 の rare_move で希少度1の手に足す評価値（0以上、仮の既定値 #352）", "opening_temperature": "R11 の序盤を一様でなく Softmax にする温度（空なら一様）"}} */
struct RandomFamilyConfig {
    Family family = Family::Uniform;
    std::uint64_t global_seed = 0;
    std::uint64_t participant_id = 0;
    std::uint64_t game_id = 0;
    int child_depth = 2;
    std::int64_t node_limit = 1000000;
    AvoidPreset avoid_preset = AvoidPreset::Standard;
    double softmax_temperature = 100.0;
    int top_k = 3;
    bool adaptive_top_k = false;
    int adaptive_margin = 100;
    double epsilon = 0.1;
    double rank_lambda = 1.0;
    double confidence_scale = 100.0;
    double confidence_max_epsilon = 0.5;
    std::array<double, 3> phase_epsilon{0.3, 0.1, 0.0};
    int opening_plies_end = 24;
    int endgame_start_ply = 120;
    int budget_min_depth = 1;
    int budget_max_depth = 2;
    std::array<double, 6> evaluator_alpha{1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    int opening_min_plies = 8;
    int opening_max_plies = 16;
    std::vector<int> branch_plies{};
    ScheduleKind schedule = ScheduleKind::Fixed;
    double decay_half_games = 1000.0; /* 仮の既定値（#352） */
    std::uint64_t completed_games = 0;
    std::vector<std::string> confidence_disagreement_specs{};
    double confidence_disagreement_weight = 0.5; /* 仮の既定値（#352） */
    bool evaluator_sample_per_game = false;
    int rare_move_bonus = 100; /* 仮の既定値（#352） */
    std::optional<double> opening_temperature{};
};

/* {"責務": "DecisionTrace: 1手の選択の記録（seed・サンプル値・候補集合・確率分布・選んだ手）を保持する。データセットの provenance に使う", "フィールド": {"family_name": "方式の機械名（pure_..._v1）", "source_family": "常に random_exploration（探索用の棋譜であることを示す tag）", "location": "この方式の主な乱数の場所", "seed": "この決定に使った seed", "rng_version": "乱数の版（再現の条件）", "ply": "手数", "phase": "局面の段階", "sampled_values": "方式がサンプルした値の名前と値の列", "candidates": "合法手（生成順）", "scores": "候補ごとの評価値（手番側の視点。未完了は0）", "complete": "候補ごとに評価が確定したか", "probabilities": "候補ごとの選択確率（candidates と同じ順）", "selected_index": "選んだ手の candidates 上の添字（無ければ空）", "selected": "選んだ手", "best_score": "確定した候補の最大評価（無ければ空）", "regret": "最大評価から選んだ手の評価を引いた値（確定した場合のみ）", "fallback": "方式の条件を満たさず代わりの分布を使ったならtrue", "stochastic": "確率が正の手が2つ以上ならtrue", "nodes": "評価に使った探索ノード数の合計", "stop_reason": "選択の終わり方"}} */
struct DecisionTrace {
    std::string family_name;
    std::string source_family = "random_exploration";
    RandomnessLocation location = RandomnessLocation::LegalMove;
    std::uint64_t seed = 0;
    std::string rng_version;
    int ply = 0;
    GamePhase phase = GamePhase::Middlegame;
    std::vector<std::pair<std::string, double>> sampled_values{};
    std::vector<Move> candidates{};
    std::vector<int> scores{};
    std::vector<bool> complete{};
    std::vector<double> probabilities{};
    std::optional<std::size_t> selected_index{};
    std::optional<Move> selected{};
    std::optional<int> best_score{};
    std::optional<int> regret{};
    bool fallback = false;
    bool stochastic = false;
    std::uint64_t nodes = 0;
    StopReason stop_reason = StopReason::Completed;
};

/* {"責務": "SelectionResult: 1手の選択の結果（選んだ手と記録）を保持する", "フィールド": {"move": "選んだ手（合法手が無ければ空）", "trace": "選択の記録"}} */
struct SelectionResult {
    std::optional<Move> move{};
    DecisionTrace trace{};
};

/* {"責務": "RandomFamilySelector: 設定に従って、局面から Random Family の1手を選ぶ", "処理": ["1: 設定を検証する", "2: 方式ごとに候補の確率分布を作る", "3: その分布から1回抽選し、選んだ手と記録を返す"], "フィールド": {"config_": "検証済みの設定"}} */
class RandomFamilySelector {
  public:
    /* {"責務": "RandomFamilySelector: 設定を検証して選択器を作る", "引数": {"config": "方式と全パラメータ"}, "戻り値": {"selector": "作った選択器"}, "副作用": "なし", "エラー": "設定が範囲外なら invalid_argument"} */
    explicit RandomFamilySelector(RandomFamilyConfig config);

    /* {"責務": "select: 局面と手数から、設定の方式で1手を選ぶ", "処理": ["1: 手数が負なら例外にする", "2: 合法手を生成する。無ければ空の結果を返す", "3: 方式に応じて評価し、確率分布を作る", "4: seedから作った乱数で1回抽選する", "5: 停止要求があれば手を返さず stop_reason を Cancelled にする"], "引数": {"position": "局面（変更しない）", "ply": "手数（0以上）", "control": "停止要求と手の出現数（省略可）"}, "戻り値": {"result": "選んだ手と記録"}, "副作用": "なし", "エラー": "手数が負なら invalid_argument"} */
    [[nodiscard]] SelectionResult select(const shogi::Position& position, int ply,
                                         const SelectionControl& control = {}) const;

    /* {"責務": "config: 検証済みの設定を返す", "引数": {}, "戻り値": {"config": "設定の参照"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const RandomFamilyConfig& config() const noexcept;

  private:
    RandomFamilyConfig config_;
};

/* {"責務": "phase_epsilon_preset: preset に対応する段階ごとの epsilon（序盤・中盤・終盤）を返す", "引数": {"preset": "preset"}, "戻り値": {"epsilon": "3段階の epsilon（仮の値、#352）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::array<double, 3> phase_epsilon_preset(PhasePreset preset);

/* {"責務": "config_to_map: 再現に効く全設定を名前と値の map にする（config schema の保存形式と個体IDの入力）", "処理": ["1: 全項目を文字列にする", "2: 対局ごとの値（participant_id・game_id・completed_games）は入れない"], "引数": {"config": "設定"}, "戻り値": {"map": "名前と値"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::map<std::string, std::string> config_to_map(const RandomFamilyConfig& config);

/* {"責務": "config_from_map: 名前と値の map から設定を組み立てる（AI creation tool が部品を組み合わせる口）", "処理": ["1: 既定値から始めて指定の項目を上書きする", "2: 選択器で範囲を検査する"], "引数": {"values": "config_to_map の名前と値（一部だけでもよい）"}, "戻り値": {"config": "検証済みの設定"}, "副作用": "なし", "エラー": "未知の名前・解釈できない値・範囲外は invalid_argument"} */
[[nodiscard]] RandomFamilyConfig config_from_map(const std::map<std::string, std::string>& values);

/* {"責務": "derive_seed: 大域seed・参加者・対局・手数・構成要素から、1つの決定に使う seed を作る", "処理": ["1: 大域seedを splitmix64 で混ぜる", "2: 参加者・対局・手数・構成要素を順に混ぜ込む（段ごとに混ぜるので入れ替えた組は別の seed になる）"], "引数": {"global_seed": "大域seed", "participant_id": "参加者番号", "game_id": "対局番号", "ply": "手数（対局開始時の値は0）", "component_id": "構成要素の番号（方式ごとの乱数を分けるため）"}, "戻り値": {"seed": "決定に使う seed"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::uint64_t derive_seed(std::uint64_t global_seed, std::uint64_t participant_id, std::uint64_t game_id,
                                        std::uint64_t ply, std::uint64_t component_id);

/* {"責務": "family_name: 方式の機械名（Issue #352 の Pure 名）を返す", "処理": ["1: 方式を対応する機械名へ変換する"], "引数": {"family": "方式"}, "戻り値": {"name": "機械名"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string_view family_name(Family family);

/* {"責務": "primary_location: 方式の主な乱数の場所を返す", "処理": ["1: 方式を対応する場所へ変換する"], "引数": {"family": "方式"}, "戻り値": {"location": "主な乱数の場所"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] RandomnessLocation primary_location(Family family);

/* {"責務": "blunder_threshold: 悪手回避の preset に対応する評価差の基準（この値以下の評価の手を悪手とみなす）を返す", "処理": ["1: loose・standard・strict を対応する基準へ変換する"], "引数": {"preset": "悪手回避の強さ"}, "戻り値": {"threshold": "悪手の基準（正の値。手番側の視点で -threshold 以下が悪手）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] int blunder_threshold(AvoidPreset preset);

/* {"責務": "softmax_distribution: 評価値を softmax で確率にする（P(a) = exp((s(a) - max) / T) を正規化）", "処理": ["1: T が0なら最善の手（同点は均等）の分布にする", "2: 最大値を引いてから exp を取り、和で割る"], "引数": {"scores": "評価値の列（確定したもの）", "temperature": "温度T（0以上）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "scores が空なら空を返す"} */
[[nodiscard]] std::vector<double> softmax_distribution(std::span<const int> scores, double temperature);

/* {"責務": "top_k_distribution: 評価上位K手を均等な確率にする（同点は生成順の先を優先する）", "処理": ["1: 評価の高い順（同点は添字の小さい順）に並べる", "2: 先頭 min(K, 件数) 手に 1/件数 を割り振る"], "引数": {"scores": "評価値の列（確定したもの）", "k": "K（1以上）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<double> top_k_distribution(std::span<const int> scores, int k);

/* {"責務": "rank_distribution: 順位 r の手に exp(-lambda*r) の確率を割り当てる（評価値の絶対差を使わない）", "処理": ["1: 評価の高い順（同点は添字順）に順位を付ける", "2: exp(-lambda*r) を正規化して割り当てる"], "引数": {"scores": "評価値の列（確定したもの）", "lambda": "減衰の係数（0以上。0なら一様）"}, "戻り値": {"probabilities": "scores と同じ順の確率"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<double> rank_distribution(std::span<const int> scores, double lambda);

/* {"責務": "entropy: 確率分布のShannon entropy（自然対数、nats）を返す", "処理": ["1: 正の確率だけについて -p log p を足す"], "引数": {"probabilities": "確率分布"}, "戻り値": {"entropy": "エントロピー（0以上）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double entropy(std::span<const double> probabilities);

/* {"責務": "RandomnessBudget: 1局または1集合の決定が、最善からどれだけ外れたかを集計する（#352 の RandomnessBudget）", "フィールド": {"decisions": "決定の数", "stochastic_decisions": "確率が正の手が2つ以上あった決定の数", "entropy_sum": "決定ごとのエントロピーの合計（nats）", "regret_sum": "確定した後悔の合計（最大評価との差）", "regret_decisions": "後悔が定まった決定の数", "greedy_divergence_sum": "最善手の確率の -log の合計（KL(one-hot最善 || 選択分布) に等しい。確率0なら無限大）"}} */
struct RandomnessBudget {
    std::size_t decisions = 0;
    std::size_t stochastic_decisions = 0;
    double entropy_sum = 0.0;
    double regret_sum = 0.0;
    std::size_t regret_decisions = 0;
    double greedy_divergence_sum = 0.0;
};

/* {"責務": "accumulate_budget: 1つの決定の記録を RandomnessBudget に加える", "処理": ["1: 決定数を1増やす", "2: 確率分布のエントロピーを足す", "3: 確率が正の手が2つ以上なら stochastic を増やす", "4: 後悔が定まっていれば足す", "5: 最善手（確定した最大評価の手）の確率の -log を足す"], "引数": {"budget": "加算先（変更される）", "trace": "1つの決定の記録"}, "戻り値": {}, "副作用": "budget が変わる", "エラー": "なし"} */
void accumulate_budget(RandomnessBudget& budget, const DecisionTrace& trace);

/* {"責務": "DatasetValueInputs: DatasetValue の各項目（0以上の評価値）を保持する", "フィールド": {"coverage_gain": "CoverageGain", "novelty": "Novelty", "relabel_utility": "RelabelUtility", "diversity": "Diversity", "corruption_cost": "CorruptionCost（引かれる側）"}} */
struct DatasetValueInputs {
    double coverage_gain = 0.0;
    double novelty = 0.0;
    double relabel_utility = 0.0;
    double diversity = 0.0;
    double corruption_cost = 0.0;
};

/* {"責務": "dataset_value: DatasetValue = CoverageGain + Novelty + RelabelUtility + Diversity - CorruptionCost を返す", "処理": ["1: 4項目を足す", "2: CorruptionCost を引く"], "引数": {"inputs": "各項目"}, "戻り値": {"value": "DatasetValue"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double dataset_value(const DatasetValueInputs& inputs);

/* {"責務": "DatasetValueWeights: DatasetValue の各項目に掛ける重みを保持する。既定値は仮の 1.0（#352。仕様未定のため全項目を同じ重みにする）", "フィールド": {"coverage_gain": "CoverageGain の重み", "novelty": "Novelty の重み", "relabel_utility": "RelabelUtility の重み", "diversity": "Diversity の重み", "corruption_cost": "CorruptionCost の重み（引かれる側）"}} */
struct DatasetValueWeights {
    double coverage_gain = 1.0;   /* 仮の既定値（#352） */
    double novelty = 1.0;         /* 仮の既定値（#352） */
    double relabel_utility = 1.0; /* 仮の既定値（#352） */
    double diversity = 1.0;       /* 仮の既定値（#352） */
    double corruption_cost = 1.0; /* 仮の既定値（#352） */
};

/* {"責務": "unit_ratio: 部分数の全体数に対する割合を 0 以上 1 以下で返す（DatasetValue の各項目の正規化の共通部分）", "処理": ["1: 全体数が0なら 0 を返す", "2: 部分数が全体数より大きければ invalid_argument にする", "3: 部分数 ÷ 全体数 を返す"], "引数": {"part": "部分の数（全体以下）", "whole": "全体の数"}, "戻り値": {"ratio": "0以上1以下の割合"}, "副作用": "なし", "エラー": "part が whole より大きい場合は invalid_argument"} */
[[nodiscard]] double unit_ratio(std::size_t part, std::size_t whole);

/* {"責務": "coverage_gain_score: CoverageGain の正規化。基準に無い新しい辺数 ÷ 一意な辺数（定義は仮。#352）", "処理": ["1: unit_ratio(new_edges, unique_edges) を返す"], "引数": {"new_edges": "基準に無い一意な辺数", "unique_edges": "一意な辺数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "new_edges が unique_edges より大きければ invalid_argument"} */
[[nodiscard]] double coverage_gain_score(std::size_t new_edges, std::size_t unique_edges);

/* {"責務": "novelty_score: Novelty。基準に無い新しい局面の割合（定義は仮。#352）", "処理": ["1: unit_ratio(new_positions, unique_positions) を返す"], "引数": {"new_positions": "基準に無い一意な局面数", "unique_positions": "一意な局面数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "new_positions が unique_positions より大きければ invalid_argument"} */
[[nodiscard]] double novelty_score(std::size_t new_positions, std::size_t unique_positions);

/* {"責務": "relabel_utility_score: RelabelUtility。再評価で最善手が変わった局面の割合（定義は仮。#352）", "処理": ["1: unit_ratio(changed_best_moves, relabeled_positions) を返す"], "引数": {"changed_best_moves": "再評価で最善手が変わった局面数", "relabeled_positions": "再評価した局面数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "changed_best_moves が relabeled_positions より大きければ invalid_argument"} */
[[nodiscard]] double relabel_utility_score(std::size_t changed_best_moves, std::size_t relabeled_positions);

/* {"責務": "diversity_score: Diversity。異なる手の数 ÷ 件数（定義は仮。#352）", "処理": ["1: unit_ratio(distinct_moves, total_moves) を返す"], "引数": {"distinct_moves": "異なる手の数", "total_moves": "件数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "distinct_moves が total_moves より大きければ invalid_argument"} */
[[nodiscard]] double diversity_score(std::size_t distinct_moves, std::size_t total_moves);

/* {"責務": "corruption_cost_score: CorruptionCost。不正と判定された件数 ÷ 件数（定義は仮。#352）", "処理": ["1: unit_ratio(corrupted_records, total_records) を返す"], "引数": {"corrupted_records": "不正と判定された件数", "total_records": "件数"}, "戻り値": {"score": "0以上1以下"}, "副作用": "なし", "エラー": "corrupted_records が total_records より大きければ invalid_argument"} */
[[nodiscard]] double corruption_cost_score(std::size_t corrupted_records, std::size_t total_records);

/* {"責務": "weighted_dataset_value: 重み付きの DatasetValue = 重み × 各項目 の和から CorruptionCost の重み付き値を引く", "処理": ["1: 4項目を、それぞれの重みを掛けて足す", "2: CorruptionCost に重みを掛けて引く"], "引数": {"inputs": "各項目", "weights": "項目ごとの重み"}, "戻り値": {"value": "重み付きの DatasetValue"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double weighted_dataset_value(const DatasetValueInputs& inputs, const DatasetValueWeights& weights);

/* {"責務": "disagreement_score: R6 の disagreement。複数の評価器の最善手の一致から 0 以上 1 以下を作る（既定: 最善手の多数派以外の割合。仮の定義、#352）", "処理": ["1: 評価器が0か1つなら 0 を返す", "2: 最善手ごとの件数を数え、最も多い件数を求める", "3: (評価器数 − 最多件数) ÷ 評価器数 を返す"], "引数": {"best_move_keys": "評価器ごとの最善手の鍵（変更しない）"}, "戻り値": {"score": "0以上1未満（全員一致なら0）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double disagreement_score(std::span<const std::uint64_t> best_move_keys);

/* {"責務": "move_rarity_scores: R10 の希少手の選好に使う希少度を、手ごとの出現数から作る（既定: 1 − 出現数 ÷ 総出現数。仮の定義、#352）", "処理": ["1: 総出現数を求める", "2: 総出現数が0なら全て 0 にする", "3: 各手について 1 − 出現数 ÷ 総出現数 を求める"], "引数": {"move_counts": "手ごとの出現数（変更しない）"}, "戻り値": {"scores": "手の順に並んだ希少度（0以上1以下）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<double> move_rarity_scores(std::span<const std::size_t> move_counts);

/* {"責務": "capped_sample_count: family cap を適用した有効なサンプル数を返す（Raw match store は変更しない）", "処理": ["1: 件数と上限の小さい方を返す"], "引数": {"count": "元の件数", "family_cap": "方式ごとの上限"}, "戻り値": {"effective": "有効な件数"}, "副作用": "なし（元の件数は変わらない）", "エラー": "なし"} */
[[nodiscard]] std::size_t capped_sample_count(std::size_t count, std::size_t family_cap);

/* {"責務": "DatasetCoverageRecord: 学習データの1件（局面の鍵と指し手の鍵）を表す。鍵の作り方は呼び出し側が決める（Issue #352 の DatasetValue の部品。Core への依存を持たない）", "フィールド": {"position_key": "局面を識別する鍵（同じ局面は同じ値）", "move_key": "指し手を識別する鍵"}, "補足": "辺は (position_key, move_key) の組"} */
struct DatasetCoverageRecord {
    std::uint64_t position_key = 0;
    std::uint64_t move_key = 0;
};

/* {"責務": "DatasetCoverage: 学習データの一意な局面数・一意な辺数・基準集合に無い新しい辺数を表す（正規化は含まない。CoverageGain の重みと正規化は仕様不足で未定義）", "フィールド": {"unique_positions": "一意な局面数", "unique_edges": "一意な辺（局面と手の組）数", "new_edges": "基準集合に無い一意な辺数（基準が空なら unique_edges と同じ）"}} */
struct DatasetCoverage {
    std::size_t unique_positions = 0;
    std::size_t unique_edges = 0;
    std::size_t new_edges = 0;
};

/* {"責務": "measure_dataset_coverage: 学習データの局面数・辺数と、基準集合に無い新しい辺数を数える", "処理": ["1: records の局面鍵を集めて一意な局面数を求める", "2: records の (局面鍵, 手鍵) の組を集めて一意な辺数を求める", "3: reference に無い辺を数えて new_edges とする"], "引数": {"records": "学習データの各件（変更しない）", "reference": "基準の件（空なら全件が新規）"}, "戻り値": {"coverage": "数えた結果"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] DatasetCoverage measure_dataset_coverage(std::span<const DatasetCoverageRecord> records,
                                                       std::span<const DatasetCoverageRecord> reference);

/* {"責務": "edge_record: 局面と手から、被覆の計算に使う鍵の組を作る", "処理": ["1: SFEN と USI 表記を FNV-1a で64bitの鍵にする（実行環境が変わっても同じ値）"], "引数": {"position": "局面", "move": "手"}, "戻り値": {"record": "局面鍵と手鍵"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] DatasetCoverageRecord edge_record(const shogi::Position& position, const Move& move);

/* {"責務": "detect_branch_plies: 定跡の各手数で定跡手が2つ以上ある手数（分岐点）を昇順に返す。R12 の branch_plies を定跡から作る純粋部分（定跡の読み込みは含まない）", "処理": ["1: 手数0から順に、その手数の定跡手の数を見る", "2: 数が2以上の手数を集める（1手だけの手数は分岐ではない）"], "引数": {"book_move_counts": "手数0からの定跡手の数の列（各値は0以上）"}, "戻り値": {"plies": "分岐点の手数の列（昇順）"}, "副作用": "なし", "エラー": "負の定跡手数があれば invalid_argument"} */
[[nodiscard]] std::vector<int> detect_branch_plies(std::span<const int> book_move_counts);

/* {"責務": "trace_to_json: 選択の記録を provenance 用の1行のJSON文字列にする", "処理": ["1: seed・rng版・段階・方式・source_family を並べる", "2: サンプル値・候補・評価・確率・選んだ手を並べる"], "引数": {"trace": "選択の記録"}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string trace_to_json(const DecisionTrace& trace);

/* {"責務": "FamilyBenchmarkRow: 方式ごとの Strength × Diversity の指標を保持する", "フィールド": {"name": "方式の機械名", "decisions": "決定の数", "mean_regret": "平均の後悔（強さの損失。小さいほど強い）", "move_entropy": "選んだ手の経験分布のエントロピー（多様性。大きいほど多様）", "distinct_ratio": "異なる選択手の数 ÷ 決定数", "coverage_gain": "基準の辺の集合に無い辺の割合（coverage_gain_score、0以上1以下）", "rating": "対局評価が与える rating（未計測は空。#351 の対局評価が入れる）", "pareto_optimal": "他のどの方式より強さと多様性の両方で劣らず、片方で勝るなら false（非支配ならtrue）"}} */
struct FamilyBenchmarkRow {
    std::string name;
    std::size_t decisions = 0;
    double mean_regret = 0.0;
    double move_entropy = 0.0;
    double distinct_ratio = 0.0;
    bool pareto_optimal = false;
    double coverage_gain = 0.0;
    std::optional<double> rating{};
};

/* {"責務": "benchmark_families: 同じ局面列に各方式を適用し、強さと多様性の指標を求める（同じ seed の規則で再現する）", "処理": ["1: 各方式の選択器を作る", "2: 各局面で select し、後悔と選んだ手を集める", "3: 選んだ手の経験分布のエントロピーを求める", "4: mark_pareto_frontier で非支配かを判定する"], "引数": {"configs": "方式ごとの設定", "positions": "局面の列（変更しない）", "reference": "CoverageGain の基準の辺（空なら全件が新規）"}, "戻り値": {"rows": "方式ごとの指標（configs と同じ順）"}, "副作用": "なし", "エラー": "設定が不正なら invalid_argument"} */
[[nodiscard]] std::vector<FamilyBenchmarkRow> benchmark_families(std::span<const RandomFamilyConfig> configs,
                                                                 std::span<const shogi::Position> positions,
                                                                 std::span<const DatasetCoverageRecord> reference = {});

/* {"責務": "mark_pareto_frontier: 強さ（後悔の小ささ）と多様性（エントロピーの大きさ）の Pareto 前線を印す", "処理": ["1: 各行について、片方で劣らず片方で勝つ行があるか調べる", "2: 無ければ pareto_optimal を true にする"], "引数": {"rows": "指標の行（変更される）"}, "戻り値": {}, "副作用": "rows の pareto_optimal が変わる", "エラー": "なし"} */
void mark_pareto_frontier(std::vector<FamilyBenchmarkRow>& rows);

/* {"責務": "component_catalog_json: 方式と乱数の場所の対応表を、AI creation tool が読む JSON 文字列にする", "処理": ["1: 全方式について、機械名・主な乱数の場所・既定の設定の要約を並べる"], "引数": {}, "戻り値": {"json": "1行のJSON文字列"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string component_catalog_json();

} /* namespace kadoka::random_family */
