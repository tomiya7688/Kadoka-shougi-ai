#include "kadoka/kani_kani/crab_analysis.hpp"

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <algorithm>
#include <cstdint>

namespace kadoka::kanikani {

namespace {

// 仮の値 #341: 専門領域の所属度の重み（合計1.0）。実測と League の結果で調整する
constexpr double kWeightClawsAtPost = 0.30;     // 仮の値 #341
constexpr double kWeightSilversAdvanced = 0.15; // 仮の値 #341
constexpr double kWeightKingHome = 0.25;        // 仮の値 #341
constexpr double kWeightGoldsHome = 0.15;       // 仮の値 #341
constexpr double kWeightLongPiece = 0.15;       // 仮の値 #341

// 仮の値 #341: 相対段の区分（手番側から見た段）
constexpr int kClawPostRank = 6;      // 仮の値 #341: 4六/6六の段
constexpr int kAdvancedRank = 7;      // 仮の値 #341: 攻撃駒を進出とみなす段の上限
constexpr int kEnemyZoneRank = 3;     // 仮の値 #341: 相手陣とみなす段の上限
constexpr int kHomeRank = 9;          // 仮の値 #341: 自陣の最奥段（玉・金の初期段）
constexpr int kCenterFile = 5;        // 仮の値 #341: 中央の筋
constexpr int kOpponentBlockLow = 4;  // 仮の値 #341: 中央封鎖を見る相対段の下限
constexpr int kOpponentBlockHigh = 6; // 仮の値 #341: 中央封鎖を見る相対段の上限
constexpr int kCounterRank = 6;       // 仮の値 #341: 相手の攻撃駒が自陣側にあるとみなす段の下限

// 仮の値 #341: 上限で飽和させる値（各式の分母）
constexpr int kSupportCap = 8;        // 仮の値 #341
constexpr int kUnitsCap = 4;          // 仮の値 #341
constexpr int kDefenderCap = 5;       // 仮の値 #341
constexpr int kResourceCap = 6;       // 仮の値 #341
constexpr int kOpponentCap = 6;       // 仮の値 #341
constexpr double kBlockPenalty = 0.2; // 仮の値 #341: 中央封鎖時の突破確率の減点

// {
//   責務: [clamp01: 値を [0,1] に丸める],
//   引数: [value: 丸める値],
//   戻り値: [clamped: 0以上1以下の値],
//   処理: [1: 0未満なら0、1超なら1を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

// {
//   責務: [ratio: 値を上限で飽和させて 0〜1 の割合にする],
//   引数: [count: 数える値（0以上）] [cap: 飽和する上限（1以上）],
//   戻り値: [ratio: min(count, cap) / cap],
//   処理: [1: 上限で飽和させる] [2: 上限で割る],
//   副作用: [なし],
//   エラー: [なし]
// }
double ratio(int count, int cap) {
    return static_cast<double>(std::min(count, cap)) / static_cast<double>(cap);
}

// {
//   責務: [relative_rank: 手番側 color から見た段を返す（先手は段そのまま、後手は10-段）],
//   引数: [color: 視点の手番側] [rank: 盤上の段（1〜9）],
//   戻り値: [rel: 相対段（自陣の最奥は9、相手陣の最奥は1）],
//   処理: [1: 先手なら段をそのまま返す] [2: 後手なら10から引く],
//   副作用: [なし],
//   エラー: [なし]
// }
int relative_rank(shogi::Color color, int rank) {
    return color == shogi::Color::Black ? rank : 10 - rank;
}

// {
//   責務: [is_attacker: 駒が攻撃駒（銀・桂・飛・角、成りの飛角を含む）かを判定する],
//   引数: [type: 駒の種類],
//   戻り値: [attacker: 攻撃駒なら true],
//   処理: [1: 銀・桂・飛・角・竜・馬のいずれかなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_attacker(shogi::PieceType type) {
    using shogi::PieceType;
    return type == PieceType::Silver || type == PieceType::Knight || type == PieceType::Rook ||
           type == PieceType::Bishop || type == PieceType::Dragon || type == PieceType::Horse;
}

// {
//   責務: [is_long_piece: 駒が飛・角（成りを含む）かを判定する],
//   引数: [type: 駒の種類],
//   戻り値: [long_piece: 飛・角・竜・馬なら true],
//   処理: [1: 飛・角・竜・馬のいずれかなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_long_piece(shogi::PieceType type) {
    using shogi::PieceType;
    return type == PieceType::Rook || type == PieceType::Bishop || type == PieceType::Dragon ||
           type == PieceType::Horse;
}

// {
//   責務: [is_defender: 駒が守備駒（金・銀・歩）かを判定する],
//   引数: [type: 駒の種類],
//   戻り値: [defender: 金・銀・歩のいずれかなら true],
//   処理: [1: 金・銀・歩なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_defender(shogi::PieceType type) {
    using shogi::PieceType;
    return type == PieceType::Gold || type == PieceType::Silver || type == PieceType::Pawn;
}

// {
//   責務: [find_king: 手番側の玉の位置を探す],
//   引数: [position: 局面（変更しない）] [color: 探す側],
//   戻り値: [square: 玉の位置。無ければ無効な位置（file=0）],
//   処理: [1: 9x9 の全マスを見る] [2: 色が一致する玉を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Square find_king(const shogi::Position& position, shogi::Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (piece.type == shogi::PieceType::King && piece.color == color) {
                return square;
            }
        }
    }
    return shogi::Square{0, 0};
}

// {
//   責務: [count_neighbors: 玉の周囲8マスにある、指定の色の玉以外の駒を数える],
//   引数: [position: 局面（変更しない）] [center: 中心の位置] [color: 数える駒の色],
//   戻り値: [count: 駒の数（0〜8）],
//   処理: [1: 周囲8マスを見る] [2: 盤外を除き、色が一致して玉でない駒を数える],
//   副作用: [なし],
//   エラー: [なし]
// }
int count_neighbors(const shogi::Position& position, shogi::Square center, shogi::Color color) {
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = center.file + df;
            const int rank = center.rank + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const shogi::Piece piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (!piece.empty() && piece.color == color && piece.type != shogi::PieceType::King) {
                ++count;
            }
        }
    }
    return count;
}

} // namespace

// {
//   責務: [extract_features: 手番側 color から見たカニカニ銀の生の特徴量を数える],
//   処理: [1: 玉の位置を探す] [2: 9x9 の各マスの駒を相対段で分類して数える] [3: 持ち駒の攻撃駒を数える],
//   引数: [position: 局面（変更しない）] [color: 視点の手番側],
//   戻り値: [features: 生の特徴量],
//   副作用: [なし],
//   エラー: [なし]
// }
CrabFeatures extract_features(const shogi::Position& position, shogi::Color color) {
    CrabFeatures features;
    const shogi::Square king = find_king(position, color);
    const shogi::Color enemy = shogi::opposite(color);
    bool front_has_unit[10] = {false, false, false, false, false, false, false, false, false, false};

    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (piece.empty()) {
                continue;
            }
            const int rel = relative_rank(color, rank);
            if (piece.color == color) {
                if (piece.type == shogi::PieceType::King) {
                    features.king_home = file == kCenterFile && rel == kHomeRank;
                    continue;
                }
                if (is_attacker(piece.type) && rel <= kAdvancedRank) {
                    ++features.units_attacking;
                    front_has_unit[file] = true;
                }
                if (is_long_piece(piece.type)) {
                    features.long_piece = true;
                }
                if (piece.type == shogi::PieceType::Silver) {
                    if ((file == 4 || file == 6) && rel == kClawPostRank) {
                        ++features.claws_at_post;
                    }
                    if (rel <= kAdvancedRank) {
                        ++features.silvers_advanced;
                        features.dual_claw_support += count_neighbors(position, square, color);
                    }
                }
                if (piece.type == shogi::PieceType::Gold && (file == 4 || file == 6) && rel == kHomeRank) {
                    ++features.golds_home;
                }
                if (is_attacker(piece.type) && rel <= kEnemyZoneRank) {
                    features.attacker_in_enemy_zone = true;
                }
            } else {
                if (is_defender(piece.type) && rel >= kOpponentBlockLow && rel <= kOpponentBlockHigh) {
                    ++features.opponent_defenders;
                    if (file == kCenterFile) {
                        features.center_blocked = true;
                    }
                }
                if (is_attacker(piece.type) && rel >= kCounterRank) {
                    ++features.opponent_units_home;
                }
            }
        }
    }

    // 3・5・7筋のいずれかに攻撃駒がある筋の数
    for (const int file : {3, 5, 7}) {
        if (front_has_unit[file]) {
            ++features.front_count;
        }
    }

    if (king.valid()) {
        features.defenders_near_king = count_neighbors(position, king, color);
    }

    features.long_piece = features.long_piece || position.hand_count(color, shogi::PieceType::Rook) > 0 ||
                          position.hand_count(color, shogi::PieceType::Bishop) > 0;
    features.resources_in_hand =
        position.hand_count(color, shogi::PieceType::Silver) + position.hand_count(color, shogi::PieceType::Rook) +
        position.hand_count(color, shogi::PieceType::Bishop) + position.hand_count(color, shogi::PieceType::Knight);
    return features;
}

// {
//   責務: [affinity_of: KaniKaniAffinity C(position) を [0,1] の重み付き和で求める],
//   処理: [1: 二枚銀の配置・玉の居玉・金の配置・飛角の有無を重み付けして足す] [2: 0〜1に丸める],
//   引数: [features: 生の特徴量],
//   戻り値: [affinity: 専門領域への所属度 [0,1]],
//   副作用: [なし],
//   エラー: [なし]
// }
double affinity_of(const CrabFeatures& features) {
    const double value = kWeightClawsAtPost * ratio(features.claws_at_post, 2) +
                         kWeightSilversAdvanced * ratio(features.silvers_advanced, 2) +
                         kWeightKingHome * (features.king_home ? 1.0 : 0.0) +
                         kWeightGoldsHome * ratio(features.golds_home, 2) +
                         kWeightLongPiece * (features.long_piece ? 1.0 : 0.0);
    return clamp01(value);
}

// {
//   責務: [territory_is_low: 専門領域の信頼度が低く、汎用探索へ fallback すべきかを判定する],
//   引数: [affinity: 専門領域への所属度] [thresholds: 境界値],
//   戻り値: [low: affinity が low 未満なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool territory_is_low(double affinity, const TerritoryThresholds& thresholds) {
    return affinity < thresholds.low;
}

// {
//   責務: [state_name: CrabState を固定の英字名にする（info と telemetry 用）],
//   引数: [state: 状態],
//   戻り値: [name: 英字名（例: "TWO_CLAWS"）],
//   副作用: [なし],
//   エラー: [なし]
// }
const char* state_name(CrabState state) noexcept {
    switch (state) {
    case CrabState::Spawning:
        return "SPAWNING";
    case CrabState::ClawForming:
        return "CLAW_FORMING";
    case CrabState::TwoClaws:
        return "TWO_CLAWS";
    case CrabState::Centering:
        return "CENTERING";
    case CrabState::Pinching:
        return "PINCHING";
    case CrabState::Breakthrough:
        return "BREAKTHROUGH";
    case CrabState::Blocked:
        return "BLOCKED";
    case CrabState::SideAttack:
        return "SIDE_ATTACK";
    case CrabState::RetreatOrConvert:
        return "RETREAT_OR_CONVERT";
    case CrabState::Descendant:
        return "DESCENDANT";
    case CrabState::Outside:
        return "OUTSIDE";
    }
    return "OUTSIDE";
}

// {
//   責務: [analyze_crab: 局面を color の視点で専門領域・攻撃モデル・状態に分析する],
//   処理: [1: 特徴量を数える] [2: 二枚銀の協調・多正面・玉の危険・停滞を式で求める] [3: CrabAttackUtility を求める] [4: 状態を判定順で決める],
//   引数: [position: 局面（変更しない）] [color: 視点の手番側] [kani_origin: カニカニ銀の系譜を持つか] [thresholds: 境界値],
//   戻り値: [analysis: 分析結果],
//   副作用: [なし],
//   エラー: [なし]
// }
CrabAnalysis analyze_crab(const shogi::Position& position, shogi::Color color, bool kani_origin,
                          const TerritoryThresholds& thresholds) {
    CrabAnalysis out;
    out.features = extract_features(position, color);
    const CrabFeatures& f = out.features;
    out.affinity = affinity_of(f);

    // 二枚銀の協調: 前進した銀の支え（support edge）と攻撃駒の数を合わせる
    out.dual_claw = clamp01(0.5 * ratio(f.dual_claw_support, kSupportCap) + 0.5 * ratio(f.units_attacking, kUnitsCap));
    out.multi_front_pressure = clamp01(static_cast<double>(f.front_count) / 3.0);
    out.initiative = ratio(f.units_attacking, kUnitsCap);
    out.breakthrough_probability =
        clamp01(0.5 * out.dual_claw + 0.5 * out.multi_front_pressure - (f.center_blocked ? kBlockPenalty : 0.0));

    // 玉の危険: 居玉の基礎値と、玉の周囲の守備の薄さ
    out.king_exposure = clamp01((f.king_home ? 0.5 : 0.0) + 0.5 * (1.0 - ratio(f.defenders_near_king, kDefenderCap)));
    out.counterattack_risk = ratio(f.opponent_units_home, kUnitsCap);

    // 攻撃停滞の予測: 相手の守備の固まりと、残りの攻撃資源の少なさ
    const int resources = f.units_attacking + f.resources_in_hand;
    out.stall_risk =
        clamp01(0.5 * ratio(f.opponent_defenders, kOpponentCap) + 0.5 * (1.0 - ratio(resources, kResourceCap)));

    // CrabAttackUtility = BreakthroughProbability + Initiative + MultiFrontPressure + SpecialistKnowledge
    //                     - KingExposure - CounterattackRisk - AttackStallRisk
    out.utility = out.breakthrough_probability + out.initiative + out.multi_front_pressure + out.affinity -
                  out.king_exposure - out.counterattack_risk - out.stall_risk;

    // 状態は判定順で一意に決める
    if (territory_is_low(out.affinity, thresholds)) {
        out.state = CrabState::Outside;
    } else if (f.attacker_in_enemy_zone) {
        out.state = CrabState::Breakthrough;
    } else if (out.stall_risk >= thresholds.stall_high && f.silvers_advanced > 0) {
        out.state = CrabState::RetreatOrConvert;
    } else if (f.center_blocked) {
        out.state = f.front_count >= 2 ? CrabState::SideAttack : CrabState::Blocked;
    } else if (f.front_count >= 2) {
        out.state = CrabState::Pinching;
    } else if (f.claws_at_post >= 2 && f.long_piece) {
        out.state = CrabState::Centering;
    } else if (f.claws_at_post >= 2) {
        out.state = CrabState::TwoClaws;
    } else if (f.silvers_advanced >= 1) {
        out.state = CrabState::ClawForming;
    } else if (kani_origin) {
        out.state = CrabState::Descendant;
    } else {
        out.state = CrabState::Spawning;
    }
    return out;
}

// {
//   責務: [specialist_elo_delta: territory 内の専門AIと汎用基準のレーティング差を求める],
//   引数: [rating_specialist: 専門AIのレーティング] [rating_general_baseline: 汎用基準のレーティング],
//   戻り値: [delta: Rating_specialist - Rating_general_baseline],
//   副作用: [なし],
//   エラー: [なし]
// }
double specialist_elo_delta(double rating_specialist, double rating_general_baseline) {
    return rating_specialist - rating_general_baseline;
}

// {
//   責務: [promotion_gate_passes: 専門AIの昇格条件（territory 内の正の Elo Delta・既知の反駁なし・枝検査・fallback の安全性・固定条件）を満たすかを判定する],
//   処理: [1: territory 内の Elo Delta が正か確かめる] [2: 枝検査の割合が閾値以上か確かめる] [3: 未対応の反駁が無く、fallback が安全で、固定条件で測ったかを確かめる],
//   引数: [evidence: 集計値],
//   戻り値: [passes: 全条件を満たせば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool promotion_gate_passes(const PromotionEvidence& evidence) {
    return evidence.elo_delta_in_territory > 0.0 && evidence.branch_coverage >= kMinBranchCoverage &&
           evidence.known_refutations_unhandled == 0 && evidence.outside_fallback_safe &&
           evidence.fixed_compute_and_time;
}

} // namespace kadoka::kanikani
