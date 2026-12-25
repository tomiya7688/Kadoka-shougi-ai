#pragma once

/*
{
  "責務": "Median-Band Random AI の選択器と Engine を提供する。全合法手を強い探索で評価し、評価順位（または評価値）の中央帯 K 手から一様ランダムに1手を選ぶ（Issue #354）",
  "依存": ["kadoka_shogi_core（合法手・終局・千日手の判定）", "kadoka_shogi_alpha_beta（候補ごとの評価探索と評価関数）"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::median_band {

/*
{
  "責務": "BandCenter: 中央帯の中心を、評価順位の中央（公式）か、評価値の中央（研究 preset）かで表す",
  "補足": ["Rank が公式の既定。Score は評価値の数値中央値に近い K 手を取る研究用の選択"]
}
*/
enum class BandCenter : std::uint8_t {
    Rank,
    Score,
};

/*
{
  "責務": "MedianBandOptions: 候補評価の深さ・予算、中央帯の幅と中心、安全 preset の有無、乱数 seed を保持する",
  "フィールド": {
    "depth": "候補の着手後の局面を αβ 探索する深さ（1以上、既定3）。全候補に同じ深さを使う",
    "node_limit_per_move": "候補1手あたりの探索ノード数の上限（1以上、既定1000000。alpha_beta と not_minus の既定と同じ桁、#354）",
    "time_limit": "選択全体の時間上限（空なら無制限）。1ms以上",
    "total_node_limit": "全候補の探索ノード数の合計の上限（空なら無制限）。1以上",
    "band_width": "中央帯の手数 K（1以上、既定5）。合法手が K 未満なら全合法手が帯になる",
    "center": "中央帯の中心（既定は順位の中央 Rank）",
    "safe_median": "SAFE_MEDIAN preset。詰み手があればそれを、強制負けの手を除いて中央帯を取る（既定 false）",
    "seed": "最後の一様抽選に使う seed。同じ入力と seed なら同じ手を返す"
  },
  "補足": ["depth_limit は使わない。深さは depth で固定し、候補間の予算を揃える"]
}
*/
struct MedianBandOptions {
    int depth = 3;
    std::int64_t node_limit_per_move =
        1000000; /* #354: alpha_beta と not_minus の既定 node_limit と同じ桁。掃引で実測の予算を比べて決める */
    std::optional<std::chrono::milliseconds> time_limit{};
    std::optional<std::uint64_t> total_node_limit{};
    std::size_t band_width = 5;
    BandCenter center = BandCenter::Rank;
    bool safe_median = false;
    std::uint64_t seed = 0;
};

/*
{
  "責務": "CandidateEval: 1つの合法手の評価結果（根の手番から見た値）を保持する",
  "フィールド": {
    "move": "評価した合法手",
    "score": "根の手番から見た評価値。詰み・千日手の終局は ±kMateScore・0 で表す",
    "complete": "指定の深さまで評価が完了したか。未完了の手は順位付けに入れない",
    "forced_win": "完了した評価が勝ちの詰み相当か",
    "forced_loss": "完了した評価が負けの詰み相当か",
    "nodes": "この手の評価に使った探索ノード数"
  }
}
*/
struct CandidateEval {
    Move move{};
    int score = 0;
    bool complete = false;
    bool forced_win = false;
    bool forced_loss = false;
    std::uint64_t nodes = 0;
};

/*
{
  "責務": "ScoreDistribution: 完了した候補の評価値の分布（最善・四分位・最悪・平均・分散・歪度）を保持する",
  "フィールド": {
    "best": "最大の評価値",
    "q1": "第1四分位（線形補間）",
    "median": "中央値（線形補間）",
    "q3": "第3四分位（線形補間）",
    "worst": "最小の評価値",
    "mean": "平均",
    "variance": "母分散。全値が同じなら0",
    "skew": "歪度（母分散が0なら0）"
  }
}
*/
struct ScoreDistribution {
    int best = 0;
    double q1 = 0.0;
    double median = 0.0;
    double q3 = 0.0;
    int worst = 0;
    double mean = 0.0;
    double variance = 0.0;
    double skew = 0.0;
};

/*
{
  "責務": "MedianBandOutcome: 1回の選択の結果と、再現・検証に使う記録（順位・帯・指標）を保持する",
  "フィールド": {
    "move": "選んだ手（合法手が無ければ空）",
    "reason": "停止理由。median_band・median_band_partial・safe_forced_win・safe_median・safe_all_forced_loss・incomplete_fallback・no_legal_move のいずれか",
    "candidates": "合法手の生成順に並べた評価結果",
    "ranking": "抽出に使った候補の順位（評価値の降順、同点は生成順）。候補の添字",
    "band": "中央帯の候補の添字（順位の順）",
    "selected": "一様抽選で選んだ候補の添字（選ばれなければ空）",
    "saturated": "合法手の数が K 以下で、中央帯が全合法手になったか",
    "budget_interrupted": "時間・ノード・中断要求で一部の候補が未完了になったか",
    "nodes": "全候補の探索ノード数の合計",
    "seed": "抽選に使った seed",
    "distribution": "完了した候補の評価値の分布（完了した候補が無ければ空）",
    "median_regret": "最善の評価値から選んだ手の評価値を引いた値（MedianRegret）",
    "worst_gap": "選んだ手の評価値から最悪の評価値を引いた値（WorstGap）",
    "band_spread": "中央帯の最大と最小の評価値の差（BandSpread）"
  }
}
*/
struct MedianBandOutcome {
    std::optional<Move> move{};
    std::string reason{};
    std::vector<CandidateEval> candidates{};
    std::vector<std::size_t> ranking{};
    std::vector<std::size_t> band{};
    std::optional<std::size_t> selected{};
    bool saturated = false;
    bool budget_interrupted = false;
    std::uint64_t nodes = 0;
    std::uint64_t seed = 0;
    std::optional<ScoreDistribution> distribution{};
    std::optional<int> median_regret{};
    std::optional<int> worst_gap{};
    std::optional<int> band_spread{};
};

/*
{
  "責務": "BandStability: 深さを変えた2回の中央帯の一致度（BandMembershipStability と MedianConfidence）を保持する",
  "フィールド": {
    "membership_stability": "浅い帯の手のうち、深い帯にも残った割合（|A∩B| / |A|）",
    "median_confidence": "2つの帯の和集合のうち共通する割合（|A∩B| / |A∪B|）"
  }
}
*/
struct BandStability {
    double membership_stability = 0.0;
    double median_confidence = 0.0;
};

/*
{
  "責務": "extract_band: 評価値の列から中央帯の添字を、順位の順に取り出す",
  "処理": [
    "1: 評価値の降順に並べる（同点は入力の順）",
    "2: Rank は順位の中央（下側の中央）を中心に K 手の窓を取り、窓が範囲外に出ないようずらす",
    "3: Score は評価値の数値中央値に近い順（同距離は順位の上）に K 手を選び、順位の順に並べ直す"
  ],
  "引数": {
    "scores": "候補の評価値（入力の順が同点の決め順）",
    "band_width": "中央帯の手数 K（K が候補数を超えれば全候補）",
    "center": "中心の種類"
  },
  "戻り値": { "band": "中央帯の入力上の添字（順位の順）。候補が無い、または K が 0 なら空" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["偶数個の順位中央は下側を中心にする（N=4・K=2 なら順位2と3）", "Score の中央値は偶数個なら中央2つの平均（double）"]
}
*/
std::vector<std::size_t> extract_band(const std::vector<int>& scores, std::size_t band_width, BandCenter center);

/*
{
  "責務": "sample_uniform_index: seed から 0 以上 count 未満の一様な添字を決める",
  "処理": [
    "1: mt19937_64 を seed で作る（出力は規格で決まり、処理系に依らない）",
    "2: 2^64 を count で割り切れる上限で棄却し、剰余の偏りを無くす",
    "3: 残った値を count で割った余りを返す"
  ],
  "引数": { "count": "候補数（1以上）", "seed": "乱数 seed" },
  "戻り値": { "index": "0 以上 count 未満の添字。count が 0 なら 0" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t sample_uniform_index(std::size_t count, std::uint64_t seed);

/*
{
  "責務": "score_distribution: 評価値の列から分布の要約を作る",
  "処理": ["1: 昇順に並べる", "2: 四分位と中央値を線形補間で求める", "3: 平均・母分散・歪度を求める"],
  "引数": { "scores": "評価値の列（根の手番から見た値）" },
  "戻り値": { "distribution": "要約。評価値が無ければ空" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::optional<ScoreDistribution> score_distribution(const std::vector<int>& scores);

/*
{
  "責務": "band_stability: 深さを変えた2回の選択の中央帯の一致度を求める",
  "処理": [
    "1: どちらかが未完了の候補を含むなら空を返す（未確定の帯は比べない）",
    "2: 手の USI 文字列で帯の共通部分と和集合を数える",
    "3: 比率を求める"
  ],
  "引数": { "shallow": "浅い深さの選択結果", "deep": "深い深さの選択結果" },
  "戻り値": { "stability": "一致度。未確定なら空" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::optional<BandStability> band_stability(const MedianBandOutcome& shallow, const MedianBandOutcome& deep);

/*
{
  "責務": "registry_id_for: 設定から Registry 上の個体 ID を決める",
  "処理": [
    "1: 研究 preset（Score）なら pure_median_score_random_v1 を返す",
    "2: SAFE_MEDIAN なら pure_median_band_safe_v1 を返す",
    "3: それ以外は公式の pure_median_band_k5_v1 を返す"
  ],
  "引数": { "options": "個体の設定" },
  "戻り値": { "id": "Registry 上の ID" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string registry_id_for(const MedianBandOptions& options);

/*
{
  "責務": "trace_to_json: 選択の記録を #323 の可視化が読む JSON 文字列にする",
  "処理": ["1: 停止理由・選んだ手・帯・順位の USI 文字列を並べる", "2: 指標（後悔・余裕・帯の幅・分布）を並べる"],
  "引数": { "outcome": "select が返した記録" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string trace_to_json(const MedianBandOutcome& outcome);

/*
{
  "責務": "MedianBandSelector: 全合法手を評価し、中央帯から一様に1手を選ぶ選択器",
  "処理": [
    "1: 設定を検証する",
    "2: 全合法手を生成順に、同じ深さ・同じノード上限で評価する（Core の終局・千日手を先に見る）",
    "3: 完了した候補を順位付けし、中央帯を取る（SAFE_MEDIAN は詰み・強制負けを先に扱う）",
    "4: 帯から seed で一様に1手を選ぶ",
    "5: 完了しなかった候補が無い時だけ、中央帯の抽出に使える候補が無ければ生成順の中央帯から選ぶ"
  ],
  "フィールド": { "evaluator_": "葉の評価に使う評価関数（参照。寿命は呼び出し側が保証する）" },
  "補足": ["局面は変更しない", "探索は候補ごとに別の探索器で行い、状態を共有しない"]
}
*/
class MedianBandSelector {
  public:
    /*
    {
      "責務": "MedianBandSelector: 評価関数を参照して選択器を作る",
      "引数": { "evaluator": "候補の評価に使う評価関数（呼び出し中に寿命が尽きないこと）" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    explicit MedianBandSelector(const kadoka::alpha_beta::Evaluator& evaluator);

    /*
    {
      "責務": "select: 局面から中央帯の1手を選び、記録を返す",
      "処理": [
        "1: 設定を検証する",
        "2: 合法手を生成し、無ければ no_legal_move を返す",
        "3: 履歴（空なら局面だけ）に候補を足し、千日手と終局を Core で判定してから αβ 探索で評価する",
        "4: 時間・ノード・中断要求で止まった候補は未完了にする",
        "5: 完了した候補から中央帯を取り、seed で一様に1手を選ぶ"
      ],
      "引数": {
        "position": "局面（変更しない）",
        "history": "初期局面から局面までの履歴。空なら局面だけを履歴とする",
        "options": "深さ・予算・帯の設定",
        "cancel": "中断旗。立っていれば未評価の候補を未完了にする（空なら中断なし）"
      },
      "戻り値": { "outcome": "選んだ手・帯・順位・指標の記録" },
      "副作用": "なし（局面と履歴は変更しない）",
      "エラー": "設定が不正（depth・node_limit_per_move・band_width が0以下など）なら std::invalid_argument"
    }
    */
    [[nodiscard]] MedianBandOutcome select(const Position& position, std::span<const Position> history,
                                           const MedianBandOptions& options,
                                           const std::atomic<bool>* cancel = nullptr) const;

  private:
    const kadoka::alpha_beta::Evaluator& evaluator_;
};

/*
{
  "責務": "run_depth_sweep: 同じ局面を深さの列で選び直し、深さごとの記録を返す（探索予算の掃引）",
  "処理": ["1: 深さごとに options の深さだけ変えて select する", "2: 深さの順に記録を並べる"],
  "引数": {
    "position": "局面",
    "history": "履歴（空なら局面だけ）",
    "options": "基準の設定（depth は各要素で上書きする）",
    "depths": "掃引する深さの列"
  },
  "戻り値": { "sweep": "深さと記録の組の列" },
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
}
*/
[[nodiscard]] std::vector<std::pair<int, MedianBandOutcome>> run_depth_sweep(const Position& position,
                                                                             std::span<const Position> history,
                                                                             const MedianBandOptions& options,
                                                                             std::span<const int> depths);

/*
{
  "責務": "MedianBandEngine: Median-Band Random を Engine として提供する（名前なしの公式 AI の本体）",
  "処理": [
    "探索要求ごとに MedianBandSelector を作り、時間と総ノード数の上限を設定へ合わせる",
    "乱数 seed は設定の seed と手数から決める（同じ入力なら同じ手）",
    "選んだ手と、記録の info（停止理由・帯の大きさ）を返す"
  ],
  "フィールド": {
    "options_": "個体の設定",
    "evaluator_": "候補評価に使う評価関数（既定は KingSafetyEvaluator。強い評価器 #305 は未実装）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": ["合法手・終局・千日手は Core の判定だけを使う", "depth_limit は使わない"]
}
*/
class MedianBandEngine final : public Engine {
  public:
    /*
    {
      "責務": "MedianBandEngine: 設定を受けて Engine を作る",
      "引数": { "options": "個体の設定。既定は公式の Rank・K=5" },
      "エラー": "設定が不正なら std::invalid_argument（探索時に検証する）"
    }
    */
    explicit MedianBandEngine(MedianBandOptions options = {});

    /*
    {
      "責務": "name: Registry 上の個体 ID を返す",
      "戻り値": { "name": "pure_median_band_k5_v1 など、設定に対応する ID" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": "search: 履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す",
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "選んだ手と info（停止理由・帯の大きさ）" },
      "エラー": "設定が不正なら std::invalid_argument"
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": "history_aware: 千日手判定に履歴を使うため true を返す",
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": "search: 履歴つきの探索要求を処理し、千日手判定に実対局の履歴を渡す",
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "選んだ手と info" },
      "エラー": "履歴が空、または末尾が局面と一致しないなら std::invalid_argument"
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": "request_cancel: 実行中または次の探索へ中断を要求する",
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで未評価の候補は未完了になる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": "clear_cancel: 中断要求を取り消す",
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": "cancel_requested: 中断要求が立っているかを返す",
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    /*
    {
      "責務": "run: 局面と履歴から、上限を反映した選択を行い、探索結果へ変換する",
      "処理": ["1: 上限を設定へ合わせる", "2: seed を手数から決める", "3: 選択し、手と info を返す"],
      "引数": { "position": "局面", "history": "履歴（空可）", "limits": "上限" },
      "戻り値": { "result": "探索結果" },
      "エラー": "設定が不正なら std::invalid_argument"
    }
    */
    [[nodiscard]] SearchResult run(const Position& position, std::span<const Position> history,
                                   const SearchLimits& limits);

    MedianBandOptions options_;
    kadoka::alpha_beta::KingSafetyEvaluator evaluator_{};
    std::atomic<bool> cancel_{false};
};

} /* namespace kadoka::shogi::median_band */
