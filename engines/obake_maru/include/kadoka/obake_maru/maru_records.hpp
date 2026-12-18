#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruDatasetKind": "まる由来データが生の記録か、再評価で作った派生データかを区別する" },
  "補足": ["raw_maru は未加工の対局・拒否記録。relabeled_derived は強いエンジンで再評価した派生データ"]
}
*/
enum class MaruDatasetKind : std::uint8_t {
    RawMaru,
    RelabeledDerived,
};

/*
{
  "責務": { "MaruProvenance": "データがまるの何の版・設定・seed から生じたかを記録する" },
  "フィールド": {
    "engine_name": "エンジンの名前",
    "algorithm_version": "アルゴリズムの版",
    "config_version": "設定の版（共通メタデータ #22 の対応先）",
    "seed": "基になった seed"
  }
}
*/
struct MaruProvenance {
    std::string engine_name{};
    std::string algorithm_version{};
    std::string config_version{};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "MaruRejectedActionRecord": "Core に拒否された提案 1 件の記録を、合法手の履歴とは別の形で表す" },
  "フィールド": {
    "game_ref": "対局の参照（呼び出し側が与える）",
    "ply": "局面の手数",
    "observation_sfen": "提案時の観測局面",
    "proposed_usi": "拒否された提案の USI（表せない提案は空文字）",
    "accepted": "常に偽（拒否された記録のため）",
    "rejection_category": "拒否の分類（illegal_move、no_proposal）",
    "retry_index": "同じ局面での拒否回数（この記録の前までの数）",
    "provenance": "版・設定・seed",
    "dataset_kind": "生データか派生データか"
  },
  "補足": ["canonical な合法手の履歴へ混ぜない"]
}
*/
struct MaruRejectedActionRecord {
    std::string game_ref{};
    std::uint32_t ply{0};
    std::string observation_sfen{};
    std::string proposed_usi{};
    bool accepted{false};
    std::string rejection_category{};
    std::uint32_t retry_index{0};
    MaruProvenance provenance{};
    MaruDatasetKind dataset_kind{MaruDatasetKind::RawMaru};
};

/*
{
  "責務": { "to_json_line": "拒否記録を 1 行の JSON 文字列にする" },
  "処理": ["各項目を決まった順で JSON にする", "文字列は escape する"],
  "引数": { "record": "書き出す拒否記録" },
  "戻り値": { "line": "改行を含まない 1 行の JSON 文字列" }
}
*/
[[nodiscard]] std::string to_json_line(const MaruRejectedActionRecord& record);

/*
{
  "責務": { "MaruBeliefGapEntry": "まるの評価と強いエンジンの評価の順位差を、候補 1 件分の記録として表す" },
  "フィールド": {
    "move_usi": "候補の指し手（USI）",
    "maru_rank": "まるの評価での順位（1 が最上位）",
    "teacher_rank": "強いエンジンの評価での順位（1 が最上位）",
    "maru_total": "まるの得点",
    "teacher_score_cp": "強いエンジンの評価値（cp）",
    "rank_gap": "まるの順位から強いエンジンの順位を引いた値（正なら、まるが過大評価）",
    "misconception": "まるが最上位に選び、強いエンジンでは下位半分の候補の場合は真"
  }
}
*/
struct MaruBeliefGapEntry {
    std::string move_usi{};
    std::uint32_t maru_rank{0};
    std::uint32_t teacher_rank{0};
    double maru_total{0.0};
    double teacher_score_cp{0.0};
    std::int64_t rank_gap{0};
    bool misconception{false};
};

/*
{
  "責務": { "analyze_belief_gap": "まるの評価と強いエンジンの評価を候補ごとに突き合わせ、順位の差を求める" },
  "処理": [
    "両方の一覧に同じ候補が揃っているかを確かめる",
    "得点の高い順に順位を付ける（同点は入力の先頭を優先）",
    "まるの最上位が強いエンジンの下位半分なら誤解の候補とする"
  ],
  "引数": {
    "maru_scores": "候補ごとのまるの得点（USI と得点の組）",
    "teacher_scores": "候補ごとの強いエンジンの評価値（USI と cp の組）"
  },
  "戻り値": { "entries": "まるの一覧の順に並んだ差の記録" },
  "エラー": { "std::invalid_argument": "候補の集合が一致しない、または候補が空" },
  "補足": ["再評価の派生データ（relabeled_derived）の解析に使う。生データへは書き戻さない"]
}
*/
[[nodiscard]] std::vector<MaruBeliefGapEntry>
analyze_belief_gap(const std::vector<std::pair<std::string, double>>& maru_scores,
                   const std::vector<std::pair<std::string, double>>& teacher_scores);

} // namespace kadoka::shogi::obake_maru
