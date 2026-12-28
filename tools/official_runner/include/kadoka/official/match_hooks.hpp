#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/official/generation_runner.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace kadoka::official {

/*
{
  "責務": {
    "EngineFactory": "モデル参照（IDと版）から対局用の Engine を生成する接続口（実体は公式モデルの読込実装が与える。Issue #69 で未接続）"
  },
  "引数": {
    "model": "生成するモデルの参照"
  },
  "戻り値": {
    "engine": "新しい Engine。生成できない場合は例外か空を返す"
  }
}
*/
using EngineFactory = std::function<std::unique_ptr<shogi::Engine>(const best::ArtifactReference& model)>;

/*
{
  "責務": {
    "MatchHookConfig": "対局で動かす selfplay・evaluate フックの設定を保持する"
  },
  "フィールド": {
    "engines": "Engine の生成口",
    "dataset_dir": "selfplay の JSON Lines を書くdirectory",
    "selfplay_games": "selfplay の対局数（1以上。仕様の値が無いため既定値を持たない）",
    "evaluation_games": "候補と公式の評価対局数（1以上。仕様の値が無いため既定値を持たない）",
    "limits": "対局の探索制限と打ち切り条件"
  }
}
*/
struct MatchHookConfig {
    EngineFactory engines;
    std::filesystem::path dataset_dir;
    std::uint32_t selfplay_games = 0;
    std::uint32_t evaluation_games = 0;
    shogi::runtime::MatchLimits limits{};
};

/*
{
  "責務": {
    "make_match_selfplay_hook": "公式モデル同士を headless match で対局させ、学習 sample の JSON Lines を書く selfplay フックを作る"
  },
  "処理": [
    "先手と後手の Engine を公式モデルの参照から別々に生成する",
    "平手初期局面から selfplay_games 局を対局し、採用された着手ごとに sample を作る",
    "dataset_dir の selfplay-gen-<世代>.jsonl へ書き出し、そのパスを返す"
  ],
  "引数": {
    "config": "対局の設定"
  },
  "戻り値": {
    "hook": "RunnerHooks::selfplay に渡せる関数"
  },
  "副作用": [
    "dataset_dir にファイルを作る（同じ世代の再実行は置き換える）"
  ],
  "エラー": {
    "std::invalid_argument": "生成口が未設定、dataset_dir が空、または selfplay_games が0の場合",
    "std::runtime_error": "Engine を生成できない、対局が結果なしで止まった、または sample が0件の場合"
  }
}
*/
[[nodiscard]] std::function<std::string(const GenerationContext&)> make_match_selfplay_hook(MatchHookConfig config);

/*
{
  "責務": {
    "make_match_evaluate_hook": "候補と公式を headless match で対局させ、両者の評価集計を返す evaluate フックを作る"
  },
  "処理": [
    "evaluation_games 局を、候補の先手と後手を交互にして対局する",
    "候補視点と公式視点の結果を tally_match_results で集計する",
    "公式の rating を1500とし、候補の rating は得点率から Elo の式で求める"
  ],
  "引数": {
    "config": "対局の設定（dataset_dir と selfplay_games は使わない）"
  },
  "戻り値": {
    "hook": "RunnerHooks::evaluate に渡せる関数"
  },
  "エラー": {
    "std::invalid_argument": "生成口が未設定、または evaluation_games が0の場合",
    "std::runtime_error": "Engine を生成できない、または対局が結果なしで止まった場合（部分的な集計は返さない）"
  }
}
*/
[[nodiscard]] std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference&)>
make_match_evaluate_hook(MatchHookConfig config);

} // namespace kadoka::official
