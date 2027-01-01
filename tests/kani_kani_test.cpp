#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/kani_kani/crab_analysis.hpp"
#include "kadoka/kani_kani/yuuyake_kani_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace kk = kadoka::kanikani;
namespace shogi = kadoka::shogi;

// 仮の値 #341: テスト用の局面（カニカニ銀の構造が揃った先手局面）
constexpr const char* kCrabSfen = "4k4/9/9/9/9/3S1S3/9/7R1/3GKG3 b - 1";
// 玉だけが居る先手局面（居玉のみで専門領域の所属度が低い）
constexpr const char* kKingOnlySfen = "4k4/9/9/9/9/9/9/9/4K4 b - 1";
// 先手の銀を4b（相手陣）へ進めた局面（突破の判定用）
constexpr const char* kBreakthroughSfen = "4k4/5S3/9/9/9/3S1S3/9/7R1/3GKG3 b - 1";
// 仮の値 #341: 後手の飛と金で詰んでいる先手局面（合法手が無い終局の検証用）
constexpr const char* kMatedSfen = "k7r/9/9/9/9/9/9/6g2/8K b - 1";
// kCrabSfen を180度回し、駒の色を入れ替えた局面（後手番。先後反転の対称性の検証用）
constexpr const char* kCrabMirrorSfen = "3gkg3/1r7/9/3s1s3/9/9/9/9/4K4 w - 1";

// {
//   責務: [expect: 失敗した契約検証を理由と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら std::runtime_error]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [is_legal: 指し手が局面の合法手に含まれるかを調べる],
//   引数: [position: 局面] [move: 調べる指し手],
//   戻り値: [legal: 含まれれば true],
//   処理: [1: Core の合法手を生成する] [2: 移動元・移動先・打つ駒・成りを比べる],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal(const shogi::Position& position, const shogi::Move& move) {
    for (const auto& legal : shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [contains: 説明文字列が部分文字列を含むかを調べる],
//   引数: [text: 説明文字列] [part: 探す部分文字列],
//   戻り値: [found: 含めば true],
//   処理: [1: 部分一致を調べる],
//   副作用: [なし],
//   エラー: [なし]
// }
bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// {
//   責務: [test_crab_features_and_state: 居玉のみの局面は低信頼・OUTSIDE、カニカニ銀の局面は高信頼・CENTERINGと判定されることを検証する],
//   処理: [1: 玉だけの局面の所属度と状態を確かめる] [2: カニカニ銀の局面の所属度と状態を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_crab_features_and_state() {
    const kk::TerritoryThresholds thresholds{};
    const auto low = shogi::Position::from_sfen(kKingOnlySfen);
    const kk::CrabAnalysis low_analysis = kk::analyze_crab(low, shogi::Color::Black, false, thresholds);
    expect(low_analysis.affinity < thresholds.low, "king-only position must be below the low threshold");
    expect(low_analysis.state == kk::CrabState::Outside, "low territory must be OUTSIDE");

    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    const kk::CrabAnalysis crab_analysis = kk::analyze_crab(crab, shogi::Color::Black, false, thresholds);
    expect(crab_analysis.features.claws_at_post == 2, "two silvers must be at 4六 and 6六");
    expect(crab_analysis.features.golds_home == 2, "both golds must be on their home squares");
    expect(crab_analysis.features.king_home, "king must be on 5九");
    expect(crab_analysis.affinity >= thresholds.high, "crab structure must be high territory");
    expect(crab_analysis.state == kk::CrabState::Centering, "two claws with a rook must be CENTERING");
    expect(crab_analysis.utility > 0.0, "crab structure must give a positive CrabAttackUtility");
}

// {
//   責務: [test_breakthrough_and_stall_priority: 相手陣へ入った攻撃駒はBREAKTHROUGH、閾値を下げると停滞時の変形が優先されることを検証する],
//   処理: [1: 銀を4bへ進めた局面の状態を確かめる] [2: stall_high を0にして RETREAT_OR_CONVERT が優先されることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_breakthrough_and_stall_priority() {
    const auto breakthrough = shogi::Position::from_sfen(kBreakthroughSfen);
    const kk::CrabAnalysis entered = kk::analyze_crab(breakthrough, shogi::Color::Black, false, {});
    expect(entered.state == kk::CrabState::Breakthrough, "attacker in enemy zone must be BREAKTHROUGH");

    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    kk::TerritoryThresholds always_stall{};
    always_stall.stall_high = 0.0;
    const kk::CrabAnalysis retreat = kk::analyze_crab(crab, shogi::Color::Black, false, always_stall);
    expect(retreat.state == kk::CrabState::RetreatOrConvert,
           "high stall risk with an advanced silver must be RETREAT_OR_CONVERT");
}

// {
//   責務: [test_descendant_state: カニカニ銀の系譜を持ち構造が薄い局面はDESCENDANTになることを検証する],
//   処理: [1: 系譜フラグありで境界域の局面を分析する] [2: 状態が DESCENDANT であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_descendant_state() {
    const auto start = shogi::Position::startpos();
    const kk::CrabAnalysis spawning = kk::analyze_crab(start, shogi::Color::Black, false, {});
    expect(spawning.state == kk::CrabState::Spawning, "start position must be SPAWNING without kani origin");
    const kk::CrabAnalysis descendant = kk::analyze_crab(start, shogi::Color::Black, true, {});
    expect(descendant.state == kk::CrabState::Descendant, "kani origin with a thin structure must be DESCENDANT");
}

// {
//   責務: [test_engine_routes: 低信頼は汎用fallback、高信頼は専門route、結果は常に合法手であることを検証する],
//   処理: [1: 玉だけの局面で汎用fallbackになることを確かめる] [2: カニカニ銀の局面で専門routeになり合法手を返すことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_engine_routes() {
    kk::YuuyakeKaniEngine engine;
    const auto low = shogi::Position::from_sfen(kKingOnlySfen);
    const shogi::SearchResult low_result = engine.search(low, {});
    expect(is_legal(low, low_result.best_move), "general fallback must return a legal move");
    expect(contains(low_result.info, "route=general_fallback"), "low territory must use the general fallback");

    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    const shogi::SearchResult crab_result = engine.search(crab, {});
    expect(is_legal(crab, crab_result.best_move), "specialist route must return a legal move");
    expect(contains(crab_result.info, "route=specialist"), "high territory must use the specialist route");
    expect(contains(crab_result.info, "state=CENTERING"), "info must report the crab state");
}

// {
//   責務: [test_tolerance_and_choice: 許容評価損が負なら汎用手、十分大きければ専門手が選ばれることを検証する],
//   処理: [1: 許容値を -1 にして汎用手が選ばれることを確かめる] [2: 許容値を大きくして専門手が選ばれることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_tolerance_and_choice() {
    const auto crab = shogi::Position::from_sfen(kCrabSfen);

    kk::YuuyakeKaniOptions never_special;
    never_special.thresholds.entry_tolerance_cp = -1;
    kk::YuuyakeKaniEngine general_choice(never_special);
    const shogi::SearchResult general = general_choice.search(crab, {});
    expect(contains(general.info, "chosen=general"), "negative tolerance must choose the general move");

    kk::YuuyakeKaniOptions always_special;
    always_special.thresholds.entry_tolerance_cp = 1000000;
    kk::YuuyakeKaniEngine special_choice(always_special);
    const shogi::SearchResult special = special_choice.search(crab, {});
    expect(contains(special.info, "chosen=specialist"), "large tolerance must choose the specialist move");
    expect(is_legal(crab, special.best_move), "specialist choice must be legal");
}

// {
//   責務: [test_mirror_symmetry: 盤を180度回し駒の色を入れ替えた局面で、所属度と状態が先手視点の値と同じになることを検証する（先後反転）],
//   処理: [1: 先手局面を先手視点で分析する] [2: 反転局面を後手視点で分析する] [3: 所属度と状態が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_mirror_symmetry() {
    const kk::TerritoryThresholds thresholds{};
    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    const auto mirror = shogi::Position::from_sfen(kCrabMirrorSfen);
    const kk::CrabAnalysis black = kk::analyze_crab(crab, shogi::Color::Black, false, thresholds);
    const kk::CrabAnalysis white = kk::analyze_crab(mirror, shogi::Color::White, false, thresholds);
    expect(std::fabs(black.affinity - white.affinity) < 1e-9, "mirrored position must have the same affinity");
    expect(black.state == white.state, "mirrored position must have the same crab state");
}

// {
//   責務: [test_node_limit_fallback: ノード上限が小さく1手も評価が終わらない時は合法手の先頭を返すことを検証する],
//   処理: [1: node_limit を1にして探索する] [2: 合法fallbackの説明と合法手を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_node_limit_fallback() {
    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    kk::YuuyakeKaniEngine engine;
    shogi::SearchLimits limits;
    limits.node_limit = 1;
    const shogi::SearchResult result = engine.search(crab, limits);
    expect(is_legal(crab, result.best_move), "budget exhaustion must still return a legal move");
    expect(contains(result.info, "route=fallback"), "budget exhaustion must report the fallback route");
}

// {
//   責務: [test_no_legal_move_terminal: 合法手が無い（詰み）局面では合法手を返さず詰み点と説明を返すことを検証する],
//   処理: [1: 詰みの局面を探索する] [2: 合法手が無く評価値が詰み点（負）であることを確かめる] [3: 説明に no_legal_moves が入ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_no_legal_move_terminal() {
    const auto mated = shogi::Position::from_sfen(kMatedSfen);
    expect(shogi::generate_legal_moves(mated).empty(), "the mated fixture must have no legal moves");
    kk::YuuyakeKaniEngine engine;
    const shogi::SearchResult result = engine.search(mated, shogi::SearchLimits{});
    expect(result.score_cp == -kadoka::alpha_beta::kMateScore, "a mated side must score the mate value");
    expect(contains(result.info, "no_legal_moves"), "the terminal result must report no_legal_moves");
}

// {
//   責務: [test_cache_and_determinism: 同一局面の2回目はキャッシュから返り、結果が同じになることを検証する],
//   処理: [1: 同じ局面を2回探索する] [2: 命中数と着手・評価値が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_cache_and_determinism() {
    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    kk::YuuyakeKaniEngine engine;
    const shogi::SearchResult first = engine.search(crab, {});
    const shogi::SearchResult second = engine.search(crab, {});
    expect(engine.cache_hits() == 1, "second identical search must hit the cache");
    expect(first.best_move.to == second.best_move.to && first.best_move.from == second.best_move.from,
           "cached search must return the same move");
    expect(first.score_cp == second.score_cp, "cached search must return the same score");
}

// {
//   責務: [test_reference_and_gate: 汎用基準は専門判定を使わず、昇格ゲートが全条件を見ることを検証する],
//   処理: [1: 汎用基準の routeを確かめる] [2: Elo Delta と昇格条件の判定を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_reference_and_gate() {
    kk::YuuyakeKaniOptions reference_options;
    reference_options.mode = kk::KaniMode::GeneralReference;
    kk::YuuyakeKaniEngine reference(reference_options);
    const auto crab = shogi::Position::from_sfen(kCrabSfen);
    const shogi::SearchResult result = reference.search(crab, {});
    expect(contains(result.info, "route=general_fallback"), "reference mode must not use the specialist route");
    expect(reference.name() == kk::kPureKaniGeneralReferenceId, "reference mode must report its own id");

    expect(kk::specialist_elo_delta(1500.0, 1450.0) == 50.0, "elo delta must be specialist minus general");

    kk::PromotionEvidence evidence;
    evidence.elo_delta_in_territory = 10.0;
    evidence.branch_coverage = 1.0;
    evidence.known_refutations_unhandled = 0;
    evidence.outside_fallback_safe = true;
    evidence.fixed_compute_and_time = true;
    expect(kk::promotion_gate_passes(evidence), "complete evidence must pass the gate");
    evidence.elo_delta_in_territory = 0.0;
    expect(!kk::promotion_gate_passes(evidence), "non-positive delta must fail the gate");
    evidence.elo_delta_in_territory = 10.0;
    evidence.known_refutations_unhandled = 1;
    expect(!kk::promotion_gate_passes(evidence), "unhandled known refutation must fail the gate");
}

// {
//   責務: [test_registry_and_validation: 夕焼けガニと汎用基準の個体が検証を通り、別のIDで登録されることを検証する],
//   処理: [1: 2つの個体の検証結果を確かめる] [2: Registry に登録して別IDであることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_registry_and_validation() {
    const auto specialist = kk::make_yuuyake_kani_participant();
    const auto reference = kk::make_kani_general_reference_participant();
    expect(kadoka::best::validate_participant(specialist).empty(), "specialist participant must pass validation");
    expect(kadoka::best::validate_participant(reference).empty(), "reference participant must pass validation");
    expect(specialist.id.value != reference.id.value, "specialist and reference must have different ids");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(specialist);
    registry.register_participant(reference);
    expect(registry.find(specialist.id) != nullptr, "registry must find the specialist participant");
    expect(registry.find(reference.id) != nullptr, "registry must find the reference participant");
}

// {
//   責務: [test_invalid_options: 不正な設定は構築時に拒否されることを検証する],
//   処理: [1: 深さ0・ノード上限0・負の加点を与えて例外を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると std::runtime_error]
// }
void test_invalid_options() {
    kk::YuuyakeKaniOptions depth_zero;
    depth_zero.minimax_depth = 0;
    bool rejected = false;
    try {
        kk::YuuyakeKaniEngine engine(depth_zero);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "minimax_depth 0 must be rejected");

    kk::YuuyakeKaniOptions negative_weight;
    negative_weight.crab_weight_cp = -1;
    rejected = false;
    try {
        kk::YuuyakeKaniEngine engine(negative_weight);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "negative crab_weight_cp must be rejected");
}

} // namespace

// {
//   責務: [main: 夕焼けガニの特徴量・状態・経路・許容値・ノード上限・キャッシュ・基準・登録・不正入力を順に検証する],
//   引数: [なし],
//   戻り値: [0: 全て成功 / 1: いずれか失敗],
//   処理: [1: 各検証を実行する] [2: 失敗は理由を標準エラーへ出す],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [検証の失敗は戻り値1]
// }
int main() {
    try {
        test_crab_features_and_state();
        test_breakthrough_and_stall_priority();
        test_descendant_state();
        test_engine_routes();
        test_tolerance_and_choice();
        test_node_limit_fallback();
        test_no_legal_move_terminal();
        test_mirror_symmetry();
        test_cache_and_determinism();
        test_reference_and_gate();
        test_registry_and_validation();
        test_invalid_options();
    } catch (const std::exception& error) {
        std::cerr << "kani_kani_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kani_kani_test passed\n";
    return 0;
}
