#pragma once

/* {"責務": "Median-Band Random AI（Issue #354）の中央帯抽出と一様抽選を、探索器から独立した関数として提供する", "依存": ["kadoka_shogi_core（Move）"], "補足": "評価値は呼び出し側（強い探索器。#210・#208・#305）が全合法手について与える"} */

#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::median_band {

using shogi::Move;

/* {"責務": "Verdict: 探索器が確定した候補の勝敗の見込み（SAFE_MEDIAN だけが使う）", "値": {"None": "確定なし", "ForcedWin": "根の手番側の詰み勝ちが確定", "ForcedLoss": "根の手番側の詰み負けが確定"}} */
enum class Verdict {
    None,
    ForcedWin,
    ForcedLoss,
};

/* {"責務": "Candidate: 全合法手の1手と、探索器が与えた評価を保持する", "フィールド": {"move": "合法手", "score": "根の手番側の視点の評価値（大きいほど良い）", "complete": "評価が完了したならtrue（予算中断・評価不能はfalse）", "verdict": "詰みの確定", "nominal_depth": "この候補に使った名目の探索深さ（全候補で同じであること）", "nodes": "この候補に使った探索ノード数"}} */
struct Candidate {
    Move move{};
    double score = 0.0;
    bool complete = true;
    Verdict verdict = Verdict::None;
    int nominal_depth = 0;
    std::uint64_t nodes = 0;
};

/* {"責務": "BandCenter: 中央帯の中心の決め方", "値": {"RankMedian": "順位の中央（公式の既定）", "ScoreMedian": "評価値の中央値（研究用）"}} */
enum class BandCenter {
    RankMedian,
    ScoreMedian,
};

/* {"責務": "Config: 中央帯の抽出の設定", "フィールド": {"center": "中心の決め方", "width": "帯の手数K（1以上、既定5。候補が少なければ全候補）", "safe": "trueならSAFE_MEDIAN（詰みの確定による絞り込み）。公式の既定はfalse"}} */
struct Config {
    BandCenter center = BandCenter::RankMedian;
    std::size_t width = 5;
    bool safe = false;
};

/* {"責務": "Status: 抽出の結果の種別（停止理由）", "値": {"Selected": "帯を抽出して1手を選んだ", "NoCandidate": "合法手が無い", "IncompleteEvaluation": "評価が未完了か非有限の候補があり、帯を作らなかった", "UnequalDepth": "候補の名目の探索深さが揃わず、帯を作らなかった"}} */
enum class Status {
    Selected,
    NoCandidate,
    IncompleteEvaluation,
    UnequalDepth,
};

/* {"責務": "BandResult: 抽出と抽選の結果と、#323 の表示や比較に使う記録", "フィールド": {"status": "停止理由", "ranking": "全候補の入力添字を評価の降順（同点は入力順）に並べた列。帯を作れなければ空", "band": "帯の入力添字（順位順）", "selected": "選んだ手の入力添字（選ばなければ空）", "saturated": "帯の対象の手数がK以下なら true（median_band_saturated）", "median_regret": "全候補の最大評価から選んだ手の評価を引いた値", "worst_gap": "選んだ手の評価から全候補の最小評価を引いた値", "band_spread": "帯の中の評価の最大と最小の差"}} */
struct BandResult {
    Status status = Status::NoCandidate;
    std::vector<std::size_t> ranking{};
    std::vector<std::size_t> band{};
    std::optional<std::size_t> selected{};
    bool saturated = false;
    double median_regret = 0.0;
    double worst_gap = 0.0;
    double band_spread = 0.0;
};

/* {"責務": "RandomSource: 呼ぶたびに64bit全域の一様な乱数を返す注入用の乱数源"} */
using RandomSource = std::function<std::uint64_t()>;

/* {"責務": "extract_median_band: 全候補を順位付けし、中央帯を決定的に抽出する（抽選はしない）", "処理": ["1: 設定と手の重複を検証する", "2: 未完了・非有限・深さ不揃いなら帯を作らずに返す", "3: 評価の降順（同点は入力順）に並べる", "4: safeなら詰み勝ちだけ、無ければ詰み負け以外（全部詰み負けなら全候補）に絞る", "5: 順位の中央か評価値の中央値に近いK手を帯にする（同距離は上位を優先）"], "引数": {"candidates": "全合法手と評価（合法手の生成順）", "config": "抽出の設定"}, "戻り値": {"result": "selectedと指標が未設定の抽出結果。成功ならstatusはSelected"}, "副作用": "なし", "エラー": "widthが0、または同じ手が重複すればinvalid_argument"} */
[[nodiscard]] BandResult extract_median_band(std::span<const Candidate> candidates, const Config& config);

/* {"責務": "select_median_band: 中央帯を抽出し、注入した乱数源で帯の中から一様に1手を選ぶ", "処理": ["1: extract_median_bandで帯を作る", "2: 棄却法で偏りのない添字を引く", "3: 後悔・最悪との差・帯の幅を求める"], "引数": {"candidates": "全合法手と評価", "config": "抽出の設定", "random": "乱数源（帯ができた時だけ呼ぶ）"}, "戻り値": {"result": "選んだ手と記録"}, "副作用": "乱数源の状態が進む", "エラー": "extract_median_bandのエラーと、乱数源が空ならinvalid_argument、棄却が64回続けばruntime_error"} */
[[nodiscard]] BandResult select_median_band(std::span<const Candidate> candidates, const Config& config,
                                            const RandomSource& random);

/* {"責務": "select_median_band: seedから作る乱数源で1手を選ぶ（seed replay）", "処理": ["1: seedでmt19937_64を作り、乱数源版を呼ぶ"], "引数": {"candidates": "全合法手と評価", "config": "抽出の設定", "seed": "乱数seed"}, "戻り値": {"result": "同じ入力とseedなら同じ結果"}, "副作用": "なし", "エラー": "乱数源版と同じ"} */
[[nodiscard]] BandResult select_median_band(std::span<const Candidate> candidates, const Config& config,
                                            std::uint64_t seed);

/* {"責務": "band_membership_stability: 深さなどを変えた評価の列で、帯の手の集合が保たれる度合いを求める（BandMembershipStability）", "処理": ["1: 各評価列で帯を抽出する", "2: 隣り合う帯のJaccard係数（共通の手数÷和集合の手数）を平均する"], "引数": {"evaluations": "同じ合法手の集合を同じ順で評価した列（浅い順）", "config": "抽出の設定"}, "戻り値": {"stability": "0以上1以下。評価列が2未満か、帯を作れない列があれば空"}, "副作用": "なし", "エラー": "手の並びが一致しない、または抽出の引数が不正ならinvalid_argument"} */
[[nodiscard]] std::optional<double> band_membership_stability(std::span<const std::vector<Candidate>> evaluations,
                                                              const Config& config);

/* {"責務": "median_confidence: 最後の評価の帯の周りで、順位の前後関係が保たれる度合いを求める（MedianConfidence）", "処理": ["1: 最後の評価列の帯を抽出する", "2: 帯の手と他の各手の評価の大小関係（大・等・小）を隣り合う評価列で比べる", "3: 一致した割合を返す"], "引数": {"evaluations": "同じ合法手の集合を同じ順で評価した列（浅い順）", "config": "抽出の設定"}, "戻り値": {"confidence": "0以上1以下。評価列が2未満、候補が2未満、帯を作れない列があれば空"}, "副作用": "なし", "エラー": "手の並びが一致しない、または抽出の引数が不正ならinvalid_argument"} */
[[nodiscard]] std::optional<double> median_confidence(std::span<const std::vector<Candidate>> evaluations,
                                                      const Config& config);

} // namespace kadoka::median_band
