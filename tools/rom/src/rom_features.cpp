#include "kadoka/rom/rom_features.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::rom {
namespace {

// 接触数を正規化する基準（この数で DisengagementGain が 1 になる）
constexpr double kContactFull = 4.0;
// 一方的利益を正規化する基準（この価値差で OneSidedGain が 1 になる）
constexpr double kGainFull = 10.0;
// 殴り合い危険の飽和の半値（raw == kSlugHalf で 0.5 になる）
constexpr double kSlugHalf = 3.0;
// 1手目の安全な移動先の数の基準（この数で逃走の1手目の質が 1 になる）
constexpr double kEscapeFull = 4.0;
// 2手目の安全な経路の総数の基準（仮の値。#395 で実測して決める）
constexpr double kBranchFull = 8.0;
// 詰めろの一方的利益への費用（仮の値。#395 で実測して決める）
constexpr int kMateThreatCost = 8;

/*
{
  "責務": { "EscapeInfo": "動かした駒の逃走の集計（1手目の安全な移動数・2手目の安全な経路の総数・逃走の深さ・全移動数）を表す" },
  "フィールド": {
    "immediate": "安全かを問わない1手目の移動の数",
    "safe_one": "1手目に安全に行ける移動の数",
    "branching": "安全な1手目の先から、さらに安全に行ける2手目の総数",
    "depth": "逃走の深さ（0: 逃げ道なし、1: 1手だけ、2: 2手まで安全な経路がある）"
  }
}
*/
struct EscapeInfo {
    int safe_one{0};
    int branching{0};
    int depth{0};
    int immediate{0};
};

/*
{
  "責務": { "piece_value": "駒種の価値（概算の整数）を返す" },
  "処理": ["駒種ごとの価値を返す。成り駒は元の駒に近い価値とする。玉は 0"],
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒の価値" },
  "副作用": {},
  "エラー": {}
}
*/
int piece_value(const shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 1;
    case shogi::PieceType::Lance:
    case shogi::PieceType::Knight:
        return 3;
    case shogi::PieceType::Silver:
        return 5;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 6;
    case shogi::PieceType::Bishop:
        return 8;
    case shogi::PieceType::Horse:
        return 9;
    case shogi::PieceType::Rook:
        return 10;
    case shogi::PieceType::Dragon:
        return 12;
    case shogi::PieceType::King:
    case shogi::PieceType::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": { "with_side_to_move": "同じ盤面で手番だけを指定した側に変えた局面を作る" },
  "処理": [
    "手番が既に一致すれば複製を返す",
    "SFEN の手番欄を b か w にする",
    "SFEN から局面を作り直す"
  ],
  "引数": { "position": "元の局面", "color": "新しい手番" },
  "戻り値": { "result": "手番を変えた局面" },
  "副作用": {},
  "エラー": { "invalid_argument": "SFEN の形式が不正" }
}
*/
shogi::Position with_side_to_move(const shogi::Position& position, const shogi::Color color) {
    if (position.side_to_move() == color)
        return position;
    std::string sfen = position.to_sfen();
    const std::size_t first = sfen.find(' ');
    if (first == std::string::npos || first + 1 >= sfen.size())
        throw std::invalid_argument("rom: malformed sfen");
    sfen[first + 1] = color == shogi::Color::Black ? 'b' : 'w';
    return shogi::Position::from_sfen(sfen);
}

/*
{
  "責務": { "saturate": "非負の生の値を 0 以上 1 未満に飽和させる" },
  "処理": ["x / (x + half) を返す"],
  "引数": { "raw": "非負の生の値", "half": "値が half のとき 0.5 になる基準" },
  "戻り値": { "value": "飽和後の値" },
  "副作用": {},
  "エラー": {}
}
*/
double saturate(const double raw, const double half) {
    return raw <= 0.0 ? 0.0 : raw / (raw + half);
}

/*
{
  "責務": { "clamp_unit": "値を [-1,1] に収める" },
  "処理": ["std::clamp で範囲に収める"],
  "引数": { "value": "有限の値" },
  "戻り値": { "clamped": "[-1,1] の値" },
  "副作用": {},
  "エラー": {}
}
*/
double clamp_unit(const double value) {
    return std::clamp(value, -1.0, 1.0);
}

/*
{
  "責務": { "find_king": "指定した側の玉の位置を求める" },
  "処理": ["盤上を走査し、指定した側の玉を探す"],
  "引数": { "position": "対象の局面", "color": "玉の側" },
  "戻り値": { "square": "玉の位置（無ければ nullopt）" },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<shogi::Square> find_king(const shogi::Position& position, const shogi::Color color) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (!piece.empty() && piece.type == shogi::PieceType::King && piece.color == color)
                return square;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "static_moves": "手番側の静的な合法手（相手玉を取る手と、自玉が利きに入る手を除いた擬似合法手）を返す" },
  "処理": [
    "擬似合法手を生成する",
    "移動先が相手の玉の手を除く（Core は玉を取る手を拒否するため）",
    "指した後に自玉が敵の利きに入る手を除く"
  ],
  "引数": { "position": "対象の局面（手番側が指す前提）" },
  "戻り値": { "moves": "静的な合法手の一覧" },
  "副作用": {},
  "エラー": {},
  "補足": ["打ち歩詰めなどの細かい禁則は静的な近似では扱わない（v0）"]
}
*/
std::vector<shogi::Move> static_moves(const shogi::Position& position) {
    const shogi::Color mover = position.side_to_move();
    const shogi::Color enemy = shogi::opposite(mover);
    std::vector<shogi::Move> moves;
    for (const shogi::Move& move : shogi::generate_pseudo_legal_moves(position)) {
        const shogi::Piece target = position.at(move.to);
        if (!target.empty() && target.type == shogi::PieceType::King)
            continue;
        const shogi::Position next = position.after_move(move);
        const std::optional<shogi::Square> king = find_king(next, mover);
        if (king.has_value() && shogi::is_square_attacked(next, *king, enemy))
            continue;
        moves.push_back(move);
    }
    return moves;
}

/*
{
  "責務": { "analyze_escape": "動かした駒の逃走（1手目と、必要なら2手目）を静的に数える" },
  "処理": [
    "手番側の合法手のうち、指定した駒の移動を1手目として調べる",
    "1手目の移動先が敵の利きに入らないものを安全な1手目として数える",
    "two_ply なら、その局面で駒を動かした後の安全な2手目を数える（相手は応手しない近似）",
    "安全な1手目が無ければ深さ0、2手目が無ければ1、あれば2とする"
  ],
  "引数": {
    "position": "対象の局面（手番は問わない）",
    "piece": "逃走を調べる駒の位置",
    "mover": "駒の持ち主（手番側）",
    "two_ply": "2手目まで数えるかどうか"
  },
  "戻り値": { "info": "逃走の集計" },
  "副作用": {},
  "エラー": {},
  "補足": ["two_ply が false のとき depth は安全な1手目の有無（0か1）だけを表す"]
}
*/
EscapeInfo analyze_escape(const shogi::Position& position, const shogi::Square piece, const shogi::Color mover,
                          const bool two_ply) {
    const shogi::Color enemy = shogi::opposite(mover);
    const shogi::Position own_turn = with_side_to_move(position, mover);
    EscapeInfo info;
    for (const shogi::Move& first : static_moves(own_turn)) {
        if (!first.from.has_value() || !(*first.from == piece))
            continue;
        ++info.immediate;
        if (shogi::is_square_attacked(position, first.to, enemy))
            continue;
        ++info.safe_one;
        if (!two_ply)
            continue;
        // 1手目を指した後の局面で、同じ駒の安全な2手目を数える
        const shogi::Position moved = own_turn.after_move(first);
        const shogi::Position moved_turn = with_side_to_move(moved, mover);
        for (const shogi::Move& second : static_moves(moved_turn)) {
            if (!second.from.has_value() || !(*second.from == first.to))
                continue;
            if (!shogi::is_square_attacked(moved, second.to, enemy))
                ++info.branching;
        }
    }
    if (!two_ply)
        info.depth = info.safe_one > 0 ? 1 : 0;
    else if (info.safe_one == 0)
        info.depth = 0;
    else
        info.depth = info.branching > 0 ? 2 : 1;
    return info;
}

} // namespace

/*
{
  "責務": { "build_turn_context": "Core の Position から同一手番の共有文脈（合法手・指す前の接触・脅かされている自駒）を作る（Core 接続の入口）" },
  "処理": [
    "手番側を Position から取る",
    "合法手を生成する",
    "指す前の接触を数える",
    "脅かされている自駒の位置を求める",
    "文脈にまとめて返す"
  ],
  "引数": { "position": "対象の局面（手番は Position の手番）" },
  "戻り値": { "context": "同一手番の共有文脈" },
  "副作用": {},
  "エラー": {},
  "補足": ["履歴付き局面（千日手・#217）はこの入口に未接続。v0 は現局面のみを扱う"]
}
*/
TurnContext build_turn_context(const shogi::Position& position) {
    const shogi::Color mover = position.side_to_move();
    return TurnContext{position, mover, shogi::generate_legal_moves(position), analyze_contact(position, mover),
                       own_threatened_squares(position, mover)};
}

/*
{
  "責務": { "analyze_contact": "手番側の視点で局面の接触（脅威を受ける自駒・脅かす敵駒・相互の組）を数える" },
  "処理": [
    "脅かされている自駒の数を数える",
    "玉以外の各敵駒について、自分の利きに入っているかを調べる",
    "相互の組数を両者の小さい方で近似する"
  ],
  "引数": { "position": "対象の局面（手番は問わない）", "mover": "視点とする側" },
  "戻り値": { "map": "接触の集計" },
  "副作用": {},
  "エラー": {}
}
*/
ContactMap analyze_contact(const shogi::Position& position, const shogi::Color mover) {
    const shogi::Color enemy = shogi::opposite(mover);
    ContactMap map;
    map.own_threatened = static_cast<int>(own_threatened_squares(position, mover).size());
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (piece.empty() || piece.type == shogi::PieceType::King || piece.color == mover)
                continue;
            if (shogi::is_square_attacked(position, square, mover))
                ++map.enemy_threatened;
        }
    }
    map.mutual = std::min(map.own_threatened, map.enemy_threatened);
    return map;
}

/*
{
  "責務": { "own_threatened_squares": "視点側の玉以外の自駒で、敵の利きに入っているものの位置を求める" },
  "処理": ["盤上の各マスを調べ、視点側の玉以外の駒で敵の利きに入るものを集める"],
  "引数": { "position": "対象の局面（手番は問わない）", "mover": "視点とする側" },
  "戻り値": { "squares": "脅かされている自駒の位置の一覧" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<shogi::Square> own_threatened_squares(const shogi::Position& position, const shogi::Color mover) {
    const shogi::Color enemy = shogi::opposite(mover);
    std::vector<shogi::Square> squares;
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (piece.empty() || piece.type == shogi::PieceType::King || piece.color != mover)
                continue;
            if (shogi::is_square_attacked(position, square, enemy))
                squares.push_back(square);
        }
    }
    return squares;
}

/*
{
  "責務": { "analyze_candidate": "文脈と指し手1手から ROM の特徴量を計算する（共有文脈を使う版）" },
  "処理": [
    "移動元の駒が手番側の駒か、移動先が盤内で自駒でないか検査する",
    "指した後の局面と接触を、共有文脈の指す前の接触と比べる",
    "敵の合法応手ごとに、反撃・別地点の反撃・詰めろ・追い詰めを数える",
    "動かした駒の逃走を1手と2手まで数える",
    "捕獲の一方的利益と殴り合い危険を計算する",
    "脅威への応じ方を分類する"
  ],
  "引数": { "context": "同一手番の共有文脈", "move": "評価する合法手（移動元の駒は手番側のもの）" },
  "戻り値": { "features": "ROM の特徴量" },
  "副作用": {},
  "エラー": { "invalid_argument": "移動先が盤外、移動元が空・敵の駒、移動先が自駒の場合" },
  "補足": ["逃走の2手目と詰めろは相手の応手を挟まない静的な近似（v0）"]
}
*/
RomFeatures analyze_candidate(const TurnContext& context, const shogi::Move move) {
    if (!move.to.valid())
        throw std::invalid_argument("rom: move destination is outside the board");
    const shogi::Position& before = context.position;
    const shogi::Color mover = context.mover;
    const shogi::Color enemy = shogi::opposite(mover);
    const bool drop = move.is_drop();
    if (!drop) {
        const shogi::Piece origin = before.at(*move.from);
        if (origin.empty() || origin.color != mover)
            throw std::invalid_argument("rom: move origin must hold a piece of the side to move");
    }
    const shogi::Piece target = before.at(move.to);
    if (!target.empty() && target.color == mover)
        throw std::invalid_argument("rom: move destination holds a piece of the side to move");

    RomFeatures features;
    const bool capture = !target.empty();
    features.captured_value = capture ? piece_value(target.type) : 0;

    const bool threatened_before = !drop && shogi::is_square_attacked(before, *move.from, enemy);
    const shogi::Position after = before.after_move(move);
    const ContactMap after_map = analyze_contact(after, mover);
    const bool threatened_after = shogi::is_square_attacked(after, move.to, enemy);

    features.contact_before = context.contact.contact();
    features.contact_after = after_map.contact();
    features.disengagement = features.contact_before - features.contact_after;
    features.mutual_after = after_map.mutual;

    // 指した後に脅かされている自駒（新たに脅かされたものを別地点の反撃として数える基準）
    const std::vector<shogi::Square> threats_after = own_threatened_squares(after, mover);

    // 敵の応手（敵が手番）ごとに、反撃・別地点の反撃・詰めろ・追い詰めを数える
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    features.enemy_reply_count = static_cast<int>(replies.size());
    int counter_threat = 0;
    bool mate_threat = false;
    for (const shogi::Move& reply : replies) {
        const shogi::Piece victim = after.at(reply.to);
        const bool takes_own = !victim.empty() && victim.color == mover && victim.type != shogi::PieceType::King;
        const shogi::Position after_reply = after.after_move(reply);
        if (takes_own) {
            ++features.retaliation_count;
            features.exposed_value = std::max(features.exposed_value, piece_value(victim.type));
        } else {
            // 捕獲でない応手が新たに脅かす、動かした駒以外の自駒の価値（別地点の反撃）
            for (const shogi::Square square : own_threatened_squares(after_reply, mover)) {
                if (square == move.to ||
                    std::find(threats_after.begin(), threats_after.end(), square) != threats_after.end())
                    continue;
                counter_threat = std::max(counter_threat, piece_value(after_reply.at(square).type));
            }
        }

        // 王手の後に自玉の合法手が1手以下なら詰めろとみなす（静的な近似）
        if (!mate_threat) {
            const std::optional<shogi::Square> king = find_king(after_reply, mover);
            if (king.has_value() && shogi::is_square_attacked(after_reply, *king, enemy) &&
                shogi::generate_legal_moves(after_reply).size() <= 1)
                mate_threat = true;
        }

        // 動かした駒を攻撃し続ける応手を圧力とし、その駒に安全な1手が無ければ追い詰めとして数える
        const bool attacks_moved = reply.to == move.to || shogi::is_square_attacked(after_reply, move.to, enemy);
        if (attacks_moved) {
            ++features.pressure_replies;
            if (analyze_escape(after_reply, move.to, mover, false).safe_one == 0)
                ++features.cornering_replies;
        }
    }
    features.counter_threat_value = counter_threat;
    features.mate_threat = mate_threat;

    // 動かした駒の逃走（1手目と2手目）
    const EscapeInfo escape = analyze_escape(after, move.to, mover, true);
    features.safe_escape_count = escape.safe_one;
    features.escape_depth = escape.depth;
    features.escape_branching = escape.branching;
    features.immediate_escape_count = escape.immediate;

    // 反撃も別地点の反撃も詰めろも無い捕獲だけを SafeHit とする
    features.safe_hit = capture && features.retaliation_count == 0 && counter_threat == 0 && !mate_threat;

    // 一方的利益 = 取った価値 - max(露出価値, 別地点の反撃価値) - 接触の増加 - 詰めろの費用（負なら損）
    const int contact_increase = std::max(0, features.contact_after - features.contact_before);
    const int penalty = std::max(features.exposed_value, counter_threat);
    const int mate_cost = mate_threat ? kMateThreatCost : 0;
    features.one_sided_gain = static_cast<double>(features.captured_value - penalty - contact_increase - mate_cost);

    // 殴り合い危険 = 相互脅威・反撃・別地点の反撃を飽和させた値
    const int slugfest_raw = features.mutual_after + features.retaliation_count + (counter_threat > 0 ? 1 : 0);
    features.slugfest_risk = saturate(static_cast<double>(slugfest_raw), kSlugHalf);

    // 逃走の質 = 1手目の安全な数と、2手目の安全な経路の総数の平均（それぞれ飽和させる）
    features.escape_quality = 0.5 * std::min(1.0, static_cast<double>(escape.safe_one) / kEscapeFull) +
                              0.5 * std::min(1.0, static_cast<double>(escape.branching) / kBranchFull);

    // 行き止まり危険: 脅かされた駒に安全な1手が無い（1.0）か、1手だけで2手目が無い（0.5）
    if (!threatened_after)
        features.dead_end_risk = 0.0;
    else if (escape.safe_one == 0)
        features.dead_end_risk = 1.0;
    else
        features.dead_end_risk = escape.depth == 1 ? 0.5 : 0.0;

    // 追撃費用 = 敵が追撃に払える応手の割合を引いた値（圧力と追い詰めの応手を、2つまで数えて平均する）
    if (features.enemy_reply_count == 0) {
        features.pursuit_cost = 0.0;
    } else {
        const double pressed = static_cast<double>(features.pressure_replies + features.cornering_replies);
        features.pursuit_cost = clamp_unit(1.0 - pressed / (2.0 * static_cast<double>(features.enemy_reply_count)));
        features.pursuit_cost = std::max(0.0, features.pursuit_cost);
    }

    // 脅威への応じ方を最初に当てはまったものに決める
    if (features.safe_hit)
        features.mode = ThreatMode::SafeHit;
    else if (features.disengagement >= 2)
        features.mode = ThreatMode::BreakContact;
    else if (capture)
        features.mode = ThreatMode::Shed;
    else if (threatened_before && !threatened_after)
        features.mode = ThreatMode::Evade;
    else if (threatened_before && threatened_after && escape.safe_one > 0)
        features.mode = ThreatMode::Slip;
    else
        features.mode = ThreatMode::None;
    return features;
}

/*
{
  "責務": { "analyze_candidate": "局面と指し手1手から ROM の特徴量を計算する（局面だけを受け取る版）" },
  "処理": ["build_turn_context で文脈を作り、共有文脈の版に委譲する"],
  "引数": { "before": "指す前の局面（手番側が指す）", "move": "評価する合法手" },
  "戻り値": { "features": "ROM の特徴量" },
  "副作用": {},
  "エラー": { "invalid_argument": "analyze_candidate(TurnContext, Move) と同じ" }
}
*/
RomFeatures analyze_candidate(const shogi::Position& before, const shogi::Move move) {
    return analyze_candidate(build_turn_context(before), move);
}

/*
{
  "責務": {
    "escape_routes": "指定した駒の1手の逃走経路を列挙する"
  },
  "処理": [
    "手番を駒の持ち主にした局面の静的な合法手を求める",
    "指定した駒の移動を経路にし、移動先が敵の利きに入るかで安全を決める"
  ],
  "引数": {
    "position": "対象の局面（手番は問わない）",
    "piece": "駒の位置",
    "mover": "駒の持ち主"
  },
  "戻り値": {
    "routes": "逃走経路の一覧"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<EscapeRoute> escape_routes(const shogi::Position& position, const shogi::Square piece,
                                       const shogi::Color mover) {
    const shogi::Color enemy = shogi::opposite(mover);
    std::vector<EscapeRoute> routes;
    for (const shogi::Move& move : static_moves(with_side_to_move(position, mover))) {
        if (move.from.has_value() && *move.from == piece)
            routes.push_back(EscapeRoute{piece, move.to, !shogi::is_square_attacked(position, move.to, enemy)});
    }
    return routes;
}

/*
{
  "責務": { "rom_score": "特徴量と重みから ROM スコアを [-1,1] で計算する（v0 の RomScore 式）" },
  "処理": [
    "重みが負または非有限なら拒否する",
    "接触の減少と一方的利益を正規化して [-1,1] に収める",
    "重み付き和を取り、殴り合い危険と行き止まり危険を減点する",
    "結果を [-1,1] に収める"
  ],
  "引数": { "features": "候補の特徴量", "weights": "スコア式の重み" },
  "戻り値": { "score": "ROM スコア（[-1,1]）" },
  "副作用": {},
  "エラー": { "invalid_argument": "重みが負または非有限" }
}
*/
double rom_score(const RomFeatures& features, const RomWeights& weights) {
    const double parts[] = {weights.disengagement, weights.escape,   weights.pursuit,
                            weights.one_sided,     weights.slugfest, weights.dead_end};
    for (const double part : parts) {
        if (!std::isfinite(part) || part < 0.0)
            throw std::invalid_argument("rom: weights must be finite and non-negative");
    }
    const double disengagement = clamp_unit(features.disengagement / kContactFull);
    const double one_sided = clamp_unit(features.one_sided_gain / kGainFull);
    const double score = weights.disengagement * disengagement + weights.escape * features.escape_quality +
                         weights.pursuit * features.pursuit_cost + weights.one_sided * one_sided -
                         weights.slugfest * features.slugfest_risk - weights.dead_end * features.dead_end_risk;
    return clamp_unit(score);
}

/*
{
  "責務": { "threat_mode_name": "脅威への応じ方を telemetry 用の英字の名前にする" },
  "処理": ["列挙値ごとの名前を返す"],
  "引数": { "mode": "名前にする脅威への応じ方" },
  "戻り値": { "name": "英小文字の名前" },
  "副作用": {},
  "エラー": {}
}
*/
std::string threat_mode_name(const ThreatMode mode) {
    switch (mode) {
    case ThreatMode::None:
        return "none";
    case ThreatMode::Evade:
        return "evade";
    case ThreatMode::Slip:
        return "slip";
    case ThreatMode::Shed:
        return "shed";
    case ThreatMode::SafeHit:
        return "safe_hit";
    case ThreatMode::BreakContact:
        return "break_contact";
    }
    return "none";
}

} // namespace kadoka::rom
