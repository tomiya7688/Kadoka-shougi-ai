#pragma once

#include "kadoka/ai_package/path_history.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": "CandidateScore: 候補手1つの評価値を表す",
  "フィールド": "move_usi: 候補のUSI着手, score: 評価値（大きいほど良い）",
  "補足": "評価値の大小だけを意味し、確率や勝率ではない"
}
*/
struct CandidateScore {
    std::string move_usi;
    double score{0.0};
};

/*
{
  "責務": "EvaluationRequest: 現局面・経路履歴・候補手を評価器へ渡す入力",
  "フィールド": "position_sfen: 評価する現局面, history: 経路履歴（所有しない）, candidates_usi: 評価する候補手（入力順）",
  "処理": "評価器が局面・履歴・候補手を検証してから使う",
  "補足": "history->current_position_sfen() は position_sfen と一致しなければならない"
}
*/
struct EvaluationRequest {
    std::string position_sfen;
    const PathHistory* history{nullptr};
    std::vector<std::string> candidates_usi;
};

/*
{
  "責務": "EvaluationResult: 候補手の評価順位と退避利用の有無を返す",
  "フィールド": "ranked: 評価値の大きい順に並んだ候補（同点は入力順）, used_fallback: 空モデルの退避評価を使ったか"
}
*/
struct EvaluationResult {
    std::vector<CandidateScore> ranked;
    bool used_fallback{false};
};

/*
{
  "責務": "CandidateEvaluator: 現局面と経路履歴から候補手を評価する最小のモデル境界を定める",
  "処理": "1: 派生評価器の識別名を返す 2: 入力を検証して候補手を評価順に並べる",
  "補足": "評価器はモデルの学習方法を問わない（非学習型も実装できる）"
}
*/
class CandidateEvaluator {
  public:
    /*
    {
      "責務": "~CandidateEvaluator: 派生評価器を基底型経由で安全に破棄する",
      "処理": "1: virtual デストラクタとして解放を派生型へ委譲する",
      "戻り値": ""
    }
    */
    virtual ~CandidateEvaluator() = default;

    /*
    {
      "責務": "kind: 評価器の安定した識別名を返す",
      "処理": "1: 派生評価器の固定名を返す",
      "戻り値": "評価器の識別名"
    }
    */
    [[nodiscard]] virtual std::string_view kind() const noexcept = 0;

    /*
    {
      "責務": "evaluate: 候補手を評価値の大きい順に並べる",
      "処理": "1: 入力を検証する 2: 派生評価器の規則で評価値を求め順位を決める",
      "引数": "request: 現局面・経路履歴・候補手",
      "戻り値": "順位付きの候補手と退避利用の有無",
      "エラー": "局面・履歴・候補手の不整合なら std::invalid_argument"
    }
    */
    [[nodiscard]] virtual EvaluationResult evaluate(const EvaluationRequest& request) const = 0;
};

/*
{
  "責務": "MoveScoreTable: USI着手ごとの学習済み評価値の表",
  "補足": "空の表は空モデルとみなし、退避評価に切り替える"
}
*/
using MoveScoreTable = std::unordered_map<std::string, double>;

/*
{
  "責務": "HistoryFeatureHook: 経路履歴から候補手ごとの加点を求める差し込み口",
  "引数": "history: 経路履歴, move_usi: 評価する候補手",
  "戻り値": "加点値（0なら影響なし）",
  "補足": "未指定（空の関数）なら加点は 0 とする"
}
*/
using HistoryFeatureHook = std::function<double(const PathHistory& history, std::string_view move_usi)>;

/*
{
  "責務": "TableCandidateEvaluator: 着手ごとの評価表と経路加点から候補手を評価する",
  "フィールド": "table_: 着手ごとの評価値, hook_: 経路由来の加点（空なら無し）",
  "処理": "1: 表が空なら退避評価（入力順・評価値0）を返す 2: 表の値と経路加点を足し、大きい順に並べる",
  "補足": "退避評価では経路加点を使わない"
}
*/
class TableCandidateEvaluator final : public CandidateEvaluator {
  public:
    /*
    {
      "責務": "TableCandidateEvaluator: 評価表と任意の経路加点を指定して評価器を作る",
      "処理": "1: 表と加点の差し込み口を保存する",
      "引数": "table: 着手ごとの評価値（空なら退避評価）, hook: 経路加点（省略可）",
      "戻り値": ""
    }
    */
    explicit TableCandidateEvaluator(MoveScoreTable table, HistoryFeatureHook hook = {});

    /*
    {
      "責務": "kind: 表ベース評価器の識別名を返す",
      "処理": "1: 固定名を返す",
      "戻り値": "kadoka.path_evaluator.table"
    }
    */
    [[nodiscard]] std::string_view kind() const noexcept override;

    /*
    {
      "責務": "evaluate: 表と経路加点で候補手を並べる",
      "処理": "1: 入力を検証する 2: 空モデルなら退避評価を返す 3: 評価値を求め安定ソートで順位を決める",
      "引数": "request: 現局面・経路履歴・候補手",
      "戻り値": "順位付きの候補手と退避利用の有無",
      "エラー": "局面・履歴・候補手の不整合なら std::invalid_argument"
    }
    */
    [[nodiscard]] EvaluationResult evaluate(const EvaluationRequest& request) const override;

  private:
    MoveScoreTable table_{};
    HistoryFeatureHook hook_{};
};

/*
{
  "責務": "RecentMoveHookSettings: 直近着手への加点規則の設定値を持つ",
  "フィールド": "window: 直近何手を見るか（#57 仮値: 実測前の既定値）, weight: 直近着手と一致した候補への加点（負なら減点。#57 仮値: 実測前の既定値）",
  "補足": "既定値は採用可否の根拠にしない。実測後に定める"
}
*/
struct RecentMoveHookSettings {
    std::size_t window{4};
    double weight{-0.1};
};

/*
{
  "責務": "make_recent_move_hook: 直近着手と同じ候補へ一定の加点を返す経路加点を作る",
  "処理": "1: 履歴の末尾から window 手分の着手を見る 2: 候補と一致すれば weight を、なければ 0 を返す",
  "引数": "settings: 直近手数と加点",
  "戻り値": "経路加点の差し込み口",
  "補足": "window が 0 の場合は常に 0 を返す"
}
*/
[[nodiscard]] HistoryFeatureHook make_recent_move_hook(RecentMoveHookSettings settings);

/*
{
  "責務": "AdoptionMetrics: 同一条件の評価で得た固有目的と既存制約の結果を持つ",
  "フィールド": "path_contribution: 経路寄与の指標, strength: 棋力の指標（勝率など）, constraints_satisfied: 既存制約を満たしたか"
}
*/
struct AdoptionMetrics {
    double path_contribution{0.0};
    double strength{0.0};
    bool constraints_satisfied{false};
};

/*
{
  "責務": "AdoptionThresholds: 採用判定の閾値を持つ",
  "フィールド": "min_path_gain: 経路寄与の最小改善量（#57 仮値: 実測前の既定値）, max_strength_loss: 棋力の許容低下量（#57 仮値: 実測前の既定値）",
  "補足": "閾値は実測後に定める。既定値は仮の値で（#57）、採用の根拠にしない"
}
*/
struct AdoptionThresholds {
    double min_path_gain{0.0};
    double max_strength_loss{0.0};
};

/*
{
  "責務": "is_adopted: 経路寄与の改善・棋力の許容範囲・既存制約を同時に満たすかを判定する",
  "処理": "1: 既存制約が満たされているかを確かめる 2: 経路寄与の改善量が閾値以上かを確かめる 3: 棋力の低下量が許容内かを確かめる",
  "引数": "baseline: 比較元の評価, candidate: 採用候補の評価, thresholds: 閾値",
  "戻り値": "全条件を満たせば true",
  "補足": "勝率の改善だけでは採用しない（経路寄与の改善が必須）"
}
*/
[[nodiscard]] bool is_adopted(const AdoptionMetrics& baseline, const AdoptionMetrics& candidate,
                              const AdoptionThresholds& thresholds);

} // namespace kadoka::shogi::ai_package
