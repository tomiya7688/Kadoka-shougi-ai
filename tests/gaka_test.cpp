/* {
  "責務": "kadoka_gaka_test: Gaka の描画契約・ArtScore・Free/Target 選択・ArtProgress・軌跡探索・reward-hacking telemetry・作品 artifact の範囲と決定性を検証する",
  "依存": "kadoka_shogi_gaka"
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/gaka/art_benchmark.hpp"
#include "kadoka/gaka/art_evaluator.hpp"
#include "kadoka/gaka/art_guard.hpp"
#include "kadoka/gaka/art_selector.hpp"
#include "kadoka/gaka/art_trajectory_search.hpp"
#include "kadoka/gaka/artwork_artifact.hpp"
#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/gaka/gaka_participant.hpp"
#include "kadoka/gaka/reward_hacking_telemetry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::gaka::ArtEvaluatorConfig;
using kadoka::gaka::ArtImage;
using kadoka::gaka::ArtworkIntent;
using kadoka::gaka::ArtworkRecorder;
using kadoka::gaka::PaintingMode;
using kadoka::gaka::RenderPreset;
using kadoka::gaka::RewardHackingMonitor;
using kadoka::gaka::RewardHackingThresholds;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// 検査の件数
int g_checks = 0;

/* {
  "責務": "require: 条件を検査し、満たさなければ例外にする",
  "処理": ["1: 件数を数える", "2: 条件が偽なら runtime_error を投げる"],
  "引数": ["condition: 満たすべき条件", "message: 失敗時の説明"],
  "戻り値": "なし",
  "副作用": "検査の件数を増やす",
  "エラー": "条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの値がほぼ等しいかを判定する",
  "引数": ["a: 比較する値", "b: 比較する値", "tolerance: 許容差"],
  "戻り値": "差が許容差以内なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "best_art_score_over_legal_moves: 合法手の手後 ArtScore の最大を総当たりで求める（検査用の基準）",
  "処理": ["1: 合法手を列挙する", "2: 各手の後の ArtScore を求める", "3: 最大を返す"],
  "引数": ["position: 局面", "preset: 描画 preset", "config: 絵評価器の設定"],
  "戻り値": "最大の ArtScore",
  "副作用": "なし",
  "エラー": "なし"
} */
double best_art_score_over_legal_moves(const Position& position, RenderPreset preset,
                                       const ArtEvaluatorConfig& config) {
    double best = -1.0;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        const double score = kadoka::gaka::art_score_of_position(position.after_move(move), preset, config).score;
        if (score > best)
            best = score;
    }
    return best;
}

/* {
  "責務": "test_renderer_contract: 描画の決定性・添字・preset の値を検証する",
  "処理": ["1: 初期局面の占有数を数える", "2: 同じ入力で2回描いて一致を確かめる", "3: preset 識別子が空でなく互いに異なることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_renderer_contract() {
    const Position start = Position::startpos();
    const ArtImage occupancy = kadoka::gaka::render_board_art(start, RenderPreset::OccupancyMap);
    int occupied = 0;
    for (const double ink : occupancy.ink)
        if (ink > 0.5)
            ++occupied;
    require(occupied == 40, "startpos must have 40 occupied cells in OccupancyMap");

    const ArtImage again = kadoka::gaka::render_board_art(start, RenderPreset::OccupancyMap);
    require(again.ink == occupancy.ink && again.tone == occupancy.tone, "rendering must be deterministic");

    // 手番の色調は OwnershipContrast で確かめる（OccupancyMap の tone は 0）
    require(near(occupancy.tone[static_cast<std::size_t>(kadoka::gaka::art_image_index(1, 7))], 0.0),
            "OccupancyMap tone must be 0");
    const ArtImage ownership = kadoka::gaka::render_board_art(start, RenderPreset::OwnershipContrast);
    // 先手の歩は (1,7) にあり、tone は +1。後手の歩は (1,3) にあり、tone は -1
    require(near(ownership.tone[static_cast<std::size_t>(kadoka::gaka::art_image_index(1, 7))], 1.0),
            "black pawn must have tone +1");
    require(near(ownership.tone[static_cast<std::size_t>(kadoka::gaka::art_image_index(1, 3))], -1.0),
            "white pawn must have tone -1");

    // 全 preset が描け、識別子は互いに異なる
    const RenderPreset presets[] = {RenderPreset::LiteralShogiBoard, RenderPreset::AbstractGeometry,
                                    RenderPreset::OccupancyMap,      RenderPreset::PieceWeightMap,
                                    RenderPreset::OwnershipContrast, RenderPreset::PromotionAccent};
    for (std::size_t i = 0; i < std::size(presets); ++i) {
        static_cast<void>(kadoka::gaka::render_board_art(start, presets[i]));
        require(!kadoka::gaka::preset_id(presets[i]).empty(), "preset id must not be empty");
        for (std::size_t j = i + 1; j < std::size(presets); ++j)
            require(kadoka::gaka::preset_id(presets[i]) != kadoka::gaka::preset_id(presets[j]),
                    "preset ids must differ");
    }
}

/* {
  "責務": "test_evaluator: ArtScore の空盤・範囲・設定検査・対称性を検証する",
  "処理": ["1: 空盤は空フラグと点数0", "2: 初期局面は [0,1] の点数", "3: 不正な設定を拒否する", "4: 初期局面は左右対称"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_evaluator() {
    const ArtEvaluatorConfig config{};
    const Position empty = Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1");
    const auto empty_result = kadoka::gaka::art_score_of_position(empty, RenderPreset::PieceWeightMap, config);
    require(empty_result.empty && near(empty_result.score, 0.0), "empty board must score 0 and be flagged");

    const auto start_result =
        kadoka::gaka::art_score_of_position(Position::startpos(), RenderPreset::PieceWeightMap, config);
    require(!start_result.empty, "startpos must not be empty");
    require(start_result.score >= 0.0 && start_result.score <= 1.0, "score must be in [0,1]");

    // 初期局面は占有が左右対称（飛車と角の種類は非対称）なので、占有画像の対称度は 1
    const auto occupancy_features = kadoka::gaka::extract_art_features(
        kadoka::gaka::render_board_art(Position::startpos(), RenderPreset::OccupancyMap));
    require(near(occupancy_features.symmetry, 1.0), "startpos occupancy must be left-right symmetric");
    const auto symmetric_pair = kadoka::gaka::art_score_of_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"),
                                                                    RenderPreset::PieceWeightMap, config);
    require(near(symmetric_pair.features.symmetry, 1.0), "a centred symmetric position must have symmetry 1");

    ArtEvaluatorConfig negative = config;
    negative.weights.balance = -0.1;
    bool rejected = false;
    try {
        kadoka::gaka::validate_art_evaluator_config(negative);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative weight must be rejected");

    ArtEvaluatorConfig zero{};
    zero.weights = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    rejected = false;
    try {
        kadoka::gaka::validate_art_evaluator_config(zero);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero weight sum must be rejected");

    ArtEvaluatorConfig out_of_range{};
    out_of_range.negative_space_target = 1.5;
    rejected = false;
    try {
        kadoka::gaka::validate_art_evaluator_config(out_of_range);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative_space_target outside [0,1] must be rejected");
}

/* {
  "責務": "test_selectors: Free と Target の選択、意図の検査、ArtProgress を検証する",
  "処理": ["1: Free は総当たりの最大と一致する", "2: Target は目標を作った手を選び類似度1になる", "3: 意図の不整合を拒否する", "4: ArtProgress の差が一致する"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_selectors() {
    const ArtEvaluatorConfig config{};
    const Position start = Position::startpos();
    const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(start);

    const auto free_selection = kadoka::gaka::select_free_painting(start, RenderPreset::PieceWeightMap, config);
    require(free_selection.move.has_value(), "free selection must pick a move");
    require(free_selection.candidates == moves.size(), "candidate count must equal legal move count");
    require(free_selection.reason == "selected", "free selection reason must be selected");
    require(near(free_selection.value, best_art_score_over_legal_moves(start, RenderPreset::PieceWeightMap, config)),
            "free selection must reach the brute-force maximum");

    // 目標 = 最初の合法手の後の画像。Target 選択はその手を選び類似度 1 になる
    const Move target_move = moves.front();
    ArtworkIntent target_intent;
    target_intent.mode = PaintingMode::Target;
    target_intent.target_id = "first-move";
    target_intent.target = kadoka::gaka::render_board_art(start.after_move(target_move), RenderPreset::PieceWeightMap);
    const auto target_selection =
        kadoka::gaka::select_target_painting(start, RenderPreset::PieceWeightMap, target_intent, config);
    require(target_selection.move.has_value(), "target selection must pick a move");
    require(near(target_selection.value, 1.0) && target_selection.similarity.has_value() &&
                near(*target_selection.similarity, 1.0),
            "target selection must reach similarity 1 when the target is a reachable image");

    // 意図の不整合
    bool rejected = false;
    try {
        ArtworkIntent broken;
        broken.mode = PaintingMode::Target;
        broken.target_id = "x";
        static_cast<void>(kadoka::gaka::select_target_painting(start, RenderPreset::PieceWeightMap, broken, config));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Target intent without an image must be rejected");

    rejected = false;
    try {
        ArtworkIntent broken;
        broken.mode = PaintingMode::Free;
        broken.target = target_intent.target;
        kadoka::gaka::validate_artwork_intent(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Free intent with an image must be rejected");

    // ArtProgress: Free の差は後と前の ArtScore の差、Target の完成度は類似度の差
    const auto free_progress =
        kadoka::gaka::compute_art_progress(start, target_move, RenderPreset::PieceWeightMap, config, nullptr);
    const double before = kadoka::gaka::art_score_of_position(start, RenderPreset::PieceWeightMap, config).score;
    const double after =
        kadoka::gaka::art_score_of_position(start.after_move(target_move), RenderPreset::PieceWeightMap, config).score;
    require(near(free_progress.art_progress, after - before), "art_progress must be after minus before");
    require(!free_progress.completion.has_value(), "Free progress must not report completion");

    const auto target_progress =
        kadoka::gaka::compute_art_progress(start, target_move, RenderPreset::PieceWeightMap, config, &target_intent);
    require(target_progress.completion.has_value() && near(*target_progress.similarity_after, 1.0),
            "target progress must reach similarity 1 after the target move");
    require(near(*target_progress.completion, 1.0 - *target_progress.similarity_before),
            "completion must be similarity after minus before");
}

/* {
  "責務": "test_trajectory: 軌跡探索の1手読みと予算・深さの検査を検証する",
  "処理": ["1: 1手読みは Free の最大と一致する", "2: 予算が小さいと node_limit で止まる", "3: 深さ0は拒否する", "4: 十分な予算なら読み切る"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_trajectory() {
    const ArtEvaluatorConfig config{};
    const Position start = Position::startpos();
    const auto value = [&config](const Position& position) {
        return kadoka::gaka::art_score_of_position(position, RenderPreset::PieceWeightMap, config).score;
    };

    kadoka::gaka::TrajectorySearchConfig one_ply;
    one_ply.depth = 1;
    const auto one = kadoka::gaka::search_art_trajectory(start, value, one_ply);
    require(one.best.has_value(), "1-ply search must pick a move");
    require(near(one.value, best_art_score_over_legal_moves(start, RenderPreset::PieceWeightMap, config)),
            "1-ply trajectory must equal the free selection maximum");
    require(one.stop_reason == "depth_complete", "1-ply search must complete");

    kadoka::gaka::TrajectorySearchConfig small;
    small.depth = 2;
    small.node_limit = 5;
    const auto limited = kadoka::gaka::search_art_trajectory(start, value, small);
    require(limited.best.has_value() && limited.stop_reason == "node_limit",
            "small node budget must stop at node_limit and still pick a move");

    kadoka::gaka::TrajectorySearchConfig deep;
    deep.depth = 2;
    deep.node_limit = 100000;
    const auto complete = kadoka::gaka::search_art_trajectory(start, value, deep);
    require(complete.stop_reason == "depth_complete", "large budget must read to the full depth");

    kadoka::gaka::TrajectorySearchConfig invalid;
    invalid.depth = 0;
    bool rejected = false;
    try {
        static_cast<void>(kadoka::gaka::search_art_trajectory(start, value, invalid));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "depth 0 must be rejected");
}

/* {
  "責務": "test_telemetry: reward-hacking の検出（空盤・固定構図・対称のみ・一極集中）と構図ハッシュの決定性を検証する",
  "処理": ["1: 空盤に近い局面は too_empty", "2: 同じ構図が現在より前に3回出た4回目の観測は fixed_composition（3回目までは未検出）", "3: repeat_limit 1 では初回は未検出、2回目から fixed_composition", "4: 対称の連続は mirror_only", "5: 一極集中は concentrated", "6: 閾値不正を拒否する"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_telemetry() {
    const Position sparse = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    RewardHackingMonitor sparse_monitor;
    sparse_monitor.observe(sparse);
    require(sparse_monitor.report().too_empty && sparse_monitor.report().flagged,
            "a board with two pieces must be flagged as too_empty");

    RewardHackingMonitor repeat_monitor(RewardHackingThresholds{});
    const Position start = Position::startpos();
    for (int i = 0; i < 3; ++i)
        repeat_monitor.observe(start);
    require(!repeat_monitor.report().fixed_composition && repeat_monitor.report().repeat_count == 2,
            "the third identical composition has two earlier occurrences and must not be flagged yet");
    repeat_monitor.observe(start);
    require(repeat_monitor.report().fixed_composition && repeat_monitor.report().repeat_count == 3,
            "the fourth identical composition must be flagged as fixed_composition");

    // repeat_limit 1 は「過去に1回以上出た構図」。初回の観測は今の観測を数えないので未検出になる
    RewardHackingThresholds once{};
    once.repeat_limit = 1;
    RewardHackingMonitor first_monitor(once);
    first_monitor.observe(start);
    require(!first_monitor.report().fixed_composition && first_monitor.report().repeat_count == 0,
            "with repeat_limit 1 the first observation must not be flagged as fixed_composition");
    first_monitor.observe(start);
    require(first_monitor.report().fixed_composition, "with repeat_limit 1 the second observation must be flagged");

    RewardHackingMonitor mirror_monitor;
    for (int i = 0; i < 4; ++i)
        mirror_monitor.observe(start);
    require(mirror_monitor.report().mirror_only, "a mirror streak of 4 must be flagged as mirror_only");

    const Position clustered = Position::from_sfen("ppp6/ppp6/ppp6/9/9/9/9/9/4K4 b - 1");
    RewardHackingThresholds loose;
    loose.concentration_limit = 0.85;
    RewardHackingMonitor cluster_monitor(loose);
    cluster_monitor.observe(clustered);
    require(cluster_monitor.report().concentrated, "pieces packed in one 3x3 window must be concentrated");

    require(kadoka::gaka::composition_hash(start) == kadoka::gaka::composition_hash(start),
            "composition hash must be deterministic");
    require(kadoka::gaka::composition_hash(start) != kadoka::gaka::composition_hash(sparse),
            "different compositions must hash differently");

    RewardHackingThresholds broken;
    broken.repeat_limit = 0;
    bool rejected = false;
    try {
        RewardHackingMonitor invalid(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "repeat_limit 0 must be rejected");
}

/* {
  "責務": "test_artifact: 作品 artifact の記録順・JSON の内容・未開始の拒否を検証する",
  "処理": ["1: 未開始の record は拒否", "2: 1手記録した作品の手数と制作過程の長さを確かめる", "3: JSON に識別子と SFEN が含まれ、引用符が逃げられていることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_artifact() {
    const ArtEvaluatorConfig config{};
    ArtworkIntent intent;
    intent.mode = PaintingMode::Target;
    intent.target_id = "quote\"id";
    const Position start = Position::startpos();
    intent.target = kadoka::gaka::render_board_art(start, RenderPreset::PieceWeightMap);

    ArtworkRecorder recorder(RenderPreset::PieceWeightMap, config, intent);
    bool rejected = false;
    try {
        recorder.record(start, 0.0);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "record before start must be rejected");

    recorder.start(start);
    const Move move = kadoka::shogi::generate_legal_moves(start).front();
    const Position after = start.after_move(move);
    recorder.record(after, 0.25);
    const auto artwork = recorder.finish("game-1");
    require(artwork.move_count == 1 && artwork.progress_sfens.size() == 2 && artwork.art_progress_curve.size() == 1,
            "one recorded move must give one curve point and two progress boards");
    require(artwork.mode == "target" && artwork.target_id.has_value(), "target artwork must keep its target id");

    const std::string json = kadoka::gaka::artwork_to_json(artwork);
    require(json.find("\"game_id\":\"game-1\"") != std::string::npos, "JSON must contain the game id");
    require(json.find("quote\\\"id") != std::string::npos, "JSON must escape quotes in the target id");
    require(json.find(after.to_sfen()) != std::string::npos, "JSON must contain the final position SFEN");
    require(json.find("\"art_progress_curve\":[0.25]") != std::string::npos, "JSON must contain the curve");
}

/* {
  "責務": "same_move: 2 つの手が同じ手（移動元・移動先・打つ駒・成り）かを比べる",
  "処理": ["1: 移動元の有無と値を比べる", "2: 移動先・打つ駒・成りを比べる"],
  "引数": ["a: 比べる手", "b: 比べる手"],
  "戻り値": "同じ手なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {
  "責務": "test_control_preset: ControlFieldArt の識別子・決定性・値の範囲を検証する",
  "処理": ["1: 識別子が control_field_art_v1 であることを確かめる", "2: 初期局面を2回描いて一致を確かめる", "3: ink は 0・0.5・1 のいずれか、tone は -1・0・1 のいずれかであることを確かめる", "4: 利きの無い空盤（駒無し）は全マス ink 0 になることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_control_preset() {
    require(kadoka::gaka::preset_id(RenderPreset::ControlFieldArt) == "control_field_art_v1",
            "ControlFieldArt identifier must be control_field_art_v1");
    const Position start = Position::startpos();
    const ArtImage first = kadoka::gaka::render_board_art(start, RenderPreset::ControlFieldArt);
    const ArtImage second = kadoka::gaka::render_board_art(start, RenderPreset::ControlFieldArt);
    require(first.ink == second.ink && first.tone == second.tone, "ControlFieldArt rendering must be deterministic");

    bool values_ok = true;
    int controlled = 0;
    for (std::size_t i = 0; i < kadoka::gaka::kArtCellCount; ++i) {
        const double ink = first.ink[i];
        const double tone = first.tone[i];
        if (!(ink == 0.0 || ink == 0.5 || ink == 1.0) || !(tone == -1.0 || tone == 0.0 || tone == 1.0))
            values_ok = false;
        if (ink > 0.0)
            ++controlled;
    }
    require(values_ok, "ControlFieldArt ink must be 0, 0.5 or 1 and tone must be -1, 0 or 1");
    require(controlled > 0, "startpos must have controlled squares in ControlFieldArt");

    const Position empty = Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1");
    const ArtImage blank = kadoka::gaka::render_board_art(empty, RenderPreset::ControlFieldArt);
    bool all_zero = true;
    for (const double ink : blank.ink) {
        if (ink != 0.0)
            all_zero = false;
    }
    require(all_zero, "an empty board must have no control in ControlFieldArt");
}

/* {
  "責務": "test_guard: ガード preset（GAKA_PURE・GAKA_NEAR_EQUAL）の選択・候補数・入力検査を検証する",
  "処理": ["1: Pure が Free の選択と同じ手・点数になることを確かめる", "2: NearEqual で epsilon 0 のとき将棋値の最大の手だけが候補になることを確かめる", "3: epsilon が十分大きいとき全合法手が候補になることを確かめる", "4: 将棋値関数の欠落・負の epsilon・有限でない値を拒否することを確かめる", "5: preset 名が互いに異なることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_guard() {
    using kadoka::gaka::StrengthGuard;
    const ArtEvaluatorConfig config{};
    const Position start = Position::startpos();
    const std::vector<Move> moves = kadoka::shogi::generate_legal_moves(start);

    const auto pure = kadoka::gaka::select_guarded_painting(start, RenderPreset::PieceWeightMap, config,
                                                            StrengthGuard::Pure, 0.0, nullptr);
    const auto free_selection = kadoka::gaka::select_free_painting(start, RenderPreset::PieceWeightMap, config);
    require(pure.selection.move.has_value() && same_move(*pure.selection.move, *free_selection.move),
            "GAKA_PURE must pick the same move as Free Painting");
    require(near(pure.selection.art_score, free_selection.art_score), "GAKA_PURE must keep the same ArtScore");
    require(pure.guard_candidates == moves.size(), "GAKA_PURE must treat every legal move as a candidate");

    // 将棋値は先頭の合法手だけ 1、他は 0 にする。epsilon 0 なら候補はその手だけになる
    const Move favored = moves.front();
    const kadoka::gaka::ShogiValueFn only_first = [&favored](const Position&, const Move& move) {
        return same_move(move, favored) ? 1.0 : 0.0;
    };
    const auto strict = kadoka::gaka::select_guarded_painting(start, RenderPreset::PieceWeightMap, config,
                                                              StrengthGuard::NearEqual, 0.0, only_first);
    require(strict.guard_candidates == 1, "epsilon 0 must keep only the shogi best move");
    require(strict.selection.move.has_value() && same_move(*strict.selection.move, favored),
            "NearEqual with epsilon 0 must pick the shogi best move");

    const auto loose = kadoka::gaka::select_guarded_painting(start, RenderPreset::PieceWeightMap, config,
                                                             StrengthGuard::NearEqual, 2.0, only_first);
    require(loose.guard_candidates == moves.size(), "a large epsilon must keep every legal move");

    bool rejected = false;
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::select_guarded_painting(
            start, RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 0.0, nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NearEqual without a shogi value function must be rejected");

    rejected = false;
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::select_guarded_painting(
            start, RenderPreset::PieceWeightMap, config, StrengthGuard::Pure, -0.1, nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a negative epsilon must be rejected");

    rejected = false;
    const kadoka::gaka::ShogiValueFn not_finite = [](const Position&, const Move&) {
        return std::numeric_limits<double>::quiet_NaN();
    };
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::select_guarded_painting(
            start, RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 0.0, not_finite);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a non-finite shogi value must be rejected");

    require(kadoka::gaka::guard_preset_name(StrengthGuard::Pure) == "GAKA_PURE" &&
                kadoka::gaka::guard_preset_name(StrengthGuard::NearEqual) == "GAKA_NEAR_EQUAL",
            "guard preset names must be GAKA_PURE and GAKA_NEAR_EQUAL");
}

/* {
  "責務": "test_benchmark: Rating の推定・OFF 比較・対照との比較の入口を検証する",
  "処理": ["1: 引き分けだけの結果は相手と同じ Rating になることを確かめる", "2: 勝ちは相手より高く、負けは低くなることを確かめる", "3: OFF 比較の平均・勝ち数・件数不一致の拒否を確かめる", "4: 選んだ手は対照（合法手の一様平均）以上になることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_benchmark() {
    using kadoka::gaka::GameOutcome;
    const std::vector<GameOutcome> draws = {GameOutcome::Draw, GameOutcome::Draw};
    require(near(kadoka::gaka::estimate_rating(draws, 1500.0), 1500.0), "draws only must estimate the opponent rating");
    require(kadoka::gaka::estimate_rating({GameOutcome::Win, GameOutcome::Win}, 1500.0) > 1500.0,
            "wins must raise the estimated rating");
    require(kadoka::gaka::estimate_rating({GameOutcome::Loss, GameOutcome::Loss}, 1500.0) < 1500.0,
            "losses must lower the estimated rating");
    bool rejected = false;
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::estimate_rating({}, 1500.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty outcomes must be rejected");

    const auto comparison = kadoka::gaka::compare_on_off({1.0, 2.0, 3.0}, {1.0, 1.0, 5.0});
    require(near(comparison.mean_on, 2.0) && near(comparison.mean_off, 7.0 / 3.0),
            "OFF comparison must report the mean scores");
    require(near(comparison.mean_delta, -1.0 / 3.0), "OFF comparison must report the mean delta");
    require(comparison.on_better == 1 && comparison.off_better == 1 && comparison.equal == 1,
            "OFF comparison must count better and equal positions");
    rejected = false;
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::compare_on_off({1.0}, {1.0, 2.0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "OFF comparison with different sizes must be rejected");

    const ArtEvaluatorConfig config{};
    const Position start = Position::startpos();
    const auto selection = kadoka::gaka::select_free_painting(start, RenderPreset::PieceWeightMap, config);
    const auto control = kadoka::gaka::evaluate_against_control(start, RenderPreset::PieceWeightMap, config, selection);
    require(control.legal_moves == kadoka::shogi::generate_legal_moves(start).size(),
            "control must count every legal move");
    require(control.gain >= -1e-12, "the Free selection must not be below the uniform control");
    rejected = false;
    try {
        [[maybe_unused]] const auto ignored = kadoka::gaka::evaluate_against_control(
            start, RenderPreset::PieceWeightMap, config, kadoka::gaka::SelectionResult{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a selection without a move must be rejected");
}

/* {
  "責務": "test_participant: Gaka の Participant が ID つきで Registry に登録でき、設定の違いで ID が変わることを検証する",
  "処理": ["1: 同じ設定から同じ ID ができることを確かめる", "2: validate_participant が空（登録可能）であることを確かめる", "3: Registry に登録し、同じ ID の再登録を拒否することを確かめる", "4: NearEqual の epsilon の違いで ID が変わり、Pure の epsilon は無視されることを確かめる", "5: 1e-7 と 0 のように小数点以下6桁未満の差でも ID が変わることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "検査件数を増やす",
  "エラー": "検査に失敗すると std::runtime_error"
} */
void test_participant() {
    using kadoka::gaka::StrengthGuard;
    const ArtEvaluatorConfig config{};
    const auto first =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::Pure, 0.0);
    const auto again =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::Pure, 0.0);
    require(first.id.value == again.id.value, "the same Gaka settings must give the same participant ID");
    require(kadoka::best::validate_participant(first).empty(), "the Gaka participant must pass validation");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(first);
    require(registry.find(first.id) != nullptr, "the registered Gaka participant must be found");
    bool rejected = false;
    try {
        registry.register_participant(again);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a duplicate participant ID must be rejected");

    const auto near_equal =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 0.1);
    const auto near_equal_other =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 0.2);
    require(near_equal.id.value != near_equal_other.id.value, "a different epsilon must change the participant ID");
    // 小数点以下6桁未満の差（1e-7 と 0）でも ID が変わること
    const auto near_equal_tiny =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 1e-7);
    const auto near_equal_zero =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::NearEqual, 0.0);
    require(near_equal_tiny.id.value != near_equal_zero.id.value,
            "an epsilon difference below 1e-6 must still change the participant ID");
    const auto pure_other =
        kadoka::gaka::make_gaka_participant(RenderPreset::PieceWeightMap, config, StrengthGuard::Pure, 0.7);
    require(first.id.value == pure_other.id.value, "epsilon must not change a Pure participant ID");
}

} // namespace

int main() {
    try {
        test_renderer_contract();
        test_evaluator();
        test_selectors();
        test_trajectory();
        test_telemetry();
        test_artifact();
        test_control_preset();
        test_guard();
        test_benchmark();
        test_participant();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_gaka_test: " << g_checks << " checks passed\n";
    return 0;
}
