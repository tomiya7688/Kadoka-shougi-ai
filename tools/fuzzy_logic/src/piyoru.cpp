// {
//   責務: [長老ピヨルの特徴抽出、初期規則集、評価器、Engine、登録の実装（#440）],
//   依存: [kadoka/fuzzy/piyoru.hpp]
// }

#include "kadoka/fuzzy/piyoru.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/fuzzy/firing_log.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace kadoka::fuzzy::piyoru {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 入力の概念番号（low/mid/high）と出力の概念番号。
enum : std::size_t { kLow, kMid, kHigh };
enum : std::size_t { kVeryBad, kBad, kEven, kGood, kVeryGood };

// {
//   責務: [piece_value: 駒の価値を返す（αβのMaterialEvaluatorと同じ尺度）],
//   引数: [type: 駒種],
//   戻り値: [価値。玉と空は0]
// }
int piece_value(PieceType type) {
    static constexpr int values[] = {0, 100, 300, 400, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200};
    return values[static_cast<std::size_t>(type)];
}

// {
//   責務: [make_square: 整数の筋と段から升を作る],
//   引数: [file: 筋] [rank: 段],
//   戻り値: [升]
// }
Square make_square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// {
//   責務: [KingState: 玉周辺の被攻撃升数と逃走可能升数を持つ],
//   フィールド: [danger: 玉の升と隣接升のうち相手の利きがある数] [escapes: 味方駒が無く利きも無い隣接升の数]
// }
struct KingState {
    std::optional<double> danger;
    std::optional<double> escapes;
};

// {
//   責務: [king_state: 指定側の玉の周りを調べる],
//   引数: [position: 局面] [color: 玉の持ち主],
//   戻り値: [被攻撃升数と逃走可能升数。玉が無ければ欠損],
//   補足: ["飛び利きが玉を貫通する先の升は、安全と数える近似"]
// }
KingState king_state(const Position& position, Color color) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(make_square(file, rank));
            if (piece.type != PieceType::King || piece.color != color) {
                continue;
            }
            int danger = 0;
            int escapes = 0;
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    const Square square = make_square(file + df, rank + dr);
                    if (file + df < 1 || file + df > 9 || rank + dr < 1 || rank + dr > 9) {
                        continue;
                    }
                    const bool attacked = shogi::is_square_attacked(position, square, shogi::opposite(color));
                    danger += attacked ? 1 : 0;
                    const auto& target = position.at(square);
                    if ((df != 0 || dr != 0) && !attacked && (target.empty() || target.color != color)) {
                        ++escapes;
                    }
                }
            }
            return {static_cast<double>(danger), static_cast<double>(escapes)};
        }
    }
    return {};
}

// {
//   責務: [shoulder_sets: 0..1 の入力を low/mid/high に分ける共通の概念集合を作る],
//   引数: [name: 変数名],
//   戻り値: [入力変数]
// }
Variable shoulder_sets(const std::string& name) {
    return Variable{name,
                    {{"low", *Membership::trapezoid(-1.0, -0.5, 0.2, 0.5)},
                     {"mid", *Membership::triangle(0.2, 0.5, 0.8)},
                     {"high", *Membership::trapezoid(0.5, 0.8, 1.5, 2.0)}}};
}

// {
//   責務: [make_rule: 出力概念番号を持つ規則を作る。Sugeno定数は概念の中心にする],
//   引数: [id: 規則ID] [antecedents: 前件] [output: 出力概念] [protect: 保護指定],
//   戻り値: [出自と版を持つ規則]
// }
KnowledgeRule make_rule(std::string id, std::vector<RuleAntecedent> antecedents, std::size_t output,
                        bool protect = false) {
    KnowledgeRule knowledge;
    knowledge.rule = Rule{std::move(id), std::move(antecedents), output, 0.25 * static_cast<double>(output), 1.0};
    knowledge.source = "human-initial-v1";
    knowledge.protected_rule = protect;
    return knowledge;
}

// {
//   責務: [terminal_loss: 手番側に合法手が無い（詰み等）かを返す],
//   引数: [position: 局面],
//   戻り値: [合法手が無ければtrue]
// }
bool terminal_loss(const Position& position) {
    return shogi::generate_legal_moves(position).empty();
}

} // namespace

const std::vector<FeatureSpec>& feature_specs() {
    static const std::vector<FeatureSpec> specs = {{"own_king_danger", "升", 0, 9, false, 1},
                                                   {"enemy_king_danger", "升", 0, 9, false, 1},
                                                   {"own_king_escapes", "升", 0, 8, false, 1},
                                                   {"enemy_king_escapes", "升", 0, 8, false, 1},
                                                   {"material_balance", "点", -3000, 3000, true, 1},
                                                   {"hand_balance", "枚", -10, 10, true, 1},
                                                   {"activity_balance", "升", -30, 30, true, 1},
                                                   {"attack_reach_balance", "升", -15, 15, true, 1},
                                                   {"defense_link_balance", "枚", -10, 10, true, 1},
                                                   {"to_move", "真偽", 0, 1, false, 1},
                                                   {"phase", "枚", 0, 20, false, 1}};
    return specs;
}

std::vector<std::optional<double>> extract_features(const Position& position, Color side) {
    const Color enemy = shogi::opposite(side);
    int material = 0;
    int hand = 0;
    int activity = 0;
    int reach = 0;
    int defense = 0;
    int phase = 0;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square square = make_square(file, rank);
            const auto& piece = position.at(square);
            if (!piece.empty()) {
                const int sign = piece.color == side ? 1 : -1;
                material += sign * piece_value(piece.type);
                if (piece.type >= PieceType::ProPawn) {
                    ++phase;
                }
                if (piece.type != PieceType::King && shogi::is_square_attacked(position, square, piece.color)) {
                    defense += sign;
                }
            }
            for (const Color color : {side, enemy}) {
                if (!shogi::is_square_attacked(position, square, color)) {
                    continue;
                }
                const int sign = color == side ? 1 : -1;
                activity += sign;
                // 敵陣は先手なら1〜3段、後手なら7〜9段。
                if (color == Color::Black ? rank <= 3 : rank >= 7) {
                    reach += sign;
                }
            }
        }
    }
    for (std::size_t i = 0; i < 7; ++i) {
        const auto type = static_cast<PieceType>(i + 1);
        const int own = position.hand_count(side, type);
        const int other = position.hand_count(enemy, type);
        material += (own - other) * piece_value(type);
        hand += own - other;
        phase += own + other;
    }
    const KingState own_king = king_state(position, side);
    const KingState enemy_king = king_state(position, enemy);
    return {own_king.danger,
            enemy_king.danger,
            own_king.escapes,
            enemy_king.escapes,
            static_cast<double>(material),
            static_cast<double>(hand),
            static_cast<double>(activity),
            static_cast<double>(reach),
            static_cast<double>(defense),
            position.side_to_move() == side ? 1.0 : 0.0,
            static_cast<double>(phase)};
}

std::vector<std::optional<double>> normalized_features(const std::vector<std::optional<double>>& raw) {
    const auto& specs = feature_specs();
    std::vector<std::optional<double>> values(specs.size());
    for (std::size_t i = 0; i < specs.size() && i < raw.size(); ++i) {
        values[i] = normalize_feature(specs[i], raw[i]);
    }
    return values;
}

RuleSet initial_rule_set() {
    RuleSet set;
    set.version = "piyoru-rules-v1";
    for (const FeatureSpec& spec : feature_specs()) {
        set.inputs.push_back(shoulder_sets(spec.name));
    }
    set.output = Variable{"evaluation",
                          {{"very_bad", *Membership::trapezoid(-1.0, -0.5, 0.0, 0.25)},
                           {"bad", *Membership::triangle(0.0, 0.25, 0.5)},
                           {"even", *Membership::triangle(0.25, 0.5, 0.75)},
                           {"good", *Membership::triangle(0.5, 0.75, 1.0)},
                           {"very_good", *Membership::trapezoid(0.75, 1.0, 1.5, 2.0)}}};
    // 規則数は暫定（#440）。自分と相手の規則を対にして先後の偏りを作らない。
    set.rules = {
        make_rule("material_ahead", {{kMaterialBalance, kHigh}}, kVeryGood),
        make_rule("material_even", {{kMaterialBalance, kMid}}, kEven),
        make_rule("material_behind", {{kMaterialBalance, kLow}}, kVeryBad),
        make_rule("own_king_attacked", {{kOwnKingDanger, kHigh}, {kEnemyKingDanger, kLow}}, kVeryBad, true),
        make_rule("enemy_king_attacked", {{kEnemyKingDanger, kHigh}, {kOwnKingDanger, kLow}}, kVeryGood, true),
        make_rule("own_king_trapped", {{kOwnKingDanger, kHigh}, {kOwnKingEscapes, kLow}}, kVeryBad, true),
        make_rule("enemy_king_trapped", {{kEnemyKingDanger, kHigh}, {kEnemyKingEscapes, kLow}}, kVeryGood, true),
        make_rule("activity_ahead", {{kActivityBalance, kHigh}}, kGood),
        make_rule("activity_behind", {{kActivityBalance, kLow}}, kBad),
        make_rule("reach_ahead", {{kAttackReachBalance, kHigh}}, kGood),
        make_rule("reach_behind", {{kAttackReachBalance, kLow}}, kBad),
        make_rule("linked_ahead", {{kDefenseLinkBalance, kHigh}}, kGood),
        make_rule("linked_behind", {{kDefenseLinkBalance, kLow}}, kBad),
    };
    return set;
}

std::vector<Rule> plain_rules(const RuleSet& set) {
    std::vector<Rule> rules;
    rules.reserve(set.rules.size());
    for (const KnowledgeRule& knowledge : set.rules) {
        rules.push_back(knowledge.rule);
    }
    return rules;
}

InferenceResult infer_evaluation(const RuleSet& set, const std::vector<std::optional<double>>& values,
                                 InferenceKind kind) {
    if (kind == InferenceKind::sugeno) {
        return infer_sugeno(set.inputs, values, plain_rules(set), 0.5);
    }
    MamdaniConfig config;
    config.fallback_value = 0.5;
    return infer_mamdani(set.inputs, values, set.output, plain_rules(set), config);
}

Priorities infer_priorities(const RuleSet& set, const std::vector<std::optional<double>>& values) {
    const Variable priority = shoulder_sets("priority");
    MamdaniConfig config;
    config.fallback_value = 0.5;
    const std::vector<Rule> attack = {
        {"attack_exposed_king", {{kEnemyKingDanger, kHigh}, {kOwnKingDanger, kLow}}, kHigh},
        {"attack_waits", {{kEnemyKingDanger, kLow}}, kLow}};
    const std::vector<Rule> defense = {{"defend_under_attack", {{kOwnKingDanger, kHigh}}, kHigh},
                                       {"defend_safe", {{kOwnKingDanger, kLow}}, kLow}};
    return {infer_mamdani(set.inputs, values, priority, attack, config),
            infer_mamdani(set.inputs, values, priority, defense, config)};
}

int linear_score(const std::vector<std::optional<double>>& values) {
    // FeatureIndex 順の重み。暫定の手設定（#440）。
    static constexpr double weights[kFeatureCount] = {-0.3, 0.3, 0.1, -0.1, 1.0, 0.1, 0.2, 0.2, 0.1, 0.0, 0.0};
    double sum = 0.0;
    for (std::size_t i = 0; i < values.size() && i < kFeatureCount; ++i) {
        if (values[i]) {
            sum += weights[i] * (*values[i] - 0.5);
        }
    }
    return static_cast<int>(std::lround(sum * kScoreScale));
}

PiyoruEvaluator::PiyoruEvaluator(RuleSet set, EvaluatorKind kind, InferenceKind inference)
    : set_(std::move(set)), kind_(kind), inference_(inference) {
    if (set_.inputs.size() != kFeatureCount || !validate_rules(plain_rules(set_), set_.inputs, set_.output.sets.size(),
                                                               inference_ == InferenceKind::mamdani)) {
        throw std::invalid_argument("invalid piyoru rule set");
    }
}

int PiyoruEvaluator::evaluate(const Position& position) const {
    const auto values = normalized_features(extract_features(position, position.side_to_move()));
    if (kind_ == EvaluatorKind::linear) {
        return linear_score(values);
    }
    const InferenceResult result = infer_evaluation(set_, values, inference_);
    if (result.reason != FallbackReason::None) {
        ++fallbacks_;
        return linear_score(values);
    }
    return static_cast<int>(std::lround((result.value - 0.5) * kScoreScale));
}

std::size_t PiyoruEvaluator::fallbacks() const noexcept {
    return fallbacks_;
}

const RuleSet& PiyoruEvaluator::rule_set() const noexcept {
    return set_;
}

PiyoruEngine::PiyoruEngine(PiyoruOptions options, RuleSet set)
    : options_(options), evaluator_(std::move(set), options.evaluator, options.inference) {
    if (options_.depth < 1) {
        throw std::invalid_argument("piyoru depth must be at least 1");
    }
}

std::string PiyoruEngine::name() const {
    return "elder_piyoru";
}

shogi::SearchResult PiyoruEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    const auto start = std::chrono::steady_clock::now();
    shogi::SearchResult out;
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        out.action = shogi::EngineAction::Resign;
        out.info = "no legal moves";
        return out;
    }
    const std::uint64_t node_limit = limits.node_limit.value_or(options_.node_limit);
    const std::size_t fallbacks_before = evaluator_.fallbacks();
    out.best_move = moves.front();
    bool found = false;
    std::string stop = "completed";
    for (const auto& move : moves) {
        // 期限や上限に達しても、ここまでの最善の合法手を返す。
        if (out.nodes >= node_limit ||
            (limits.time_limit && std::chrono::steady_clock::now() - start >= *limits.time_limit)) {
            stop = "budget";
            break;
        }
        const Position child = position.after_move(move);
        ++out.nodes;
        const int score = terminal_loss(child) ? alpha_beta::kMateScore - 1 : -evaluator_.evaluate(child);
        if (!found || score > out.score_cp) {
            found = true;
            out.best_move = move;
            out.score_cp = score;
        }
    }
    out.depth = found ? 1U : 0U;

    const int depth =
        std::min(options_.depth, static_cast<int>(limits.depth_limit.value_or(static_cast<unsigned>(options_.depth))));
    if (depth > 1 && stop == "completed" && out.nodes < node_limit) {
        alpha_beta::SearchOptions search_options;
        search_options.max_depth = depth;
        search_options.node_limit = static_cast<std::int64_t>(node_limit - out.nodes);
        if (limits.time_limit) {
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
            search_options.time_limit_ms = std::max<std::int64_t>(1, (*limits.time_limit - elapsed).count());
        }
        const auto result = alpha_beta::AlphaBetaSearch(evaluator_).search(position, search_options);
        out.nodes += result.nodes;
        if (result.best_move && result.depth_reached >= 2) {
            out.best_move = *result.best_move;
            out.score_cp = result.score;
            out.depth = static_cast<unsigned>(result.depth_reached);
        }
        if (result.depth_reached < depth) {
            stop = "budget";
        }
    }

    // 説明は根の局面の静的な発火ログだけで、着手理由の断定ではない。
    const auto values = normalized_features(extract_features(position, position.side_to_move()));
    out.info = "stop=" + stop + " rules=" + evaluator_.rule_set().version +
               " fallbacks=" + std::to_string(evaluator_.fallbacks() - fallbacks_before);
    if (options_.evaluator == EvaluatorKind::fuzzy) {
        out.info +=
            " root_static=" + format_firing_log(infer_evaluation(evaluator_.rule_set(), values, options_.inference));
    }
    return out;
}

best::Participant make_piyoru_participant(const PiyoruOptions& options, const std::string& rule_version) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "elder_piyoru";
    participant.layer = best::LayerType::raw;
    participant.model_id = "elder_piyoru";
    participant.model_version = rule_version;
    participant.search_config_hash =
        best::compute_config_hash({{"evaluator", options.evaluator == EvaluatorKind::fuzzy ? "fuzzy" : "linear"},
                                   {"inference", options.inference == InferenceKind::mamdani ? "mamdani" : "sugeno"},
                                   {"depth", std::to_string(options.depth)},
                                   {"node_limit", std::to_string(options.node_limit)}});
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "request"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::fuzzy::piyoru
