#include "kadoka/training/preprocessing_pipeline.hpp"

#include "kadoka/position.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::training {
namespace {

/*
{
  "責務": {"piece_letter": "駒種から SFEN の駒文字（大文字）を返す"},
  "処理": ["成駒は元の駒種の文字へ写す", "空の駒は例外にする"],
  "引数": {"type": "駒種"},
  "戻り値": {"letter": "SFEN の駒文字"},
  "エラー": {"std::invalid_argument": "駒種が None の時"}
}
*/
char piece_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return 'P';
    case PieceType::Lance:
    case PieceType::ProLance:
        return 'L';
    case PieceType::Knight:
    case PieceType::ProKnight:
        return 'N';
    case PieceType::Silver:
    case PieceType::ProSilver:
        return 'S';
    case PieceType::Gold:
        return 'G';
    case PieceType::Bishop:
    case PieceType::Horse:
        return 'B';
    case PieceType::Rook:
    case PieceType::Dragon:
        return 'R';
    case PieceType::King:
        return 'K';
    case PieceType::None:
        break;
    }
    throw std::invalid_argument("empty piece has no SFEN letter");
}

/*
{
  "責務": {"promoted": "駒種が成駒かを判定する"},
  "処理": ["成駒の駒種の集合と照合する"],
  "引数": {"type": "判定する駒種"},
  "戻り値": {"promoted": "成駒なら true"},
  "エラー": {}
}
*/
bool promoted(PieceType type) noexcept {
    return type == PieceType::ProPawn || type == PieceType::ProLance || type == PieceType::ProKnight ||
           type == PieceType::ProSilver || type == PieceType::Horse || type == PieceType::Dragon;
}

/*
{
  "責務": {"append_hand": "持ち駒を SFEN の持ち駒表記で文字列へ追加する"},
  "処理": ["飛・角・金・銀・桂・香・歩の順で並べる", "枚数が 1 より大きい時は枚数を前置する", "先手は大文字、後手は小文字にする"],
  "引数": {
    "output": "追加先の文字列",
    "hand": "駒種ごとの持ち駒枚数",
    "lowercase": "true なら後手の表記（小文字）にする"
  },
  "戻り値": [],
  "副作用": {"output": "持ち駒の表記を追記する"},
  "エラー": {}
}
*/
void append_hand(std::string& output, const std::array<std::uint8_t, 7>& hand, bool lowercase) {
    constexpr std::array<PieceType, 7> order{
        PieceType::Rook,   PieceType::Bishop, PieceType::Gold, PieceType::Silver,
        PieceType::Knight, PieceType::Lance,  PieceType::Pawn,
    };
    constexpr std::array<std::size_t, 7> indices{6, 5, 4, 3, 2, 1, 0};
    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::uint8_t count = hand[indices[i]];
        if (count == 0)
            continue;
        if (count > 1)
            output += std::to_string(count);
        char letter = piece_letter(order[i]);
        if (lowercase) {
            letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }
        output += letter;
    }
}

/*
{
  "責務": {"transform_sfen": "局面を 180 度回転または左右反転した SFEN を作る"},
  "処理": ["盤面の各マスを変換後の位置へ写す", "成駒の状態と駒の色を保つ（回転時は色を入れ替える）", "手番と持ち駒を変換する", "手数を保つ"],
  "引数": {
    "position": "変換元の局面",
    "rotate_and_swap": "true なら 180 度回転し、色と手番と持ち駒を入れ替える",
    "mirror_files": "true なら左右反転する"
  },
  "戻り値": {"sfen": "変換後の SFEN 文字列"},
  "エラー": {}
}
*/
std::string transform_sfen(const Position& position, bool rotate_and_swap, bool mirror_files) {
    std::string output;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        unsigned empty = 0;
        for (int file = 9; file >= 1; --file) {
            const std::uint8_t target_file = static_cast<std::uint8_t>(file);
            const Square source_square{
                static_cast<std::uint8_t>((rotate_and_swap || mirror_files) ? 10 - target_file : target_file),
                static_cast<std::uint8_t>(rotate_and_swap ? 10 - rank : rank),
            };
            Piece piece = position.at(source_square);
            if (piece.empty()) {
                ++empty;
                continue;
            }
            if (empty != 0) {
                output += static_cast<char>('0' + empty);
                empty = 0;
            }
            if (promoted(piece.type))
                output += '+';
            char letter = piece_letter(piece.type);
            if (rotate_and_swap)
                piece.color = opposite(piece.color);
            if (piece.color == Color::White) {
                letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
            }
            output += letter;
        }
        if (empty != 0)
            output += static_cast<char>('0' + empty);
        if (rank != 9)
            output += '/';
    }

    const Color side_to_move = rotate_and_swap ? opposite(position.side_to_move()) : position.side_to_move();
    output += side_to_move == Color::Black ? " b " : " w ";

    const Hands& hands = position.hands();
    const std::array<std::uint8_t, 7>& black_hand = rotate_and_swap ? hands.white : hands.black;
    const std::array<std::uint8_t, 7>& white_hand = rotate_and_swap ? hands.black : hands.white;
    const std::size_t hand_start = output.size();
    append_hand(output, black_hand, false);
    append_hand(output, white_hand, true);
    if (output.size() == hand_start)
        output += '-';
    output += ' ';
    output += std::to_string(position.ply());
    return output;
}

/*
{
  "責務": {"transform_square": "マスを変換規則に従って写す"},
  "処理": ["左右反転または回転の時は筋を 10 から引く", "回転の時は段も 10 から引く"],
  "引数": {
    "square": "変換元のマス",
    "rotate_and_swap": "true なら 180 度回転",
    "mirror_files": "true なら左右反転"
  },
  "戻り値": {"square": "変換後のマス"},
  "エラー": {}
}
*/
Square transform_square(Square square, bool rotate_and_swap, bool mirror_files) noexcept {
    if (rotate_and_swap || mirror_files) {
        square.file = static_cast<std::uint8_t>(10 - square.file);
    }
    if (rotate_and_swap) {
        square.rank = static_cast<std::uint8_t>(10 - square.rank);
    }
    return square;
}

/*
{
  "責務": {"transform_events": "レコードの各イベントの手と手番と勝敗を変換規則に従って写す"},
  "処理": ["指し手の座標を変換する", "行為者と勝敗の色を入れ替える（回転時のみ）"],
  "引数": {
    "record": "変換対象のレコード。書き換える",
    "rotate_and_swap": "true なら回転と色の入れ替え",
    "mirror_files": "true なら左右反転"
  },
  "戻り値": [],
  "副作用": {"record": "イベントを書き換える"},
  "エラー": {}
}
*/
void transform_events(ParsedRecord& record, bool rotate_and_swap, bool mirror_files) {
    for (ParsedEvent& event : record.events) {
        if (rotate_and_swap && event.actor.has_value()) {
            event.actor = opposite(*event.actor);
        }
        if (event.action.has_value() && event.action->move.has_value()) {
            Move& move = *event.action->move;
            if (move.from.has_value()) {
                move.from = transform_square(*move.from, rotate_and_swap, mirror_files);
            }
            move.to = transform_square(move.to, rotate_and_swap, mirror_files);
        }
        if (!rotate_and_swap || !event.terminal.has_value())
            continue;

        runtime::GameOutcome& outcome = *event.terminal;
        if (outcome.result == runtime::GameResult::BlackWin) {
            outcome.result = runtime::GameResult::WhiteWin;
        } else if (outcome.result == runtime::GameResult::WhiteWin) {
            outcome.result = runtime::GameResult::BlackWin;
        }
        if (outcome.winner.has_value()) {
            outcome.winner = opposite(*outcome.winner);
        }
        if (outcome.loser.has_value()) {
            outcome.loser = opposite(*outcome.loser);
        }
    }
}

/*
{
  "責務": {"transformed_record": "レコードの局面と手と時計を変換規則に従って写した新しいレコードを作る"},
  "処理": ["入力の SFEN を解析する", "局面を変換して SFEN と手番を更新する", "イベントを変換する", "回転時は先手と後手の時計を入れ替える"],
  "引数": {
    "input": "変換元のレコード",
    "rotate_and_swap": "true なら 180 度回転し、色を入れ替える",
    "mirror_files": "true なら左右反転する"
  },
  "戻り値": {"output": "変換後のレコード"},
  "エラー": {"std::invalid_argument": "入力の SFEN を解析できない時"}
}
*/
ParsedRecord transformed_record(const ParsedRecord& input, bool rotate_and_swap, bool mirror_files) {
    const Position position = Position::from_sfen(input.sfen);
    ParsedRecord output = input;
    output.sfen = transform_sfen(position, rotate_and_swap, mirror_files);
    const Position transformed = Position::from_sfen(output.sfen);
    output.side_to_move = transformed.side_to_move();
    transform_events(output, rotate_and_swap, mirror_files);

    if (rotate_and_swap) {
        std::swap(output.clock.black_main_ms, output.clock.white_main_ms);
        std::swap(output.clock.black_byoyomi_ms, output.clock.white_byoyomi_ms);
        std::swap(output.clock.black_increment_ms, output.clock.white_increment_ms);
    }
    return output;
}

/*
{
  "責務": {"append_field": "長さ付きの区切り形式で 1 つの項目を文字列にする"},
  "処理": ["項目の長さと区切りを前置する"],
  "引数": {"field": "書き出す項目"},
  "戻り値": {"encoded": "長さ・コロン・項目・セミコロンの並び"},
  "エラー": {}
}
*/
std::string append_field(std::string_view field) {
    return std::to_string(field.size()) + ':' + std::string(field) + ';';
}

/*
{
  "責務": {"record_key": "局面・手番・時計・イベント列から重複判定用のキーを作る。ゲームIDと手数と出所は含めない"},
  "処理": ["SFEN を正規化する（解析できない時は元の文字列を使う）", "時計の値を順に書く", "イベントの種類・行為者・指し手・結果・終局を順に書く"],
  "引数": {"record": "キーを作るレコード"},
  "戻り値": {"key": "重複判定用のキー"},
  "エラー": {}
}
*/
std::string record_key(const ParsedRecord& record) {
    std::string canonical_sfen = record.sfen;
    try {
        canonical_sfen = Position::from_sfen(record.sfen).to_sfen();
    } catch (const std::invalid_argument&) {
        // Keep malformed records distinct; validation stages can reject them.
    }
    std::string key = append_field(canonical_sfen);
    const auto append_clock = [&key](const std::optional<std::int64_t>& value) {
        key += value.has_value() ? std::to_string(*value) : "-";
        key += ':';
    };
    append_clock(record.clock.black_main_ms);
    append_clock(record.clock.white_main_ms);
    append_clock(record.clock.black_byoyomi_ms);
    append_clock(record.clock.white_byoyomi_ms);
    append_clock(record.clock.black_increment_ms);
    append_clock(record.clock.white_increment_ms);
    append_clock(record.clock.per_move_limit_ms);
    for (const ParsedEvent& event : record.events) {
        key += std::to_string(static_cast<unsigned>(event.type)) + ':';
        key += event.actor.has_value() ? std::to_string(static_cast<unsigned>(*event.actor)) : "-";
        key += ':';

        if (event.action.has_value()) {
            key += std::to_string(static_cast<unsigned>(event.action->type));
            key += ':';
            if (event.action->move.has_value()) {
                key += append_field(runtime::move_to_usi(*event.action->move));
            } else {
                key += "-;";
            }
        } else {
            key += "-:-;";
        }

        if (event.result.has_value()) {
            key += std::to_string(static_cast<unsigned>(event.result->status));
            key += ':';
            key += event.result->reason.has_value() ? append_field(*event.result->reason) : "-;";
        } else {
            key += "-:-;";
        }

        if (event.terminal.has_value()) {
            key += std::to_string(static_cast<unsigned>(event.terminal->result));
            key += ':';
            key += std::to_string(static_cast<unsigned>(event.terminal->reason));
            key += ':';
            key += event.terminal->winner.has_value() ? std::to_string(static_cast<unsigned>(*event.terminal->winner))
                                                      : "-";
            key += ':';
            key +=
                event.terminal->loser.has_value() ? std::to_string(static_cast<unsigned>(*event.terminal->loser)) : "-";
            key += ';';
        } else {
            key += "-;-;-;-;";
        }
    }
    return key;
}

/*
{
  "責務": {"ExcludeInvalid": "SFEN を解析できない局面と手番が一致しない局面を除外する段"},
  "処理": ["SFEN を解析する", "手番が SFEN と一致しなければ invalid_records を増やして除外する", "正規化した SFEN と手番で残す"],
  "フィールド": {},
  "補足": ["ParsedRecord の指し手の ActionResultStatus は後段のターゲット生成で扱う"]
}
*/
class ExcludeInvalid final : public Preprocessor {
  public:
    /*
    {
      "責務": {"id": "ExcludeInvalid の安定ID（exclude_invalid）を返す"},
      "処理": ["段が持つ固定のIDを返す"],
      "戻り値": {"id": "安定ID"},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string_view id() const noexcept override {
        return kExcludeInvalidPreprocessorId;
    }

    /*
    {
      "責務": {"apply": "ExcludeInvalid の変換規則を入力 1 件へ適用する"},
      "処理": ["入力を変換して残すレコードを output へ追加する", "集計と重複判定の状態を更新する"],
      "引数": {"input": "処理対象のレコード", "output": "結果の追加先", "context": "重複判定と集計の状態"},
      "戻り値": [],
      "副作用": {"context": "必要な集計と重複判定の状態を更新する"},
      "エラー": {}
    }
    */
    void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output,
               PreprocessorContext& context) const override {
        try {
            const Position position = Position::from_sfen(input.sfen);
            if (position.side_to_move() != input.side_to_move) {
                ++context.summary->invalid_records;
                return;
            }
            ParsedRecord canonical = input;
            canonical.sfen = position.to_sfen();
            canonical.side_to_move = position.side_to_move();
            output.push_back(std::move(canonical));
        } catch (const std::invalid_argument&) {
            ++context.summary->invalid_records;
        }
    }
};

/*
{
  "責務": {"NormalizeSideToMove": "後手番の局面を 180 度回転して先手番へ揃える段"},
  "処理": ["先手番はそのまま残す", "後手番は transformed_record で回転・色入れ替えを行う"],
  "補足": ["入力の SFEN が解析できることを前提とする。exclude_invalid を前段に置く"]
}
*/
class NormalizeSideToMove final : public Preprocessor {
  public:
    /*
    {
      "責務": {"id": "NormalizeSideToMove の安定ID（normalize_side_to_move）を返す"},
      "処理": ["段が持つ固定のIDを返す"],
      "戻り値": {"id": "安定ID"},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string_view id() const noexcept override {
        return kNormalizeSidePreprocessorId;
    }

    /*
    {
      "責務": {"apply": "NormalizeSideToMove の変換規則を入力 1 件へ適用する"},
      "処理": ["入力を変換して残すレコードを output へ追加する", "集計と重複判定の状態を更新する"],
      "引数": {"input": "処理対象のレコード", "output": "結果の追加先", "context": "重複判定と集計の状態"},
      "戻り値": [],
      "副作用": {"context": "必要な集計と重複判定の状態を更新する"},
      "エラー": {}
    }
    */
    void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output, PreprocessorContext&) const override {
        if (input.side_to_move == Color::Black) {
            output.push_back(input);
        } else {
            output.push_back(transformed_record(input, true, false));
        }
    }
};

/*
{
  "責務": {"ExpandFileMirror": "レコードと左右反転したレコードの 2 件を出す段"},
  "処理": ["元のレコードを出す", "左右反転したレコードを出す", "expanded_records を増やす"],
  "補足": ["手番と駒の色は変えない。指し手も反転する", "入力の SFEN が解析できることを前提とする"]
}
*/
class ExpandFileMirror final : public Preprocessor {
  public:
    /*
    {
      "責務": {"id": "ExpandFileMirror の安定ID（expand_file_mirror）を返す"},
      "処理": ["段が持つ固定のIDを返す"],
      "戻り値": {"id": "安定ID"},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string_view id() const noexcept override {
        return kExpandFileMirrorPreprocessorId;
    }

    /*
    {
      "責務": {"apply": "ExpandFileMirror の変換規則を入力 1 件へ適用する"},
      "処理": ["入力を変換して残すレコードを output へ追加する", "集計と重複判定の状態を更新する"],
      "引数": {"input": "処理対象のレコード", "output": "結果の追加先", "context": "重複判定と集計の状態"},
      "戻り値": [],
      "副作用": {"context": "必要な集計と重複判定の状態を更新する"},
      "エラー": {}
    }
    */
    void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output,
               PreprocessorContext& context) const override {
        output.push_back(input);
        output.push_back(transformed_record(input, false, true));
        ++context.summary->expanded_records;
    }
};

/*
{
  "責務": {"Deduplicate": "同じ正規化キーのレコードを 2 件目以降除外する段"},
  "処理": ["record_key で重複を判定する", "初出だけを残す", "重複は duplicate_records を増やして捨てる"],
  "補足": ["状態は PreprocessorContext::seen_records に置く"]
}
*/
class Deduplicate final : public Preprocessor {
  public:
    /*
    {
      "責務": {"id": "Deduplicate の安定ID（deduplicate）を返す"},
      "処理": ["段が持つ固定のIDを返す"],
      "戻り値": {"id": "安定ID"},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string_view id() const noexcept override {
        return kDeduplicatePreprocessorId;
    }

    /*
    {
      "責務": {"apply": "Deduplicate の変換規則を入力 1 件へ適用する"},
      "処理": ["入力を変換して残すレコードを output へ追加する", "集計と重複判定の状態を更新する"],
      "引数": {"input": "処理対象のレコード", "output": "結果の追加先", "context": "重複判定と集計の状態"},
      "戻り値": [],
      "副作用": {"context": "必要な集計と重複判定の状態を更新する"},
      "エラー": {}
    }
    */
    void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output,
               PreprocessorContext& context) const override {
        if (!context.seen_records.insert(record_key(input)).second) {
            ++context.summary->duplicate_records;
            return;
        }
        output.push_back(input);
    }
};

/*
{
  "責務": {"JsonReader": "前処理設定の JSON を厳密な規則で読む構文解析器"},
  "フィールド": {
    "input_": "読み取る JSON 文字列。所有しない",
    "position_": "現在の読み取り位置"
  },
  "処理": ["空白を読み飛ばす", "文字・数値・文字列配列・終端を検査する"],
  "補足": ["未対応の構文は受け付けない（ネスト、真偽値、null、指数表記など）"]
}
*/
class JsonReader {
  public:
    /*
    {
      "責務": {"JsonReader": "読み取る JSON 文字列を受け取り、位置を先頭に置く"},
      "引数": {"input": "読み取る JSON 文字列"},
      "副作用": {"input_": "読み取る文字列を保持する"},
      "エラー": {}
    }
    */
    explicit JsonReader(std::string_view input) : input_(input) {}

    /*
    {
      "責務": {"expect": "次の空白以外の文字が期待した文字であることを確認し、読み進める"},
      "処理": ["空白を読み飛ばす", "期待した文字でなければ拒否する", "一致すれば位置を進める"],
      "引数": {"expected": "期待する文字"},
      "戻り値": [],
      "副作用": {"position_": "一致時に 1 進める"},
      "エラー": {"std::invalid_argument": "期待した文字でない時、または終端に達した時"}
    }
    */
    void expect(char expected) {
        skip_space();
        if (position_ >= input_.size() || input_[position_] != expected) {
            throw std::invalid_argument("invalid preprocessing JSON");
        }
        ++position_;
    }

    /*
    {
      "責務": {"string": "二重引用符で囲まれた JSON 文字列を読み、エスケープを解釈する"},
      "処理": ["先頭の二重引用符を確認する", "制御文字と未終端を拒否する", "エスケープを解釈して文字を積む"],
      "戻り値": {"value": "解釈した文字列"},
      "エラー": {"std::invalid_argument": "二重引用符がない、制御文字がある、またはエスケープが不正な時"}
    }
    */
    [[nodiscard]] std::string string() {
        skip_space();
        expect('"');
        std::string value;
        while (position_ < input_.size()) {
            const char ch = input_[position_++];
            if (ch == '"')
                return value;
            if (static_cast<unsigned char>(ch) < 0x20U) {
                throw std::invalid_argument("control character in preprocessing JSON string");
            }
            if (ch != '\\') {
                value += ch;
                continue;
            }
            if (position_ >= input_.size()) {
                throw std::invalid_argument("unterminated preprocessing JSON escape");
            }
            switch (input_[position_++]) {
            case '"':
                value += '"';
                break;
            case '\\':
                value += '\\';
                break;
            case '/':
                value += '/';
                break;
            case 'b':
                value += '\b';
                break;
            case 'f':
                value += '\f';
                break;
            case 'n':
                value += '\n';
                break;
            case 'r':
                value += '\r';
                break;
            case 't':
                value += '\t';
                break;
            case 'u': {
                if (position_ + 4 > input_.size()) {
                    throw std::invalid_argument("short unicode escape in preprocessing JSON");
                }
                unsigned codepoint = 0;
                for (unsigned i = 0; i < 4; ++i) {
                    const char digit = input_[position_++];
                    codepoint <<= 4U;
                    if (digit >= '0' && digit <= '9') {
                        codepoint += static_cast<unsigned>(digit - '0');
                    } else if (digit >= 'a' && digit <= 'f') {
                        codepoint += static_cast<unsigned>(digit - 'a' + 10);
                    } else if (digit >= 'A' && digit <= 'F') {
                        codepoint += static_cast<unsigned>(digit - 'A' + 10);
                    } else {
                        throw std::invalid_argument("invalid unicode escape in preprocessing JSON");
                    }
                }
                if (codepoint > 0x7FU) {
                    throw std::invalid_argument("non-ASCII preprocessing IDs are unsupported");
                }
                value += static_cast<char>(codepoint);
                break;
            }
            default:
                throw std::invalid_argument("invalid escape in preprocessing JSON");
            }
        }
        throw std::invalid_argument("unterminated preprocessing JSON string");
    }

    /*
    {
      "責務": {"number": "非負の整数を読み、32 ビット符号なしへ変換する"},
      "処理": ["先頭が数字であることを確認する", "先頭の 0 は単独だけを許す", "値が 32 ビットを超えないことを確認する"],
      "戻り値": {"value": "読み取った整数"},
      "エラー": {"std::invalid_argument": "数字でない、先頭に余分な 0 がある、または範囲外の時"}
    }
    */
    [[nodiscard]] std::uint32_t number() {
        skip_space();
        if (position_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[position_]))) {
            throw std::invalid_argument("invalid preprocessing JSON number");
        }
        if (input_[position_] == '0') {
            ++position_;
            if (position_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[position_]))) {
                throw std::invalid_argument("leading zero in preprocessing JSON number");
            }
            return 0;
        }
        std::uint32_t value = 0;
        while (position_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[position_]))) {
            const unsigned digit = static_cast<unsigned>(input_[position_++] - '0');
            if (value > (UINT32_MAX - digit) / 10U) {
                throw std::invalid_argument("preprocessing JSON number is too large");
            }
            value = value * 10U + digit;
        }
        return value;
    }

    /*
    {
      "責務": {"string_array": "文字列の配列を読み、出力へ追加する"},
      "処理": ["開き括弧を確認する", "空の配列を許す", "各要素を文字列として読み、区切りを確認する", "閉じ括弧で終える"],
      "引数": {"output": "読み取った文字列を追加する先"},
      "戻り値": [],
      "副作用": {"output": "読み取った文字列を追加する"},
      "エラー": {"std::invalid_argument": "括弧や区切りが不正な時"}
    }
    */
    void string_array(std::vector<std::string>& output) {
        expect('[');
        skip_space();
        if (consume(']'))
            return;
        while (true) {
            output.push_back(string());
            skip_space();
            if (consume(']'))
                return;
            expect(',');
        }
    }

    /*
    {
      "責務": {"consume": "次の空白以外の文字が指定の文字なら読み進め、結果を返す"},
      "処理": ["空白を読み飛ばす", "一致すれば位置を進める"],
      "引数": {"value": "読み取る文字"},
      "戻り値": {"matched": "一致して読み進めた時 true"},
      "副作用": {"position_": "一致時に 1 進める"},
      "エラー": {}
    }
    */
    [[nodiscard]] bool consume(char value) {
        skip_space();
        if (position_ >= input_.size() || input_[position_] != value) {
            return false;
        }
        ++position_;
        return true;
    }

    /*
    {
      "責務": {"finish": "入力の末尾まで空白だけが残っていることを確認する"},
      "処理": ["空白を読み飛ばす", "残りがあれば拒否する"],
      "戻り値": [],
      "エラー": {"std::invalid_argument": "末尾に余分な内容がある時"}
    }
    */
    void finish() {
        skip_space();
        if (position_ != input_.size()) {
            throw std::invalid_argument("trailing content in preprocessing JSON");
        }
    }

  private:
    /*
    {
      "責務": {"skip_space": "空白文字を読み飛ばす"},
      "処理": ["終端に達するか空白でなくなるまで位置を進める"],
      "戻り値": [],
      "副作用": {"position_": "空白の分だけ進める"},
      "エラー": {}
    }
    */
    void skip_space() {
        while (position_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[position_]))) {
            ++position_;
        }
    }

    std::string_view input_{};
    std::size_t position_{0};
};

/*
{
  "責務": {"append_json_string": "文字列を JSON の文字列リテラルとして追記する"},
  "処理": ["二重引用符と制御文字を \\u 形式などでエスケープする", "両端を二重引用符で囲む"],
  "引数": {
    "output": "追記先",
    "value": "書き出す文字列"
  },
  "戻り値": [],
  "副作用": {"output": "JSON 文字列リテラルを追記する"},
  "エラー": {}
}
*/
void append_json_string(std::string& output, std::string_view value) {
    output += '"';
    for (char ch : value) {
        switch (ch) {
        case '"':
            output += "\\\"";
            break;
        case '\\':
            output += "\\\\";
            break;
        case '\b':
            output += "\\b";
            break;
        case '\f':
            output += "\\f";
            break;
        case '\n':
            output += "\\n";
            break;
        case '\r':
            output += "\\r";
            break;
        case '\t':
            output += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20U) {
                constexpr char kHex[] = "0123456789abcdef";
                output += "\\u00";
                output += kHex[(static_cast<unsigned char>(ch) >> 4U) & 0xfU];
                output += kHex[static_cast<unsigned char>(ch) & 0xfU];
            } else {
                output += ch;
            }
        }
    }
    output += '"';
}

} // namespace

/*
{
  "責務": {"PreprocessorRegistry::add": "安定IDに対応する工場を登録する"},
  "処理": ["空のIDと空の工場を拒否する", "重複したIDを拒否する", "工場を登録する"],
  "引数": {"id": "登録する安定ID", "factory": "段を生成する工場"},
  "戻り値": [],
  "副作用": {"factories_": "1 件追加する"},
  "エラー": {"std::invalid_argument": "IDが空、工場が空、またはIDが登録済み"}
}
*/
void PreprocessorRegistry::add(std::string id, Factory factory) {
    if (id.empty()) {
        throw std::invalid_argument("preprocessor id must not be empty");
    }
    if (!factory) {
        throw std::invalid_argument("preprocessor factory must not be empty");
    }
    if (!factories_.emplace(std::move(id), std::move(factory)).second) {
        throw std::invalid_argument("duplicate preprocessor id");
    }
}

/*
{
  "責務": {"PreprocessorRegistry::create": "安定IDから前処理段を生成する"},
  "処理": ["登録されていなければ空を返す", "工場で段を生成する", "生成した段のIDを検査する"],
  "引数": {"id": "生成する段の安定ID"},
  "戻り値": {"preprocessor": "生成した段。未登録のIDでは空"},
  "エラー": {"std::logic_error": "工場が返した段のIDが要求IDと違う"}
}
*/
std::shared_ptr<const Preprocessor> PreprocessorRegistry::create(std::string_view id) const {
    const auto found = factories_.find(std::string(id));
    if (found == factories_.end())
        return {};
    std::shared_ptr<const Preprocessor> preprocessor = found->second();
    if (!preprocessor || preprocessor->id() != id) {
        throw std::logic_error("preprocessor factory returned an invalid stage");
    }
    return preprocessor;
}

/*
{
  "責務": {"make_reference_preprocessor_registry": "参照の 4 段を登録した登録簿を作る"},
  "処理": ["exclude_invalid・normalize_side_to_move・expand_file_mirror・deduplicate を登録する"],
  "戻り値": {"registry": "参照の 4 段を持つ登録簿"},
  "エラー": {}
}
*/
PreprocessorRegistry make_reference_preprocessor_registry() {
    PreprocessorRegistry registry;
    registry.add(std::string(kExcludeInvalidPreprocessorId), [] { return std::make_shared<ExcludeInvalid>(); });
    registry.add(std::string(kNormalizeSidePreprocessorId), [] { return std::make_shared<NormalizeSideToMove>(); });
    registry.add(std::string(kExpandFileMirrorPreprocessorId), [] { return std::make_shared<ExpandFileMirror>(); });
    registry.add(std::string(kDeduplicatePreprocessorId), [] { return std::make_shared<Deduplicate>(); });
    return registry;
}

/*
{
  "責務": {"make_reference_preprocessing_pipeline_config": "参照の既定順序（4 段）の設定を作る"},
  "戻り値": {"config": "既定順序の設定"},
  "エラー": {}
}
*/
PreprocessingPipelineConfig make_reference_preprocessing_pipeline_config() {
    return PreprocessingPipelineConfig{{
        std::string(kExcludeInvalidPreprocessorId),
        std::string(kNormalizeSidePreprocessorId),
        std::string(kExpandFileMirrorPreprocessorId),
        std::string(kDeduplicatePreprocessorId),
    }};
}

/*
{
  "責務": {"serialize_preprocessing_pipeline_config": "設定を版付きの JSON 文字列へ変換する"},
  "処理": ["schema・version・steps の順に JSON を組み立てる", "文字列はエスケープして書く"],
  "引数": {"config": "変換する設定"},
  "戻り値": {"json": "schema・version・steps を持つ JSON 文字列"},
  "エラー": {}
}
*/
std::string serialize_preprocessing_pipeline_config(const PreprocessingPipelineConfig& config) {
    std::string output = "{\"schema\":";
    append_json_string(output, kPreprocessingConfigSchema);
    output += ",\"version\":" + std::to_string(kPreprocessingConfigVersion) + ",\"steps\":[";
    for (std::size_t i = 0; i < config.steps.size(); ++i) {
        if (i != 0)
            output += ',';
        append_json_string(output, config.steps[i]);
    }
    output += "]}";
    return output;
}

/*
{
  "責務": {"deserialize_preprocessing_pipeline_config": "版付き JSON 文字列を設定へ戻す"},
  "処理": ["JSON を厳密に読む", "未知または重複したフィールドを拒否する", "schema・version・steps を検査する", "空の段IDを拒否する"],
  "引数": {"json": "serialize_preprocessing_pipeline_config の出力"},
  "戻り値": {"config": "復元した設定"},
  "エラー": {"std::invalid_argument": "不正な JSON、未知または重複したフィールド、未対応の schema や version、空の段ID"}
}
*/
PreprocessingPipelineConfig deserialize_preprocessing_pipeline_config(std::string_view json) {
    JsonReader reader{json};
    reader.expect('{');

    std::optional<std::string> schema;
    std::optional<std::uint32_t> version;
    std::optional<std::vector<std::string>> steps;
    if (!reader.consume('}')) {
        while (true) {
            const std::string key = reader.string();
            reader.expect(':');
            if (key == "schema") {
                if (schema.has_value()) {
                    throw std::invalid_argument("duplicate schema field");
                }
                schema = reader.string();
            } else if (key == "version") {
                if (version.has_value()) {
                    throw std::invalid_argument("duplicate version field");
                }
                version = reader.number();
            } else if (key == "steps") {
                if (steps.has_value()) {
                    throw std::invalid_argument("duplicate steps field");
                }
                steps.emplace();
                reader.string_array(*steps);
            } else {
                throw std::invalid_argument("unknown preprocessing config field: " + key);
            }

            if (reader.consume('}'))
                break;
            reader.expect(',');
        }
    }
    reader.finish();

    if (!schema.has_value() || *schema != kPreprocessingConfigSchema) {
        throw std::invalid_argument("unexpected preprocessing config schema");
    }
    if (!version.has_value() || *version != kPreprocessingConfigVersion) {
        throw std::invalid_argument("unsupported preprocessing config version");
    }
    if (!steps.has_value()) {
        throw std::invalid_argument("preprocessing config is missing steps");
    }
    for (const std::string& step : *steps) {
        if (step.empty()) {
            throw std::invalid_argument("preprocessing step id must not be empty");
        }
    }
    return PreprocessingPipelineConfig{std::move(*steps)};
}

/*
{
  "責務": {"PreprocessingPipeline": "設定から段を生成し、下流の出力先を結びつける"},
  "処理": ["設定の段IDを登録簿から生成する", "未登録のIDを拒否する", "集計先を結びつける"],
  "引数": {
    "config": "段の順序",
    "registry": "段を生成する登録簿",
    "downstream": "結果の送り先"
  },
  "副作用": {"steps_": "生成した段を保持する"},
  "エラー": {"std::invalid_argument": "未登録の段ID"}
}
*/
PreprocessingPipeline::PreprocessingPipeline(PreprocessingPipelineConfig config, const PreprocessorRegistry& registry,
                                             ParsedRecordSink& downstream)
    : downstream_(&downstream) {
    steps_.reserve(config.steps.size());
    for (const std::string& id : config.steps) {
        std::shared_ptr<const Preprocessor> step = registry.create(id);
        if (!step) {
            throw std::invalid_argument("unknown preprocessor id: " + id);
        }
        steps_.push_back(std::move(step));
    }
    context_.summary = &summary_;
}

/*
{
  "責務": {"PreprocessingPipeline::on_record": "1 件のレコードを段の順に通し、残った全件を下流へ送る"},
  "処理": ["入力件数を数える", "各段で 0 件以上へ変換する", "残りを下流へ送り、送信件数を数える"],
  "引数": {"record": "受け取るレコード"},
  "戻り値": [],
  "副作用": {"summary_": "件数を更新する", "context_": "重複判定の状態を更新する", "downstream": "on_record を呼ぶ"},
  "エラー": {"std::invalid_argument": "段が変換できない局面を受けた時。呼び出し元へ伝播する"}
}
*/
void PreprocessingPipeline::on_record(ParsedRecord record) {
    ++summary_.input_records;
    std::vector<ParsedRecord> current;
    current.push_back(std::move(record));
    std::vector<ParsedRecord> next;

    for (const auto& step : steps_) {
        next.clear();
        for (const ParsedRecord& item : current) {
            step->apply(item, next, context_);
        }
        current.swap(next);
        if (current.empty())
            break;
    }

    for (ParsedRecord& item : current) {
        downstream_->on_record(std::move(item));
        ++summary_.emitted_records;
    }
}

/*
{
  "責務": {"PreprocessingPipeline::on_error": "解析エラーを集計して下流へそのまま転送する"},
  "処理": ["forwarded_errors を増やす", "下流の on_error を呼ぶ"],
  "引数": {"error": "転送する解析エラー"},
  "戻り値": [],
  "副作用": {"summary_": "forwarded_errors を増やす", "downstream": "on_error を呼ぶ"},
  "エラー": {}
}
*/
void PreprocessingPipeline::on_error(ParseError error) {
    ++summary_.forwarded_errors;
    downstream_->on_error(std::move(error));
}

/*
{
  "責務": {"PreprocessingPipeline::reset": "独立したデータセットで再利用するため、重複判定と集計を初期化する"},
  "処理": ["重複判定の状態を空にする", "集計値を既定値へ戻す"],
  "戻り値": [],
  "副作用": {"context_": "seen_records を空にする", "summary_": "既定値へ戻す"},
  "補足": ["段の設定は変えない"]
}
*/
void PreprocessingPipeline::reset() {
    summary_ = {};
    context_.seen_records.clear();
}

} // namespace kadoka::shogi::training
