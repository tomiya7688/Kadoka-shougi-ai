#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dynamic_machine/dynamic_machine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/specialty/seesaw_experiment.hpp"
#include "kadoka/specialty/seesaw_objective.hpp"
#include "kadoka/specialty/seesaw_policy.hpp"
#include "kadoka/specialty/seesaw_registry.hpp"
#include "kadoka/specialty/seesaw_symmetry.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/types.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::specialty::CandidateContext;
using kadoka::specialty::EpisodeState;
using kadoka::specialty::ObjectiveResult;
using kadoka::specialty::seesaw::SeesawChoice;
using kadoka::specialty::seesaw::SeesawObjective;
using kadoka::specialty::seesaw::SeesawPolicyConfig;
using kadoka::specialty::seesaw::SeesawPreset;
using kadoka::specialty::seesaw::SymmetryComponents;
using kadoka::specialty::seesaw::SymmetryWeights;

/*
{
  "責務": {
    "require": "条件が偽なら検査失敗として例外を投げる"
  },
  "引数": {
    "condition": "検査する条件",
    "message": "失敗時の説明"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "条件が偽なら std::runtime_error"
  ]
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数がほぼ等しいかを判定する"
  },
  "引数": {
    "a": "比べる値",
    "b": "比べる値"
  },
  "戻り値": [
    "差が 1e-9 以下なら true"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/*
{
  "責務": {
    "symmetric_base": "左右対称な基準局面（飛を2筋と8筋に置いた平手形）を返す"
  },
  "引数": [
    "なし"
  ],
  "戻り値": [
    "左右対称な局面"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
Position symmetric_base() {
    return Position::from_sfen("lnsgkgsnl/1r5r1/ppppppppp/9/9/9/PPPPPPPPP/1R5R1/LNSGKGSNL b - 1");
}

/*
{
  "責務": {
    "after_usi": "局面からUSI表記の手を指した後の局面を返す"
  },
  "引数": {
    "position": "局面",
    "usi": "指す手（合法であること）"
  },
  "戻り値": [
    "手後の局面"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "手が解釈できなければ std::runtime_error"
  ]
}
*/
Position after_usi(const Position& position, const std::string& usi) {
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    require(move.has_value(), "move must be legal: " + usi);
    return position.after_move(*move);
}

/*
{
  "責務": {
    "test_mirror_transform": "左右反転が筋を写し、二回で元に戻り、駒の所有者を保つことを検証する"
  },
  "処理": [
    "1: 1g→9g などの写像を検査する",
    "2: 二回反転で元に戻ることを検査する",
    "3: 持駒と手番が保たれることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_mirror_transform() {
    using kadoka::specialty::seesaw::mirror_lr;
    using kadoka::specialty::seesaw::mirror_square;

    require(mirror_square(Square{1, 7}).file == 9 && mirror_square(Square{1, 7}).rank == 7,
            "1-file must map to 9-file");
    require(mirror_square(Square{5, 3}).file == 5, "center file must stay");

    const Position start = symmetric_base();
    require(mirror_lr(start).to_sfen() == start.to_sfen(), "symmetric base must be left-right symmetric");

    const Position asym = after_usi(start, "7g7f");
    const Position twice = mirror_lr(mirror_lr(asym));
    require(twice.to_sfen() == asym.to_sfen(), "two mirrors must restore the position");
    require(mirror_lr(asym).to_sfen() != asym.to_sfen(), "7g7f must change under mirror");
    require(mirror_lr(mirror_lr(start)).to_sfen() == start.to_sfen(), "two mirrors must restore the base");

    const Position with_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const Position mirrored = mirror_lr(with_hand);
    require(mirrored.hand_count(Color::Black, kadoka::shogi::PieceType::Pawn) == 2, "hands must be kept");
    require(mirrored.side_to_move() == Color::Black, "side to move must be kept");
}

/*
{
  "責務": {
    "test_components_and_invariance": "対称な局面で全成分が1、非対称な局面で1未満、鏡映・手番反転で合成値が不変であることを検証する"
  },
  "処理": [
    "1: 平手の合成値が1であることを検査する",
    "2: 7g7f 後の合成値が1未満であることを検査する",
    "3: 鏡映後と手番だけ反転した局面で合成値が一致することを検査する",
    "4: 成分が [0,1] 内であることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_components_and_invariance() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::mirror_lr;

    const SymmetryWeights weights{};
    const SymmetryComponents symmetric = measure_symmetry(symmetric_base(), weights);
    require(near(symmetric.total, 1.0), "symmetric base total must be 1");
    require(near(symmetric.control, 1.0) && near(symmetric.mobility, 1.0),
            "symmetric base control and mobility must be 1");

    const Position asym = after_usi(symmetric_base(), "7g7f");
    const SymmetryComponents broken = measure_symmetry(asym, weights);
    require(broken.total < 1.0 - 1e-6, "7g7f must lower the composite symmetry");
    require(broken.piece < 1.0 && broken.shape < 1.0, "7g7f must lower piece and shape symmetry");

    const SymmetryComponents mirrored = measure_symmetry(mirror_lr(asym), weights);
    require(near(mirrored.total, broken.total), "mirror must keep the composite score");

    const Position flipped = Position::from_sfen(asym.to_sfen().substr(0, asym.to_sfen().find(' ')) + " w - 2");
    require(near(measure_symmetry(flipped, weights).total, broken.total), "side to move must not change the score");

    for (const double value :
         {broken.piece, broken.ownership, broken.shape, broken.control, broken.mobility, broken.total}) {
        require(value >= 0.0 && value <= 1.0, "components must stay within [0,1]");
    }
}

/*
{
  "責務": {
    "test_weights_and_repair": "重みの検査・RepairGain と残存非対称度の記録を検証する"
  },
  "処理": [
    "1: 負の重み・全ゼロの重みが拒否されることを検査する",
    "2: 手後と手前の差が RepairGain になることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_weights_and_repair() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::repair_gain;
    using kadoka::specialty::seesaw::residual_asymmetry;

    bool rejected = false;
    try {
        kadoka::specialty::seesaw::validate_symmetry_weights(SymmetryWeights{-1.0, 1.0, 1.0, 1.0, 1.0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative weight must be rejected");

    rejected = false;
    try {
        kadoka::specialty::seesaw::validate_symmetry_weights(SymmetryWeights{0.0, 0.0, 0.0, 0.0, 0.0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "all-zero weights must be rejected");

    const Position before = after_usi(Position::startpos(), "7g7f");
    const Position repaired = after_usi(before, "3c3d");
    const SymmetryWeights weights{};
    const double gain = repair_gain(before, repaired, weights);
    require(near(gain, measure_symmetry(repaired, weights).total - measure_symmetry(before, weights).total),
            "repair gain must be the difference of composite scores");
    require(
        near(residual_asymmetry(measure_symmetry(repaired, weights)), 1.0 - measure_symmetry(repaired, weights).total),
        "residual asymmetry must be 1 - total");
}

/*
{
  "責務": {
    "test_one_ply_selector": "1手選択が合成値の最大手を返し、同じ入力に同じ手を返すことを検証する"
  },
  "処理": [
    "1: 全合法手の手後の合成値を求める",
    "2: 選ばれた手の合成値が最大と等しいことを検査する",
    "3: 2回の選択が同じ手であることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_one_ply_selector() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::select_seesaw_move;

    const Position position = after_usi(Position::startpos(), "7g7f");
    SeesawPolicyConfig config;
    const SeesawChoice first = select_seesaw_move(position, config);
    const SeesawChoice second = select_seesaw_move(position, config);
    require(first.move.has_value(), "a legal move must be chosen");
    require(first.move->from == second.move->from && first.move->to == second.move->to,
            "selection must be deterministic");

    double best = -1.0;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        best = std::max(best, measure_symmetry(position.after_move(move), config.weights).total);
    }
    const double chosen_total = measure_symmetry(position.after_move(*first.move), config.weights).total;
    require(near(chosen_total, best), "the selected move must maximize the composite symmetry");
    require(near(first.repair_gain, chosen_total - measure_symmetry(position, config.weights).total),
            "choice repair gain must match the composite difference");
}

/*
{
  "責務": {
    "test_piece_only_reference": "駒種の重みだけの設定が参照実装と同じ駒配置一致を最大化することを検証する"
  },
  "処理": [
    "1: 駒種のみの重みで選んだ手の駒配置一致が全手の最大と等しいことを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_piece_only_reference() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::select_seesaw_move;

    const auto reference = kadoka::specialty::seesaw::find_seesaw_reference("pure_lr_piece_symmetry_v1");
    require(reference.has_value(), "piece reference must be registered");
    const Position position = after_usi(Position::startpos(), "3g3f");
    const SeesawChoice choice = select_seesaw_move(position, reference->config);
    require(choice.move.has_value(), "reference must choose a move");

    double best = -1.0;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        best = std::max(best, measure_symmetry(position.after_move(move), reference->config.weights).piece);
    }
    const double chosen = measure_symmetry(position.after_move(*choice.move), reference->config.weights).piece;
    require(near(chosen, best), "piece reference must maximize piece symmetry");
}

/*
{
  "責務": {
    "test_presets_and_depth": "preset・2手先・終局・設定の検査を検証する"
  },
  "処理": [
    "1: 3つの preset で合法手が選ばれることを検査する",
    "2: 2手先で選べることを検査する",
    "3: 深さ3と負の割引率が拒否されることを検査する",
    "4: 合法手が無い局面で stop_reason が付くことを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_presets_and_depth() {
    using kadoka::specialty::seesaw::select_seesaw_move;
    using kadoka::specialty::seesaw::validate_seesaw_config;

    const Position position = after_usi(Position::startpos(), "7g7f");
    for (const SeesawPreset preset :
         {SeesawPreset::PureSymmetry, SeesawPreset::SymmetryWithSurvival, SeesawPreset::SymmetryNearEqual}) {
        SeesawPolicyConfig config;
        config.preset = preset;
        require(select_seesaw_move(position, config).move.has_value(), "every preset must choose a move");
    }

    SeesawPolicyConfig deep;
    deep.depth = 2;
    deep.mode = kadoka::specialty::seesaw::LookaheadMode::WorstCase;
    require(select_seesaw_move(Position::startpos(), deep).move.has_value(), "2-ply search must choose a move");

    bool rejected = false;
    try {
        SeesawPolicyConfig bad;
        bad.depth = 3;
        validate_seesaw_config(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "depth 3 must be rejected");

    rejected = false;
    try {
        SeesawPolicyConfig bad;
        bad.discount = -0.1;
        validate_seesaw_config(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative discount must be rejected");

    // 玉の詰んだ局面（先手の玉 1i は 1h の金と 2a の飛で詰み）
    const Position mated = Position::from_sfen("4k2r1/9/9/9/9/9/8p/8g/8K b - 1");
    require(kadoka::shogi::adjudicate_terminal_position(mated).status != kadoka::shogi::TerminalPositionStatus::Ongoing,
            "constructed position must be terminal");
    const SeesawChoice none = select_seesaw_move(mated, SeesawPolicyConfig{});
    require(!none.move.has_value() && none.stop_reason == "no_legal_moves", "no legal move must be reported");
}

/*
{
  "責務": {
    "test_anti_symmetry_and_objective": "exploiter の手と Objective の評価・内訳を検証する"
  },
  "処理": [
    "1: exploiter が合法手を選び、その手後の合成値が最小であることを検査する",
    "2: 対称な手と非対称な手で Objective の score の大小を検査する",
    "3: 手前がある時 repair_gain の内訳があることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_anti_symmetry_and_objective() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::select_anti_symmetry_move;

    const Position start = Position::startpos();
    const SymmetryWeights weights{};
    const auto exploit = select_anti_symmetry_move(start, weights);
    require(exploit.has_value(), "exploiter must choose a move");
    const double exploited = measure_symmetry(start.after_move(*exploit), weights).total;
    for (const Move& move : kadoka::shogi::generate_legal_moves(start)) {
        require(exploited <= measure_symmetry(start.after_move(move), weights).total + 1e-12,
                "exploiter must choose the least symmetric result");
    }

    const SeesawObjective objective(weights);
    const Position after_sym = after_usi(start, "5g5f");
    const Position after_asym = after_usi(start, "7g7f");
    CandidateContext symmetric{&start, *kadoka::shogi::move_from_usi(start, "5g5f"), after_sym, std::nullopt};
    CandidateContext asymmetric{&start, *kadoka::shogi::move_from_usi(start, "7g7f"), after_asym, std::nullopt};

    class Noop final : public EpisodeState {
      public:
        void on_game_start(const Position&) override {}
        void on_transition(const Position&, Move, const Position&) override {}
    };
    const Noop noop;
    const ObjectiveResult sym_result = objective.evaluate(symmetric, noop);
    const ObjectiveResult asym_result = objective.evaluate(asymmetric, noop);
    require(sym_result.score > asym_result.score, "5g5f must score higher than 7g7f");
    require(sym_result.metrics.size() == 8, "objective must report 7 components and repair gain");
}

/*
{
  "責務": {
    "test_registry": "Pure/Reference の登録表（6件・重複なし・検索）を検証する"
  },
  "処理": [
    "1: 登録件数と id の重複がないことを検査する",
    "2: 既知の id が見つかり未知の id が見つからないことを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
/*
{
  "責務": {
    "test_lookahead_exploiter": "2手読みの anti-symmetry exploiter が、シーソーの最善の回復を最小化する手を選ぶことを検査する"
  },
  "処理": [
    "1: 平手で全合法手の回復上限と比べ、選んだ手が最小であることを確かめる",
    "2: 詰みの局面で nullopt になることを確かめる",
    "3: 負の重みが invalid_argument で拒否されることを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし（失敗時は require が例外を投げる）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査が崩れた場合は std::runtime_error"
  ]
}
*/
void test_lookahead_exploiter() {
    using kadoka::specialty::seesaw::measure_symmetry;
    using kadoka::specialty::seesaw::select_anti_symmetry_lookahead_move;

    // 手後にシーソーが取れる最善の応手後の合成値（応手がある局面で使う）
    const auto recoverable = [](const Position& position, const Move& move, const SymmetryWeights& weights) {
        const Position after = position.after_move(move);
        const std::vector<Move> replies = kadoka::shogi::generate_legal_moves(after);
        double best = measure_symmetry(after, weights).total;
        bool first = true;
        for (const Move& reply : replies) {
            const double total = measure_symmetry(after.after_move(reply), weights).total;
            best = first ? total : std::max(best, total);
            first = false;
        }
        return best;
    };

    const Position start = Position::startpos();
    const SymmetryWeights weights{};
    const auto exploit = select_anti_symmetry_lookahead_move(start, weights);
    require(exploit.has_value(), "lookahead exploiter must choose a move");
    const double chosen_value = recoverable(start, *exploit, weights);
    for (const Move& move : kadoka::shogi::generate_legal_moves(start)) {
        require(chosen_value <= recoverable(start, move, weights) + 1e-12,
                "lookahead exploiter must minimize the seesaw's best recovery");
    }

    // 空候補: 後手玉を先手の飛車と金で詰ませた局面（後手に合法手が無い）
    const Position mated = Position::from_sfen("8k/7GR/9/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(mated).empty(), "fixture must have no legal move");
    require(!select_anti_symmetry_lookahead_move(mated, weights).has_value(), "no legal move must give nullopt");

    // 重みの不正は拒否する
    SymmetryWeights invalid{};
    invalid.piece = -1.0;
    bool rejected = false;
    try {
        (void)select_anti_symmetry_lookahead_move(start, invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative weight must be rejected by lookahead exploiter");
}

void test_registry() {
    using kadoka::specialty::seesaw::find_seesaw_reference;
    using kadoka::specialty::seesaw::seesaw_references;

    const auto& table = seesaw_references();
    require(table.size() == 6, "six pure references must be registered");
    for (std::size_t i = 0; i < table.size(); ++i) {
        for (std::size_t j = i + 1; j < table.size(); ++j) {
            require(table[i].id != table[j].id, "reference ids must be unique");
        }
    }
    require(find_seesaw_reference("pure_symmetry_trajectory_v1").has_value(), "trajectory reference must be found");
    require(!find_seesaw_reference("pure_unknown_v1").has_value(), "unknown id must not be found");
}

/*
{
  "責務": {
    "test_match_and_benchmark": "mirror-match・exploiter 対局・ベンチマーク・overlay JSON を検証する"
  },
  "処理": [
    "1: mirror-match の軌跡の長さと範囲を検査する",
    "2: 同じ入力で同じ軌跡になることを検査する",
    "3: exploiter 対局のベンチマークが範囲内であることを検査する",
    "4: overlay JSON に81マスと選んだ手があることを検査する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_match_and_benchmark() {
    using namespace kadoka::specialty::seesaw;

    const SeesawPolicyConfig config{};
    const auto trace = play_seesaw_match(Position::startpos(), 8, config, config);
    require(trace.totals.size() == trace.repair_gains.size() && trace.totals.size() == trace.usi_moves.size(),
            "trace records must have equal lengths");
    require(trace.totals.size() <= 8, "trace must not exceed max plies");
    require(trace.exploit_tactics.size() == trace.totals.size(), "tactic labels must match plies");
    for (const double total : trace.totals)
        require(total >= 0.0 && total <= 1.0, "trace totals must stay within [0,1]");
    const auto again = play_seesaw_match(Position::startpos(), 8, config, config);
    require(again.usi_moves == trace.usi_moves, "mirror-match must be deterministic");

    std::cout << "mirror-match: plies=" << trace.totals.size() << " start=" << trace.start_total
              << " center_moves=" << trace.center_file_moves << "/" << trace.seesaw_moves << "\n";

    const std::vector<Position> starts{Position::startpos(), after_usi(Position::startpos(), "7g7f")};
    const SeesawBenchmark bench = run_seesaw_benchmark(starts, 8, config, SymmetryWeights{});
    require(bench.samples == 2, "benchmark must count samples");
    require(bench.average_symmetry >= 0.0 && bench.average_symmetry <= 1.0, "average symmetry must be in range");
    require(bench.center_file_move_rate >= 0.0 && bench.center_file_move_rate <= 1.0, "center rate must be in range");
    require(bench.exploiter_forcing_rate >= 0.0 && bench.exploiter_forcing_rate <= 1.0,
            "forcing rate must be in range");
    require(bench.trajectory_diversity > 0.0 && bench.trajectory_diversity <= 1.0, "diversity must be in (0,1]");
    std::cout << "exploiter benchmark: avg_symmetry=" << bench.average_symmetry
              << " repair_after_exploiter=" << bench.average_repair_gain_after_exploiter
              << " residual=" << bench.average_residual_asymmetry << " center_rate=" << bench.center_file_move_rate
              << " recovery_plies=" << bench.mean_recovery_plies << "\n";

    const Position position = after_usi(Position::startpos(), "7g7f");
    const SeesawChoice choice = select_seesaw_move(position, config);
    const std::string json = build_symmetry_overlay_json(position, choice, std::nullopt, SymmetryWeights{});
    std::size_t count = 0;
    for (std::size_t pos = json.find("\"mirror_file\""); pos != std::string::npos;
         pos = json.find("\"mirror_file\"", pos + 1))
        ++count;
    require(count == 81, "overlay must contain 81 mirror pairs");
    require(json.find("\"selected_move\":\"") != std::string::npos, "overlay must contain the selected move");
}

/*
{
  "責務": {
    "test_exploit_tactics": "相手の手の分類（片翼・取る・成り・打つ・王手）と分類名を検証する"
  },
  "処理": [
    "平手の 7g7f（片翼）と 5g5f（中央）を分類する",
    "取る・成り・打つ・王手の各局面で対応する分類になることを検査する",
    "分類名が軌跡で使う名前と一致することを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {
    "検査失敗": "std::runtime_error"
  }
}
*/
void test_exploit_tactics() {
    using kadoka::specialty::seesaw::classify_exploit_tactic;
    using kadoka::specialty::seesaw::exploit_tactic_name;
    using kadoka::specialty::seesaw::ExploitTactic;

    const Position start = Position::startpos();
    require(classify_exploit_tactic(start, *kadoka::shogi::move_from_usi(start, "7g7f")) == ExploitTactic::OneWing,
            "7g7f must be a one-wing move");
    require(classify_exploit_tactic(start, *kadoka::shogi::move_from_usi(start, "5g5f")) == ExploitTactic::Quiet,
            "5g5f must be quiet");

    // 5g の飛車が 5e の歩を取る（王は 9a にあり、王手にはならない）
    const Position capture = Position::from_sfen("k8/9/9/9/4p4/9/4R4/9/4K4 b - 1");
    require(classify_exploit_tactic(capture, *kadoka::shogi::move_from_usi(capture, "5g5e")) == ExploitTactic::Capture,
            "5g5e must capture");

    // 9c の歩が 9b で成る（王は 1a にあり、王手にはならない）
    const Position promotion = Position::from_sfen("8k/9/P8/9/9/9/9/9/4K4 b - 1");
    require(classify_exploit_tactic(promotion, *kadoka::shogi::move_from_usi(promotion, "9c9b+")) ==
                ExploitTactic::Promotion,
            "9c9b+ must promote");

    // 持駒の歩を 5e へ打つ（王手にはならない）
    const Position drop = Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b P 1");
    require(classify_exploit_tactic(drop, *kadoka::shogi::move_from_usi(drop, "P*5e")) == ExploitTactic::Drop,
            "P*5e must be a drop");

    // 持駒の金を 1b へ打つと 1a の玉を王手する（王手は打つより優先する）
    const Position check = Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b G 1");
    require(classify_exploit_tactic(check, *kadoka::shogi::move_from_usi(check, "G*1b")) == ExploitTactic::Check,
            "G*1b must give check");

    require(exploit_tactic_name(ExploitTactic::OneWing) == "one_wing", "one_wing name");
    require(exploit_tactic_name(ExploitTactic::Check) == "check", "check name");
}

/*
{
  "責務": {
    "test_registration": "Pure/Reference の登録（ID 生成・重複しない登録・検索）を検証する"
  },
  "処理": [
    "6件が登録され件数が返ることを検査する",
    "同じ個体を二度登録すると invalid_argument になり件数が変わらないことを検査する",
    "各個体を ID で検索できることを検査する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {
    "検査失敗": "std::runtime_error"
  }
}
*/
void test_registration() {
    using kadoka::specialty::seesaw::make_seesaw_participant;
    using kadoka::specialty::seesaw::register_seesaw_references;
    using kadoka::specialty::seesaw::seesaw_references;

    kadoka::best::ParticipantRegistry registry;
    require(register_seesaw_references(registry) == seesaw_references().size(), "all references must be counted");
    require(registry.participants().size() == seesaw_references().size(), "six participants must be registered");
    // 同じ個体の再登録は Registry が拒否し、既存の件数は変わらない
    bool rejected = false;
    try {
        register_seesaw_references(registry);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "duplicate registration must be rejected");
    require(registry.participants().size() == seesaw_references().size(), "duplicates must not be added");
    for (const auto& reference : seesaw_references()) {
        const auto participant = make_seesaw_participant(reference);
        require(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be sha256 prefixed");
        require(registry.find(participant.id) != nullptr, "registered participant must be found by id");
    }
}

/*
{
  "責務": {
    "test_exploiter_strategies": "戦術別 exploiter の選択と退避、対局・ベンチマークへの接続を検証する"
  },
  "処理": [
    "1: 全戦術が合法手を返し、退避時は1手読みと一致することを確かめる",
    "2: 成り・王手の局面で戦術どおりの手を選ぶことを確かめる",
    "3: 全戦術でベンチマークを実行し値を出力する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "標準出力へ実測値を書く"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_exploiter_strategies() {
    using namespace kadoka::specialty::seesaw;
    const std::vector<ExploiterStrategy> strategies{ExploiterStrategy::Greedy,        ExploiterStrategy::Lookahead,
                                                    ExploiterStrategy::OneWing,       ExploiterStrategy::Sacrifice,
                                                    ExploiterStrategy::ForcedCapture, ExploiterStrategy::KingOverload,
                                                    ExploiterStrategy::Promotion,     ExploiterStrategy::CheckSequence};
    const SymmetryWeights weights{};
    const Position start = Position::startpos();

    const auto no_promotion = select_exploiter_move(start, ExploiterStrategy::Promotion, weights);
    require(no_promotion.fallback && no_promotion.move.has_value(), "promotion must fall back at startpos");
    require(kadoka::shogi::move_to_usi(*no_promotion.move) ==
                kadoka::shogi::move_to_usi(*select_anti_symmetry_move(start, weights)),
            "fallback must match the greedy move");

    const Position promotion = Position::from_sfen("8k/9/P8/9/9/9/9/9/K8 b - 1");
    const auto promoted = select_exploiter_move(promotion, ExploiterStrategy::Promotion, weights);
    require(!promoted.fallback && promoted.move->promote, "promotion strategy must promote");

    const Position check = Position::from_sfen("8k/9/8P/9/9/9/9/9/K8 b G 1");
    const auto checking = select_exploiter_move(check, ExploiterStrategy::CheckSequence, weights);
    require(!checking.fallback && classify_exploit_tactic(check, *checking.move) == ExploitTactic::Check,
            "check sequence strategy must give check");

    const auto wing = select_exploiter_move(start, ExploiterStrategy::OneWing, weights);
    require(!wing.fallback && (wing.move->to.file <= 3 || wing.move->to.file >= 7), "one wing move expected");

    for (const ExploiterStrategy strategy : strategies) {
        const SeesawBenchmark bench = run_seesaw_benchmark({start}, 12, {}, weights, strategy);
        require(bench.unfinished_games + bench.seesaw_wins + bench.seesaw_losses == 1, "game must be counted");
        std::cout << "exploiter " << exploiter_strategy_name(strategy) << ": avg_symmetry=" << bench.average_symmetry
                  << " recovery_plies=" << bench.mean_recovery_plies << " fallbacks=" << bench.exploiter_fallbacks
                  << "\n";
    }
}

/*
{
  "責務": {
    "test_opponent_rating": "相手AIとの対局と rating 反映、overlay の追加項目を検証する"
  },
  "処理": [
    "1: ダイナミックマシンと先後を入れ替えて対局する",
    "2: 決着局が rating に反映されることを確かめる",
    "3: 非合法手の拒否と overlay の追加キーを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [
    "標準出力へ成績を書く"
  ],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_opponent_rating() {
    using namespace kadoka::specialty::seesaw;
    const kadoka::best::ParticipantId seesaw_id = make_seesaw_participant(seesaw_references()[0]).id;
    const kadoka::best::ParticipantId other_id = make_seesaw_participant(seesaw_references()[1]).id;

    const kadoka::dynamic_machine::DynamicMachine dynamic;
    const MoveProvider opponent = [&](const Position& position) -> std::optional<Move> {
        return dynamic.choose(position).move;
    };
    kadoka::league::RatingStore store(std::vector<kadoka::best::ParticipantId>{seesaw_id, other_id});
    const SeesawRecord record =
        rate_seesaw_matches({Position::startpos()}, 12, {}, seesaw_id, opponent, other_id, store);
    require(record.wins + record.losses + record.unfinished == 2, "both colors must be played");
    require(store.history().size() == static_cast<std::size_t>(record.wins + record.losses),
            "only decided games are rated");
    std::cout << "vs dynamic: wins=" << record.wins << " losses=" << record.losses
              << " unfinished=" << record.unfinished << "\n";

    // 1手詰めの局面: 先手番の側が必ず決着させる
    const Position mate = Position::from_sfen("8k/9/8P/9/9/9/9/9/K8 b G 1");
    const MoveProvider mating = [](const Position& position) -> std::optional<Move> {
        return kadoka::shogi::move_from_usi(position, "G*1b");
    };
    const MatchTrace mated = play_opponent_match(mate, 1, {}, kadoka::shogi::Color::White, mating);
    require(mated.winner == kadoka::shogi::Color::Black && mated.stop_reason == "terminal", "mate must be decided");

    const Move illegal = *kadoka::shogi::move_from_usi(mate, "G*1b");
    const MoveProvider cheating = [&](const Position&) -> std::optional<Move> { return illegal; };
    bool rejected = false;
    try {
        (void)play_opponent_match(Position::startpos(), 2, {}, kadoka::shogi::Color::White, cheating);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "illegal opponent move must be rejected");

    const SeesawChoice choice = select_seesaw_move(Position::startpos(), {});
    const std::string json = build_symmetry_overlay_json(Position::startpos(), choice, std::nullopt, {});
    require(json.find("\"control_asymmetry\":") != std::string::npos, "overlay must contain control heatmap");
    require(json.find("\"attacked_squares\":") != std::string::npos, "overlay must contain activity balance");
    require(json.find("\"general_best\":null") != std::string::npos, "missing general best must be null");
}

} // namespace

int main() {
    const char* current = "start";
    try {
        current = "mirror";
        test_mirror_transform();
        current = "components";
        test_components_and_invariance();
        current = "weights";
        test_weights_and_repair();
        current = "one_ply";
        test_one_ply_selector();
        current = "piece_ref";
        test_piece_only_reference();
        current = "presets";
        test_presets_and_depth();
        current = "anti";
        test_anti_symmetry_and_objective();
        current = "lookahead";
        test_lookahead_exploiter();
        current = "registry";
        test_registry();
        current = "match";
        test_match_and_benchmark();
        current = "tactics";
        test_exploit_tactics();
        current = "registration";
        test_registration();
        current = "strategies";
        test_exploiter_strategies();
        current = "rating";
        test_opponent_rating();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_seesaw_test failed in " << current << ": " << error.what() << "\n";
        return 1;
    }
    std::cout << "kadoka_seesaw_test passed\n";
    return 0;
}
