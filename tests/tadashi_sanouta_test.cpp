#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/tadashi/benchmark.hpp"
#include "kadoka/tadashi/feedback_training.hpp"
#include "kadoka/tadashi/legality_network.hpp"
#include "kadoka/tadashi/tadashi_engine.hpp"
#include "kadoka/tadashi/tadashi_league.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tadashi;
namespace best = kadoka::best;
namespace league = kadoka::league;

namespace {

// {
//   責務: [expect: 条件が偽ならテスト名を出して終了する],
//   引数: [condition: 検査する条件] [message: 失敗時に出す名前]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << "\n";
        std::exit(1);
    }
}

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手なら true]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [accuracy: 対応表から正答率（tp と tn の和を全数で割る）を求める],
//   引数: [counts: 対応表],
//   戻り値: [正答率。全数が 0 なら 0]
// }
double accuracy(const ConfusionCounts& counts) {
    const std::size_t total = counts.tp + counts.fp + counts.fn + counts.tn;
    return total == 0 ? 0.0 : static_cast<double>(counts.tp + counts.tn) / static_cast<double>(total);
}

// {
//   責務: [training_set: 学習用の局面を段階を混ぜて作る（環境側の生成）],
//   戻り値: [局面の列]
// }
std::vector<Position> training_set() {
    std::vector<Position> positions;
    for (CurriculumStage stage :
         {CurriculumStage::Sparse, CurriculumStage::SinglePiece, CurriculumStage::Capture, CurriculumStage::Drop}) {
        const std::vector<Position> part = generate_positions(stage, 40, 7 + static_cast<std::uint64_t>(stage));
        positions.insert(positions.end(), part.begin(), part.end());
    }
    return positions;
}

// {
//   責務: [test_vocabulary_roundtrip: 合法手の全てが行動語彙を往復し、範囲外の入力を拒否する],
//   戻り値: [なし。失敗は expect で終了]
// }
void test_vocabulary_roundtrip() {
    for (const Position& position : {Position::startpos(), Position::from_sfen("4k4/9/9/9/4p4/4P4/9/9/4K4 b - 1")}) {
        for (const Move& move : generate_legal_moves(position)) {
            const ActionId id = encode_action(move);
            expect(id < kActionCount, "action id is inside the vocabulary");
            expect(same_move(decode_action(id), move), "legal move survives encode and decode");
        }
    }
    Move bad_drop{};
    bad_drop.drop_piece = PieceType::King;
    bad_drop.to = Square{5, 5};
    bool threw = false;
    try {
        (void)encode_action(bad_drop);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "encode rejects a drop of a non-hand piece");
    threw = false;
    try {
        (void)decode_action(static_cast<ActionId>(kActionCount));
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw, "decode rejects ids outside the vocabulary");
}

// {
//   責務: [test_observation_has_no_rule_feature: 観測は盤面・持ち駒・手番だけで、行動の特徴量は語彙の範囲に収まる],
//   戻り値: [なし]
// }
void test_observation_has_no_rule_feature() {
    const std::vector<std::uint32_t> features = board_features(Position::startpos());
    // 開始局面は40枚の駒、持ち駒の段階（14種）、手番1つ。
    expect(features.size() == 40 + 14 + 1, "start observation has piece, hand and side features only");
    for (std::uint32_t feature : features) {
        expect(feature < kBoardFeatureCount, "board features stay in the board range");
    }
    for (std::size_t id = 0; id < kActionCount; id += 997) {
        for (std::uint32_t feature : action_features(static_cast<ActionId>(id))) {
            expect(feature >= kBoardFeatureCount && feature < kFeatureCount,
                   "action features stay in the action range");
        }
    }
}

// {
//   責務: [test_reward_is_legality_only: 報酬の入力が合法性の bit だけで、値が ±1 であることを確かめる],
//   戻り値: [なし]
// }
void test_reward_is_legality_only() {
    static_assert(std::is_invocable_r_v<float, decltype(legality_reward), bool>, "reward takes only a legality bit");
    expect(legality_reward(true) == 1.0f, "legal gives +1");
    expect(legality_reward(false) == -1.0f, "illegal gives -1");
}

// {
//   責務: [test_legal_move_count: 環境側の合法手の列が開始局面で30手になる],
//   戻り値: [なし]
// }
void test_legal_move_count() {
    expect(legal_action_ids(Position::startpos()).size() == 30, "start position has 30 legal moves");
}

// {
//   責務: [test_checkpoint_roundtrip: チェックポイントの保存と読み戻しが完全に一致し、壊れた入力を拒否する],
//   戻り値: [なし]
// }
void test_checkpoint_roundtrip() {
    const LegalityNetwork network(NetworkConfig{8, 3, 0.2f});
    const std::string text = network.serialize();
    const LegalityNetwork restored = LegalityNetwork::deserialize(text);
    expect(restored.serialize() == text, "checkpoint round trip is exact");
    const std::vector<std::uint32_t> features = board_features(Position::startpos());
    const std::vector<float> base_a = network.base_hidden(features);
    const std::vector<float> base_b = restored.base_hidden(features);
    expect(base_a == base_b, "restored network computes the same hidden state");

    bool threw = false;
    try {
        (void)LegalityNetwork::deserialize(text.substr(0, text.size() / 2));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "truncated checkpoint is rejected");
    threw = false;
    try {
        (void)LegalityNetwork::deserialize("WRONG_HEADER\n");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "wrong checkpoint header is rejected");
}

// {
//   責務: [test_training_is_deterministic_and_feedback_only: 同じ seed と局面なら学習結果が一致し、記録の報酬が合法性 bit と対応する],
//   戻り値: [なし]
// }
void test_training_is_deterministic_and_feedback_only() {
    const std::vector<Position> positions = training_set();
    FeedbackConfig config;
    config.seed = 11;
    config.exploration_rate = 0.2f;
    LegalityNetwork first(NetworkConfig{16, 5, 0.1f});
    LegalityNetwork second(NetworkConfig{16, 5, 0.1f});
    const TrainingReport report = FeedbackTrainer(first, config).train(positions, true);
    (void)FeedbackTrainer(second, config).train(positions);
    expect(first.serialize() == second.serialize(), "same seed and positions give the same weights");

    expect(report.positions == positions.size(), "report counts every position");
    expect(report.proposals == report.legal_proposals + report.illegal_rejections,
           "proposals split into legal and illegal");
    expect(report.telemetry.size() == report.proposals, "telemetry keeps one record per proposal");
    expect(report.policy_proposals > 0, "policy head proposes during training");
    for (const ProposalRecord& record : report.telemetry) {
        expect(record.reward == (record.legal ? 1.0f : -1.0f), "reward is exactly the legality bit");
    }
}

// {
//   責務: [test_training_improves_legality: 学習後に未学習の局面で、合法と違法を区別できる（全件違法・全件合法では通らない）ことと、校正と提案の集計が有効範囲に入ることを検査する（Issue #318）],
//   処理: [学習前は全件違法の偶然に頼らない比較として precision と recall の下限を課す] [学習後の precision は無作為な予測（合法の割合）の 10 倍以上、recall は 0.15 以上、違法の棄却率は 0.9 以上を要求する] [全件違法（recall 0）と全件合法（棄却率 0）の両方を落とす],
//   戻り値: [なし]
// }
void test_training_improves_legality() {
    const std::vector<CurriculumStage> stages{CurriculumStage::Sparse,  CurriculumStage::SinglePiece,
                                              CurriculumStage::Capture, CurriculumStage::Promotion,
                                              CurriculumStage::Drop,    CurriculumStage::PawnRestriction};
    std::vector<Position> held_out;
    for (CurriculumStage stage : stages) {
        const std::vector<Position> part = generate_positions(stage, 76, 5000 + static_cast<std::uint64_t>(stage));
        held_out.insert(held_out.end(), part.begin(), part.end());
    }
    LegalityNetwork network(NetworkConfig{32, 1, 0.1f});
    const EvaluationReport before = evaluate_legality(network, held_out, 10, 1, 1.0f);

    FeedbackConfig config;
    config.seed = 3;
    config.exploration_rate = 1.0f; // 一様探索だけで学習し、時間を抑える（Issue #318）
    std::vector<Position> training;
    for (CurriculumStage stage : stages) {
        const std::vector<Position> part = generate_positions(stage, 300, 100 + static_cast<std::uint64_t>(stage));
        training.insert(training.end(), part.begin(), part.end());
    }
    const TrainingReport report = FeedbackTrainer(network, config).train(training);
    const EvaluationReport after = evaluate_legality(network, held_out, 10, 1, 1.0f);

    const ConfusionCounts& c = after.overall;
    const double base_rate = static_cast<double>(c.tp + c.fn) / static_cast<double>(c.tp + c.fp + c.fn + c.tn);
    std::cout << "metrics precision=" << c.precision() << " recall=" << c.recall()
              << " rejection=" << c.illegal_rejection() << " base=" << base_rate
              << " raw=" << after.proposal_legality_rate << " legal_proposals=" << report.legal_proposals << "\n";
    expect(report.legal_proposals > 0, "training saw legal examples");
    expect(before.overall.tp + before.overall.fp == 0 || before.overall.recall() < 0.5,
           "untrained net is not a baseline");
    expect(c.recall() >= 0.15, "recall floor: not collapsed to all-illegal");
    expect(c.illegal_rejection() >= 0.9, "rejection floor: not collapsed to all-legal");
    expect(c.precision() >= 10.0 * base_rate, "precision floor: at least 10x the legal base rate");
    expect(accuracy(after.overall) > accuracy(before.overall) - 0.1, "accuracy does not regress badly");
    expect(after.proposal_draws == held_out.size() * 10, "raw proposals are counted per draw");
    expect(after.proposal_legality_rate >= 0.0 && after.proposal_legality_rate <= 1.0, "raw legality rate is a rate");
    expect(after.expected_calibration_error >= 0.0 && after.expected_calibration_error <= 1.0, "ECE is a rate");
    expect(after.by_category.count("board_move") == 1, "category breakdown includes board moves");
}

// {
//   責務: [test_counterfactual_and_coverage: 反事実の局面対と規則の被覆が数えられ、段階の局面が Core で読める],
//   戻り値: [なし]
// }
void test_counterfactual_and_coverage() {
    const std::vector<Position> bases = generate_positions(CurriculumStage::Drop, 30, 21);
    const LegalityNetwork network(NetworkConfig{8, 2, 0.1f});
    const CounterfactualReport counterfactual = counterfactual_suite(network, bases, 4);
    expect(counterfactual.pairs > 0, "counterfactual pairs are built");
    expect(counterfactual.flipped_actions > 0, "adding a pawn flips some legal moves");
    expect(counterfactual.accuracy >= 0.0 && counterfactual.accuracy <= 1.0, "counterfactual accuracy is a rate");

    const RareRuleCoverage coverage = rare_rule_coverage(generate_positions(CurriculumStage::PawnRestriction, 60, 8));
    expect(coverage.total == 4, "four rare rules are counted");
    expect(coverage.covered >= 1, "pawn-heavy positions cover at least one rare rule");

    for (CurriculumStage stage :
         {CurriculumStage::Sparse, CurriculumStage::SinglePiece, CurriculumStage::Capture, CurriculumStage::Promotion,
          CurriculumStage::Drop, CurriculumStage::Check, CurriculumStage::PawnRestriction, CurriculumStage::RareEdge,
          CurriculumStage::FullGame}) {
        const std::vector<Position> stage_positions = generate_positions(stage, 10, 30);
        expect(stage_positions.size() == 10, "stage generates the requested count");
    }
}

// {
//   責務: [test_engine_modes_and_telemetry: Raw は違法を含む提案を返し、SafeFallback は合法手だけを返して記録を分ける],
//   戻り値: [なし]
// }
void test_engine_modes_and_telemetry() {
    const Position position = Position::startpos();
    const LegalityNetwork network(NetworkConfig{8, 9, 0.1f});

    TadashiEngine raw(network, TadashiEngineConfig{LegalityMode::RawLegality, 4, 1, 1.0f});
    const SearchResult first = raw.search(position, SearchLimits{});
    const SearchResult again = raw.search(position, SearchLimits{});
    expect(same_move(first.best_move, again.best_move), "raw search is deterministic for a position");
    expect(raw.telemetry().proposals == 2 && raw.telemetry().first_proposal_legal == 0,
           "raw mode counts proposals without judging legality itself");

    TadashiEngine safe(network, TadashiEngineConfig{LegalityMode::SafeFallback, 3, 1, 1.0f});
    const std::vector<Move> legal = generate_legal_moves(position);
    for (int i = 0; i < 5; ++i) {
        const SearchResult result = safe.search(position, SearchLimits{});
        const bool is_legal = std::any_of(legal.begin(), legal.end(),
                                          [&](const Move& move) { return same_move(move, result.best_move); });
        expect(is_legal, "safe mode always returns a legal move");
    }
    const EngineTelemetry& telemetry = safe.telemetry();
    expect(telemetry.searches == 5, "safe telemetry counts searches");
    expect(telemetry.proposals <= 5 * 3, "safe telemetry respects the retry budget");
    expect(telemetry.illegal_proposals <= telemetry.proposals, "illegal proposals are a subset of proposals");
    expect(telemetry.fallbacks <= telemetry.searches, "each fallback belongs to one search");

    bool threw = false;
    try {
        TadashiEngine bad(network, TadashiEngineConfig{LegalityMode::SafeFallback, 0, 1, 1.0f});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "zero retry budget is rejected");
}

// {
//   責務: [test_registry_and_league: Registry に2方式を登録し、League で headless 対局を行って違法出力を数える],
//   戻り値: [なし]
// }
void test_registry_and_league() {
    const LegalityNetwork network(NetworkConfig{8, 4, 0.1f});
    const std::string fingerprint_value = fingerprint(network.serialize());
    expect(fingerprint_value.size() == 16, "fingerprint is 16 hex digits");

    best::ParticipantRegistry registry;
    const TadashiEngineConfig raw_config{LegalityMode::RawLegality, 4, 1, 1.0f};
    const TadashiEngineConfig safe_config{LegalityMode::SafeFallback, 4, 1, 1.0f};
    const best::Participant raw = register_tadashi_participant(registry, raw_config, fingerprint_value);
    const best::Participant safe = register_tadashi_participant(registry, safe_config, fingerprint_value);
    expect(raw.id.value != safe.id.value, "the two League modes have different participant ids");
    expect(raw.family == std::string(kTadashiRegistryId), "participant uses the registry id");

    bool threw = false;
    try {
        (void)register_tadashi_participant(registry, raw_config, fingerprint_value);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "duplicate participant registration is rejected");

    TadashiEngine raw_engine(network, raw_config);
    TadashiEngine safe_engine(network, safe_config);
    runtime::MatchLimits limits;
    limits.max_plies = 40;
    const TadashiLeagueRun run =
        run_tadashi_league({TadashiLeagueEntrant{raw, &raw_engine}, TadashiLeagueEntrant{safe, &safe_engine}},
                           league::SchedulerOptions{}, limits, Position::startpos());
    expect(!run.games.empty(), "league plays at least one game");
    expect(!run.registry_text.empty(), "league stores the registry");
    for (const TadashiLeagueGame& game : run.games) {
        if (game.black_id == safe.id.value) {
            expect(game.black_illegal == 0, "safe fallback never emits an illegal move as black");
        }
        if (game.white_id == safe.id.value) {
            expect(game.white_illegal == 0, "safe fallback never emits an illegal move as white");
        }
    }
}

// {
//   責務: [test_manifest_and_play_metrics: 公式 manifest が禁止入力を宣言し、棋譜の振る舞い指標が手数と整合する],
//   戻り値: [なし]
// }
void test_manifest_and_play_metrics() {
    const OfficialManifest& manifest = tadashi_official_manifest();
    expect(manifest.author == "Tomiya", "manifest keeps the author notation");
    expect(manifest.reward == "legal=+1, illegal=-1 only", "manifest reward is legality only");
    expect(std::find(manifest.forbidden_inputs.begin(), manifest.forbidden_inputs.end(), "explicit_movement_rule") !=
               manifest.forbidden_inputs.end(),
           "manifest forbids explicit movement rules");

    const Position start = Position::startpos();
    std::vector<Move> moves;
    Position position = start;
    for (int i = 0; i < 12; ++i) {
        const std::vector<Move> legal = generate_legal_moves(position);
        if (legal.empty()) {
            break;
        }
        moves.push_back(legal.front());
        position = position.after_move(legal.front());
    }
    const PlayMetrics metrics = summarize_play(start, moves);
    expect(metrics.plies == moves.size(), "play metrics count every ply");
    expect(metrics.capture_rate >= 0.0 && metrics.capture_rate <= 1.0, "capture rate is a rate");
}

/*
{
  "責務": { "test_terminal_and_side_edge_cases": "合法手が無い局面（空候補）を Engine が提案なしで記録し、先後の反転で観測が変わることを確かめる" },
  "処理": [
    "手番の白の玉が 9a で詰んでいる局面を組み、前提として合法手が無いことを検査する",
    "SafeFallback の search が no_legal_moves を返し、提案数と fallback が増えないことを確かめる",
    "盤面は同じで手番だけ反対の局面は、観測の特徴量が変わることを確かめる"
  ],
  "戻り値": { "なし": "失敗は expect で終了する" }
}
*/
void test_terminal_and_side_edge_cases() {
    const Position mated = Position::from_sfen("k7R/1G7/RP7/9/9/9/9/9/8K w - 1");
    expect(generate_legal_moves(mated).empty(), "the fixture position has no legal moves");

    const LegalityNetwork network(NetworkConfig{8, 9, 0.1f});
    TadashiEngine safe(network, TadashiEngineConfig{LegalityMode::SafeFallback, 3, 1, 1.0f});
    const SearchResult result = safe.search(mated, SearchLimits{});
    expect(result.info == "no_legal_moves", "a position without legal moves returns no move");
    expect(result.nodes == 0, "a position without legal moves costs no proposal");
    expect(safe.telemetry().searches == 1 && safe.telemetry().proposals == 0 && safe.telemetry().fallbacks == 0,
           "a position without legal moves is recorded as a search only");

    const Position flipped = Position::from_sfen("k7R/1G7/RP7/9/9/9/9/9/8K b - 1");
    expect(board_features(mated) != board_features(flipped), "side to move changes the observation");
}

} // namespace

int main() {
    test_vocabulary_roundtrip();
    test_observation_has_no_rule_feature();
    test_reward_is_legality_only();
    test_legal_move_count();
    test_checkpoint_roundtrip();
    test_training_is_deterministic_and_feedback_only();
    test_training_improves_legality();
    test_counterfactual_and_coverage();
    test_engine_modes_and_telemetry();
    test_registry_and_league();
    test_manifest_and_play_metrics();
    test_terminal_and_side_edge_cases();
    std::cout << "tadashi_sanouta_test: 12 groups passed\n";
    return 0;
}
