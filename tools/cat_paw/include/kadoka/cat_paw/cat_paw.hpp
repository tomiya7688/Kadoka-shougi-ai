#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::cat_paw {

/* Registry 上の識別子。Issue #353 の参照 ID pure_best_of_random_k_v1 に合わせる。 */
inline constexpr std::string_view kCatPawRegistryId = "pure_best_of_random_k_v1";

/*
{
  "責務": { "CatPawConfig": "猫の手の予算・乱数・Safe Paw の設定を保持する" },
  "フィールド": {
    "k": "合法手から重複なしで拾う候補数 K。0 は設定エラー。K が合法手数以上なら全手を候補にする。既定 5 は Issue #353 本文の「猫の手: 5本」と candidate_sample_size = 5 に合わせる",
    "seed": "候補抽出と rollout の着手選択に使う乱数の種。同じ入力と seed なら同じ手を返す。既定 1 は flat_monte_carlo の既定（#475）に合わせる",
    "trials": "node_limit が無いときの rollout 総数の上限。候補へ round-robin で配る。既定 256 は flat_monte_carlo の既定（#475）に合わせる",
    "rollout_cap": "1 回の rollout の打ち切り手数。超えたら引分として 0.5 を返す。既定 128 は flat_monte_carlo の既定（#475）に合わせる",
    "score_scale_cp": "事後平均からの差を評価値 cp へ写す倍率。既定 1000 は flat_monte_carlo の既定（#475）に合わせる",
    "safe_paw": "true なら静的評価の最善手を必ず 1 枠入れ、残り K-1 を乱数で拾う研究 preset（公式既定は false、#353）",
    "preset_id": "Registry の個体 ID と family に使う名前。既定は pure_best_of_random_k_v1（#353）",
    "random_pick": "true なら rollout を行わず、抽出した候補から乱数で 1 手を選ぶ Pure 参照個体（#353）"
  },
  "補足": ["公式既定は一様な重複なし抽出（safe_paw = false）。Safe Paw は participant identity を分けて扱う（#353）"]
}
*/
struct CatPawConfig {
    std::uint32_t k{5};        /* 候補数。Issue #353 の「猫の手: 5本」に合わせる */
    std::uint64_t seed{1};     /* 乱数の種。flat_monte_carlo の既定（#475）に合わせる */
    std::uint64_t trials{256}; /* rollout 総数の上限。flat_monte_carlo の既定（#475）に合わせる */
    std::uint32_t rollout_cap{128}; /* 1 回の rollout の手数上限。flat_monte_carlo の既定（#475）に合わせる */
    std::int32_t score_scale_cp{1000}; /* 評価値の換算倍率。flat_monte_carlo の既定（#475）に合わせる */
    bool safe_paw{false};              /* 公式既定は false。研究 preset だけ true（#353） */
    std::string preset_id{"pure_best_of_random_k_v1"}; /* Registry の個体 ID。既定は公式 ID（#353） */
    bool random_pick{false}; /* true なら評価せず抽出から乱数で選ぶ参照個体（#353） */
};

/*
{
  "責務": { "CatPawArmStats": "候補 1 手について、試行回数と報酬の合計を保持する" },
  "フィールド": {
    "move": "根の合法手（候補）",
    "visits": "この手に割り当てた完了済み rollout の回数（中断された rollout は含まない）",
    "reward_sum": "完了した rollout の根視点報酬 [0,1] の合計"
  }
}
*/
struct CatPawArmStats {
    Move move{};
    std::uint64_t visits{0};
    double reward_sum{0.0};
};

/*
{
  "責務": { "CatPawOutcome": "1 回の探索の結果と、候補の内訳と停止理由を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果。best_move は必ず合法手",
    "candidates": "抽出した候補の合法手列内の添字。抽出順（Safe Paw の枠は先頭）",
    "arms": "候補ごとの内訳。candidates と同じ順",
    "stop": "停止理由（node_limit・time_limit・cancel・terminal・no_legal_moves・random_pick のいずれか）"
  }
}
*/
struct CatPawOutcome {
    SearchResult result{};
    std::vector<std::size_t> candidates;
    std::vector<CatPawArmStats> arms;
    std::string stop;
};

/*
{
  "責務": { "sample_uniform_subset": "[0, total) から重複なしで k 個を一様に抽出し、抽出順の添字列を返す" },
  "処理": [
    "k が 0 なら設定エラーとして例外を投げる",
    "k が total 以上なら 0 から total-1 までの恒等列を返す（|L| <= K の規則）",
    "部分 Fisher-Yates 法で先頭 k 個を決め、seed から決まる乱数列を使う"
  ],
  "引数": {
    "total": "母集団の大きさ（合法手数 |L|）",
    "k": "抽出数 K",
    "seed": "乱数の種"
  },
  "戻り値": { "indices": "抽出した添字の列。長さは min(k, total)" },
  "エラー": { "std::invalid_argument": "k が 0" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、棄却法で一様性と再現性を保つ（#353）"]
}
*/
[[nodiscard]] std::vector<std::size_t> sample_uniform_subset(std::size_t total, std::size_t k, std::uint64_t seed);

/*
{
  "責務": { "IndexSource": "注入する乱数源。呼ぶたびに [0, count) の添字を 1 つ返す（#353）" },
  "引数": { "count": "添字の個数。1 以上" },
  "戻り値": { "index": "0 以上 count 未満の添字" }
}
*/
using IndexSource = std::function<std::size_t(std::size_t count)>;

/*
{
  "責務": { "make_seeded_index_source": "seed から決まる一様な乱数源を作る（seed 版の抽出と同じ乱数列、#353）" },
  "引数": { "seed": "乱数の種" },
  "戻り値": { "source": "呼び出しごとに乱数列を進める乱数源" }
}
*/
[[nodiscard]] IndexSource make_seeded_index_source(std::uint64_t seed);

/*
{
  "責務": { "sample_uniform_subset": "注入した乱数源で [0, total) から重複なしで min(k, total) 個を抽出する（#353）" },
  "処理": [
    "k が total 以上なら恒等列を返し、乱数源は呼ばない",
    "それ以外は部分 Fisher-Yates 法で、乱数源を k 回だけ呼ぶ"
  ],
  "引数": { "total": "母集団の大きさ", "k": "抽出数 K", "source": "乱数源。一様なら抽出も一様になる" },
  "戻り値": { "indices": "抽出順の添字列" },
  "エラー": {
    "std::invalid_argument": "k が 0、または source が空",
    "std::out_of_range": "source が count 以上の値を返した"
  }
}
*/
[[nodiscard]] std::vector<std::size_t> sample_uniform_subset(std::size_t total, std::size_t k,
                                                             const IndexSource& source);

/*
{
  "責務": { "CandidateValue": "抽出した候補 1 手の評価値を返す評価器。強い探索器（#210・#208）はこの形で接続する" },
  "引数": { "index": "合法手列内の添字" },
  "戻り値": { "value": "根の手番から見た値（大きいほど良い）。予算切れなどで未評価なら空" }
}
*/
using CandidateValue = std::function<std::optional<double>(std::size_t index)>;

/*
{
  "責務": { "BestOfSample": "Best-of-Random-K の抽出と選択の記録を保持する（#353）" },
  "フィールド": {
    "candidates": "抽出した添字。抽出順（必須枠は先頭）",
    "values": "candidates と同じ順の評価値。未評価は空",
    "selected": "選んだ添字。total が 0 のときだけ空",
    "evaluated": "評価値が得られた候補の数。0 なら selected は先頭候補への fallback"
  }
}
*/
struct BestOfSample {
    std::vector<std::size_t> candidates;
    std::vector<std::optional<double>> values;
    std::optional<std::size_t> selected;
    std::size_t evaluated{0};
};

/*
{
  "責務": { "best_of_random_k": "合法手の添字から K 個を拾い、拾った候補だけを評価して最大の 1 つを選ぶ（#353）" },
  "処理": [
    "必須枠があれば先頭に置き、残りの K-1 個を必須枠以外から一様に抽出する。K が total 以上なら全件を候補にする",
    "候補を抽出順に 1 回ずつ評価する。抽出外の添字は評価器に渡さない",
    "値が最大の候補を選ぶ。同点は抽出順の先頭。評価済みが無ければ先頭候補を返す"
  ],
  "引数": {
    "total": "合法手の数 |L|",
    "k": "拾う数 K",
    "source": "乱数源",
    "value": "候補の評価器",
    "required": "必ず候補に入れる添字（Safe Paw の研究用。公式既定は空）"
  },
  "戻り値": { "sample": "候補・評価値・選んだ添字" },
  "エラー": {
    "std::invalid_argument": "k が 0、source か value が空、required が total 以上、または評価値が NaN",
    "std::out_of_range": "source が範囲外の値を返した"
  }
}
*/
[[nodiscard]] BestOfSample best_of_random_k(std::size_t total, std::size_t k, const IndexSource& source,
                                            const CandidateValue& value,
                                            std::optional<std::size_t> required = std::nullopt);

/*
{
  "責務": { "choose_candidates": "設定に従って合法手列から候補の添字を決める。Safe Paw なら静的最善手を先頭に入れる" },
  "処理": [
    "safe_paw が false なら sample_uniform_subset の結果をそのまま返す",
    "safe_paw が true なら静的評価が最大の手（同点は先頭）を先頭に置き、残りを K-1 手だけ一様に抽出する",
    "K が合法手数以上なら全手を候補にする"
  ],
  "引数": {
    "position": "根局面",
    "moves": "根の合法手（Core の列挙順）",
    "config": "候補抽出の設定",
    "root": "根局面の手番"
  },
  "戻り値": { "indices": "候補の添字列。重複なし、長さは min(K, |L|)" },
  "エラー": { "std::invalid_argument": "k が 0" },
  "補足": ["静的評価は flat_monte_carlo の固定駒価値評価を使う（Safe Paw の枠だけに使い、公式既定では使わない）"]
}
*/
[[nodiscard]] std::vector<std::size_t> choose_candidates(const Position& position, const std::vector<Move>& moves,
                                                         const CatPawConfig& config, Color root);

/*
{
  "責務": { "run_cat_paw": "候補だけに rollout を round-robin で配り、平均報酬が最大の候補を選ぶ探索本体" },
  "処理": [
    "根が終端なら指さずに終える。合法手が無ければ同様に終える",
    "choose_candidates で候補を決め、先頭を fallback として確保する",
    "試行 t を候補 t mod n へ割り当て、履歴つき rollout を行って合計と回数を更新する",
    "各試行の前と rollout の各手の前に中断旗と時間上限を確かめ、中断された rollout の結果は捨てる",
    "完了回数 1 以上の候補のうち平均が最大の手を返す。同点は先頭。無ければ fallback を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は rollout 総数の上限（無ければ config.trials）。depth_limit は使わない",
    "config": "猫の手の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と候補の内訳と停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または k が 0" },
  "補足": ["千日手は Core の adjudicate_repetition で rollout 内も判定する（独自判定を作らない）"]
}
*/
[[nodiscard]] CatPawOutcome run_cat_paw(const Position& position, std::span<const Position> history,
                                        const SearchLimits& limits, const CatPawConfig& config,
                                        const std::atomic<bool>& cancel);

/*
{
  "責務": { "run_k_sweep": "同じ局面・予算・seed で K を並べ替えて猫の手を実行し、K ごとの結果を返す（K sweep、#353）" },
  "処理": ["ks の各値を base の k に入れ替えて run_cat_paw を呼ぶ", "ks の順に結果を並べる"],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "探索の上限",
    "base": "k 以外の設定",
    "ks": "試す K の列（各値は 1 以上）"
  },
  "戻り値": { "outcomes": "K ごとの探索結果。ks と同じ順" },
  "エラー": { "std::invalid_argument": "ks に 0 がある、または履歴が不正" }
}
*/
[[nodiscard]] std::vector<CatPawOutcome> run_k_sweep(const Position& position, std::span<const Position> history,
                                                     const SearchLimits& limits, const CatPawConfig& base,
                                                     std::span<const std::uint32_t> ks);

/*
{
  "責務": { "expected_sample_best": "N 手の真の価値から、K 手の一様抽出での最善値の期待値を計算する" },
  "処理": [
    "価値を降順に並べ、i 番目（0 始まり）が抽出で最大になる確率 C(N-1-i, K-1) / C(N, K) を求める",
    "価値と確率の積の和を返す",
    "K が N 以上なら最大値を返す"
  ],
  "引数": {
    "values": "合法手ごとの真の価値（順不同）",
    "k": "抽出数 K"
  },
  "戻り値": { "expected": "抽出した K 手の最大値の期待値" },
  "エラー": { "std::invalid_argument": "values が空、または k が 0" }
}
*/
[[nodiscard]] double expected_sample_best(std::span<const double> values, std::size_t k);

/*
{
  "責務": { "candidate_luck": "抽出で得た最善値が、同じ N と K の期待値より良かったかを返す（CandidateLuck、#353）" },
  "処理": ["best_sampled から expected_sample_best を引いた差を返す"],
  "引数": {
    "best_sampled": "抽出した候補の中の真の最善値",
    "values": "合法手ごとの真の価値（順不同）",
    "k": "抽出数 K"
  },
  "戻り値": { "luck": "正なら期待より運が良い" },
  "エラー": { "std::invalid_argument": "values が空、または k が 0" }
}
*/
[[nodiscard]] double candidate_luck(double best_sampled, std::span<const double> values, std::size_t k);

/*
{
  "責務": { "RegretDecomposition": "最終的な後悔を抽出損失と評価損失に分けた値を保持する（#353）" },
  "フィールド": {
    "total": "真の最善値から選んだ手の値を引いた後悔",
    "sampling": "真の最善値から抽出内の最善値を引いた値。抽出に最善手が入らなかった損失",
    "evaluation": "抽出内の最善値から選んだ手の値を引いた値。候補にあったのに選び損ねた損失"
  },
  "補足": ["total は sampling と evaluation の和に等しい"]
}
*/
struct RegretDecomposition {
    double total{0.0};
    double sampling{0.0};
    double evaluation{0.0};
};

/*
{
  "責務": { "decompose_regret": "真の最善値・抽出内の最善値・選んだ手の値から後悔を分解する（#353）" },
  "処理": ["sampling = true_best - best_sampled", "evaluation = best_sampled - selected", "total = true_best - selected"],
  "引数": {
    "true_best": "全合法手の真の最善値",
    "best_sampled": "抽出した候補の中の真の最善値",
    "selected": "猫の手が選んだ手の真の値"
  },
  "戻り値": { "decomposition": "後悔の内訳" }
}
*/
[[nodiscard]] RegretDecomposition decompose_regret(double true_best, double best_sampled, double selected);

/*
{
  "責務": { "rescue_rate": "選んだ手が抽出内の最善と同値だった割合を返す（RescueRate、#353）" },
  "処理": [
    "選んだ値と抽出内の最善値の差が 1e-9 以内なら救出成功とみなす",
    "成功数を試行数で割る"
  ],
  "引数": {
    "selected_values": "各試行で選んだ手の真の値",
    "best_sampled_values": "各試行で抽出内の最善値（selected_values と同じ長さ）"
  },
  "戻り値": { "rate": "[0,1] の救出率。試行が無ければ 0" },
  "エラー": { "std::invalid_argument": "二つの列の長さが違う" }
}
*/
[[nodiscard]] double rescue_rate(std::span<const double> selected_values, std::span<const double> best_sampled_values);

/*
{
  "責務": { "cat_paw_preset": "Registry の研究 preset ID から猫の手の設定を作る（Pure 参照個体・Safe Paw を含む、#353）" },
  "処理": [
    "pure_best_of_random_k_v1 は公式既定の設定を返す",
    "pure_random_root_subsampling_v1 は random_pick を true にし、評価を行わない",
    "pure_random_k_deep_search_v1 は K を 2 にし、同じ予算を少数候補へ集中させる。K=2 は Issue #353 の K sweep（1,2,3,5,8,16）で K=1 の次に小さい値",
    "pure_candidate_rescue_v1 は Safe Paw（safe_paw を true）の研究 preset とする",
    "未知の ID は拒否する"
  ],
  "引数": { "preset_id": "Registry の研究 preset ID" },
  "戻り値": { "config": "preset_id を設定した猫の手の設定" },
  "エラー": { "std::invalid_argument": "未知の preset_id" }
}
*/
[[nodiscard]] CatPawConfig cat_paw_preset(std::string_view preset_id);

/*
{
  "責務": { "CatPawDecisionMetrics": "1 回の着手判断について、後悔の内訳・CandidateLuck・救出の有無を保持する（#353）" },
  "フィールド": {
    "total_regret": "真の最善値から選んだ手の値を引いた後悔",
    "sampling_regret": "抽出に真の最善手が入らなかった損失",
    "evaluation_regret": "抽出内にあった最善を選び損ねた損失",
    "candidate_luck": "抽出内の最善値から、同じ N と K の期待値を引いた値（正なら運が良い）",
    "best_in_sample": "抽出内の最善値が全体の最善値と同値なら true",
    "rescued": "選んだ手が抽出内の最善値と同値なら true（RescueRate の 1 件）"
  },
  "補足": ["total_regret は sampling_regret と evaluation_regret の和に等しい"]
}
*/
struct CatPawDecisionMetrics {
    double total_regret{0.0};
    double sampling_regret{0.0};
    double evaluation_regret{0.0};
    double candidate_luck{0.0};
    bool best_in_sample{false};
    bool rescued{false};
};

/*
{
  "責務": { "analyze_cat_paw_decision": "猫の手の 1 回の着手を、全合法手の真の価値と照らして指標にする（#353）" },
  "処理": [
    "best_move の合法手列内の位置を探し、その真の価値を選んだ値とする",
    "候補の真の価値の最大を抽出内の最善値とし、全合法手の最大を真の最善値とする",
    "decompose_regret で後悔を分け、candidate_luck と救出の有無を求める"
  ],
  "引数": {
    "outcome": "run_cat_paw の結果（candidates と best_move を使う）",
    "moves": "根の合法手（outcome.candidates の添字と同じ列）",
    "true_values": "合法手ごとの真の価値（moves と同じ順）",
    "k": "期待値の計算に使う K。0 なら候補数"
  },
  "戻り値": { "metrics": "着手の指標" },
  "エラー": { "std::invalid_argument": "列の長さが違う、候補が空、または best_move が合法手に無い" },
  "補足": ["真の価値は呼び出し側の基準（full search の再解析など）で与える。本関数は与えられた値だけを使う"]
}
*/
[[nodiscard]] CatPawDecisionMetrics analyze_cat_paw_decision(const CatPawOutcome& outcome,
                                                             const std::vector<Move>& moves,
                                                             std::span<const double> true_values, std::size_t k);

/*
{
  "責務": { "CatPawKSummary": "同じ K の着手判断を集計した結果を保持する（K sweep の 1 行、#353）" },
  "フィールド": {
    "decisions": "集計した着手数",
    "mean_total_regret": "後悔の平均",
    "mean_sampling_regret": "抽出損失の平均",
    "mean_evaluation_regret": "評価損失の平均",
    "mean_candidate_luck": "CandidateLuck の平均",
    "inclusion_rate": "真の最善が抽出に入った割合",
    "rescue_rate": "抽出内の最善を選べた割合（RescueRate）"
  }
}
*/
struct CatPawKSummary {
    std::size_t decisions{0};
    double mean_total_regret{0.0};
    double mean_sampling_regret{0.0};
    double mean_evaluation_regret{0.0};
    double mean_candidate_luck{0.0};
    double inclusion_rate{0.0};
    double rescue_rate{0.0};
};

/*
{
  "責務": { "summarize_decisions": "同じ K の着手判断の指標を平均し、抽出の包含率と救出率を求める（#353）" },
  "処理": ["各指標の平均を取る", "best_in_sample と rescued の割合を求める", "件数が 0 なら全て 0 を返す"],
  "引数": { "decisions": "同じ K の着手判断の指標" },
  "戻り値": { "summary": "集計結果" }
}
*/
[[nodiscard]] CatPawKSummary summarize_decisions(std::span<const CatPawDecisionMetrics> decisions);

/*
{
  "責務": { "TrueValueOracle": "局面と合法手から、合法手ごとの真の価値を返す基準（full search の再解析など）を表す" },
  "引数": { "position": "根局面", "moves": "根の合法手（Core の列挙順）" },
  "戻り値": { "values": "moves と同じ順の真の価値" }
}
*/
using TrueValueOracle = std::function<std::vector<double>(const Position&, const std::vector<Move>&)>;

/*
{
  "責務": { "KSweepRow": "K sweep の 1 行（K と集計）を保持する（#353）" },
  "フィールド": {
    "k": "試した K",
    "summary": "その K の集計結果"
  }
}
*/
struct KSweepRow {
    std::uint32_t k{0};
    CatPawKSummary summary{};
};

/*
{
  "責務": { "run_k_sweep_summary": "複数の局面で K を並べて猫の手を実行し、K ごとに着手指標を集計する（K sweep の集計、#353）" },
  "処理": [
    "各局面の合法手と真の価値を oracle で一度求める。合法手が無い局面は飛ばす",
    "ks の各 K について run_cat_paw を行い、候補が空でなければ analyze_cat_paw_decision で指標を取る",
    "K ごとに summarize_decisions で集計し、ks の順に返す"
  ],
  "引数": {
    "cases": "局面履歴の列。各要素の末尾が探索する局面",
    "limits": "探索の上限",
    "base": "k 以外の設定",
    "ks": "試す K の列（各値は 1 以上）",
    "oracle": "真の価値の基準"
  },
  "戻り値": { "rows": "K ごとの集計。ks と同じ順" },
  "副作用": { "なし": "局面・履歴は変更しない" },
  "エラー": { "std::invalid_argument": "ks に 0 がある、履歴が空、または oracle が空" }
}
*/
[[nodiscard]] std::vector<KSweepRow> run_k_sweep_summary(std::span<const std::vector<Position>> cases,
                                                         const SearchLimits& limits, const CatPawConfig& base,
                                                         std::span<const std::uint32_t> ks,
                                                         const TrueValueOracle& oracle);

/*
{
  "責務": { "CatPawEngine": "ランダムに拾った K 手の中だけで rollout を配り、最善の手を指す名前なしの Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "木を作らず、試行ごとに候補の 1 手から履歴つき rollout を行う",
    "node_limit か time_limit で止め、完了した評価のうち平均最大の候補を返す"
  ],
  "フィールド": { "config_": "予算と乱数の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる（#353）",
    "depth_limit は使わない",
    "中断は request_cancel で立てた旗を各試行の前と rollout の各手の前に確かめる"
  ]
}
*/
class CatPawEngine final : public Engine {
  public:
    /*
    {
      "責務": { "CatPawEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "予算と乱数の設定。既定値は Issue #353 の K=5 と flat_monte_carlo の既定（#475）に合わせる" },
      "エラー": { "std::invalid_argument": "k が 0" }
    }
    */
    explicit CatPawEngine(CatPawConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_best_of_random_k_v1" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。rollout の千日手判定に実対局の履歴を渡す" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    CatPawConfig config_;
    std::atomic<bool> cancel_{false};
};

} /* namespace kadoka::shogi::cat_paw */
