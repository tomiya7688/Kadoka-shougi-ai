#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/thompson/thompson_sampling.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::thompson {

/*
{
  "責務": { "ThompsonEngineConfig": "Thompson Sampling 個体の予算と乱数の設定を保持する" },
  "フィールド": {
    "seed": "乱数の種。同じ局面・予算・seed なら同じ手を返す（暫定 preset、#488）",
    "default_node_limit": "node_limit が無いときの rollout 数の上限（暫定 preset、#488）",
    "max_rollout_plies": "1 回の rollout の打ち切り手数。超えたら Truncated（未完了）とし、incomplete_policy に従う（暫定 preset、#488）",
    "score_scale_cp": "事後平均 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#488）",
    "incomplete_policy": "未完了の rollout の扱い。既定の NeutralHalf は旧実装の 0.5 補完と同じ対照条件（既定値は暫定、#541）"
  },
  "補足": ["暫定 preset の値は設定と一緒に記録する（#488、#541）"]
}
*/
struct ThompsonEngineConfig {
    std::uint64_t seed{1};
    std::uint64_t default_node_limit{1000};
    std::uint32_t max_rollout_plies{200};
    std::int32_t score_scale_cp{1000};
    IncompletePolicy incomplete_policy{IncompletePolicy::NeutralHalf};
};

/*
{
  "責務": { "ArmReport": "1 候補の件数・事後分布・比率を報告用に保持する（#541）" },
  "フィールド": {
    "move": "候補手",
    "tally": "rollout の結果の件数",
    "alpha": "事後分布の α",
    "beta": "事後分布の β",
    "mean": "事後平均",
    "bounds": "全試行の平均の下界と上界。試行が無ければ空",
    "selection_share": "全選択回数に対する、この候補の選択回数の割合",
    "completion_rate": "完了 / 中断を除く試行。試行が無ければ空",
    "truncation_rate": "未完了 / 中断を除く試行。試行が無ければ空"
  }
}
*/
struct ArmReport {
    Move move{};
    ArmTally tally{};
    double alpha{1.0};
    double beta{1.0};
    double mean{0.5};
    std::optional<ValueBounds> bounds{};
    double selection_share{0.0};
    std::optional<double> completion_rate{};
    std::optional<double> truncation_rate{};
};

/*
{
  "責務": { "ThompsonSearchReport": "探索結果と候補別の報告をまとめて保持する（#541）" },
  "フィールド": {
    "result": "search と同じ探索結果",
    "arms": "合法手の順に並んだ候補別の報告"
  },
  "補足": ["終局・合法手 0 の局面では arms は空"]
}
*/
struct ThompsonSearchReport {
    SearchResult result{};
    std::vector<ArmReport> arms{};
};

/*
{
  "責務": { "root_reward": "終端の判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者が根の手番なら 1、敗者が根の手番なら 0 を返す",
    "勝者が相手なら 0、敗者が相手なら 1 を返す",
    "勝敗が無い引分と未確定は 0.5 を返す"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "root": "根局面の手番（探索を始める側）"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[0,1]" },
  "補足": [
    "勝者と敗者の符号を反転すると報酬は 1 - r になる（単体試験で確かめる）",
    "先後の絶対値で判定し、rollout 中の手番交代に影響されない"
  ]
}
*/
[[nodiscard]] double root_reward(const TerminalPositionResult& terminal, Color root);

/*
{
  "責務": { "repetition_outcome": "千日手の判定結果を、根の手番から見た rollout の結果に変換する（#541）" },
  "処理": [
    "千日手でなければ空を返す",
    "Core の引分判定は TrueDraw（真の引分）",
    "連続王手の千日手は、反則側が根の手番なら Loss、相手なら Win"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "outcome": "根の手番から見た結果。千日手でなければ空" },
  "副作用": { "状態": "なし" },
  "補足": ["rollout の千日手判定の写像を、試験から直接確かめるために公開している（#541）"]
}
*/
[[nodiscard]] std::optional<RolloutOutcome> repetition_outcome(RepetitionStatus status, Color root);

/*
{
  "責務": { "sensitivity_mean": "未完了の結果を値 x と置いたときの、候補の全試行の平均を返す（感度分析の 1 点。#541）" },
  "処理": [
    "完了の平均 m = (Win + 0.5 × TrueDraw) / 完了数 を報告の件数から求める",
    "完了率 c = 完了数 / 中断を除く試行数 とし、c × m + (1 − c) × x を返す",
    "試行が無ければ空を返す。完了が無ければ x を返す"
  ],
  "引数": {
    "arm": "候補別の報告（件数を使う）",
    "x": "未完了の結果の値。[0,1] の範囲で呼び出し側が指定する（既定値は置かない。#541）"
  },
  "戻り値": { "mean": "x を与えたときの全試行の平均。試行が無ければ空" },
  "例外": { "std::invalid_argument": "x が [0,1] の外、または NaN のとき" },
  "副作用": { "状態": "なし" },
  "補足": [
    "x = 0 と x = 1 は ArmReport::bounds の下界と上界に一致する",
    "x の値の集合は Issue 本文に定義が無いため、この関数は値を決めず、呼び出し側に任せる（仕様不足。#541）"
  ]
}
*/
[[nodiscard]] std::optional<double> sensitivity_mean(const ArmReport& arm, double x);

/*
{
  "責務": { "ThompsonSamplingEngine": "候補手の Beta 事後分布に従い rollout を割り当てて、事後平均が最大の手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、終端なら指さずに終える",
    "候補ごとに Thompson sampling で rollout を割り当て、報酬で事後分布を更新する",
    "node_limit か time_limit で止め、試行済みの候補のうち事後平均が最大の手を返す"
  ],
  "フィールド": { "config_": "予算と乱数の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる",
    "depth_limit は使わない（#488）。千日手は履歴つき探索で rollout 内も Core の adjudicate_repetition で判定する（#488）",
    "中断は request_cancel で立てた旗を各試行の前と rollout の各手の前に確かめる（#486 と同じ形）"
  ]
}
*/
class ThompsonSamplingEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ThompsonSamplingEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "予算と乱数の設定。既定値は暫定 preset（#488）" }
    }
    */
    explicit ThompsonSamplingEngine(ThompsonEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_thompson_sampling" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "Thompson sampling で候補手を評価し、事後平均が最大の合法手を返す" },
      "処理": [
        "根の終端判定が終端なら、指さずに理由を info へ書く",
        "合法手を列挙し、先頭を fallback として最初から確保する",
        "試行ごとに node_limit と time_limit を確かめ、候補を選んで rollout を行い報酬で更新する",
        "試行済みの候補のうち事後平均が最大の手を返す。無ければ fallback を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は rollout 数の上限。depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は実行した rollout 数。score_cp は事後平均から換算した評価値。info は停止理由"
      },
      "副作用": { "状態": "なし。探索器の内部状態は残さない" },
      "補足": ["合法手が無い局面では best_move を既定値のままにする"]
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
      "責務": { "search": "履歴つきの探索要求を処理する。rollout の千日手判定に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "search_report": "履歴つき探索を行い、探索結果と候補別の件数・事後分布を返す（#541）" },
      "処理": [
        "履歴の末尾が局面と一致しなければ std::invalid_argument を投げる",
        "search と同じ探索本体を実行し、候補別の報告を組み立てる"
      ],
      "引数": { "request": "局面・上限・履歴をまとめた要求" },
      "戻り値": { "report": "探索結果と候補別の報告" },
      "副作用": { "状態": "なし。探索器の内部状態は残さない" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] ThompsonSearchReport search_report(const SearchRequest& request);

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
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。search と search_report から呼ばれる（#541 で報告を返す形に変えた）" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限", "history": "局面履歴。末尾は position" },
      "戻り値": { "report": "探索結果と候補別の報告" }
    }
    */
    [[nodiscard]] ThompsonSearchReport search_with_history(const Position& position, const SearchLimits& limits,
                                                           std::span<const Position> history);

    ThompsonEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::thompson
