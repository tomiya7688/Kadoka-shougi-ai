#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace kadoka::official {

/*
{
  "責務": {
    "RecordedSearch": "探索1回分の局面、根の候補手、最善手を保持する（対局記録の材料）"
  },
  "フィールド": {
    "position_sfen": "探索した局面のSFEN",
    "candidates": "根の候補手（USI と評価値）。評価の高い順",
    "best_move_usi": "探索が返した最善手のUSI"
  }
}
*/
struct RecordedSearch {
    std::string position_sfen;
    std::vector<kadoka::training_sample::Candidate> candidates;
    std::string best_move_usi;
};

/*
{
  "責務": {
    "RecordingEngine": "既存のEngineを包み、探索のたびに根の候補手を記録する。探索の結果は包んだEngineのものをそのまま返す"
  },
  "フィールド": {
    "inner_": "包むEngine（所有しない。寿命は呼び出し側が保証する）",
    "records_": "探索ごとの記録（呼ばれた順）"
  },
  "補足": [
    "1回の探索で search_root_candidates を1回だけ呼ぶため、探索の回数は増えない"
  ]
}
*/
class RecordingEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": {
        "RecordingEngine": "包むEngineを受け取り、記録を空で始める"
      },
      "引数": {
        "inner": "包むEngine（寿命は呼び出し側が保証する）"
      },
      "エラー": {
        "std::invalid_argument": "inner が null の場合（参照のため発生しない）"
      }
    }
    */
    explicit RecordingEngine(shogi::Engine& inner);

    /*
    {
      "責務": {
        "name": "包んだEngineの表示名を返す"
      },
      "戻り値": {
        "name": "表示名"
      },
      "副作用": {
        "なし": "記録は変えない"
      }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": {
        "search": "包んだEngineで探索し、根の候補手を記録してから結果を返す"
      },
      "処理": [
        "inner の search_root_candidates を既定の上限で1回呼ぶ",
        "局面・候補・最善手を records_ に追加する",
        "従来の探索結果を返す"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "探索の制限"
      },
      "戻り値": {
        "result": "包んだEngineの探索結果"
      },
      "副作用": {
        "records_": "探索1回分を追加する"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": {
        "records": "記録された探索の一覧を返す"
      },
      "戻り値": {
        "records": "探索の記録（呼ばれた順）"
      },
      "副作用": {
        "なし": "読み取りのみ"
      }
    }
    */
    [[nodiscard]] const std::vector<RecordedSearch>& records() const noexcept;

  private:
    shogi::Engine& inner_;
    std::vector<RecordedSearch> records_{};
};

/*
{
  "責務": {
    "GameRecord": "1局の記録（初期局面、指し手、結果、両対局者の探索記録）を保持する"
  },
  "フィールド": {
    "initial": "対局の開始局面",
    "moves": "採用された指し手の列（合法手のみ）",
    "outcome": "対局結果（先手・後手の勝者と敗者）",
    "black_model・white_model": "先手・後手の参照（sample の model_id・model_version に入る）",
    "black_records・white_records": "先手・後手の RecordingEngine の記録"
  }
}
*/
struct GameRecord {
    shogi::Position initial;
    std::vector<shogi::Move> moves;
    shogi::runtime::GameOutcome outcome{};
    best::ArtifactReference black_model;
    best::ArtifactReference white_model;
    std::vector<RecordedSearch> black_records;
    std::vector<RecordedSearch> white_records;
};

/*
{
  "責務": {
    "build_game_samples": "対局記録から1手ごとの学習 sample（kadoka.path_history.full）を作る"
  },
  "処理": [
    "初期局面から指し手を1つずつ進め、各手番の局面を求める",
    "その局面の探索記録のうち、採用された手と最善手が一致する最後の記録を探す",
    "経路履歴を手順どおりに積み、from_path_history で sample にする",
    "結果は手番側の視点（勝ちは1、引き分けは0、負けは-1）にする"
  ],
  "引数": {
    "game": "対局記録"
  },
  "戻り値": {
    "samples": "手順順の sample の列（1手に1 sample）"
  },
  "エラー": {
    "std::invalid_argument": "sample として不正な場合（候補に採用手が無い等）",
    "std::runtime_error": "採用手に対応する探索記録が無い場合"
  }
}
*/
[[nodiscard]] std::vector<kadoka::training_sample::TrainingSample> build_game_samples(const GameRecord& game);

/*
{
  "責務": {
    "write_samples_jsonl": "sample の列を JSON Lines のファイルへ書き出す"
  },
  "処理": [
    "親ディレクトリが無ければ作る",
    "training_sample の export_json_lines で書き出す"
  ],
  "引数": {
    "path": "書き出し先のファイル",
    "samples": "書き出す sample の列"
  },
  "副作用": [
    "path のファイルを上書きする"
  ],
  "エラー": {
    "std::invalid_argument": "いずれかの sample が不正な場合",
    "std::runtime_error": "書き込みに失敗した場合"
  }
}
*/
void write_samples_jsonl(const std::filesystem::path& path,
                         const std::vector<kadoka::training_sample::TrainingSample>& samples);

} // namespace kadoka::official
