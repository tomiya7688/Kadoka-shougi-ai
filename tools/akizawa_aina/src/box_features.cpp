#include "kadoka/akizawa/box_features.hpp"

#include "kadoka/akizawa/box_analysis.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <vector>

namespace kadoka::akizawa {

namespace {

// 以下の重みと上限はすべて仮の値。対局試験で調整する（#340）
constexpr int kDefenderWeight = 40; // 仮 #340 守備駒1枚あたりの局所安全性（上限は kDefenderCap）
constexpr int kDefenderCap = 2;     // 仮 #340 守備駒として数える上限
constexpr int kZoneBonus = 60;      // 仮 #340 玉が箱の位置にある時の加点
constexpr int kPressureWeight = 15; // 仮 #340 玉の周囲の相手の利き1升あたりの減点
constexpr int kEscapeTarget = 3;    // 仮 #340 玉が動けることの目標の手数
constexpr int kEscapeRestrictionWeight = 30; // 仮 #340 目標に足りない合法手1手あたりの減点
constexpr int kNoExitPenalty = 200; // 仮 #340 玉が動けず圧力もある時の減点（逃げ道封鎖の危険）
constexpr int kVolumeWeight = 5;    // 仮 #340 2手以内の安全な逃走升1つあたりの加点
constexpr int kVolumeCap = 12;      // 仮 #340 逃走升として数える上限
constexpr int kImmobilityWeight = 15; // 仮 #340 合法手が無い守備駒1枚あたりの減点
constexpr int kInitiativeWeight = 10; // 仮 #340 自陣の奥2段より前の攻撃駒1枚あたりの加点
constexpr int kInitiativeCap = 3;     // 仮 #340 攻撃資源として数える上限
constexpr int kLockWeight = 5;        // 仮 #340 DefenderLockCost 1あたりの減点
constexpr int kBoxCap = 300; // 仮 #340 箱の評価の絶対値の上限（駒得を箱が上回らないための制限）
constexpr int kPressuredThreshold = 2; // 仮 #340 Pressured と判定する相手の利きの升数
constexpr int kSealedThreshold = 1;    // 仮 #340 Sealed と判定する合法手の玉の手数の上限

// {
//   責務: [square_index: 升を0..80の配列添字にする],
//   引数: [square: 盤内の升],
//   戻り値: [配列添字（段1の1筋が0）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t square_index(shogi::Square square) {
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

// {
//   責務: [make_square: 筋と段から升を作る],
//   引数: [file: 筋（1..9）] [rank: 段（1..9）],
//   戻り値: [升],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Square make_square(int file, int rank) {
    return shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// {
//   責務: [on_board: 筋と段が盤内か調べる],
//   引数: [file: 筋] [rank: 段],
//   戻り値: [盤内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool on_board(int file, int rank) {
    return file >= 1 && file <= 9 && rank >= 1 && rank <= 9;
}

// {
//   責務: [in_box_zone: 玉が箱入り娘の位置にあるかを調べる（先手は6八・7八・6九・7九、後手は点対称）],
//   処理: [1: 手番側の段が自陣の奥2段か調べる] [2: 筋が箱の筋（先手は6・7、後手は4・3）か調べる],
//   引数: [color: 玉の色] [square: 玉の升],
//   戻り値: [箱の位置ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool in_box_zone(shogi::Color color, shogi::Square square) {
    if (color == shogi::Color::Black) {
        return square.rank >= 8 && (square.file == 6 || square.file == 7);
    }
    return square.rank <= 2 && (square.file == 4 || square.file == 3);
}

// {
//   責務: [in_own_back_two: 升が色の自陣の奥2段にあるかを調べる],
//   引数: [color: 色] [square: 升],
//   戻り値: [奥2段ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool in_own_back_two(shogi::Color color, shogi::Square square) {
    return color == shogi::Color::Black ? square.rank >= 8 : square.rank <= 2;
}

// {
//   責務: [is_defender_piece: 玉の守備に使う金・銀かを調べる],
//   引数: [type: 駒の種類],
//   戻り値: [金または銀ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_defender_piece(shogi::PieceType type) {
    return type == shogi::PieceType::Gold || type == shogi::PieceType::Silver;
}

// {
//   責務: [is_attacker_piece: 攻撃資源になる飛・角・銀・竜・馬かを調べる],
//   引数: [type: 駒の種類],
//   戻り値: [攻撃資源ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_attacker_piece(shogi::PieceType type) {
    return type == shogi::PieceType::Rook || type == shogi::PieceType::Bishop || type == shogi::PieceType::Silver ||
           type == shogi::PieceType::Horse || type == shogi::PieceType::Dragon;
}

// {
//   責務: [find_king: 指定した色の玉の升を探す],
//   処理: [1: 9x9の升を走査して玉を探す],
//   引数: [position: 局面] [color: 探す玉の色],
//   戻り値: [玉の升。盤上に無ければ空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<shogi::Square> find_king(const shogi::Position& position, shogi::Color color) {
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (piece.type == shogi::PieceType::King && piece.color == color) {
                return square;
            }
        }
    }
    return std::nullopt;
}

// {
//   責務: [count_escape_volume: 玉から2手以内に届き、相手の利きが無い升の数を数える（k-step escape volume の近似）],
//   処理: [1: 玉の8近傍のうち盤内で自駒が無く相手の利きが無い升を1手目とする] [2: 1手目の升の近傍から同じ条件の升を2手目として足す] [3: 重複は数えない],
//   引数: [position: 局面] [king: 玉の升] [own: 玉の色],
//   戻り値: [安全な逃走升の数（1手目と2手目の合計）],
//   副作用: [なし],
//   エラー: [なし]
// }
int count_escape_volume(const shogi::Position& position, shogi::Square king, shogi::Color own) {
    const shogi::Color enemy = shogi::opposite(own);
    std::array<bool, 81> visited{};
    visited[square_index(king)] = true;

    const auto is_safe = [&](int file, int rank) {
        if (!on_board(file, rank)) {
            return false;
        }
        const shogi::Square square = make_square(file, rank);
        const shogi::Piece& piece = position.at(square);
        if (!piece.empty() && piece.color == own) {
            return false;
        }
        return !shogi::is_square_attacked(position, square, enemy);
    };

    std::vector<shogi::Square> first;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = king.file + df;
            const int rank = king.rank + dr;
            if (is_safe(file, rank)) {
                const shogi::Square square = make_square(file, rank);
                visited[square_index(square)] = true;
                first.push_back(square);
            }
        }
    }

    int count = static_cast<int>(first.size());
    for (const shogi::Square origin : first) {
        for (int df = -1; df <= 1; ++df) {
            for (int dr = -1; dr <= 1; ++dr) {
                if (df == 0 && dr == 0) {
                    continue;
                }
                const int file = origin.file + df;
                const int rank = origin.rank + dr;
                if (!is_safe(file, rank)) {
                    continue;
                }
                const std::size_t index = square_index(make_square(file, rank));
                if (!visited[index]) {
                    visited[index] = true;
                    ++count;
                }
            }
        }
    }
    return count;
}

} // namespace

// {
//   責務: [box_state_name: BoxStateを表示用の英語の名前にする],
//   引数: [state: 変換する状態],
//   戻り値: [状態名。既知の値以外は "unknown"],
//   副作用: [なし],
//   エラー: [なし]
// }
const char* box_state_name(BoxState state) noexcept {
    switch (state) {
    case BoxState::OpenRoom:
        return "open_room";
    case BoxState::Packing:
        return "packing";
    case BoxState::Boxed:
        return "boxed";
    case BoxState::Sealed:
        return "sealed";
    case BoxState::Pressured:
        return "pressured";
    case BoxState::NoExit:
        return "no_exit";
    case BoxState::Outside:
        return "outside";
    }
    return "unknown";
}

// {
//   責務: [extract_box_features: 手番側の箱・逃走・攻撃資源の特徴量を局面から抽出する],
//   処理: [1: 手番側の玉を探す] [2: 箱の位置・守備駒・利きを数える] [3: 合法手から玉と守備駒の動ける手を数える] [4: 状態を決める],
//   引数: [position: 局面（変更しない）] [legal_moves: 手番側の合法手（Coreが生成したもの）],
//   戻り値: [BoxFeatures: 手番側の視点の特徴量],
//   副作用: [なし],
//   エラー: [なし（玉が無い局面は king_found を false にして返す）]
// }
BoxFeatures extract_box_features(const shogi::Position& position, const std::vector<shogi::Move>& legal_moves) {
    BoxFeatures features;
    const shogi::Color own = position.side_to_move();
    const shogi::Color enemy = shogi::opposite(own);
    const auto king_square = find_king(position, own);
    if (!king_square) {
        return features;
    }
    features.king_found = true;
    const shogi::Square king = *king_square;
    features.king_in_zone = in_box_zone(own, king);

    // 玉の8近傍: 守備駒・相手の利き
    std::vector<shogi::Square> defender_squares;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = king.file + df;
            const int rank = king.rank + dr;
            if (!on_board(file, rank)) {
                continue;
            }
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (!piece.empty() && piece.color == own && is_defender_piece(piece.type)) {
                defender_squares.push_back(square);
            }
            if (shogi::is_square_attacked(position, square, enemy)) {
                ++features.pressure;
            }
        }
    }
    features.defenders = static_cast<int>(defender_squares.size());

    // 玉から2升以内の相手駒と、自陣の奥2段より前の攻撃資源
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (piece.empty()) {
                continue;
            }
            if (piece.color == enemy && std::abs(file - king.file) <= 2 && std::abs(rank - king.rank) <= 2) {
                ++features.enemy_near;
            }
            if (piece.color == own && is_attacker_piece(piece.type) && !in_own_back_two(own, square)) {
                ++features.active_attackers;
            }
        }
    }

    // Coreの合法手から、玉と守備駒が動ける手を数える
    for (const shogi::Move& move : legal_moves) {
        if (move.from && *move.from == king) {
            ++features.king_legal_moves;
        }
    }
    for (const shogi::Square square : defender_squares) {
        bool movable = false;
        for (const shogi::Move& move : legal_moves) {
            if (move.from && *move.from == square) {
                movable = true;
                break;
            }
        }
        if (!movable) {
            ++features.immobile_defenders;
        }
    }

    features.escape_volume = count_escape_volume(position, king, own);

    // 状態の決定（上から順に判定する）
    if (!features.king_in_zone) {
        features.state = in_own_back_two(own, king) ? BoxState::OpenRoom : BoxState::Outside;
    } else if (features.defenders < 2) {
        features.state = BoxState::Packing;
    } else if (features.king_legal_moves == 0) {
        features.state = BoxState::NoExit;
    } else if (features.pressure >= kPressuredThreshold) {
        features.state = BoxState::Pressured;
    } else if (features.king_legal_moves <= kSealedThreshold) {
        features.state = BoxState::Sealed;
    } else {
        features.state = BoxState::Boxed;
    }
    return features;
}

// {
//   責務: [box_utility: 箱の特徴量を、安全・逃走・攻撃資源の重みつき和（手番側の視点）にする],
//   処理: [1: 局所安全性（守備駒・箱の位置）を足す] [2: 横からの圧力・逃げ道不足・守備駒の固定を引く] [3: 逃走の広さと攻撃資源を足す] [4: 上限で挟む],
//   引数: [features: 手番側の特徴量],
//   戻り値: [箱の評価値（駒得に足す。絶対値は kBoxCap 以下）],
//   副作用: [なし],
//   エラー: [なし]
// }
int box_utility(const BoxFeatures& features) noexcept {
    if (!features.king_found) {
        return 0;
    }
    const int safety =
        kDefenderWeight * std::min(features.defenders, kDefenderCap) + (features.king_in_zone ? kZoneBonus : 0);
    const int resistance = -kPressureWeight * features.pressure;
    const int restriction = -kEscapeRestrictionWeight * std::max(0, kEscapeTarget - features.king_legal_moves);
    const int no_exit = (features.king_legal_moves == 0 && features.pressure > 0) ? -kNoExitPenalty : 0;
    const int volume = kVolumeWeight * std::min(features.escape_volume, kVolumeCap);
    const int immobility = -kImmobilityWeight * features.immobile_defenders;
    const int initiative = kInitiativeWeight * std::min(features.active_attackers, kInitiativeCap);
    const int total = safety + resistance + restriction + no_exit + volume + immobility + initiative;
    return std::clamp(total, -kBoxCap, kBoxCap);
}

// {
//   責務: [akizawa_evaluate: 手番側の視点で駒得と箱の評価を合わせた静的評価を返す],
//   処理: [1: 駒得の評価関数を求める] [2: 箱の評価に攻撃資源を足し守備駒の固定コストを引いて上限で挟み、駒得に足す],
//   引数: [position: 評価する局面] [legal_moves: 手番側の合法手],
//   戻り値: [手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int akizawa_evaluate(const shogi::Position& position, const std::vector<shogi::Move>& legal_moves) {
    const alpha_beta::MaterialEvaluator material;
    const int base = material.evaluate(position);
    const BoxFeatures features = extract_box_features(position, legal_moves);
    if (!features.king_found) {
        return base;
    }
    const shogi::Color own = position.side_to_move();
    const int box = box_utility(features) + attack_compatibility(attack_profile(position, own)) -
                    kLockWeight * defender_lock_cost(defender_lock_terms(position, own));
    return base + std::clamp(box, -kBoxCap, kBoxCap);
}

} // namespace kadoka::akizawa
