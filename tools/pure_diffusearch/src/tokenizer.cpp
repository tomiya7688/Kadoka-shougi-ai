#include "kadoka/diffusearch/tokenizer.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::diffusearch {

namespace {

// 1 手ぶんの着手系列のトークン数と、盤面系列のトークン数（スロット配置の計算で使う）。
constexpr std::size_t kSlotPerAction = kMoveTokens;

/*
{
  "責務": { "build_allowed": "指定範囲のトークンに PAD と TERM を足した許容一覧を作る" },
  "引数": { "base": "先頭トークン", "count": "個数" },
  "戻り値": { "tokens": "base..base+count-1 の後ろに PAD と TERM を足した一覧" }
}
*/
std::vector<Token> build_allowed(Token base, std::size_t count) {
    std::vector<Token> tokens;
    tokens.reserve(count + 2);
    for (std::size_t index = 0; index < count; ++index) {
        tokens.push_back(static_cast<Token>(base + index));
    }
    tokens.push_back(kPadToken);
    tokens.push_back(kTermToken);
    return tokens;
}

/*
{
  "責務": { "sfen_letter": "駒種を SFEN の英字（成駒は基本駒の英字）にする" },
  "引数": { "type": "駒種（None 以外）" },
  "戻り値": { "letter": "大文字の英字" }
}
*/
char sfen_letter(PieceType type) {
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
    return '?';
}

/*
{
  "責務": { "is_promoted_type": "成駒かどうかを返す" },
  "引数": { "type": "駒種" },
  "戻り値": { "promoted": "成駒なら true" }
}
*/
bool is_promoted_type(PieceType type) {
    return static_cast<int>(type) >= static_cast<int>(PieceType::ProPawn);
}

} // namespace

/*
{
  "責務": { "FutureLayout::slot_count": "未来系列のトークン数を返す" },
  "戻り値": { "count": "a0 ... a(H-1) と H-1 個の盤面（と価値）の合計" },
  "エラー": { "std::invalid_argument": "horizon が 0" }
}
*/
std::size_t FutureLayout::slot_count() const {
    if (horizon == 0) {
        throw std::invalid_argument("diffusearch horizon must be at least 1");
    }
    std::size_t count = horizon * kSlotPerAction;
    if (variant != SequenceVariant::ActionOnly) {
        count += (horizon - 1) * kStateTokens;
    }
    if (variant == SequenceVariant::StateActionValue) {
        count += 1;
    }
    return count;
}

/*
{
  "責務": { "FutureLayout::action_offset": "h 手目の着手トークンの先頭位置を返す" },
  "引数": { "ply": "手数" },
  "戻り値": { "offset": "先頭スロット番号" },
  "エラー": { "std::invalid_argument": "ply が horizon 以上" }
}
*/
std::size_t FutureLayout::action_offset(std::size_t ply) const {
    if (ply >= horizon) {
        throw std::invalid_argument("diffusearch action ply out of range");
    }
    const std::size_t stride = kSlotPerAction + (variant == SequenceVariant::ActionOnly ? 0 : kStateTokens);
    return ply * stride;
}

/*
{
  "責務": { "FutureLayout::state_offset": "h 手後の盤面トークンの先頭位置を返す" },
  "引数": { "ply": "1 から horizon-1" },
  "戻り値": { "offset": "先頭スロット番号" },
  "エラー": { "std::invalid_argument": "s-aaa、または ply が範囲外" }
}
*/
std::size_t FutureLayout::state_offset(std::size_t ply) const {
    if (variant == SequenceVariant::ActionOnly || ply < 1 || ply >= horizon) {
        throw std::invalid_argument("diffusearch state ply out of range");
    }
    return (ply - 1) * (kSlotPerAction + kStateTokens) + kSlotPerAction;
}

/*
{
  "責務": { "FutureLayout::has_value_slot": "価値スロットを持つかを返す" },
  "戻り値": { "has": "s-asv なら true" }
}
*/
bool FutureLayout::has_value_slot() const noexcept {
    return variant == SequenceVariant::StateActionValue;
}

/*
{
  "責務": { "FutureLayout::slot_kind": "スロット番号のトークン種別を返す" },
  "引数": { "slot": "スロット番号" },
  "戻り値": { "kind": "トークン種別" },
  "エラー": { "std::invalid_argument": "slot が範囲外" }
}
*/
TokenKind FutureLayout::slot_kind(std::size_t slot) const {
    const std::size_t total = slot_count();
    if (slot >= total) {
        throw std::invalid_argument("diffusearch slot out of range");
    }
    if (has_value_slot() && slot == total - 1) {
        return TokenKind::Value;
    }
    // 着手と盤面は周期 stride で繰り返す。先頭の 3 つが着手、残りが盤面
    const std::size_t stride = kSlotPerAction + (variant == SequenceVariant::ActionOnly ? 0 : kStateTokens);
    const std::size_t within = slot % stride;
    if (within < kSlotPerAction) {
        return within == 0 ? TokenKind::Src : (within == 1 ? TokenKind::To : TokenKind::Promote);
    }
    const std::size_t state_slot = within - kSlotPerAction;
    if (state_slot < 81) {
        return TokenKind::Piece;
    }
    return state_slot < 95 ? TokenKind::Count : TokenKind::Turn;
}

/*
{
  "責務": { "allowed_tokens": "種類ごとに出力で許すトークンの一覧を返す" },
  "引数": { "kind": "トークンの種類" },
  "戻り値": { "tokens": "PAD と TERM を含み、MASK を含まない一覧" }
}
*/
std::span<const Token> allowed_tokens(TokenKind kind) {
    static const std::vector<Token> piece = build_allowed(kPieceBase, kPieceKinds);
    static const std::vector<Token> count = build_allowed(kCountBase, kCountKinds);
    static const std::vector<Token> turn = build_allowed(kTurnBase, 2);
    static const std::vector<Token> src = [] {
        std::vector<Token> tokens = build_allowed(kFromBase, 81 + 7);
        return tokens;
    }();
    static const std::vector<Token> to = build_allowed(kToBase, 81);
    static const std::vector<Token> promote = build_allowed(kPromoteBase, 2);
    static const std::vector<Token> value = build_allowed(kValueBase, kValueBins);
    switch (kind) {
    case TokenKind::Piece:
        return piece;
    case TokenKind::Count:
        return count;
    case TokenKind::Turn:
        return turn;
    case TokenKind::Src:
        return src;
    case TokenKind::To:
        return to;
    case TokenKind::Promote:
        return promote;
    case TokenKind::Value:
        return value;
    }
    return piece;
}

/*
{
  "責務": { "square_index": "マスを 0..80 の通し番号にする" },
  "引数": { "square": "盤上のマス" },
  "戻り値": { "index": "(段-1)*9 + (筋-1)" },
  "エラー": { "std::invalid_argument": "マスが盤外" }
}
*/
std::size_t square_index(Square square) {
    if (!square.valid()) {
        throw std::invalid_argument("diffusearch square out of board");
    }
    return static_cast<std::size_t>(square.rank - 1) * 9 + static_cast<std::size_t>(square.file - 1);
}

/*
{
  "責務": { "piece_token": "盤上の駒 1 個をトークンにする" },
  "引数": { "piece": "駒（空も可）" },
  "戻り値": { "token": "駒トークン" }
}
*/
Token piece_token(const Piece& piece) {
    if (piece.empty()) {
        return kPieceBase;
    }
    const std::size_t type = static_cast<std::size_t>(piece.type);
    return static_cast<Token>(kPieceBase + (piece.color == Color::Black ? type : 14 + type));
}

/*
{
  "責務": { "piece_from_token": "駒トークンを駒へ戻す" },
  "引数": { "token": "駒トークン" },
  "戻り値": { "piece": "復元した駒。範囲外なら空の optional" }
}
*/
std::optional<Piece> piece_from_token(Token token) {
    if (token < kPieceBase || token >= kPieceBase + kPieceKinds) {
        return std::nullopt;
    }
    const std::size_t code = token - kPieceBase;
    Piece piece;
    if (code == 0) {
        return piece;
    }
    piece.color = code <= 14 ? Color::Black : Color::White;
    piece.type = static_cast<PieceType>(code <= 14 ? code : code - 14);
    return piece;
}

/*
{
  "責務": { "encode_state": "局面を 96 トークンへ可逆に符号化する" },
  "引数": { "position": "符号化する局面" },
  "戻り値": { "tokens": "盤面 81・持駒 14・手番 1" }
}
*/
std::array<Token, kStateTokens> encode_state(const Position& position) {
    std::array<Token, kStateTokens> tokens{};
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square square{file, rank};
            tokens[square_index(square)] = piece_token(position.at(square));
        }
    }
    for (std::size_t type = 1; type <= 7; ++type) {
        const PieceType piece_type = static_cast<PieceType>(type);
        tokens[81 + type - 1] = static_cast<Token>(kCountBase + position.hand_count(Color::Black, piece_type));
        tokens[88 + type - 1] = static_cast<Token>(kCountBase + position.hand_count(Color::White, piece_type));
    }
    tokens[95] = static_cast<Token>(kTurnBase + (position.side_to_move() == Color::Black ? 0 : 1));
    return tokens;
}

/*
{
  "責務": { "decode_state": "96 トークンを局面へ戻す" },
  "処理": ["盤面を SFEN の段ごとに組み立てる", "持駒と手番を足して Core の from_sfen へ渡す"],
  "引数": { "tokens": "kStateTokens 個のトークン" },
  "戻り値": { "position": "復元した局面" },
  "エラー": { "std::invalid_argument": "個数が違う、または範囲外のトークンを含む" }
}
*/
Position decode_state(std::span<const Token> tokens) {
    if (tokens.size() != kStateTokens) {
        throw std::invalid_argument("diffusearch state needs 96 tokens");
    }
    std::string sfen;
    // SFEN の盤面は 9 筋から 1 筋の順に書く
    for (int rank = 1; rank <= 9; ++rank) {
        int empty = 0;
        for (int file = 9; file >= 1; --file) {
            const std::size_t index = static_cast<std::size_t>(rank - 1) * 9 + static_cast<std::size_t>(file - 1);
            const std::optional<Piece> piece = piece_from_token(tokens[index]);
            if (!piece) {
                throw std::invalid_argument("diffusearch state has a non-piece token on the board");
            }
            if (piece->empty()) {
                ++empty;
                continue;
            }
            if (empty != 0) {
                sfen += static_cast<char>('0' + empty);
                empty = 0;
            }
            if (is_promoted_type(piece->type)) {
                sfen += '+';
            }
            char letter = sfen_letter(piece->type);
            if (piece->color == Color::White) {
                letter = static_cast<char>(letter - 'A' + 'a');
            }
            sfen += letter;
        }
        if (empty != 0) {
            sfen += static_cast<char>('0' + empty);
        }
        if (rank != 9) {
            sfen += '/';
        }
    }
    const Token turn = tokens[95];
    if (turn != kTurnBase && turn != kTurnBase + 1) {
        throw std::invalid_argument("diffusearch state has an invalid turn token");
    }
    sfen += turn == kTurnBase ? " b " : " w ";
    static constexpr char kHandLetters[7] = {'P', 'L', 'N', 'S', 'G', 'B', 'R'};
    std::string hands;
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t type = 0; type < 7; ++type) {
            const Token token = tokens[81 + side * 7 + type];
            if (token < kCountBase || token >= kCountBase + kCountKinds) {
                throw std::invalid_argument("diffusearch state has an invalid hand token");
            }
            const unsigned count = token - kCountBase;
            if (count == 0) {
                continue;
            }
            if (count > 1) {
                hands += std::to_string(count);
            }
            const char letter = kHandLetters[type];
            hands += side == 0 ? letter : static_cast<char>(letter - 'A' + 'a');
        }
    }
    sfen += hands.empty() ? "-" : hands;
    sfen += " 1";
    return Position::from_sfen(sfen);
}

/*
{
  "責務": { "encode_move": "着手を 3 トークンへ可逆に符号化する" },
  "引数": { "move": "盤上の移動または打ち" },
  "戻り値": { "tokens": "[出発, 到達, 成り]" },
  "エラー": { "std::invalid_argument": "持駒にならない駒種を打つ、またはマスが盤外" }
}
*/
std::array<Token, kMoveTokens> encode_move(const Move& move) {
    std::array<Token, kMoveTokens> tokens{};
    if (move.from) {
        tokens[0] = static_cast<Token>(kFromBase + square_index(*move.from));
    } else {
        const int type = static_cast<int>(move.drop_piece);
        if (type < 1 || type > 7) {
            throw std::invalid_argument("diffusearch drop piece must be a hand piece");
        }
        tokens[0] = static_cast<Token>(kDropBase + static_cast<std::size_t>(type - 1));
    }
    tokens[1] = static_cast<Token>(kToBase + square_index(move.to));
    tokens[2] = static_cast<Token>(kPromoteBase + (move.promote ? 1 : 0));
    return tokens;
}

/*
{
  "責務": { "decode_move": "3 トークンを着手へ戻す" },
  "引数": { "tokens": "[出発, 到達, 成り]" },
  "戻り値": { "move": "復元した着手。種類違いや特殊トークンを含めば空" }
}
*/
std::optional<Move> decode_move(std::span<const Token> tokens) {
    if (tokens.size() != kMoveTokens) {
        return std::nullopt;
    }
    const auto square_of = [](std::size_t index) {
        return Square{static_cast<std::uint8_t>(index % 9 + 1), static_cast<std::uint8_t>(index / 9 + 1)};
    };
    Move move;
    if (tokens[0] >= kFromBase && tokens[0] < kFromBase + 81) {
        move.from = square_of(tokens[0] - kFromBase);
    } else if (tokens[0] >= kDropBase && tokens[0] < kDropBase + 7) {
        move.drop_piece = static_cast<PieceType>(tokens[0] - kDropBase + 1);
    } else {
        return std::nullopt;
    }
    if (tokens[1] < kToBase || tokens[1] >= kToBase + 81) {
        return std::nullopt;
    }
    move.to = square_of(tokens[1] - kToBase);
    if (tokens[2] != kPromoteBase && tokens[2] != kPromoteBase + 1) {
        return std::nullopt;
    }
    move.promote = tokens[2] == kPromoteBase + 1;
    return move;
}

/*
{
  "責務": { "quantize_value": "評価値を価値トークンへ量子化する" },
  "引数": { "score_cp": "手番側から見た評価値" },
  "戻り値": { "token": "±1600 に丸めた 200cp 刻みの 17 段階" }
}
*/
Token quantize_value(std::int32_t score_cp) {
    const std::int32_t clamped = std::clamp<std::int32_t>(score_cp, -1600, 1600);
    const std::int32_t shifted = clamped + 1600;
    return static_cast<Token>(kValueBase + static_cast<std::size_t>((shifted + 100) / 200));
}

/*
{
  "責務": { "dequantize_value": "価値トークンを評価値の代表値へ戻す" },
  "引数": { "token": "価値トークン" },
  "戻り値": { "score_cp": "段階の代表値。価値トークンでなければ空" }
}
*/
std::optional<std::int32_t> dequantize_value(Token token) {
    if (token < kValueBase || token >= kValueBase + kValueBins) {
        return std::nullopt;
    }
    return (static_cast<std::int32_t>(token - kValueBase) * 200) - 1600;
}

} // namespace kadoka::shogi::diffusearch
