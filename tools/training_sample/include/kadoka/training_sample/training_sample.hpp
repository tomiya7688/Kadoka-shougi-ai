#pragma once

#include "kadoka/ai_package/path_history.hpp"

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::training_sample {

// 学習sampleのschema版。JSON形式を変えるときはここを上げ、読込側で未知の版を拒否する。
inline constexpr int kSchemaVersion = 1;

// 経路履歴の保存形式の版（PathHistory::serialize のheaderに入るversion）。
inline constexpr int kHistoryFormatVersion = 1;

/*
{
  "責務": {
    "Candidate": "1つの候補手と、その評価値を保持する"
  },
  "フィールド": {
    "move_usi": "候補手のUSI表記（空不可）",
    "score": "候補手の評価値（有限な double）"
  },
  "補足": [
    "candidates の中で同じ move_usi が複数あっても、この型は拒否しない"
  ]
}
*/
struct Candidate {
    std::string move_usi{};
    double score{0.0};

    /*
    {
      "責務": {
        "operator==": "2つの候補が同じ内容かを比較する"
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
    friend bool operator==(const Candidate& lhs, const Candidate& rhs) = default;
};

/*
{
  "責務": {
    "TrainingSample": "1局面の学習入力、候補手、選んだ手、結果、モデル情報を保持する"
  },
  "フィールド": {
    "schema_version": "sample形式の版（現在は kSchemaVersion のみ）",
    "history_format_version": "経路履歴の保存形式の版（現在は kHistoryFormatVersion のみ）",
    "format_id": "経路履歴の形式識別名（PathHistory::format_id）",
    "position_sfen": "現在局面のSFEN",
    "moves_usi": "初期局面からの着手列（空可）",
    "initial_position_sfen": "履歴の開始局面のSFEN",
    "side_to_move": "現在の手番。b（先手）かw（後手）",
    "candidates": "候補手と評価値の配列（空不可）",
    "chosen_move": "選んだ着手。candidates に含まれる必要がある",
    "result": "手番側から見た結果。1は勝ち、0は引き分け、-1は負け",
    "model_id": "学習・推論に使ったモデルの識別子（空不可）",
    "model_version": "モデルの版（空不可）"
  },
  "補足": [
    "初期局面のみの sample では moves_usi を空にし、position_sfen と initial_position_sfen を一致させる"
  ]
}
*/
struct TrainingSample {
    int schema_version{kSchemaVersion};
    int history_format_version{kHistoryFormatVersion};
    std::string format_id{};
    std::string position_sfen{};
    std::vector<std::string> moves_usi{};
    std::string initial_position_sfen{};
    std::string side_to_move{};
    std::vector<Candidate> candidates{};
    std::string chosen_move{};
    int result{0};
    std::string model_id{};
    std::string model_version{};

    /*
    {
      "責務": {
        "operator==": "2つのsampleが全項目で一致するかを比較する"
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
    friend bool operator==(const TrainingSample& lhs, const TrainingSample& rhs) = default;
};

/*
{
  "責務": {
    "validate": "sampleの必須項目と整合性を検査し、不正なら例外にする"
  },
  "処理": [
    "schema_version と history_format_version が既知の版か確認する",
    "必須の文字列と候補配列が空でないか確認する",
    "result・score・chosen_move を検査する",
    "初期局面と着手列から手番を再計算し、position_sfen と照合する"
  ],
  "引数": {
    "sample": "検査するsample"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "いずれかの検査に失敗した場合"
  },
  "補足": [
    "着手の合法性は検査しない。SFENの盤面部分も解釈しない（手番の字句だけを見る）"
  ]
}
*/
void validate(const TrainingSample& sample);

/*
{
  "責務": {
    "to_json_line": "sampleを1行のJSON文字列へ符号化する（改行は含まない）"
  },
  "処理": [
    "validate で検査する",
    "固定の項目順で JSON オブジェクトを組み立てる",
    "score は最短の往復可能な表記で書く"
  ],
  "引数": {
    "sample": "符号化するsample"
  },
  "戻り値": {
    "line": "改行を含まない1行のJSON"
  },
  "エラー": {
    "std::invalid_argument": "sampleが不正な場合"
  }
}
*/
[[nodiscard]] std::string to_json_line(const TrainingSample& sample);

/*
{
  "責務": {
    "parse_json_line": "1行のJSONをsampleへ復元する"
  },
  "処理": [
    "JSONとして解析する（重複キー・未知のキーは拒否する）",
    "各項目の型と値を検査してsampleを組み立てる",
    "validate で整合性を検査する"
  ],
  "引数": {
    "line": "1行分のJSON文字列"
  },
  "戻り値": {
    "sample": "復元したsample"
  },
  "エラー": {
    "std::invalid_argument": "JSONの構文・型・項目・整合性のいずれかが不正な場合"
  }
}
*/
[[nodiscard]] TrainingSample parse_json_line(std::string_view line);

/*
{
  "責務": {
    "from_path_history": "経路履歴と学習情報から、経路を含むsampleを作る"
  },
  "処理": [
    "履歴の形式識別名・着手列・現在局面を取り込む",
    "serialize の先頭headerから経路履歴の保存形式versionを読む",
    "validate で整合性を検査する"
  ],
  "引数": {
    "history": "取り込む経路履歴",
    "initial_position_sfen": "履歴の開始局面のSFEN（PathHistoryは保持しないため呼び出し側が渡す）",
    "side_to_move": "現在の手番（b または w）",
    "candidates": "候補手と評価値",
    "chosen_move": "選んだ着手",
    "result": "手番側から見た結果（1・0・-1）",
    "model_id": "モデルの識別子",
    "model_version": "モデルの版"
  },
  "戻り値": {
    "sample": "作成したsample"
  },
  "エラー": {
    "std::invalid_argument": "sampleとして不正な場合、または serialize のheaderが読めない場合"
  }
}
*/
[[nodiscard]] TrainingSample from_path_history(const kadoka::shogi::ai_package::PathHistory& history,
                                               std::string initial_position_sfen, std::string side_to_move,
                                               std::vector<Candidate> candidates, std::string chosen_move, int result,
                                               std::string model_id, std::string model_version);

/*
{
  "責務": {
    "write_json_lines": "sampleの列を JSON Lines として出力へ書き出す"
  },
  "処理": [
    "各sampleを validate して1行にする",
    "行末に改行を付けて順に書く",
    "書き込み後に出力の状態を確認する"
  ],
  "引数": {
    "out": "書き出し先のストリーム",
    "samples": "書き出すsampleの列"
  },
  "戻り値": {},
  "副作用": {
    "out": "行を追記する"
  },
  "エラー": {
    "std::invalid_argument": "いずれかのsampleが不正な場合（その時点までの行は書かれている）",
    "std::runtime_error": "ストリームへの書き込みに失敗した場合"
  }
}
*/
void write_json_lines(std::ostream& out, const std::vector<TrainingSample>& samples);

/*
{
  "責務": {
    "read_json_lines": "JSON Lines の入力から sample の列を復元する"
  },
  "処理": [
    "1行ずつ読む",
    "空行は拒否する",
    "各行を parse_json_line で復元する"
  ],
  "引数": {
    "in": "読み込み元のストリーム"
  },
  "戻り値": {
    "samples": "読んだsampleの列（ファイルの順）"
  },
  "エラー": {
    "std::invalid_argument": "行の内容が不正な場合（行番号を含む）"
  }
}
*/
[[nodiscard]] std::vector<TrainingSample> read_json_lines(std::istream& in);

/*
{
  "責務": {
    "export_json_lines": "sampleの列をファイルへ書き出し、読み直して一致を確かめる"
  },
  "処理": [
    "同じdirectoryの一時ファイルへ書き出す",
    "一時ファイルを読み直し、件数と各sampleが一致するか確認する",
    "一致した場合だけ一時ファイルを目的のパスへ置き換える"
  ],
  "引数": {
    "path": "書き出し先のファイルパス（既存なら置き換える）",
    "samples": "書き出すsampleの列"
  },
  "戻り値": {},
  "副作用": {
    "path": "成功時に内容を置き換える。失敗時は既存内容を変えず、一時ファイルを削除する"
  },
  "エラー": {
    "std::invalid_argument": "sampleが不正な場合",
    "std::runtime_error": "ファイルの作成・書き込み・読み直しの不一致・置き換えに失敗した場合"
  }
}
*/
void export_json_lines(const std::filesystem::path& path, const std::vector<TrainingSample>& samples);

/*
{
  "責務": {
    "load_json_lines": "JSON Lines ファイルを読み、sampleの列を返す"
  },
  "処理": [
    "ファイルを開く",
    "read_json_lines で復元する"
  ],
  "引数": {
    "path": "読み込むファイルパス"
  },
  "戻り値": {
    "samples": "読んだsampleの列"
  },
  "エラー": {
    "std::invalid_argument": "行の内容が不正な場合",
    "std::runtime_error": "ファイルを開けない場合"
  }
}
*/
[[nodiscard]] std::vector<TrainingSample> load_json_lines(const std::filesystem::path& path);

} // namespace kadoka::training_sample
