#include "kadoka/rom/rom_pure_reference.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::rom {
namespace {

/*
{
  "責務": {
    "pure_piece_value": "参照実装の駒の価値（統合版の表を使わず独立に持つ）"
  },
  "処理": [
    "駒種ごとの概算の整数を返す"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "value": "価値（玉は0）"
  },
  "副作用": {},
  "エラー": {}
}
*/
int pure_piece_value(const shogi::PieceType type) {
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
  "責務": {
    "pure_contact": "指定した側の視点で、利きに入っている自駒と敵駒の数を数える"
  },
  "処理": [
    "玉以外の駒を走査し、相手の利きに入るものを持ち主ごとに数える"
  ],
  "引数": {
    "position": "局面",
    "mover": "視点の側"
  },
  "戻り値": {
    "counts": "first が自駒、second が敵駒"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::pair<int, int> pure_contact(const shogi::Position& position, const shogi::Color mover) {
    std::pair<int, int> counts{0, 0};
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (piece.empty() || piece.type == shogi::PieceType::King ||
                !shogi::is_square_attacked(position, square, shogi::opposite(piece.color)))
                continue;
            ++(piece.color == mover ? counts.first : counts.second);
        }
    }
    return counts;
}

/*
{
  "責務": {
    "pure_safe_moves": "動かした駒の安全な次の移動数を数える（相手は応手しない静的な近似）"
  },
  "処理": [
    "手番を mover に戻した局面の擬似合法手のうち、対象の駒の移動を調べる",
    "相手の玉を取る手、自玉が利きに入る手、移動先が利きに入る手を除く"
  ],
  "引数": {
    "position": "指した後の局面",
    "piece": "動かした駒の位置",
    "mover": "駒の持ち主"
  },
  "戻り値": {
    "count": "安全な移動数"
  },
  "副作用": {},
  "エラー": {}
}
*/
int pure_safe_moves(const shogi::Position& position, const shogi::Square piece, const shogi::Color mover) {
    std::string sfen = position.to_sfen();
    sfen[sfen.find(' ') + 1] = mover == shogi::Color::Black ? 'b' : 'w';
    const shogi::Position turn = shogi::Position::from_sfen(sfen);
    const shogi::Color enemy = shogi::opposite(mover);
    int count = 0;
    for (const shogi::Move& move : shogi::generate_pseudo_legal_moves(turn)) {
        if (!move.from.has_value() || !(*move.from == piece))
            continue;
        const shogi::Piece target = turn.at(move.to);
        if (!target.empty() && target.type == shogi::PieceType::King)
            continue;
        const shogi::Position next = turn.after_move(move);
        bool king_attacked = false;
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            for (std::uint8_t file = 1; file <= 9; ++file) {
                const shogi::Square square{file, rank};
                const shogi::Piece found = next.at(square);
                if (!found.empty() && found.type == shogi::PieceType::King && found.color == mover)
                    king_attacked = shogi::is_square_attacked(next, square, enemy);
            }
        }
        if (!king_attacked && !shogi::is_square_attacked(position, move.to, enemy))
            ++count;
    }
    return count;
}

} // namespace

/*
{
  "責務": {
    "pure_rom_manifest": "参照実装の manifest を返す"
  },
  "処理": [
    "識別子ごとの固定の manifest を返す"
  ],
  "引数": {
    "id": "識別子"
  },
  "戻り値": {
    "manifest": "静的な manifest"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  }
}
*/
const PureRomManifest& pure_rom_manifest(const PureRomId id) {
    static constexpr std::string_view kForbidden = "rom_features,rom_objective,rom_selector,rom_engine";
    static const PureRomManifest manifests[] = {
        {"pure_contact_avoidance_v1", 1, "core", kForbidden},  {"pure_disengagement_gain_v1", 1, "core", kForbidden},
        {"pure_escape_network_v1", 1, "core", kForbidden},     {"pure_pursuit_cost_v1", 1, "core", kForbidden},
        {"pure_slugfest_avoidance_v1", 1, "core", kForbidden}, {"pure_safe_hit_v1", 1, "core", kForbidden},
    };
    const auto index = static_cast<std::size_t>(id);
    if (index >= std::size(manifests))
        throw std::invalid_argument("rom pure: unknown id");
    return manifests[index];
}

/*
{
  "責務": {
    "pure_rom_value": "合法手1手について、指定した技法だけの値を計算する"
  },
  "処理": [
    "指した後の局面を作る",
    "技法1つの値を返す"
  ],
  "引数": {
    "id": "技法",
    "position": "指す前の局面",
    "move": "合法手"
  },
  "戻り値": {
    "value": "技法の値"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  }
}
*/
double pure_rom_value(const PureRomId id, const shogi::Position& position, const shogi::Move move) {
    const shogi::Color mover = position.side_to_move();
    const shogi::Position after = position.after_move(move);
    switch (id) {
    case PureRomId::ContactAvoidance: {
        const auto [own, enemy] = pure_contact(after, mover);
        return -static_cast<double>(own + enemy);
    }
    case PureRomId::DisengagementGain: {
        const auto before = pure_contact(position, mover);
        const auto now = pure_contact(after, mover);
        return static_cast<double>(before.first + before.second - now.first - now.second);
    }
    case PureRomId::EscapeNetwork:
        return static_cast<double>(pure_safe_moves(after, move.to, mover));
    case PureRomId::PursuitCost: {
        const auto replies = shogi::generate_legal_moves(after);
        if (replies.empty())
            return 0.0;
        const auto chasing = std::count_if(replies.begin(), replies.end(), [&](const shogi::Move& reply) {
            return reply.to == move.to ||
                   shogi::is_square_attacked(after.after_move(reply), move.to, shogi::opposite(mover));
        });
        return 1.0 - static_cast<double>(chasing) / static_cast<double>(replies.size());
    }
    case PureRomId::SlugfestAvoidance: {
        int captures = 0;
        for (const shogi::Move& reply : shogi::generate_legal_moves(after)) {
            const shogi::Piece victim = after.at(reply.to);
            if (!victim.empty() && victim.color == mover)
                ++captures;
        }
        const auto [own, enemy] = pure_contact(after, mover);
        return -static_cast<double>(captures + std::min(own, enemy));
    }
    case PureRomId::SafeHit: {
        const shogi::Piece target = position.at(move.to);
        if (target.empty())
            return 0.0;
        for (const shogi::Move& reply : shogi::generate_legal_moves(after)) {
            const shogi::Piece victim = after.at(reply.to);
            if (!victim.empty() && victim.color == mover)
                return 0.0;
        }
        return static_cast<double>(pure_piece_value(target.type));
    }
    }
    throw std::invalid_argument("rom pure: unknown id");
}

/*
{
  "責務": {
    "select_pure_rom_move": "指定した技法の値が最大の合法手を選ぶ"
  },
  "処理": [
    "合法手を順に評価し、値が真に大きいときだけ更新する"
  ],
  "引数": {
    "id": "技法",
    "position": "局面"
  },
  "戻り値": {
    "choice": "選んだ手（無ければ nullopt）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  }
}
*/
std::optional<PureRomChoice> select_pure_rom_move(const PureRomId id, const shogi::Position& position) {
    static_cast<void>(pure_rom_manifest(id));
    std::optional<PureRomChoice> best;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        const double value = pure_rom_value(id, position, move);
        if (!best.has_value() || value > best->value)
            best = PureRomChoice{move, value};
    }
    return best;
}

/*
{
  "責務": {
    "pure_rom_selector_index": "Progress Floor の内で ROM スコア最大の添字を単独で計算する"
  },
  "処理": [
    "入力を検査する",
    "基準評価の最大 - epsilon_cp 以上の候補からスコア最大を選ぶ"
  ],
  "引数": {
    "base_cp": "基準評価",
    "rom_scores": "ROM スコア",
    "epsilon_cp": "許容差"
  },
  "戻り値": {
    "index": "添字（空なら nullopt）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "件数の不一致、負の epsilon_cp、非有限のスコア"
  }
}
*/
std::optional<std::size_t> pure_rom_selector_index(const std::span<const int> base_cp,
                                                   const std::span<const double> rom_scores, const int epsilon_cp) {
    if (base_cp.size() != rom_scores.size() || epsilon_cp < 0 ||
        !std::all_of(rom_scores.begin(), rom_scores.end(), [](const double score) { return std::isfinite(score); }))
        throw std::invalid_argument("rom pure: invalid selector input");
    if (base_cp.empty())
        return std::nullopt;
    const long long floor = static_cast<long long>(*std::max_element(base_cp.begin(), base_cp.end())) - epsilon_cp;
    std::optional<std::size_t> best;
    for (std::size_t index = 0; index < base_cp.size(); ++index) {
        if (base_cp[index] >= floor && (!best.has_value() || rom_scores[index] > rom_scores[*best]))
            best = index;
    }
    return best;
}

} // namespace kadoka::rom
