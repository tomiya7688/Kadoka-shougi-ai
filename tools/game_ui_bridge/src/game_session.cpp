#include "kadoka/game_ui/game_session.hpp"

#include "kadoka/json/json_document.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::game_ui {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::runtime::ActionResultStatus;
using shogi::runtime::GameEndReason;
using shogi::runtime::GameOutcome;
using shogi::runtime::MatchClock;
using shogi::runtime::PlayerAction;
using shogi::runtime::PlayerTimeControl;

// 持ち時間（5 分）と秒読み（10 秒）。1 手 10 秒の制限を、秒読みとして持つ。
constexpr std::chrono::milliseconds kMainTime{300000};
constexpr std::chrono::milliseconds kByoyomi{10000};

/*
{
  "責務": { "default_clock": "両者に同じ持ち時間と秒読みを与えた時計を作る" },
  "処理": ["持ち時間と秒読みの値を PlayerTimeControl にする", "両者に同じ値を入れた MatchClock を返す"],
  "引数": {},
  "戻り値": { "clock": "作った時計" },
  "副作用": [],
  "エラー": {}
}
*/
MatchClock default_clock() {
    const PlayerTimeControl control{kMainTime, kByoyomi};
    return MatchClock(control, control);
}

/*
{
  "責務": { "escape_json": "文字列を JSON の文字列リテラルの中身にする" },
  "処理": ["引用符・バックスラッシュ・制御文字を、JSON の書き方にする"],
  "引数": { "text": "書き出す文字列" },
  "戻り値": { "escaped": "二重引用符を含まない JSON 用の文字列" },
  "副作用": [],
  "エラー": {}
}
*/
std::string escape_json(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const auto code = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (code < 0x20) {
            // 制御文字は \u00XX の形にする
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(code));
            out += buffer;
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

/*
{
  "責務": { "json_string": "文字列を JSON の文字列（二重引用符付き）にする" },
  "処理": ["escape_json で中身を書き直す", "前後に二重引用符を付ける"],
  "引数": { "text": "書き出す文字列" },
  "戻り値": { "json": "JSON の文字列リテラル" },
  "副作用": [],
  "エラー": {}
}
*/
std::string json_string(const std::string& text) {
    return "\"" + escape_json(text) + "\"";
}

/*
{
  "責務": { "color_name": "手番の色を画面用の英語の名前にする" },
  "処理": ["先手は black、後手は white を返す"],
  "引数": { "color": "色" },
  "戻り値": { "name": "black か white" },
  "副作用": [],
  "エラー": {}
}
*/
std::string color_name(Color color) {
    return color == Color::Black ? "black" : "white";
}

/*
{
  "責務": { "piece_letter": "駒の種類を SFEN の文字（成りは + 付き）にする" },
  "処理": ["種類ごとに P・L・N・S・G・B・R・K と成りの記号を返す"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "letter": "駒の SFEN 文字。空の駒は空文字" },
  "副作用": [],
  "エラー": {}
}
*/
std::string piece_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return "P";
    case PieceType::Lance:
        return "L";
    case PieceType::Knight:
        return "N";
    case PieceType::Silver:
        return "S";
    case PieceType::Gold:
        return "G";
    case PieceType::Bishop:
        return "B";
    case PieceType::Rook:
        return "R";
    case PieceType::King:
        return "K";
    case PieceType::ProPawn:
        return "+P";
    case PieceType::ProLance:
        return "+L";
    case PieceType::ProKnight:
        return "+N";
    case PieceType::ProSilver:
        return "+S";
    case PieceType::Horse:
        return "+B";
    case PieceType::Dragon:
        return "+R";
    case PieceType::None:
        break;
    }
    return "";
}

/*
{
  "責務": { "outcome_reason_name": "終局の理由を画面用の英語の名前にする" },
  "処理": ["既知の理由は対応する名前を返す", "それ以外は other を返す"],
  "引数": { "reason": "終局の理由" },
  "戻り値": { "name": "画面で使う理由の名前" },
  "副作用": [],
  "エラー": {}
}
*/
std::string outcome_reason_name(GameEndReason reason) {
    switch (reason) {
    case GameEndReason::Checkmate:
        return "checkmate";
    case GameEndReason::Resignation:
        return "resignation";
    case GameEndReason::TimeForfeit:
        return "time_forfeit";
    case GameEndReason::NoLegalMoves:
        return "no_legal_moves";
    default:
        break;
    }
    return "other";
}

/*
{
  "責務": { "is_digits": "文字列が空でない10進の数字だけかを判定する" },
  "処理": ["空なら偽", "1文字ずつ数字かを確かめる"],
  "引数": { "text": "判定する文字列" },
  "戻り値": { "digits": "数字だけなら真" },
  "副作用": [],
  "エラー": {}
}
*/
bool is_digits(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
}

/*
{
  "責務": { "error_response": "処理できなかった要求への応答を作る" },
  "処理": ["ok を false にする", "error に理由の識別子を入れる"],
  "引数": { "error": "理由の識別子" },
  "戻り値": { "response": "1行の JSON 応答" },
  "副作用": [],
  "エラー": {}
}
*/
std::string error_response(const std::string& error) {
    return "{\"ok\":false,\"error\":" + json_string(error) + ",\"state\":null}";
}

} // namespace

/*
{
  "責務": { "GameSession::GameSession": "平手の初期局面で、持ち時間 5 分・秒読み 10 秒の対局を始める" },
  "処理": ["時計を既定の値で作る", "平手から始める"],
  "引数": {},
  "戻り値": {},
  "副作用": ["内部状態を初期化する"],
  "エラー": {}
}
*/
GameSession::GameSession() : clock_(default_clock()) {
    start_game("");
}

/*
{
  "責務": { "GameSession::handle_request": "1行の JSON 要求を処理し、1行の JSON 応答を返す" },
  "処理": [
    "JSON として読み、失敗なら invalid_json を返す",
    "op を判定し、new_game・move・resign・state の処理へ分ける",
    "結果と状態を1行の JSON にする"
  ],
  "引数": { "line": "1行の JSON 要求" },
  "戻り値": { "response": "1行の JSON 応答" },
  "副作用": ["new_game・move・resign の時は内部状態を変える"],
  "エラー": {
    "invalid_json": "JSON として読めない",
    "unknown_op": "op が無い・未知",
    "invalid_sfen": "sfen が読めない",
    "invalid_elapsed": "elapsed_ms が非負の整数でない"
  }
}
*/
std::string GameSession::handle_request(std::string_view line) {
    shogi::json::Node root;
    try {
        root = shogi::json::parse(line);
    } catch (const std::exception&) {
        return error_response("invalid_json");
    }
    if (root.kind != shogi::json::Kind::Object) {
        return error_response("invalid_json");
    }
    const shogi::json::Node* op_node = root.find("op");
    if (op_node == nullptr || op_node->kind != shogi::json::Kind::String) {
        return error_response("unknown_op");
    }
    const std::string& op = op_node->text;

    if (op == "state") {
        return "{\"ok\":true,\"accepted\":true,\"reason\":null,\"error\":null,\"state\":" + build_state() + "}";
    }

    if (op == "new_game") {
        std::string sfen;
        if (const shogi::json::Node* node = root.find("sfen")) {
            if (node->kind != shogi::json::Kind::String) {
                return error_response("invalid_sfen");
            }
            sfen = node->text;
        }
        try {
            start_game(sfen);
        } catch (const std::exception&) {
            return error_response("invalid_sfen");
        }
        return "{\"ok\":true,\"accepted\":true,\"reason\":null,\"error\":null,\"state\":" + build_state() + "}";
    }

    if (op == "move") {
        const shogi::json::Node* usi_node = root.find("usi");
        if (usi_node == nullptr || usi_node->kind != shogi::json::Kind::String) {
            return error_response("unknown_op");
        }
        // 経過時間は、試験用の elapsed_ms があればそれを使い、無ければ実時間を使う
        std::chrono::nanoseconds elapsed = std::chrono::steady_clock::now() - turn_started_;
        if (const shogi::json::Node* node = root.find("elapsed_ms")) {
            if (node->kind != shogi::json::Kind::Number || !is_digits(node->text) || node->text.size() > 15) {
                return error_response("invalid_elapsed");
            }
            elapsed = std::chrono::milliseconds(std::stoll(node->text));
        }
        const std::optional<std::string> reason = apply_move(usi_node->text, elapsed);
        const bool accepted = !reason.has_value();
        return "{\"ok\":true,\"accepted\":" + std::string(accepted ? "true" : "false") +
               ",\"reason\":" + (reason ? json_string(*reason) : std::string("null")) +
               ",\"error\":null,\"state\":" + build_state() + "}";
    }

    if (op == "resign") {
        if (outcome_.has_value()) {
            return "{\"ok\":true,\"accepted\":false,\"reason\":\"game_over\",\"error\":null,\"state\":" +
                   build_state() + "}";
        }
        // 投了した側の相手が勝つ
        outcome_ =
            shogi::runtime::make_win_outcome(shogi::opposite(position_.side_to_move()), GameEndReason::Resignation);
        return "{\"ok\":true,\"accepted\":true,\"reason\":null,\"error\":null,\"state\":" + build_state() + "}";
    }

    return error_response("unknown_op");
}

/*
{
  "責務": { "GameSession::start_game": "指定の局面（空なら平手）から新しい対局を始める" },
  "処理": ["局面を作る", "履歴・終局・最終着手を消す", "時計を作り直し、先手の手番を始める"],
  "引数": { "sfen": "開始局面の SFEN（空なら平手）" },
  "戻り値": {},
  "副作用": ["局面・履歴・時計・終局結果を置き換える"],
  "エラー": { "std::invalid_argument": "SFEN が読めない" }
}
*/
void GameSession::start_game(const std::string& sfen) {
    Position next = sfen.empty() ? Position::startpos() : Position::from_sfen(sfen);
    position_ = next;
    moves_.clear();
    last_move_.clear();
    outcome_.reset();
    clock_ = default_clock();
    clock_.begin_turn(position_.side_to_move());
    turn_started_ = std::chrono::steady_clock::now();
}

/*
{
  "責務": { "GameSession::apply_move": "着手の要求を検査し、受理されれば局面を進める" },
  "処理": [
    "終局済みなら game_over を返す",
    "USI を合法手に照合し、無ければ illegal_move を返す",
    "手番側の時計に経過時間を加え、時間切れなら終局させる",
    "着手して終局判定を行い、次の手番の時計を始める"
  ],
  "引数": {
    "usi": "着手の USI 文字列",
    "elapsed": "この手の経過時間"
  },
  "戻り値": { "reason": "受理されなかった理由（受理時は空）" },
  "副作用": ["局面・着手履歴・時計・終局結果を変える（受理時と時間切れ時）"],
  "エラー": { "illegal_move": "合法手に無い、または形式が不正", "time_forfeit": "持ち時間と秒読みを超えた" }
}
*/
std::optional<std::string> GameSession::apply_move(const std::string& usi, std::chrono::nanoseconds elapsed) {
    if (outcome_.has_value()) {
        return std::string("game_over");
    }
    const std::optional<shogi::Move> move = shogi::move_from_usi(position_, usi);
    if (!move.has_value()) {
        return std::string("illegal_move");
    }
    const Color mover = position_.side_to_move();
    // 時計は、受理される手の時だけ進める。合法手の検査の後で加える
    const shogi::runtime::ClockChargeResult charged = clock_.charge(mover, elapsed);
    if (charged.time_forfeit) {
        outcome_ = shogi::runtime::make_win_outcome(shogi::opposite(mover), GameEndReason::TimeForfeit);
        return std::string("time_forfeit");
    }
    const shogi::runtime::NativeActionApplication applied =
        shogi::runtime::apply_player_action(position_, PlayerAction::move_action(*move));
    if (applied.result.status != ActionResultStatus::Accepted || !applied.next_position.has_value()) {
        return std::string("illegal_move");
    }
    position_ = *applied.next_position;
    moves_.push_back(shogi::move_to_usi(*move));
    last_move_ = moves_.back();

    // 終局判定。詰みなら手を指した側が勝つ
    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position_);
    if (terminal.status == shogi::TerminalPositionStatus::Checkmate) {
        outcome_ = shogi::runtime::make_win_outcome(terminal.winner.value_or(mover), GameEndReason::Checkmate);
    } else if (terminal.status == shogi::TerminalPositionStatus::NoLegalMoves) {
        outcome_ = shogi::runtime::make_win_outcome(terminal.winner.value_or(mover), GameEndReason::NoLegalMoves);
    }

    // 次の手番の時計を始める
    turn_started_ = std::chrono::steady_clock::now();
    clock_.begin_turn(position_.side_to_move());
    return std::nullopt;
}

/*
{
  "責務": { "GameSession::build_state": "画面に出す局面・合法手・時計・終局結果を1つの JSON オブジェクトにする" },
  "処理": [
    "盤面を 81 マスの駒記号にする（上段の左から、9 一から 1 九の順）",
    "持ち駒を種類ごとの枚数にする",
    "合法手と着手履歴を USI で並べる",
    "手番側の残り時間は、経過時間を引いて返す"
  ],
  "引数": {},
  "戻り値": { "json": "state オブジェクトの JSON 文字列" },
  "副作用": [],
  "エラー": {}
}
*/
std::string GameSession::build_state() const {
    std::string out = "{";
    out += "\"sfen\":" + json_string(position_.to_sfen());
    out += ",\"side_to_move\":" + json_string(color_name(position_.side_to_move()));
    out += ",\"ply\":" + std::to_string(position_.ply());

    // 盤面: rank 1（一段目）の file 9 から順に、rank 9 まで並べる
    out += ",\"board\":[";
    bool first = true;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 9; file >= 1; --file) {
            const shogi::Piece piece = position_.at(shogi::Square{file, rank});
            std::string letter = piece_letter(piece.type);
            if (!letter.empty() && piece.color == Color::White) {
                // 後手は小文字（SFEN と同じ書き方）
                std::transform(letter.begin(), letter.end(), letter.begin(),
                               [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            }
            if (!first) {
                out += ",";
            }
            first = false;
            out += json_string(letter);
        }
    }
    out += "]";

    // 持ち駒: 0 枚の駒は含めない
    static constexpr PieceType kHandTypes[] = {PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                               PieceType::Gold, PieceType::Bishop, PieceType::Rook};
    out += ",\"hands\":{";
    bool first_color = true;
    for (const Color color : {Color::Black, Color::White}) {
        if (!first_color) {
            out += ",";
        }
        first_color = false;
        out += json_string(color_name(color)) + ":{";
        bool first_hand = true;
        for (const PieceType type : kHandTypes) {
            const unsigned count = position_.hand_count(color, type);
            if (count == 0) {
                continue;
            }
            if (!first_hand) {
                out += ",";
            }
            first_hand = false;
            out += json_string(piece_letter(type)) + ":" + std::to_string(count);
        }
        out += "}";
    }
    out += "}";

    // 合法手: 終局後は空にする
    out += ",\"legal_moves\":[";
    if (!outcome_.has_value()) {
        bool first_move = true;
        for (const shogi::Move& move : shogi::generate_legal_moves(position_)) {
            if (!first_move) {
                out += ",";
            }
            first_move = false;
            out += json_string(shogi::move_to_usi(move));
        }
    }
    out += "]";

    out += ",\"moves\":[";
    for (std::size_t index = 0; index < moves_.size(); ++index) {
        if (index > 0) {
            out += ",";
        }
        out += json_string(moves_[index]);
    }
    out += "]";
    out += ",\"last_move\":" + (last_move_.empty() ? std::string("null") : json_string(last_move_));

    // 時計: 手番側の残りは、今の手番で経過した時間を引く
    const auto snapshot = clock_.snapshot();
    const auto now = std::chrono::steady_clock::now();
    const auto turn_elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - turn_started_).count();
    const auto remaining_for = [&](Color color, const std::optional<std::chrono::milliseconds>& base) -> std::string {
        if (!base.has_value()) {
            return "null";
        }
        long long value = base->count();
        if (!outcome_.has_value() && color == position_.side_to_move()) {
            value = std::max<long long>(0, value - turn_elapsed_ms);
        }
        return std::to_string(value);
    };
    out += ",\"clock\":{";
    out += "\"main_ms\":" + std::to_string(kMainTime.count());
    out += ",\"byoyomi_ms\":" + std::to_string(kByoyomi.count());
    out += ",\"black_main_remaining_ms\":" + remaining_for(Color::Black, snapshot.black_main_remaining);
    out += ",\"white_main_remaining_ms\":" + remaining_for(Color::White, snapshot.white_main_remaining);
    out += ",\"turn_elapsed_ms\":" + std::to_string(outcome_.has_value() ? 0 : turn_elapsed_ms);
    out += "}";

    // 終局結果: 対局中は null
    out += ",\"result\":";
    if (!outcome_.has_value()) {
        out += "null";
    } else {
        const GameOutcome& outcome = *outcome_;
        out += "{\"reason\":" + json_string(outcome_reason_name(outcome.reason));
        out += ",\"winner\":" + (outcome.winner ? json_string(color_name(*outcome.winner)) : std::string("null"));
        out += "}";
    }
    out += "}";
    return out;
}

} // namespace kadoka::game_ui
