#pragma once

#include "kadoka/obake_maru/maru_fruit_thought.hpp"
#include "kadoka/obake_maru/maru_local_scorer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruCandidateTrace": "1 候補について、まるがどう思ったかと Core への提出結果を記録する" },
  "フィールド": {
    "move_usi": "候補の指し手（USI 形式。表せない指し手は空文字）",
    "rejected_by_maru": "同じ決定サイクルで拒否済みのため評価しなかった",
    "scored": "評価した（予算内で採点した）",
    "selected": "最終的に提出する候補として選んだ",
    "contributions": "特徴ごとの寄与",
    "total": "まるの得点",
    "noise": "seed 由来のノイズ",
    "reason": "理由コード名（reason_name の値）",
    "core_status": "unvalidated / accepted / illegal のいずれか。Core へ提出した結果"
  }
}
*/
struct MaruCandidateTrace {
    std::string move_usi{};
    bool rejected_by_maru{false};
    bool scored{false};
    bool selected{false};
    std::vector<MaruFeatureContribution> contributions{};
    double total{0.0};
    double noise{0.0};
    std::string reason{};
    std::string core_status{"unvalidated"};
};

/*
{
  "責務": { "MaruThoughtTrace": "1 手の思考（候補・寄与・Fruit Thought・予算・決定状態）を説明・debug・dataset 用に記録する" },
  "フィールド": {
    "algorithm_version": "アルゴリズムの版",
    "config_version": "設定の版",
    "seed": "決定に使った seed（設定の seed と局面と再試行回数から導く）",
    "retry_index": "同じ局面での拒否済み回数",
    "generated_count": "生成した候補の数",
    "scored_count": "採点した候補の数",
    "candidates": "生成した候補ごとの記録",
    "fruit_thoughts": "行った Fruit Thought の記録",
    "budget_total": "思考予算の総量",
    "budget_remaining": "思考予算の残り",
    "decision_status": "complete（全候補を評価）、partial（予算切れで途中終了）、no_candidate（提出できる候補なし）",
    "selected_move_usi": "提出した候補の USI。提出なしなら空文字"
  },
  "補足": ["Core の状態には影響しない", "発話文は含めない（理由コードだけを持つ）"]
}
*/
struct MaruThoughtTrace {
    std::string algorithm_version{};
    std::string config_version{};
    std::uint64_t seed{0};
    std::uint32_t retry_index{0};
    std::size_t generated_count{0};
    std::size_t scored_count{0};
    std::vector<MaruCandidateTrace> candidates{};
    std::vector<MaruFruitEvent> fruit_thoughts{};
    std::uint32_t budget_total{0};
    std::uint32_t budget_remaining{0};
    std::string decision_status{};
    std::string selected_move_usi{};

    /*
    {
      "責務": { "mark_core_status": "指定の USI の候補へ Core の提出結果を書き込む" },
      "処理": ["USI が一致する候補を探す", "一致した候補の core_status を書き換える"],
      "引数": {
        "move_usi": "提出した指し手の USI",
        "status": "accepted または illegal"
      },
      "副作用": { "candidates": "一致する候補の core_status が変わる" }
    }
    */
    void mark_core_status(std::string_view move_usi, std::string_view status);

    /*
    {
      "責務": { "to_json": "思考の記録を 1 行の JSON 文字列にする" },
      "処理": ["版・seed・予算・決定状態を書く", "候補ごとの寄与を書く", "Fruit Thought を thought 名で書く"],
      "戻り値": { "json": "1 行の JSON 文字列" },
      "補足": ["文字列は JSON の規則に合わせて escape する"]
    }
    */
    [[nodiscard]] std::string to_json() const;
};

/*
{
  "責務": { "json_escape": "文字列を JSON の文字列リテラルの中身として安全な形にする" },
  "処理": ["引用符・バックスラッシュ・制御文字を escape する"],
  "引数": { "text": "変換する文字列" },
  "戻り値": { "escaped": "escape 後の文字列（前後の引用符は含まない）" }
}
*/
[[nodiscard]] std::string json_escape(std::string_view text);

} // namespace kadoka::shogi::obake_maru
