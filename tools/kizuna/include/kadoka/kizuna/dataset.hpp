#pragma once

/*
{
  "責務": { "kizuna_dataset": "命絆の一局を kadoka.kizuna.dataset version 1 の JSON Lines の行にする（保存は呼び出し側）" },
  "依存": ["kadoka/kizuna/kizuna.hpp", "標準ライブラリ"],
  "補足": ["行の形式の正本は doc/ai/KIZUNA_ECOSYSTEM_V0.md", "64bit の seed と状態ハッシュは文字列にする"]
}
*/

#include "kadoka/kizuna/kizuna.hpp"

#include <string>
#include <vector>

namespace kadoka::kizuna {

/*
{
  "責務": { "DatasetContext": "一局の由来の情報" },
  "フィールド": {
    "game_id": "対局の識別子",
    "source": "データの由来（self_play、external、generated など）",
    "participant_id": "参加した個体の識別子"
  }
}
*/
struct DatasetContext {
    std::string game_id{};
    std::string source{};
    std::string participant_id{};
};

/*
{
  "責務": { "GameResult": "命絆側から見た対局の結果" }
}
*/
enum class GameResult { Win, Loss, Draw };

/*
{
  "責務": { "dataset_header_line": "開始行（由来・manifest・config・初期集団）を作る" },
  "引数": {
    "state": "手番 0 の生態系",
    "manifest": "state を作った manifest",
    "config": "state を作った調整値",
    "context": "一局の由来"
  },
  "戻り値": { "line": "改行を含まない JSON 1行" },
  "エラー": {
    "std::logic_error": "手番が確定済みのとき",
    "std::invalid_argument": "有限でない数値があるとき"
  }
}
*/
[[nodiscard]] std::string dataset_header_line(const EcosystemState& state, const InitialPopulationManifest& manifest,
                                              const EcoConfig& config, const DatasetContext& context);

/*
{
  "責務": { "dataset_turn_line": "直前に確定した手番の行（候補・投票・提案・集団・事象・系譜）を作る" },
  "引数": {
    "state": "commit_transition の直後の生態系",
    "decision": "その手番の evaluate の結果",
    "candidates": "その手番の候補",
    "eval_delta": "commit_transition に渡した値"
  },
  "戻り値": { "line": "改行を含まない JSON 1行" },
  "エラー": {
    "std::logic_error": "確定した手番が無い、または選択が直前の要約と違うとき",
    "std::invalid_argument": "候補数と decision が合わない、または有限でない数値があるとき"
  }
}
*/
[[nodiscard]] std::string dataset_turn_line(const EcosystemState& state, const EcoDecision& decision,
                                            const std::vector<CandidateFeatures>& candidates, double eval_delta);

/*
{
  "責務": { "dataset_result_line": "結果行（勝敗と、生き残った個体とその初代の祖先）を作る" },
  "引数": {
    "state": "終局時の生態系",
    "result": "対局の結果"
  },
  "戻り値": { "line": "改行を含まない JSON 1行" }
}
*/
[[nodiscard]] std::string dataset_result_line(const EcosystemState& state, GameResult result);

} // namespace kadoka::kizuna
