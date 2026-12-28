#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/official/generation_runner.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace kadoka::official {

/*
{
  "責務": {
    "kUntrainedModelVersion": "学習前の公式モデルを表す版。この版は統計を持たず、合法手から乱数で指す"
  }
}
*/
inline constexpr std::string_view kUntrainedModelVersion = "untrained";

/*
{
  "責務": {
    "kDefaultMatchGames": "selfplay と evaluate の1段階あたりの対局数の既定値"
  },
  "補足": "暫定値です（Issue #69）。"
}
*/
inline constexpr std::uint64_t kDefaultMatchGames = 100; // 仮の値（#69）

/*
{
  "責務": {
    "kDefaultMatchMaxPlies": "1局の手数の上限の既定値（runtime の MatchLimits の既定値と同じ）"
  }
}
*/
inline constexpr std::uint32_t kDefaultMatchMaxPlies = 512;

/*
{
  "責務": {
    "EngineFactory": "モデル参照から対局用の Engine を1局分作る口"
  },
  "引数": {
    "model": "モデル参照", "initial": "対局の開始局面", "seed": "手の選択に使う乱数の種"
  },
  "戻り値": {
    "engine": "1局だけに使う Engine"
  },
  "補足": "モデルレジストリなど別の解決先は、この型で差し替えます。"
}
*/
using EngineFactory = std::function<std::unique_ptr<shogi::Engine>(const best::ArtifactReference& model,
                                                                   const shogi::Position& initial, std::uint64_t seed)>;

/*
{
  "責務": {
    "MatchSettings": "selfplay と evaluate の対局条件を保持する"
  },
  "フィールド": {
    "games": "対局数（先後を交互にする）", "max_plies": "1局の手数の上限", "initial": "開始局面"
  }
}
*/
struct MatchSettings {
    std::uint64_t games = kDefaultMatchGames;
    std::uint32_t max_plies = kDefaultMatchMaxPlies;
    shogi::Position initial = shogi::Position::startpos();
};

/*
{
  "責務": {
    "make_trainer_v1_engine_factory": "trainer_v1 の checkpoint から指し手を選ぶ Engine を作る口を返す"
  },
  "処理": [
    "版が untrained なら統計なしの Engine を作る",
    "それ以外は版を checkpoint のパスとして読み、training_config_hash（history_aware）を照合する",
    "読んだ統計はパスごとに保持して再利用する",
    "Engine は経路の一致する統計があれば chosen_move の件数に比例して、無ければ合法手から等確率で選ぶ"
  ],
  "戻り値": {
    "factory": "EngineFactory"
  },
  "エラー": {
    "std::runtime_error": "checkpoint の破損、config_hash の不一致、統計の不整合（口の呼び出し時）",
    "std::filesystem::filesystem_error": "checkpoint を読めない場合（口の呼び出し時）"
  }
}
*/
[[nodiscard]] EngineFactory make_trainer_v1_engine_factory();

/*
{
  "責務": {
    "make_match_selfplay_hook": "公式モデルと直前の公式モデルを対局させ、学習 sample の JSON Lines を書く selfplay フックを作る"
  },
  "処理": [
    "直前の公式モデルが無ければ公式モデル同士で対局する",
    "先後を交互にして games 局を指し、1手1 sample を作る",
    "dataset_dir/generation-<世代>/selfplay.jsonl へ一時ファイル経由で書き、そのパスを返す"
  ],
  "引数": {
    "factory": "Engine を作る口", "dataset_dir": "データの保存先", "settings": "対局条件"
  },
  "戻り値": {
    "hook": "RunnerHooks::selfplay に渡せる関数"
  },
  "エラー": {
    "std::invalid_argument": "factory が未設定、dataset_dir が空、対局数か手数の上限が0の場合",
    "std::runtime_error": "対局が途中で止まった、または sample が0件の場合（フックの呼び出し時）"
  }
}
*/
[[nodiscard]] std::function<std::string(const GenerationContext&)>
make_match_selfplay_hook(EngineFactory factory, std::filesystem::path dataset_dir, MatchSettings settings = {});

/*
{
  "責務": {
    "make_match_evaluate_hook": "候補と公式モデルを対局させ、両者の評価集計を返す evaluate フックを作る"
  },
  "処理": [
    "先後を交互にして games 局を指す。手数上限・千日手・持将棋の指し直しは引き分けに数える",
    "公式モデルの rating を 1500 とし、候補は得点率から Elo 差を足す（得点率は半局分の範囲に切り詰める）"
  ],
  "引数": {
    "factory": "Engine を作る口", "settings": "対局条件"
  },
  "戻り値": {
    "hook": "RunnerHooks::evaluate に渡せる関数"
  },
  "エラー": {
    "std::invalid_argument": "factory が未設定、対局数か手数の上限が0の場合",
    "std::runtime_error": "対局が途中で止まった場合（フックの呼び出し時。部分的な集計は返さない）"
  }
}
*/
[[nodiscard]] std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference&)>
make_match_evaluate_hook(EngineFactory factory, MatchSettings settings = {});

} // namespace kadoka::official
