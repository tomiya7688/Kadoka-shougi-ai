#pragma once

#include "kadoka/foreshadow/reanalysis.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::foreshadow {

/*
{
  "責務": { "RobustMode": "相手の応手ごとのスコアの集約方法を表す" },
  "補足": [
    "blend: 平均と最小値を混ぜる（公式）",
    "trap: 最大値を使う（相手の悪手を待つ罠型の研究用）"
  ]
}
*/
enum class RobustMode : std::uint8_t {
    blend,
    trap,
};

/*
{
  "責務": { "RobustConfig": "相手応手に対する頑健性の評価を設定する" },
  "フィールド": {
    "mode": "集約方法",
    "worst_weight": "blend で最小値に掛ける重み（0から1）。既定は仮の値 #371",
    "min_robust_rate": "遅延寄与が正の応手の割合がこれ未満なら相手依存とする（0から1）。既定は仮の値 #371"
  }
}
*/
struct RobustConfig {
    RobustMode mode = RobustMode::blend;
    double worst_weight = 0.5;    // 仮の値 #371
    double min_robust_rate = 0.5; // 仮の値 #371
};

/*
{
  "責務": { "RobustForeshadow": "複数の相手応手に対する伏線評価の集約結果を保持する" },
  "フィールド": {
    "score": "集約した RobustForeshadowScore",
    "mean_score": "応手の平均",
    "worst_score": "応手の最小",
    "robust_rate": "遅延寄与が正の応手の割合",
    "opponent_dependent": "robust_rate が下限未満なら true",
    "representative": "最小スコアの応手の内訳（説明に使う）"
  }
}
*/
struct RobustForeshadow {
    double score = 0.0;
    double mean_score = 0.0;
    double worst_score = 0.0;
    double robust_rate = 0.0;
    bool opponent_dependent = false;
    ForeshadowBreakdown representative{};
};

/*
{
  "責務": { "evaluate_robust": "相手の妥当な応手ごとの記録から頑健な伏線スコアを求める" },
  "引数": {
    "responses": "同じ着手を応手ごとに解析した記録（空でない）",
    "strength_gap": "最善評価との差", "scoring": "伏線評価の設定", "unsoundness_weight": "罰則の重み", "robust": "集約の設定"
  },
  "戻り値": { "robust": "集約結果" },
  "エラー": "空や不正な値は std::invalid_argument"
}
*/
RobustForeshadow evaluate_robust(std::span<const MoveCreditTrace> responses, double strength_gap,
                                 const ForeshadowConfig& scoring, double unsoundness_weight,
                                 const RobustConfig& robust);

/*
{
  "責務": { "SearchCandidate": "探索の合法な候補手を保持する" },
  "フィールド": {
    "move_id": "着手の識別子",
    "strong_eval": "強い探索の評価値（手番側の視点、有限）",
    "features": "予測器へ渡す着手直前の特徴（予測器を使わない時は空でよい）"
  }
}
*/
struct SearchCandidate {
    std::string move_id;
    double strong_eval = 0.0;
    std::vector<double> features;
};

/*
{
  "責務": { "SearchPort": "局面の合法手と深い解析を提供する接続口（Core #217 と強い探索 #305 を差し込む）" },
  "補足": [ "解析は現在の局面から先を読む。実際の未来の棋譜は渡さない" ]
}
*/
class SearchPort {
  public:
    /*
    { "責務": { "~SearchPort": "派生実装を安全に破棄する" } }
    */
    virtual ~SearchPort() = default;

    /*
    { "責務": { "is_terminal": "現在の局面が終局かを返す" }, "引数": { "position": "局面の識別子" }, "戻り値": { "terminal": "終局なら true" } }
    */
    virtual bool is_terminal(const std::string& position) = 0;

    /*
    { "責務": { "candidates": "合法な候補手と強い評価値を返す" }, "引数": { "position": "局面の識別子" }, "戻り値": { "candidates": "候補の一覧" } }
    */
    virtual std::vector<SearchCandidate> candidates(const std::string& position) = 0;

    /*
    {
      "責務": { "analyze": "候補手を深く読み、相手の応手ごとの反事実の記録を返す（selective deepening）" },
      "引数": { "position": "局面の識別子", "move_id": "候補手", "seed": "相手方策の seed" },
      "戻り値": { "responses": "応手ごとの記録。解析できなければ空" }
    }
    */
    virtual std::vector<MoveCreditTrace> analyze(const std::string& position, const std::string& move_id,
                                                 std::uint64_t seed) = 0;
};

/*
{
  "責務": { "SearchRequest": "探索の入力（局面・予算・seed・version）と方針を保持する" },
  "フィールド": {
    "position": "局面の識別子",
    "analysis_budget": "深く解析する候補の上限。既定は仮の値 #371",
    "seed": "相手方策の seed",
    "version": "出力に記録する方針の版",
    "preset": "安全下限のプリセット",
    "scoring": "伏線評価の設定",
    "robust": "頑健性の設定"
  }
}
*/
struct SearchRequest {
    std::string position;
    std::size_t analysis_budget = 8; // 仮の値 #371
    std::uint64_t seed = 0;
    std::string version = "foreshadow-search-v1";
    ForeshadowPreset preset = ForeshadowPreset::sound;
    ForeshadowConfig scoring{};
    RobustConfig robust{};
};

/*
{
  "責務": { "CandidateTrace": "候補1手の探索の記録を保持する（固有 trace）" },
  "フィールド": {
    "move_id": "着手の識別子",
    "priority": "予測器の優先度（予測器なしは 0）",
    "excluded_by_floor": "安全下限で除いたら true",
    "robust": "解析した時の結果。未解析は未設定"
  }
}
*/
struct CandidateTrace {
    std::string move_id;
    double priority = 0.0;
    bool excluded_by_floor = false;
    std::optional<RobustForeshadow> robust;
};

/*
{
  "責務": { "SearchResult": "探索の出力（着手・停止理由・固有 trace）を保持する" },
  "フィールド": {
    "move_id": "選んだ手。終局や空候補、取消で何も無い時は未設定",
    "stop_reason": "停止理由",
    "fallback_to_strong": "解析した候補が無く、強い評価の最善手を返した時 true",
    "analyzed": "深く解析した候補の数",
    "seed": "入力の seed",
    "version": "入力の版",
    "candidates": "候補ごとの記録（入力の順）"
  }
}
*/
struct SearchResult {
    std::optional<std::string> move_id;
    StopReason stop_reason = StopReason::completed;
    bool fallback_to_strong = false;
    std::size_t analyzed = 0;
    std::uint64_t seed = 0;
    std::string version;
    std::vector<CandidateTrace> candidates;
};

/*
{
  "責務": { "foreshadow_search": "予測器の優先度で候補を選んで深く読み、頑健な伏線スコアが最大の手を返す" },
  "処理": [
    "1: 終局と空候補を先に判定する",
    "2: 安全下限の外の手を除き、残りを優先度の降順（同点は入力順）に並べる",
    "3: 予算と取消の範囲で解析し、スコアが最大の手を選ぶ（同点は入力順で先の手）",
    "4: 解析できた手が無ければ強い評価の最善手を返す"
  ],
  "引数": {
    "request": "探索の入力", "port": "接続口",
    "predictor": "予測器（null なら入力順に解析する）", "cancelled": "取消の確認（空なら取消なし）"
  },
  "戻り値": { "result": "着手・停止理由・固有 trace" },
  "副作用": "port の呼び出しのみ",
  "エラー": "不正な設定や値は std::invalid_argument"
}
*/
SearchResult foreshadow_search(const SearchRequest& request, SearchPort& port, const ForeshadowPredictor* predictor,
                               const std::function<bool()>& cancelled = {});

/*
{
  "責務": { "PureReference": "Pure/Reference の名前と内容を表す" },
  "フィールド": { "name": "Issue #371 の参照名", "description": "計算の内容" }
}
*/
struct PureReference {
    std::string_view name;
    std::string_view description;
};

/*
{
  "責務": { "pure_references": "参照実装の一覧を返す（AI レジストリ #317 へ渡す口）" },
  "戻り値": { "references": "6件の一覧" }
}
*/
std::span<const PureReference> pure_references();

/*
{
  "責務": { "pure_delayed_credit_v1": "即効性や罰則を含まない遅延寄与だけを返す" },
  "引数": { "trace": "着手の記録", "config": "伏線評価の設定" },
  "戻り値": { "credit": "遅延寄与" }
}
*/
double pure_delayed_credit_v1(const MoveCreditTrace& trace, const ForeshadowConfig& config);

/*
{
  "責務": { "pure_foreshadow_score_v1": "安全下限なしの伏線スコアを返す" },
  "引数": { "trace": "着手の記録", "config": "伏線評価の設定" },
  "戻り値": { "score": "伏線スコア" }
}
*/
double pure_foreshadow_score_v1(const MoveCreditTrace& trace, const ForeshadowConfig& config);

/*
{
  "責務": { "pure_counterfactual_move_credit_v1": "1件の比較の因果（実際 - 反事実）を返す" },
  "引数": { "observation": "比較" },
  "戻り値": { "credit": "因果の差" },
  "エラー": "非有限の値は std::invalid_argument"
}
*/
double pure_counterfactual_move_credit_v1(const CounterfactualObservation& observation);

/*
{
  "責務": { "pure_future_event_predictor_v1": "学習した予測器の payoff 曲線を返す" },
  "引数": { "predictor": "予測器", "features": "特徴" },
  "戻り値": { "probabilities": "区間ごとの確率" }
}
*/
std::vector<double> pure_future_event_predictor_v1(const ForeshadowPredictor& predictor,
                                                   std::span<const double> features);

/*
{
  "責務": { "pure_foreshadow_search_v1": "安全下限なし・予測器なしで探索する" },
  "引数": { "request": "探索の入力（preset は pure に置き換える）", "port": "接続口" },
  "戻り値": { "result": "探索の出力" }
}
*/
SearchResult pure_foreshadow_search_v1(SearchRequest request, SearchPort& port);

/*
{
  "責務": { "pure_robust_foreshadow_v1": "罰則なしで最小の応手を重視した頑健スコアを返す" },
  "引数": { "responses": "応手ごとの記録", "config": "伏線評価の設定" },
  "戻り値": { "robust": "集約結果（最小値の重み 1）" }
}
*/
RobustForeshadow pure_robust_foreshadow_v1(std::span<const MoveCreditTrace> responses, const ForeshadowConfig& config);

} // namespace kadoka::foreshadow
