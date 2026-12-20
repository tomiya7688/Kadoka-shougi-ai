#pragma once

#include "kadoka/runtime/game_history.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::training_record {

// TrainingRecord の schema 版。JSON 形式を変えるときはここを上げ、読込側で未知の版を拒否する。
inline constexpr std::uint32_t kTrainingRecordSchemaVersion = 1;

// JSON Lines の1行の上限（バイト）。1 record は1行に収まる必要がある。
inline constexpr std::size_t kMaxTrainingRecordLineBytes = std::size_t{1} << 20;

/*
{
  "責務": {
    "TrainingLayer": "参加者がどの層（自己対局・リーグ・外部対局）に属するかを表す"
  },
  "値": {
    "SelfPlay": "自己対局（wire 名 self_play）",
    "League": "リーグ対局（wire 名 league）",
    "ExternalGame": "外部対局（wire 名 external_game）"
  }
}
*/
enum class TrainingLayer : std::uint8_t {
    SelfPlay,
    League,
    ExternalGame,
};

/*
{
  "責務": {
    "TrainingParticipant": "学習・評価の元になった参加者（source / opponent）を識別する"
  },
  "フィールド": {
    "participant_id": "参加者の識別子（空不可、制御文字不可）",
    "layer": "参加者の層"
  }
}
*/
struct TrainingParticipant {
    std::string participant_id{};
    TrainingLayer layer{TrainingLayer::SelfPlay};

    /*
    {
      "責務": {
        "operator==": "2つの参加者が同じ内容かを比較する"
      },
      "引数": {
        "lhs": "比較元",
        "rhs": "比較先"
      },
      "戻り値": {
        "same": "全フィールドが一致すれば真"
      }
    }
    */
    friend bool operator==(const TrainingParticipant& lhs, const TrainingParticipant& rhs) = default;
};

/*
{
  "責務": {
    "TrainingTarget": "学習が目標とする値を保持する。観測された着手（observed_move）とは別物"
  },
  "フィールド": {
    "move_usi": "学習目標の着手（USI）。目標が無ければ null",
    "value": "学習目標の数値（有限な double）。目標が無ければ null"
  },
  "補足": [
    "観測された着手は TrainingRecord::observed_move_usi に置き、ここには再ラベル等で決めた目標だけを置く",
    "AI評価値・policy・Q 等は v1 では対象外。追加時は schema 版を上げる"
  ]
}
*/
struct TrainingTarget {
    std::optional<std::string> move_usi{};
    std::optional<double> value{};

    /*
    {
      "責務": {
        "operator==": "2つの学習目標が同じ内容かを比較する"
      },
      "引数": {
        "lhs": "比較元",
        "rhs": "比較先"
      },
      "戻り値": {
        "same": "全フィールドが一致すれば真"
      }
    }
    */
    friend bool operator==(const TrainingTarget& lhs, const TrainingTarget& rhs) = default;
};

/*
{
  "責務": {
    "TrainingModelRef": "学習・評価に使ったモデル・チェックポイント・設定の由来を、ハッシュで識別する"
  },
  "フィールド": {
    "model_hash": "モデルのハッシュ（空不可）",
    "checkpoint_hash": "チェックポイントのハッシュ（空不可）",
    "config_hash": "設定のハッシュ（空不可）"
  }
}
*/
struct TrainingModelRef {
    std::string model_hash{};
    std::string checkpoint_hash{};
    std::string config_hash{};

    /*
    {
      "責務": {
        "operator==": "2つのモデル参照が同じ内容かを比較する"
      },
      "引数": {
        "lhs": "比較元",
        "rhs": "比較先"
      },
      "戻り値": {
        "same": "全フィールドが一致すれば真"
      }
    }
    */
    friend bool operator==(const TrainingModelRef& lhs, const TrainingModelRef& rhs) = default;
};

/*
{
  "責務": {
    "TrainingRecord": "1局面の学習・評価入力を、BoardState/GameAux の参照（game_id + ply）と学習固有情報で表す"
  },
  "フィールド": {
    "game_id": "対局の ULID。BoardState/GameAux の game_id と一致させる",
    "ply": "参照する局面の ply（合法着手数）。BoardState/GameAux の ply と join する",
    "source": "学習の元になった参加者",
    "opponent": "相手の参加者（自己対局では source と同じでもよい）",
    "observed_move_usi": "その局面で実際に指された着手（USI）。GameAux の accepted な action と一致が必要",
    "training_target": "学習が目標とする値。observed_move_usi とは分離する",
    "model": "学習・評価に使ったモデル・チェックポイント・設定のハッシュ"
  },
  "補足": [
    "盤面の正本は BoardState JSONL、補助対局情報の正本は GameAux JSONL であり、この record は複製しない",
    "1 record は JSON Lines の1行。読込は行単位で行い、全体を一度に保持しなくてもよい"
  ]
}
*/
struct TrainingRecord {
    std::string game_id{};
    std::uint64_t ply{0};
    TrainingParticipant source{};
    TrainingParticipant opponent{};
    std::string observed_move_usi{};
    TrainingTarget training_target{};
    TrainingModelRef model{};

    /*
    {
      "責務": {
        "operator==": "2つの record が全項目で一致するかを比較する"
      },
      "引数": {
        "lhs": "比較元",
        "rhs": "比較先"
      },
      "戻り値": {
        "same": "全項目が一致すれば真"
      }
    }
    */
    friend bool operator==(const TrainingRecord& lhs, const TrainingRecord& rhs) = default;
};

/*
{
  "責務": {
    "JoinedTrainingRecord": "TrainingRecord と、それに対応する BoardState・GameAux の1件をまとめて保持する"
  },
  "フィールド": {
    "record": "参照元の TrainingRecord",
    "board_state": "game_id + ply で解決した BoardState",
    "matched_event": "observed_move_usi と一致する accepted な action の GameAux 事象"
  }
}
*/
struct JoinedTrainingRecord {
    TrainingRecord record{};
    kadoka::shogi::runtime::BoardStateRecord board_state{};
    kadoka::shogi::runtime::GameAuxRecord matched_event{};
};

/*
{
  "責務": {
    "BoardStateResolver": "reader hook。game_id と ply から BoardState を必要時に取り出す関数を表す"
  },
  "引数": {
    "game_id": "対局の ULID",
    "ply": "局面の ply"
  },
  "戻り値": {
    "board": "見つかった BoardState。無ければ std::nullopt"
  },
  "補足": [
    "呼び出し側は BoardState の保管場所（JSONL の読込結果など）を、この関数より長く生存させる必要がある"
  ]
}
*/
using BoardStateResolver =
    std::function<std::optional<kadoka::shogi::runtime::BoardStateRecord>(std::string_view game_id, std::uint64_t ply)>;

/*
{
  "責務": {
    "validate_training_record": "record の必須項目と値の形式を検査し、不正なら例外にする"
  },
  "引数": {
    "record": "検査する TrainingRecord"
  },
  "戻り値": {
    "none": "正しければ何も返さない"
  },
  "エラー": {
    "std::invalid_argument": "game_id・参加者・着手・目標値・ハッシュのいずれかが不正な場合"
  },
  "副作用": {
    "なし": "外部状態を変えない"
  }
}
*/
void validate_training_record(const TrainingRecord& record);

/*
{
  "責務": {
    "serialize_training_record": "1 record を検証したうえで JSON 1行に変換する"
  },
  "引数": {
    "record": "変換する TrainingRecord"
  },
  "戻り値": {
    "json": "改行を含まない JSON 文字列"
  },
  "エラー": {
    "std::invalid_argument": "validate_training_record が失敗した場合"
  }
}
*/
[[nodiscard]] std::string serialize_training_record(const TrainingRecord& record);

/*
{
  "責務": {
    "deserialize_training_record": "JSON 1行を TrainingRecord に復元し、検証する"
  },
  "引数": {
    "json": "1 record の JSON 文字列"
  },
  "戻り値": {
    "record": "復元した TrainingRecord"
  },
  "エラー": {
    "std::invalid_argument": "構文不正、schema・version の不一致、必須項目の欠落や型不一致、値の検証失敗"
  },
  "補足": [
    "未知の項目は無視する（将来の optional 項目を読めるようにするため）"
  ]
}
*/
[[nodiscard]] TrainingRecord deserialize_training_record(std::string_view json);

/*
{
  "責務": {
    "serialize_training_jsonl": "record の列を、1行1 record の JSON Lines に変換する"
  },
  "引数": {
    "records": "変換する TrainingRecord の列"
  },
  "戻り値": {
    "jsonl": "各行が改行で終わる JSON Lines"
  },
  "エラー": {
    "std::invalid_argument": "いずれかの record が不正な場合"
  }
}
*/
[[nodiscard]] std::string serialize_training_jsonl(std::span<const TrainingRecord> records);

/*
{
  "責務": {
    "deserialize_training_jsonl": "JSON Lines 全体を TrainingRecord の列に復元する"
  },
  "引数": {
    "jsonl": "JSON Lines 文字列。空行は拒否する"
  },
  "戻り値": {
    "records": "復元した TrainingRecord の列（入力の行順）"
  },
  "エラー": {
    "std::invalid_argument": "いずれかの行が不正な場合"
  }
}
*/
[[nodiscard]] std::vector<TrainingRecord> deserialize_training_jsonl(std::string_view jsonl);

/*
{
  "責務": {
    "write_training_jsonl": "record の列を出力ストリームへ1件ずつ書く（streaming 向け）"
  },
  "引数": {
    "output": "書き込み先のストリーム",
    "records": "書く TrainingRecord の列"
  },
  "戻り値": {
    "none": "書き込みのみを行う"
  },
  "副作用": {
    "出力": "output へ各 record を1行ずつ書く"
  },
  "エラー": {
    "std::invalid_argument": "いずれかの record が不正な場合（それまでに書いた行は残る）"
  }
}
*/
void write_training_jsonl(std::ostream& output, std::span<const TrainingRecord> records);

/*
{
  "責務": {
    "read_training_jsonl": "入力ストリームから1行ずつ TrainingRecord を読む（streaming 向け）"
  },
  "引数": {
    "input": "読み込む入力ストリーム"
  },
  "戻り値": {
    "records": "読んだ TrainingRecord の列"
  },
  "副作用": {
    "入力": "input を行単位で読む。全体を一度に読み込まない"
  },
  "エラー": {
    "std::invalid_argument": "行が kMaxTrainingRecordLineBytes を超える、空行がある、または record が不正な場合"
  }
}
*/
[[nodiscard]] std::vector<TrainingRecord> read_training_jsonl(std::istream& input);

/*
{
  "責務": {
    "join_training_record": "record を game_id + ply で BoardState と GameAux に結び付け、observed_move の整合を確かめる"
  },
  "引数": {
    "record": "結び付ける TrainingRecord",
    "resolve_board": "BoardState を game_id + ply から取り出す reader hook",
    "game_aux": "GameAux JSONL の読込結果"
  },
  "戻り値": {
    "joined": "BoardState と一致した GameAux 事象を含む結果"
  },
  "処理": [
    "resolve_board で BoardState を取り出し、game_id が一致するか確認する",
    "game_aux から game_id と ply が一致し、status が accepted の action を探す",
    "その action の move が observed_move_usi と一致する事象を matched_event とする"
  ],
  "エラー": {
    "std::invalid_argument": "BoardState が無い、game_id が一致しない、または一致する accepted 事象が無い場合"
  },
  "副作用": {
    "なし": "引数を変更しない"
  }
}
*/
[[nodiscard]] JoinedTrainingRecord
join_training_record(const TrainingRecord& record, const BoardStateResolver& resolve_board,
                     std::span<const kadoka::shogi::runtime::GameAuxRecord> game_aux);

/*
{
  "責務": {
    "make_span_board_resolver": "BoardState の列を検索する BoardStateResolver を作る"
  },
  "引数": {
    "boards": "検索対象の BoardState の列。呼び出し側がリゾルバより長く保持する"
  },
  "戻り値": {
    "resolver": "game_id と ply が一致する最初の BoardState を返す関数"
  },
  "副作用": {
    "なし": "boards を変更しない"
  }
}
*/
[[nodiscard]] BoardStateResolver
make_span_board_resolver(std::span<const kadoka::shogi::runtime::BoardStateRecord> boards);

} // namespace kadoka::training_record
