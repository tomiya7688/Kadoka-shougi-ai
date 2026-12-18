#include "kadoka/obake_maru/maru_candidate_generator.hpp"

#include "kadoka/attack.hpp"

#include <array>
#include <utility>

namespace kadoka::shogi::obake_maru {
namespace {

// 持ち駒として打てる種類（玉と成り駒は持ち駒にならない）
constexpr std::array<PieceType, 7> kHandTypes{
    PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
    PieceType::Gold, PieceType::Bishop, PieceType::Rook,
};

/*
{
  "責務": { "Offset": "1 手で動ける方向を、前を正とした相対座標で表す" },
  "フィールド": {
    "file": "筋の差分（右が正）",
    "forward": "段の差分。正なら敵陣の方向（先手は 1 段目、後手は 9 段目の向き）"
  },
  "補足": ["実際の盤上の段は、手番の色で符号を変えて使う"]
}
*/
struct Offset {
    int file;
    int forward;
};

/*
{
  "責務": { "step_offsets": "駒の 1 手の動き（歩数 1 の動き）の知識を返す" },
  "処理": ["駒の種類ごとに、知っている 1 歩の方向を並べる"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "offsets": "1 歩で動ける方向の列。知らない駒は空" },
  "補足": ["桂馬は飛び越える 2 段の跳びとして扱う"]
}
*/
std::vector<Offset> step_offsets(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return {{0, 1}};
    case PieceType::Knight:
        return {{-1, 2}, {1, 2}};
    case PieceType::Silver:
        return {{0, 1}, {-1, 1}, {1, 1}, {-1, -1}, {1, -1}};
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return {{0, 1}, {-1, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, -1}};
    case PieceType::King:
        return {{0, 1}, {-1, 1}, {1, 1}, {-1, 0}, {1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    case PieceType::Horse:
        return {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
    case PieceType::Dragon:
        return {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    default:
        return {};
    }
}

/*
{
  "責務": { "slide_offsets": "駒の滑る方向の知識を返す" },
  "処理": ["駒の種類ごとに、滑って進める方向を並べる"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "offsets": "滑れる方向の列。滑れない駒は空" }
}
*/
std::vector<Offset> slide_offsets(PieceType type) {
    switch (type) {
    case PieceType::Lance:
        return {{0, 1}};
    case PieceType::Bishop:
    case PieceType::Horse:
        return {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    case PieceType::Rook:
    case PieceType::Dragon:
        return {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
    default:
        return {};
    }
}

/*
{
  "責務": { "is_promotable": "成れる種類かを判定する" },
  "引数": { "type": "判定する駒の種類" },
  "戻り値": { "promotable": "歩・香・桂・銀・角・飛なら真" }
}
*/
bool is_promotable(PieceType type) {
    return type == PieceType::Pawn || type == PieceType::Lance || type == PieceType::Knight ||
           type == PieceType::Silver || type == PieceType::Bishop || type == PieceType::Rook;
}

/*
{
  "責務": { "is_promoted": "既に成った駒かを判定する" },
  "引数": { "type": "判定する駒の種類" },
  "戻り値": { "promoted": "成り駒・馬・龍なら真" }
}
*/
bool is_promoted(PieceType type) {
    return type == PieceType::ProPawn || type == PieceType::ProLance || type == PieceType::ProKnight ||
           type == PieceType::ProSilver || type == PieceType::Horse || type == PieceType::Dragon;
}

/*
{
  "責務": { "in_promotion_zone": "指定の段が、その色の敵陣かを判定する" },
  "処理": ["先手は 1〜3 段目、後手は 7〜9 段目を敵陣とする"],
  "引数": {
    "color": "駒の色",
    "rank": "判定する段（1〜9）"
  },
  "戻り値": { "zone": "敵陣なら真" }
}
*/
bool in_promotion_zone(Color color, std::uint8_t rank) {
    return color == Color::Black ? rank <= 3 : rank >= 7;
}

/*
{
  "責務": { "forward_rank": "前方向の差分を、盤上の段の差分へ変換する" },
  "処理": ["先手は段が減る向きが前、後手は増える向きが前"],
  "引数": {
    "color": "駒の色",
    "forward": "前を正とした差分"
  },
  "戻り値": { "delta": "盤上の段の差分" }
}
*/
int forward_rank(Color color, int forward) {
    return color == Color::Black ? -forward : forward;
}

/*
{
  "責務": { "on_board": "筋と段が盤内かを判定する" },
  "引数": {
    "file": "筋",
    "rank": "段"
  },
  "戻り値": { "inside": "1〜9 の範囲なら真" }
}
*/
bool on_board(int file, int rank) {
    return file >= 1 && file <= 9 && rank >= 1 && rank <= 9;
}

/*
{
  "責務": { "is_restricted_drop": "持ち駒を打つ場所が、行き所のない段などの制限に当たるかを判定する" },
  "処理": [
    "歩と香は、その色の最奥段に打てない",
    "桂は、その色の最奥 2 段に打てない"
  ],
  "引数": {
    "type": "打つ駒の種類",
    "color": "打つ側の色",
    "rank": "打つ段"
  },
  "戻り値": { "restricted": "制限に当たれば真" }
}
*/
bool is_restricted_drop(PieceType type, Color color, std::uint8_t rank) {
    const std::uint8_t last = color == Color::Black ? 1 : 9;
    const std::uint8_t last_two = color == Color::Black ? 2 : 8;
    if (type == PieceType::Pawn || type == PieceType::Lance) {
        return rank == last;
    }
    if (type == PieceType::Knight) {
        return color == Color::Black ? rank <= last_two : rank >= last_two;
    }
    return false;
}

/*
{
  "責務": { "has_own_pawn_on_file": "指定の筋に、手番側の成っていない歩があるかを判定する（二歩の判定）" },
  "処理": ["筋の 9 段を調べ、手番側の歩があれば真を返す"],
  "引数": {
    "position": "観測した局面",
    "side": "手番側の色",
    "file": "判定する筋（1〜9）"
  },
  "戻り値": { "found": "同じ筋に自分の歩があれば真" }
}
*/
bool has_own_pawn_on_file(const Position& position, Color side, std::uint8_t file) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        const Piece piece = position.at(Square{file, rank});
        if (piece.type == PieceType::Pawn && piece.color == side) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "make_candidates": "移動の候補を作り、列へ追加する" },
  "処理": ["移動先と成りの組を作る", "成れる駒が敵陣に関わるとき、成りも候補に加える"],
  "引数": {
    "out": "追加先の候補列",
    "from": "動かす元のマス",
    "to": "移動先のマス",
    "type": "動かす駒の種類（成る前）",
    "color": "動かす駒の色"
  },
  "副作用": { "out": "候補を 1 件以上追加する" }
}
*/
void make_candidates(std::vector<MaruCandidate>& out, Square from, Square to, PieceType type, Color color) {
    out.push_back(MaruCandidate{Move{from, to, PieceType::None, false}, type, false});
    // 成れる駒で元か先が敵陣なら、成りの候補も作る
    if (is_promotable(type) && (in_promotion_zone(color, from.rank) || in_promotion_zone(color, to.rank))) {
        out.push_back(MaruCandidate{Move{from, to, PieceType::None, true}, type, false});
    }
}

/*
{
  "責務": { "resolves_check": "手番側の玉が、その手の後に王手を受けないかを判定する（王手を受けている時の候補の保証）" },
  "処理": ["手を指した後の局面で、手番側の玉が敵の利きに入らないかを調べる"],
  "引数": {
    "position": "観測した局面",
    "move": "試す手",
    "side": "手番側の色"
  },
  "戻り値": { "resolves": "その手で王手が解けるなら真" },
  "補足": ["擬似合法の判定（玉が取られない）であり、合法性は Core が判定する（#203）"]
}
*/
bool resolves_check(const Position& position, const Move& move, Color side) {
    return !is_in_check(position.after_move(move), side);
}

} // namespace

/*
{
  "責務": { "MaruCandidateGenerator::generate": "局面から候補手の列を作り、seed 由来の順序で返す" },
  "処理": [
    "盤を走査して手番側の駒を見つける",
    "歩幅 1 の動きで移動先を作る",
    "滑る駒は、設定に応じて途中の駒を無視して進む",
    "持ち駒を打つ候補を作る",
    "王手を受けている時は、見落としを使わず、王手を解く候補だけを残す（#216）",
    "候補列を Fisher-Yates で混ぜる"
  ],
  "引数": {
    "position": "観測した局面",
    "config": "移動知識の範囲を決める設定",
    "rng": "候補順序に使う乱数"
  },
  "戻り値": { "candidates": "混ぜた後の候補列" },
  "副作用": { "rng": "候補数に応じて乱数を引く" },
  "補足": ["Core の generate_legal_moves は呼ばない"]
}
*/
std::vector<MaruCandidate> MaruCandidateGenerator::generate(const Position& position, const MaruConfig& config,
                                                            MaruRandom& rng) const {
    std::vector<MaruCandidate> out;
    const Color side = position.side_to_move();
    // 王手を受けている時は、玉に届く利きが見えているので、敵駒で止まる滑りと二歩の見落としを使わない（#216）
    const bool in_check = is_in_check(position, side);

    // 盤上の自駒からの移動
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Square from{file, rank};
            const Piece piece = position.at(from);
            if (piece.empty() || piece.color != side) {
                continue;
            }
            // 歩幅 1 の動き
            for (const Offset& step : step_offsets(piece.type)) {
                const int to_file = file + step.file;
                const int to_rank = rank + forward_rank(side, step.forward);
                if (!on_board(to_file, to_rank)) {
                    continue;
                }
                const Square to{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
                const Piece target = position.at(to);
                // 自駒の上へ動く候補は作らない（知っている制約）
                if (!target.empty() && target.color == side) {
                    continue;
                }
                make_candidates(out, from, to, piece.type, side);
            }
            // 滑る動き。途中の駒を無視する設定なら、先まで候補を作る
            for (const Offset& slide : slide_offsets(piece.type)) {
                for (int step = 1;; ++step) {
                    const int to_file = file + slide.file * step;
                    const int to_rank = rank + forward_rank(side, slide.forward) * step;
                    if (!on_board(to_file, to_rank)) {
                        break;
                    }
                    const Square to{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
                    const Piece target = position.at(to);
                    if (!target.empty()) {
                        // 自駒は越えられないと知っている（駒の利きの基本）ので、ここで止まる
                        if (target.color == side) {
                            break;
                        }
                        // 敵駒は取る候補として作る
                        make_candidates(out, from, to, piece.type, side);
                        // 敵駒で止まることを見落とすか（seed 由来、千分率）。見落とすと先の違法な候補が出る
                        const bool overlooks = !in_check && config.sliding_ignores_blockers &&
                                               rng.next_below(1000) < config.enemy_blocker_miss_permille;
                        if (!overlooks) {
                            break;
                        }
                        continue;
                    }
                    make_candidates(out, from, to, piece.type, side);
                }
            }
        }
    }

    // 二歩を知っているかを筋ごとに決める（自分の歩がある筋だけ、seed 由来で見落とす）
    std::array<bool, 9> nifu_known{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        const bool has_pawn = has_own_pawn_on_file(position, side, file);
        const bool missed = !in_check && config.drops_ignore_restrictions && has_pawn &&
                            rng.next_below(1000) < config.nifu_miss_permille;
        nifu_known[file - 1] = has_pawn && !missed;
    }

    // 持ち駒を打つ候補
    for (const PieceType type : kHandTypes) {
        if (position.hand_count(side, type) == 0) {
            continue;
        }
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            for (std::uint8_t file = 1; file <= 9; ++file) {
                const Square to{file, rank};
                if (!position.at(to).empty()) {
                    continue;
                }
                // 行き所のない駒（歩・香の最奥段、桂の最奥 2 段）は、基本の知識として避ける
                if (is_restricted_drop(type, side, rank)) {
                    continue;
                }
                // 二歩は、見落とす筋（seed 由来）では避けない（設計上の不完全な理解）
                if (type == PieceType::Pawn && nifu_known[file - 1]) {
                    continue;
                }
                out.push_back(MaruCandidate{Move{std::nullopt, to, type, false}, type, true});
            }
        }
    }

    // 王手を受けている時は、王手を解く候補だけを残す（候補生成の段階での保証。#216）
    // 解けない候補は作られても除くため、王手中の違法提案は見落としに由来しない
    if (in_check) {
        std::vector<MaruCandidate> resolving;
        for (const MaruCandidate& candidate : out) {
            if (resolves_check(position, candidate.move, side)) {
                resolving.push_back(candidate);
            }
        }
        out = std::move(resolving);
    }

    // 候補の順序を seed 由来で混ぜる（予算不足時に評価される候補を seed で変えるため）
    for (std::size_t i = out.size(); i > 1; --i) {
        const std::size_t j = rng.next_below(static_cast<std::uint32_t>(i));
        std::swap(out[i - 1], out[j]);
    }
    return out;
}

} // namespace kadoka::shogi::obake_maru
