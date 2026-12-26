#pragma once

#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <array>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::runtime {

inline constexpr std::uint32_t kGameHistorySchemaVersion = 1;

struct HistoryClock {
    std::optional<std::int64_t> black_main_ms{};
    std::optional<std::int64_t> white_main_ms{};
    std::optional<std::int64_t> black_byoyomi_ms{};
    std::optional<std::int64_t> white_byoyomi_ms{};
    std::optional<std::int64_t> black_increment_ms{};
    std::optional<std::int64_t> white_increment_ms{};
    std::optional<std::int64_t> per_move_limit_ms{};
};

struct BoardStateRecord {
    std::string game_id{};
    std::uint64_t ply{0};
    std::string sfen{};
    Color side_to_move{Color::Black};
    HistoryClock clock{};
};

enum class GameAuxEventType : std::uint8_t {
    Action,
    Terminal,
};

struct GameAuxRecord {
    std::string game_id{};
    std::uint64_t ply{0};
    std::uint64_t event_index{0};
    GameAuxEventType event_type{GameAuxEventType::Action};
    std::optional<Color> actor{};
    std::optional<PlayerAction> action{};
    std::optional<ActionResult> result{};
    std::optional<GameOutcome> terminal{};
};

/*
{
  "責務": { "make_ulid": "時刻と乱数部から26文字の ULID 文字列を組み立てる（乱数は呼び出し側が渡す）" },
  "処理": [
    "timestamp_ms が48bit以下か確認する",
    "先頭10文字に時刻を Crockford Base32 で詰める",
    "entropy の10バイトを5bitずつ区切って後半16文字を詰める",
    "26文字の文字列を返す"
  ],
  "引数": {
    "timestamp_ms": "UNIX時刻のミリ秒（48bit以下）",
    "entropy": "乱数部の10バイト（生成は呼び出し側が行う）"
  },
  "戻り値": { "ULID": "26文字の大文字 Crockford Base32 文字列" },
  "エラー": {
    "std::invalid_argument": "timestamp_ms が 2^48 以上",
    "std::logic_error": "内部の符号化で長さやビット数が合わない"
  },
  "補足": [ "同じ入力には同じ文字列を返す。副作用はない" ]
}
*/
[[nodiscard]] std::string make_ulid(
    std::uint64_t timestamp_ms,
    const std::array<std::uint8_t, 10>& entropy
);
/*
{
  "責務": { "generate_ulid": "現在時刻と乱数から新しい ULID を生成する" },
  "処理": [
    "system_clock の現在時刻をミリ秒に変換する",
    "std::random_device で10バイトの乱数部を作る",
    "make_ulid で文字列にして返す"
  ],
  "引数": {},
  "戻り値": { "ULID": "新しく生成した26文字の ULID" },
  "エラー": { "std::invalid_argument": "make_ulid から伝播する。現在時刻が48bitを超えた場合" },
  "副作用": { "OS の乱数源": "std::random_device を通じて読み取るのみ。保持する状態はない" }
}
*/
[[nodiscard]] std::string generate_ulid();
/*
{
  "責務": { "is_valid_ulid": "文字列が正規の ULID（26文字、Crockford Base32、先頭は '7' 以下）かを判定する" },
  "処理": [
    "長さが26文字か確認する",
    "先頭文字が '7' 以下か確認する（48bit範囲に収まる上限）",
    "全文字が大文字の許可アルファベットに含まれるか確認する"
  ],
  "引数": { "value": "判定する文字列" },
  "戻り値": { "bool": "正規の ULID なら true" },
  "補足": [ "小文字は無効。noexcept で例外を投げない" ]
}
*/
[[nodiscard]] bool is_valid_ulid(std::string_view value) noexcept;

/*
{
  "責務": { "make_board_state_record": "局面と手数から BoardStateRecord を作る。SFEN は Position から生成する" },
  "処理": [
    "game_id が正規の ULID か検証する",
    "Position を SFEN に変換する",
    "手番と時計情報を合わせて record を組み立てて返す"
  ],
  "引数": {
    "game_id": "対局ID（正規の ULID）",
    "ply": "手数",
    "position": "記録する局面",
    "clock": "時計情報（省略時は全て未設定）"
  },
  "戻り値": { "BoardStateRecord": "作成した盤面記録" },
  "エラー": { "std::invalid_argument": "game_id が正規の ULID ではない" }
}
*/
[[nodiscard]] BoardStateRecord make_board_state_record(
    std::string game_id,
    std::uint64_t ply,
    const Position& position,
    HistoryClock clock = {}
);

/*
{
  "責務": { "serialize_board_state_record": "BoardStateRecord を1行分の JSON 文字列に変換する" },
  "処理": [
    "game_id を検証する",
    "sfen を解析し、side_to_move と一致するか確認する",
    "schema・version・各フィールドを固定順で JSON に並べる"
  ],
  "引数": { "record": "直列化する盤面記録" },
  "戻り値": { "json": "1行の JSON 文字列（改行なし）" },
  "エラー": {
    "std::invalid_argument": "game_id が不正、side_to_move と SFEN が不一致、clock が負の値",
    "解析の失敗": "sfen が解析できない場合は Position::from_sfen の例外をそのまま伝播する"
  },
  "補足": [ "出力のキー順は schema, version, game_id, ply, sfen, side_to_move, clock に固定" ]
}
*/
[[nodiscard]] std::string serialize_board_state_record(
    const BoardStateRecord& record
);
/*
{
  "責務": { "deserialize_board_state_record": "1行の JSON 文字列から BoardStateRecord を復元する" },
  "処理": [
    "JSON を解析する",
    "schema と version を確認する",
    "必須フィールドを型付きで読み取る",
    "game_id を検証する",
    "sfen を解析し side_to_move と一致するか確認する"
  ],
  "引数": { "json": "1行の BoardState JSON 文字列" },
  "戻り値": { "BoardStateRecord": "復元した盤面記録" },
  "エラー": {
    "std::invalid_argument": "schema や version の不一致、必須フィールドの欠落、型や値の不正、side_to_move と SFEN の不一致",
    "解析の失敗": "JSON 構文が不正な場合は解析処理の例外をそのまま伝播する"
  }
}
*/
[[nodiscard]] BoardStateRecord deserialize_board_state_record(
    std::string_view json
);

/*
{
  "責務": { "serialize_game_aux_record": "GameAuxRecord を1行分の JSON 文字列に変換し、イベント種別ごとの形を検証する" },
  "処理": [
    "game_id を検証する",
    "event_type ごとに許される項目の組合せを確認する",
    "schema・version・各フィールドを固定順で JSON に並べる"
  ],
  "引数": { "record": "直列化する補助記録" },
  "戻り値": { "json": "1行の JSON 文字列（改行なし）" },
  "エラー": { "std::invalid_argument": "game_id が不正、またはイベントの項目組合せが種別と合わない" },
  "補足": [
    "action イベントは actor, action, result が必須で terminal は不可",
    "terminal イベントは terminal のみ必須"
  ]
}
*/
[[nodiscard]] std::string serialize_game_aux_record(
    const GameAuxRecord& record
);
/*
{
  "責務": { "deserialize_game_aux_record": "1行の JSON 文字列から GameAuxRecord を復元する" },
  "処理": [
    "JSON を解析し schema と version を確認する",
    "game_id と数値フィールドを読み取る",
    "event_type を読み取る",
    "actor, action, result, terminal は null 以外の時だけ復元する",
    "event_type ごとの形を検証する"
  ],
  "引数": { "json": "1行の GameAux JSON 文字列" },
  "戻り値": { "GameAuxRecord": "復元した補助記録" },
  "エラー": {
    "std::invalid_argument": "schema や version の不一致、未知の event_type、型や値の不正、イベント形状の不一致",
    "解析の失敗": "JSON 構文が不正な場合は解析処理の例外をそのまま伝播する"
  }
}
*/
[[nodiscard]] GameAuxRecord deserialize_game_aux_record(
    std::string_view json
);

/*
{
  "責務": { "serialize_board_state_jsonl": "BoardStateRecord の列を JSONL 文字列（1行1 record）に変換する" },
  "処理": [
    "先頭から順に serialize_board_state_record で1行にする",
    "各行の末尾に改行を付ける",
    "連結した文字列を返す"
  ],
  "引数": { "records": "直列化する盤面記録の列（順序を保つ）" },
  "戻り値": { "jsonl": "改行区切りの JSONL 文字列。空の列なら空文字列" },
  "エラー": { "std::invalid_argument": "いずれかの record が serialize_board_state_record の条件に違反する" },
  "補足": [ "最後の行にも改行が付く" ]
}
*/
[[nodiscard]] std::string serialize_board_state_jsonl(
    std::span<const BoardStateRecord> records
);
/*
{
  "責務": { "deserialize_board_state_jsonl": "JSONL 文字列から BoardStateRecord の列を復元する" },
  "処理": [
    "空行と空白だけの行を除いて行に分ける",
    "各行を deserialize_board_state_record で復元する",
    "入力の順序を保って返す"
  ],
  "引数": { "jsonl": "JSONL 文字列（改行は LF または CRLF）" },
  "戻り値": { "records": "復元した盤面記録の列。入力が空なら空の列" },
  "エラー": { "std::invalid_argument": "いずれかの行が deserialize_board_state_record の条件に違反する" },
  "補足": [ "CRLF の行末は末尾の CR を除いて読む" ]
}
*/
[[nodiscard]] std::vector<BoardStateRecord> deserialize_board_state_jsonl(
    std::string_view jsonl
);

/*
{
  "責務": { "serialize_game_aux_jsonl": "GameAuxRecord の列を JSONL 文字列（1行1 record）に変換する" },
  "処理": [
    "先頭から順に serialize_game_aux_record で1行にする",
    "各行の末尾に改行を付ける",
    "連結した文字列を返す"
  ],
  "引数": { "records": "直列化する補助記録の列（順序を保つ）" },
  "戻り値": { "jsonl": "改行区切りの JSONL 文字列。空の列なら空文字列" },
  "エラー": { "std::invalid_argument": "いずれかの record が serialize_game_aux_record の条件に違反する" },
  "補足": [ "最後の行にも改行が付く" ]
}
*/
[[nodiscard]] std::string serialize_game_aux_jsonl(
    std::span<const GameAuxRecord> records
);
/*
{
  "責務": { "deserialize_game_aux_jsonl": "JSONL 文字列から GameAuxRecord の列を復元する" },
  "処理": [
    "空行と空白だけの行を除いて行に分ける",
    "各行を deserialize_game_aux_record で復元する",
    "入力の順序を保って返す"
  ],
  "引数": { "jsonl": "JSONL 文字列（改行は LF または CRLF）" },
  "戻り値": { "records": "復元した補助記録の列。入力が空なら空の列" },
  "エラー": { "std::invalid_argument": "いずれかの行が deserialize_game_aux_record の条件に違反する" },
  "補足": [ "CRLF の行末は末尾の CR を除いて読む" ]
}
*/
[[nodiscard]] std::vector<GameAuxRecord> deserialize_game_aux_jsonl(
    std::string_view jsonl
);

/*
{
  "責務": { "write_board_state_jsonl": "BoardStateRecord の列を出力ストリームへ JSONL として書き出す" },
  "処理": [
    "serialize_board_state_jsonl で文字列を作る",
    "出力ストリームへ書き込む",
    "書き込み後にストリームの状態を確認する"
  ],
  "引数": {
    "output": "書き込み先ストリーム（呼び出し側が所有する）",
    "records": "書き出す盤面記録の列"
  },
  "戻り値": [],
  "副作用": { "output": "JSONL 本文を書き込む" },
  "エラー": {
    "std::runtime_error": "ストリームへの書き込みが失敗した",
    "std::invalid_argument": "直列化の条件違反（書き込み前に伝播する）"
  }
}
*/
void write_board_state_jsonl(
    std::ostream& output,
    std::span<const BoardStateRecord> records
);
/*
{
  "責務": { "read_board_state_jsonl": "入力ストリームから BoardStateRecord の JSONL を読み込み、列として返す" },
  "処理": [
    "ストリームから1行ずつ読む",
    "空行と空白だけの行を飛ばす",
    "各行を deserialize_board_state_record で復元する",
    "EOF 以外の読み取り失敗がないか確認する",
    "復元した列を返す"
  ],
  "引数": { "input": "読み込み元ストリーム" },
  "戻り値": { "records": "復元した盤面記録の列" },
  "副作用": { "input": "読み取り位置を末尾まで進める" },
  "エラー": {
    "std::runtime_error": "EOF 以外の読み取り失敗",
    "std::invalid_argument": "いずれかの行の復元に失敗した"
  }
}
*/
[[nodiscard]] std::vector<BoardStateRecord> read_board_state_jsonl(
    std::istream& input
);

/*
{
  "責務": { "write_game_aux_jsonl": "GameAuxRecord の列を出力ストリームへ JSONL として書き出す" },
  "処理": [
    "serialize_game_aux_jsonl で文字列を作る",
    "出力ストリームへ書き込む",
    "書き込み後にストリームの状態を確認する"
  ],
  "引数": {
    "output": "書き込み先ストリーム（呼び出し側が所有する）",
    "records": "書き出す補助記録の列"
  },
  "戻り値": [],
  "副作用": { "output": "JSONL 本文を書き込む" },
  "エラー": {
    "std::runtime_error": "ストリームへの書き込みが失敗した",
    "std::invalid_argument": "直列化の条件違反（書き込み前に伝播する）"
  }
}
*/
void write_game_aux_jsonl(
    std::ostream& output,
    std::span<const GameAuxRecord> records
);
/*
{
  "責務": { "read_game_aux_jsonl": "入力ストリームから GameAuxRecord の JSONL を読み込み、列として返す" },
  "処理": [
    "ストリームから1行ずつ読む",
    "空行と空白だけの行を飛ばす",
    "各行を deserialize_game_aux_record で復元する",
    "EOF 以外の読み取り失敗がないか確認する",
    "復元した列を返す"
  ],
  "引数": { "input": "読み込み元ストリーム" },
  "戻り値": { "records": "復元した補助記録の列" },
  "副作用": { "input": "読み取り位置を末尾まで進める" },
  "エラー": {
    "std::runtime_error": "EOF 以外の読み取り失敗",
    "std::invalid_argument": "いずれかの行の復元に失敗した"
  }
}
*/
[[nodiscard]] std::vector<GameAuxRecord> read_game_aux_jsonl(
    std::istream& input
);

class GameHistoryRecorder {
public:
    /*
    {
      "責務": { "GameHistoryRecorder": "初期局面から記録を始める。初期局面の BoardState（ply 0）を1件記録する" },
      "処理": [
        "game_id が空なら generate_ulid で新規に発行し、空でなければその値を使う",
        "game_id が正規の ULID か検証する",
        "初期局面を保持する",
        "ply 0 の BoardState を1件記録する"
      ],
      "引数": {
        "initial_position": "初期局面",
        "initial_clock": "初期時計（省略時は全て未設定）",
        "game_id": "対局ID（空なら自動発行する）"
      },
      "戻り値": [],
      "副作用": { "board_states_": "ply 0 の BoardState を1件追加する" },
      "エラー": { "std::invalid_argument": "game_id が空でなく、正規の ULID ではない" }
    }
    */
    explicit GameHistoryRecorder(
        Position initial_position,
        HistoryClock initial_clock = {},
        std::string game_id = {}
    );

    /*
    {
      "責務": { "game_id": "対局IDを参照で返す" },
      "処理": [ "game_id_ を参照で返す" ],
      "引数": {},
      "戻り値": { "game_id": "記録器の対局ID（const 参照）" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] const std::string& game_id() const noexcept {
        return game_id_;
    }
    /*
    {
      "責務": { "ply": "現在の手数を返す" },
      "処理": [ "ply_ を返す" ],
      "引数": {},
      "戻り値": { "ply": "現在の手数（0 は初期局面）" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] std::uint64_t ply() const noexcept { return ply_; }
    /*
    {
      "責務": { "position": "現在の局面を参照で返す" },
      "処理": [ "position_ を参照で返す" ],
      "引数": {},
      "戻り値": { "Position": "現在の局面（const 参照）" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] const Position& position() const noexcept {
        return position_;
    }
    /*
    {
      "責務": { "board_states": "記録済みの盤面記録の列を参照で返す" },
      "処理": [ "board_states_ を参照で返す" ],
      "引数": {},
      "戻り値": { "board_states": "手数順の BoardState 列（const 参照）" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] const std::vector<BoardStateRecord>& board_states()
        const noexcept {
        return board_states_;
    }
    /*
    {
      "責務": { "events": "記録済みの補助記録の列を参照で返す" },
      "処理": [ "events_ を参照で返す" ],
      "引数": {},
      "戻り値": { "events": "GameAux 列（const 参照）" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] const std::vector<GameAuxRecord>& events()
        const noexcept {
        return events_;
    }
    /*
    {
      "責務": { "terminal_recorded": "終局が記録済みかを返す" },
      "処理": [ "terminal_recorded_ を返す" ],
      "引数": {},
      "戻り値": { "bool": "record_terminal で終局が記録済みなら true" },
      "副作用": { "なし": "状態を変更しない" }
    }
    */
    [[nodiscard]] bool terminal_recorded() const noexcept {
        return terminal_recorded_;
    }

    // Applies the normal public Player API action through the authoritative
    // native bridge and records the resulting action event. Accepted moves
    // append exactly one new BoardState; illegal actions leave ply unchanged.
    [[nodiscard]] ActionResult apply_and_record(
        Color actor,
        const PlayerAction& action,
        HistoryClock clock_after = {}
    );

    /*
    {
      "責務": { "record_terminal": "終局結果を terminal イベントとして記録し、以後の操作を受け付けないようにする" },
      "処理": [
        "終局が未記録か確認する",
        "現在の ply と次の event_index で Terminal の GameAux を追加する",
        "terminal_recorded_ を true にし、terminal_pending_ を false にする"
      ],
      "引数": { "outcome": "終局の結果と理由" },
      "戻り値": [],
      "副作用": {
        "events_": "terminal イベントを1件追加する",
        "terminal_recorded_": "true にする",
        "terminal_pending_": "false にする"
      },
      "エラー": { "std::logic_error": "終局が既に記録済み" }
    }
    */
    void record_terminal(const GameOutcome& outcome);

private:
    std::string game_id_{};
    Position position_{};
    std::uint64_t ply_{0};
    std::uint64_t next_event_index_{0};
    bool terminal_recorded_{false};
    bool terminal_pending_{false};
    std::vector<BoardStateRecord> board_states_{};
    std::vector<GameAuxRecord> events_{};
};

/*
{
  "責務": { "GameHistoryJsonlPair": "BoardState JSONL と GameAux JSONL の本文を1組で保持する" },
  "フィールド": {
    "board_state_jsonl": "BoardState JSONL の本文（1行1record、UTF-8）",
    "game_aux_jsonl": "GameAux JSONL の本文（1行1record、UTF-8）"
  },
  "補足": [
    "ファイル名・保存先は含まない。保存先の仕様は未決（Issue #85 本文に指定が無い）",
    "両本文の game_id と ply は同じ記録器から生成されるため、join 規則を満たす"
  ]
}
*/
struct GameHistoryJsonlPair {
    std::string board_state_jsonl{};
    std::string game_aux_jsonl{};
};

/*
{
  "責務": { "export_game_history_jsonl": "終局済みの記録器から BoardState JSONL と GameAux JSONL を文字列として取り出す。ファイルへは書かない" },
  "処理": [
    "記録器が終局を記録済みか確認する",
    "BoardState 系列を JSONL 文字列へ直列化する",
    "GameAux 系列を JSONL 文字列へ直列化する",
    "2本の文字列を1組で返す"
  ],
  "引数": { "recorder": "終局を記録済みの GameHistoryRecorder（読み取りのみ）" },
  "戻り値": { "GameHistoryJsonlPair": "2本の JSONL 本文" },
  "エラー": { "std::logic_error": "終局が未記録の場合" },
  "副作用": { "なし": "記録器・ファイルシステムを変更しない" },
  "補足": [
    "保存先・ファイル命名は未決。仮の値（#85）として本関数は保存先を決めない",
    "保存処理は本関数の戻り値を受けて行う。接続規則は GAME_HISTORY_RECORD.md に書く"
  ]
}
*/
[[nodiscard]] GameHistoryJsonlPair export_game_history_jsonl(const GameHistoryRecorder& recorder);

} // namespace kadoka::shogi::runtime
