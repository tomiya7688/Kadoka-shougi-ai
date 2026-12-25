#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::thompson {

/*
{
  "責務": { "TruncationPolicy": "打ち切り・未確定の rollout を、事後分布の更新にどう扱うかを選ぶ" },
  "値": {
    "NeutralHalf": "現行の対照条件。打ち切り・未確定を報酬 0.5 として更新する（既定、#541）",
    "Exclude": "打ち切り・未確定の rollout は更新に使わない。試行数には数える（#541）"
  },
  "補足": ["Exclude は残りの候補の選択に偏りを生みうるため、比較対象として別条件で扱う（#541）"]
}
*/
enum class TruncationPolicy : std::uint8_t {
    NeutralHalf,
    Exclude,
};

/*
{
  "責務": { "RolloutOutcome": "1 回の rollout が何で終わったかを分類する" },
  "値": {
    "Win": "根の手番が勝った（Core の終局判定または連続王手の千日手）",
    "Loss": "根の手番が負けた（Core の終局判定または連続王手の千日手）",
    "Draw": "真の引分。Core の千日手判定、または勝敗の無い終局",
    "Truncated": "max_rollout_plies に達して打ち切られた。引分ではない（#541）",
    "Unresolved": "未終端なのに合法手が 0。Core と矛盾する未確定（#541）",
    "Interrupted": "中断旗により途中で止まった。学習結果へは混入させない（#541）"
  }
}
*/
enum class RolloutOutcome : std::uint8_t {
    Win,
    Loss,
    Draw,
    Truncated,
    Unresolved,
    Interrupted,
};

/*
{
  "責務": { "ArmOutcomeCounts": "1 つの候補手について、rollout の分類ごとの件数を保持する" },
  "フィールド": {
    "trials": "この候補に割り当てた rollout の数（打ち切り・未確定を含む）",
    "updated": "事後分布の更新に使った rollout の数",
    "wins": "根の勝ちの数",
    "losses": "根の負けの数",
    "draws": "真の引分の数",
    "truncated": "手数上限による打ち切りの数",
    "unresolved": "未確定の数"
  },
  "補足": ["trials は wins + losses + draws + truncated + unresolved に等しい（中断を除く）"]
}
*/
struct ArmOutcomeCounts {
    std::uint64_t trials{0};
    std::uint64_t updated{0};
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};
    std::uint64_t truncated{0};
    std::uint64_t unresolved{0};
};

/*
{
  "責務": { "ThompsonSearchReport": "1 回の探索で候補ごとに数えた rollout の分類と事後平均を保持する（#541）" },
  "フィールド": {
    "arms": "候補手ごとの件数。添字は合法手の並びに対応する",
    "posterior_mean": "候補手ごとの探索終了時の事後平均。試行が無い候補は 0.5（事前分布の平均）",
    "interrupted": "中断により途中で止まった rollout の数。どの候補の更新にも使わない"
  },
  "補足": ["探索ごとに作り直し、探索器の内部状態としては残さない"]
}
*/
struct ThompsonSearchReport {
    std::vector<ArmOutcomeCounts> arms;
    std::vector<double> posterior_mean;
    std::uint64_t interrupted{0};
};

/*
{
  "責務": { "ThompsonEngineConfig": "Thompson Sampling 個体の予算と乱数の設定を保持する" },
  "フィールド": {
    "seed": "乱数の種。同じ局面・予算・seed なら同じ手を返す（暫定 preset、#488）",
    "default_node_limit": "node_limit が無いときの rollout 数の上限（暫定 preset、#488）",
    "max_rollout_plies": "1 回の rollout の打ち切り手数。超えたら打ち切りとして分類する（暫定 preset、#488）",
    "score_scale_cp": "事後平均 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#488）",
    "truncation_policy": "打ち切り・未確定の扱い。既定は現行の 0.5 補完（対照条件、#541）"
  },
  "補足": ["暫定 preset の値は設定と一緒に記録する（#488）"]
}
*/
struct ThompsonEngineConfig {
    std::uint64_t seed{1};
    std::uint64_t default_node_limit{1000};
    std::uint32_t max_rollout_plies{200};
    std::int32_t score_scale_cp{1000};
    TruncationPolicy truncation_policy{TruncationPolicy::NeutralHalf};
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
      "責務": { "search_with_report": "履歴つき探索を行い、同時に候補ごとの rollout の分類を report へ書く（#541）" },
      "処理": [
        "履歴が空、または末尾が局面と一致しなければ std::invalid_argument を投げる",
        "search と同じ探索を行い、分類の件数を report へ書く"
      ],
      "引数": {
        "request": "局面・上限・履歴。履歴の末尾は局面と一致すること",
        "report": "分類の件数の出力先。呼び出しごとに作り直す"
      },
      "戻り値": { "result": "探索結果。search(request) と同じ値になる" },
      "副作用": { "状態": "report を書き換える。探索器の内部状態は変えない" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search_with_report(const SearchRequest& request, ThompsonSearchReport& report);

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
      "責務": { "search_with_history": "履歴を受け取る探索本体。search と search_with_report から呼ばれる" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限",
        "history": "局面履歴。末尾は position",
        "report": "分類の出力先。nullptr なら分類を記録しない（#541）"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history, ThompsonSearchReport* report);

    ThompsonEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::thompson
