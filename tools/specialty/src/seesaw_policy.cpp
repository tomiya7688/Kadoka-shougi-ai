#include "kadoka/specialty/seesaw_policy.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace kadoka::specialty::seesaw {
namespace {

// 材料計算で持駒として数える駒種（歩・香・桂・銀・金・角・飛の順）
constexpr std::array<shogi::PieceType, 7> kHandTypes{
    shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
    shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook,
};

/*
{
  "責務": {
    "piece_value": "駒種の材料価値（歩=1）を返す（生存条件の目安。成駒は元の駒より高く数える）"
  },
  "引数": {
    "type": "駒種"
  },
  "戻り値": [
    "価値（王は0。成駒は金相当か馬・龍の値）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double piece_value(shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 1.0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::Knight:
        return 3.0;
    case shogi::PieceType::Silver:
        return 5.0;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 6.0;
    case shogi::PieceType::Bishop:
        return 8.0;
    case shogi::PieceType::Rook:
        return 10.0;
    case shogi::PieceType::Horse:
        return 10.0;
    case shogi::PieceType::Dragon:
        return 12.0;
    default:
        return 0.0;
    }
}

/*
{
  "責務": {
    "ReplyStats": "手後の局面で相手の応手を集計した結果を表す"
  },
  "フィールド": {
    "has_reply": "応手が1つ以上あるか",
    "aggregate": "応手後の合成値の平均または最小",
    "worst_material": "応手後の自分の材料の最小値"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct ReplyStats {
    bool has_reply{false};
    double aggregate{0.0};
    double worst_material{0.0};
};

/*
{
  "責務": {
    "collect_reply_stats": "手後の局面について相手の全応手を調べ、集計値と自分の最悪材料を求める"
  },
  "処理": [
    "1: 合法応手を列挙する",
    "2: 各応手後の材料を求め最小を取る",
    "3: depth が 2 以上なら合成値も求め平均か最小で集約する"
  ],
  "引数": {
    "after": "手後の局面（手番は相手）",
    "mover": "自分の色",
    "config": "選択設定"
  },
  "戻り値": [
    "集計結果（応手が無ければ has_reply は false で、worst_material は手後の自分の材料）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
ReplyStats collect_reply_stats(const shogi::Position& after, shogi::Color mover, const SeesawPolicyConfig& config) {
    ReplyStats stats;
    // 応手が無い場合は手後の材料をそのまま最悪値とする
    stats.worst_material = material_value(after, mover);
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    if (replies.empty())
        return stats;

    stats.has_reply = true;
    stats.worst_material = std::numeric_limits<double>::infinity();
    double sum = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    for (const shogi::Move& reply : replies) {
        const shogi::Position next = after.after_move(reply);
        stats.worst_material = std::min(stats.worst_material, material_value(next, mover));
        if (config.depth >= 2) {
            const double total = measure_symmetry(next, config.weights).total;
            sum += total;
            lowest = std::min(lowest, total);
        }
    }
    if (config.depth >= 2)
        stats.aggregate = config.mode == LookaheadMode::WorstCase ? lowest : sum / static_cast<double>(replies.size());
    return stats;
}

/*
{
  "責務": {
    "SearchCandidate": "合法手1つの探索結果を表す"
  },
  "フィールド": {
    "move": "指し手",
    "value": "選択に使う評価値",
    "total": "手後の合成値",
    "worst_material": "応手後の自分の最悪材料"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SearchCandidate {
    shogi::Move move{};
    double value{0.0};
    double total{0.0};
    double worst_material{0.0};
};

} // namespace

/*
{
  "責務": {
    "validate_seesaw_config": "設定の値が範囲内かを検査する"
  },
  "処理": [
    "1: 重みを validate_symmetry_weights で検査する",
    "2: depth が 1 か 2 か確かめる",
    "3: discount・near_equal_epsilon・survival_loss_limit が有限かつ範囲内か確かめる"
  ],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外なら invalid_argument"
  ]
}
*/
void validate_seesaw_config(const SeesawPolicyConfig& config) {
    validate_symmetry_weights(config.weights);
    if (config.depth != 1 && config.depth != 2)
        throw std::invalid_argument("seesaw: depth must be 1 or 2");
    if (!std::isfinite(config.discount) || config.discount < 0.0 || config.discount > 1.0)
        throw std::invalid_argument("seesaw: discount must be within [0,1]");
    if (!std::isfinite(config.near_equal_epsilon) || config.near_equal_epsilon < 0.0)
        throw std::invalid_argument("seesaw: near_equal_epsilon must be finite and non-negative");
    if (!std::isfinite(config.survival_loss_limit) || config.survival_loss_limit < 0.0)
        throw std::invalid_argument("seesaw: survival_loss_limit must be finite and non-negative");
}

/*
{
  "責務": {
    "material_value": "局面の指定色の材料（盤上と持駒の駒価値の合計）を返す"
  },
  "処理": [
    "1: 盤上の指定色の駒の価値を足す",
    "2: 持駒の価値を枚数分足す"
  ],
  "引数": {
    "position": "局面",
    "color": "数える色"
  },
  "戻り値": [
    "材料の合計（歩=1）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
double material_value(const shogi::Position& position, shogi::Color color) {
    double total = 0.0;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const shogi::Piece& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (!piece.empty() && piece.color == color)
                total += piece_value(piece.type);
        }
    }
    for (const shogi::PieceType type : kHandTypes)
        total += piece_value(type) * position.hand_count(color, type);
    return total;
}

/*
{
  "責務": {
    "select_seesaw_move": "合法手から、手後の対称性が最も高くなる手を選ぶ（1手または2手先の探索）"
  },
  "処理": [
    "1: 合法手を列挙する",
    "2: 各手の手後の合成値（depth=2 なら相手の応手との加重平均）を求める",
    "3: preset に応じて生存条件や近似同点の扱いをする",
    "4: 最大の手を選ぶ（同点は生成順で先のもの）",
    "5: 選んだ手の RepairGain と残存非対称度を記録する"
  ],
  "引数": {
    "position": "手番側の局面",
    "config": "選択設定"
  },
  "戻り値": [
    "選択結果。合法手が無ければ move は nullopt で stop_reason を持つ"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定が不正なら invalid_argument"
  ]
}
*/
SeesawChoice select_seesaw_move(const shogi::Position& position, const SeesawPolicyConfig& config) {
    validate_seesaw_config(config);

    SeesawChoice choice;
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        choice.stop_reason = "no_legal_moves";
        return choice;
    }

    const shogi::Color mover = position.side_to_move();
    const double before_total = measure_symmetry(position, config.weights).total;
    const double base_material = material_value(position, mover);
    const bool needs_replies = config.depth >= 2 || config.preset != SeesawPreset::PureSymmetry;

    std::vector<SearchCandidate> candidates;
    candidates.reserve(legal.size());
    for (const shogi::Move& move : legal) {
        const shogi::Position after = position.after_move(move);
        SearchCandidate candidate;
        candidate.move = move;
        candidate.total = measure_symmetry(after, config.weights).total;
        candidate.value = candidate.total;
        candidate.worst_material = material_value(after, mover);
        if (needs_replies) {
            const ReplyStats stats = collect_reply_stats(after, mover, config);
            candidate.worst_material = stats.worst_material;
            if (config.depth >= 2 && stats.has_reply) {
                // 手後と応手後の合成値を割引率つきで平均する（応手が無い局面は手後のみ）
                candidate.value = (candidate.total + config.discount * stats.aggregate) / (1.0 + config.discount);
            }
        }
        candidates.push_back(candidate);
    }

    std::vector<SearchCandidate> pool;
    if (config.preset == SeesawPreset::SymmetryWithSurvival) {
        for (const SearchCandidate& candidate : candidates) {
            if (candidate.worst_material >= base_material - config.survival_loss_limit)
                pool.push_back(candidate);
        }
        // 生存条件を満たす手が無ければ全候補から選び、その旨を記録する
        choice.survival_fallback = pool.empty();
        if (choice.survival_fallback)
            pool = candidates;
    } else {
        pool = candidates;
    }

    double best_value = -std::numeric_limits<double>::infinity();
    for (const SearchCandidate& candidate : pool)
        best_value = std::max(best_value, candidate.value);

    const SearchCandidate* chosen = nullptr;
    for (const SearchCandidate& candidate : pool) {
        if (config.preset == SeesawPreset::SymmetryNearEqual) {
            // 最良に近い手のうち、応手後の自分の材料が最も多い手を選ぶ（同点は先のもの）
            if (candidate.value < best_value - config.near_equal_epsilon)
                continue;
            if (chosen == nullptr || candidate.worst_material > chosen->worst_material)
                chosen = &candidate;
        } else if (chosen == nullptr || candidate.value > chosen->value) {
            chosen = &candidate;
        }
    }

    choice.move = chosen->move;
    choice.value = chosen->value;
    choice.repair_gain = chosen->total - before_total;
    choice.residual_asymmetry = 1.0 - chosen->total;
    return choice;
}

/*
{
  "責務": {
    "select_anti_symmetry_move": "相手（手番側）として、手後の対称性を最も崩す合法手を選ぶ（anti-symmetry exploiter）"
  },
  "処理": [
    "1: 合法手を列挙する",
    "2: 各手の手後の合成値を求める",
    "3: 最小の手を選ぶ（同点は生成順で先のもの）"
  ],
  "引数": {
    "position": "手番側の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "崩す手。合法手が無ければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
std::optional<shogi::Move> select_anti_symmetry_move(const shogi::Position& position, const SymmetryWeights& weights) {
    validate_symmetry_weights(weights);
    std::optional<shogi::Move> chosen;
    double lowest = std::numeric_limits<double>::infinity();
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        const double total = measure_symmetry(position.after_move(move), weights).total;
        if (!chosen.has_value() || total < lowest) {
            chosen = move;
            lowest = total;
        }
    }
    return chosen;
}

/*
{
  "責務": {
    "restoring_total": "手後の局面でシーソー側が最善の応手を指した後の合成値（取り戻せる対称度）を返す"
  },
  "処理": [
    "1: シーソー側の合法手を列挙する",
    "2: 各応手後の合成値の最大を求める",
    "3: 応手が無ければ手後の合成値を返す"
  ],
  "引数": {
    "after": "相手が指した後の局面（シーソー側が手番）",
    "weights": "成分の重み"
  },
  "戻り値": [
    "取り戻せる合成値 [0,1]"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
static double restoring_total(const shogi::Position& after, const SymmetryWeights& weights) {
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(after);
    if (replies.empty())
        return measure_symmetry(after, weights).total;
    double best = -std::numeric_limits<double>::infinity();
    for (const shogi::Move& reply : replies) {
        best = std::max(best, measure_symmetry(after.after_move(reply), weights).total);
    }
    return best;
}

/*
{
  "責務": {
    "select_restoring_exploit_move": "相手（手番側）として、シーソーが最善の応手で取り戻せる対称度を最も低く抑える合法手を選ぶ（2手先の anti-symmetry exploiter）"
  },
  "処理": [
    "1: 相手の合法手を列挙する",
    "2: 各手について restoring_total（取り戻せる合成値）を求める",
    "3: 最小の手を選ぶ（同点は生成順で先のもの）"
  ],
  "引数": {
    "position": "手番側（崩す側）の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "崩す手。合法手が無ければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
std::optional<shogi::Move> select_restoring_exploit_move(const shogi::Position& position,
                                                         const SymmetryWeights& weights) {
    validate_symmetry_weights(weights);
    std::optional<shogi::Move> chosen;
    double lowest = std::numeric_limits<double>::infinity();
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        const double restored = restoring_total(position.after_move(move), weights);
        if (!chosen.has_value() || restored < lowest) {
            chosen = move;
            lowest = restored;
        }
    }
    return chosen;
}

/*
{
  "責務": {
    "seesaw_references": "Pure/Reference の登録表（候補 pure_*_v1 の6件）を返す"
  },
  "処理": [
    "1: 初回呼び出し時に重みと深さの組を作り静的な表として保持する",
    "2: 表を返す"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "登録の一覧（id の重複なし）"
  ],
  "副作用": [
    "初回のみ静的な表を作る"
  ],
  "エラー": [
    "なし"
  ]
}
*/
const std::vector<SeesawReference>& seesaw_references() {
    static const std::vector<SeesawReference> table = [] {
        SeesawPolicyConfig piece;
        piece.weights = SymmetryWeights{1.0, 0.0, 0.0, 0.0, 0.0};
        SeesawPolicyConfig shape;
        shape.weights = SymmetryWeights{0.0, 0.0, 1.0, 0.0, 0.0};
        SeesawPolicyConfig control;
        control.weights = SymmetryWeights{0.0, 0.0, 0.0, 1.0, 1.0};
        SeesawPolicyConfig composite;
        SeesawPolicyConfig repair;
        SeesawPolicyConfig trajectory;
        trajectory.depth = 2;
        trajectory.mode = LookaheadMode::Expected;
        return std::vector<SeesawReference>{
            {"pure_lr_piece_symmetry_v1", piece, "駒種と手番の左右一致のみを見る（参照実装と同じ方向）"},
            {"pure_lr_shape_symmetry_v1", shape, "駒種を抽象化した形の左右一致のみを見る"},
            {"pure_lr_control_symmetry_v1", control, "利きマップと可動手数の左右釣り合いを見る"},
            {"pure_composite_symmetry_v1", composite, "全成分の重み付き平均を1手で最大化する"},
            {"pure_symmetry_repair_v1", repair, "全成分の平均を最大化し、RepairGain と残存非対称度を記録する"},
            {"pure_symmetry_trajectory_v1", trajectory, "2手先の応手平均で対称性の軌道を見る"},
        };
    }();
    return table;
}

/*
{
  "責務": {
    "find_seesaw_reference": "登録名から Pure/Reference の個体を探す"
  },
  "処理": [
    "1: 登録表を id で線形探索する",
    "2: 見つかれば複製を返す"
  ],
  "引数": {
    "id": "登録名"
  },
  "戻り値": [
    "見つかれば個体、なければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::optional<SeesawReference> find_seesaw_reference(std::string_view id) {
    for (const SeesawReference& reference : seesaw_references()) {
        if (reference.id == id)
            return reference;
    }
    return std::nullopt;
}

} // namespace kadoka::specialty::seesaw
