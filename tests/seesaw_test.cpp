#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dynamic_machine/dynamic_machine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/specialty/seesaw_balance.hpp"
#include "kadoka/specialty/seesaw_experiment.hpp"
#include "kadoka/specialty/seesaw_exploiter.hpp"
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
        bad.depth = 4;
        validate_seesaw_config(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "depth 4 must be rejected");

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
    "test_recovery_search": "3手の修復探索の評価値が、応手後の最善の修復手までの割引平均に一致することを検証する"
  },
  "処理": [
    "1: 駒の少ない局面で各候補の手後・応手後・修復後の値を公開APIから独立に求める",
    "2: Expected と WorstCase のそれぞれで選択の評価値が最大値に一致することを検査する"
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
void test_recovery_search() {
    using namespace kadoka::specialty::seesaw;
    using kadoka::shogi::generate_legal_moves;

    const Position position = Position::from_sfen("4k4/9/9/9/9/9/2P6/9/4K4 b - 1");
    for (const LookaheadMode mode : {LookaheadMode::Expected, LookaheadMode::WorstCase}) {
        SeesawPolicyConfig config;
        config.depth = 3;
        config.mode = mode;
        const double d = config.discount;
        double best_value = 0.0;
        for (const auto& move : generate_legal_moves(position)) {
            const Position after = position.after_move(move);
            const auto replies = generate_legal_moves(after);
            require(!replies.empty(), "fixture must have replies");
            double reply_sum = 0.0;
            double reply_low = 1.0;
            double recovery_sum = 0.0;
            double recovery_low = 1.0;
            for (const auto& reply : replies) {
                const Position next = after.after_move(reply);
                const double total = measure_symmetry(next, config.weights).total;
                double recovered = 0.0;
                for (const auto& repair : generate_legal_moves(next))
                    recovered = std::max(recovered, measure_symmetry(next.after_move(repair), config.weights).total);
                reply_sum += total;
                reply_low = std::min(reply_low, total);
                recovery_sum += recovered;
                recovery_low = std::min(recovery_low, recovered);
            }
            const double count = static_cast<double>(replies.size());
            const bool worst = mode == LookaheadMode::WorstCase;
            const double value =
                (measure_symmetry(after, config.weights).total + d * (worst ? reply_low : reply_sum / count) +
                 d * d * (worst ? recovery_low : recovery_sum / count)) /
                (1.0 + d + d * d);
            best_value = std::max(best_value, value);
        }
        const SeesawChoice choice = select_seesaw_move(position, config);
        require(choice.move.has_value() && near(choice.value, best_value), "recovery search value must match");
    }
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
    require(trace.activities.size() == trace.totals.size(), "activity records must match plies");
    require(bench.average_activity_balance > 0.0 && bench.average_activity_balance <= 1.0,
            "activity balance must be in (0,1]");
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
    require(json.find("\"left_right_imbalance\":") != std::string::npos, "overlay must contain the balance");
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
    "test_balance": "左右の偏りと重心の筋を、対称局面・片側局面・左右反転で検証する"
  },
  "処理": [
    "1: 左右対称の局面は偏り0・重心5",
    "2: 低い筋だけの駒は偏り-1",
    "3: 左右反転で偏りの符号と重心が反転する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_balance() {
    using kadoka::specialty::seesaw::measure_balance;
    using kadoka::specialty::seesaw::mirror_lr;

    const auto even = measure_balance(symmetric_base());
    require(near(even.imbalance, 0.0) && near(even.axis, 5.0), "symmetric base must be balanced");
    const Position tilted = Position::from_sfen("4k4/9/9/9/9/9/9/8R/4K4 b - 1");
    const auto reading = measure_balance(tilted);
    require(near(reading.black_imbalance, -1.0) && near(reading.axis, 1.0), "rook on file 1 must tilt to low files");
    const auto mirrored = measure_balance(mirror_lr(tilted));
    require(near(mirrored.black_imbalance, 1.0) && near(mirrored.axis, 9.0), "mirror must flip the tilt");
    require(near(mirrored.imbalance, reading.imbalance), "imbalance magnitude must be mirror invariant");
}

/*
{
  "責務": {
    "test_exploit_strategies": "戦術別の崩し手が条件に従い、代替・王手列・設定検査・対局が働くことを検証する"
  },
  "処理": [
    "1: Immediate は従来の崩し手と一致する",
    "2: RepairDenial の評価値が全手の最小の修復後対称度になる",
    "3: 条件に当たらない局面は matched=false で代替する",
    "4: 王手できる局面で CheckSequence が王手を選ぶ",
    "5: 後手番の局面でも合法手を返し、設定の範囲外は拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_exploit_strategies() {
    using namespace kadoka::specialty::seesaw;

    const SymmetryWeights weights{};
    const Position start = Position::startpos();
    const auto immediate = select_exploit_move(start, weights, ExploiterConfig{});
    const auto greedy = select_anti_symmetry_move(start, weights);
    require(immediate.move->from == greedy->from && immediate.move->to == greedy->to,
            "immediate must equal the existing exploiter");

    const Position small = Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b G 1");
    const auto denial = select_exploit_move(small, weights, ExploiterConfig{ExploitStrategy::RepairDenial});
    double lowest = 2.0;
    for (const Move& move : kadoka::shogi::generate_legal_moves(small)) {
        const Position after = small.after_move(move);
        const auto replies = kadoka::shogi::generate_legal_moves(after);
        double repaired = replies.empty() ? measure_symmetry(after, weights).total : 0.0;
        for (const Move& reply : replies)
            repaired = std::max(repaired, measure_symmetry(after.after_move(reply), weights).total);
        lowest = std::min(lowest, repaired);
    }
    require(near(denial.value, lowest), "repair denial must minimize the best repair");

    const auto none = select_exploit_move(start, weights, ExploiterConfig{ExploitStrategy::AsymmetricPromotion});
    require(!none.matched && none.move.has_value() && none.move->to == greedy->to,
            "missing candidates must fall back to immediate");

    for (const int depth : {1, 2}) {
        const auto check = select_exploit_move(small, weights, ExploiterConfig{ExploitStrategy::CheckSequence, depth});
        require(check.matched && classify_exploit_tactic(small, *check.move) == ExploitTactic::Check,
                "check sequence must choose a check");
    }

    const Position white = after_usi(start, "7g7f");
    for (const ExploitStrategy strategy : {ExploitStrategy::OneWing, ExploitStrategy::Sacrifice,
                                           ExploitStrategy::ForcedCapture, ExploitStrategy::KingSideOverload}) {
        require(select_exploit_move(white, weights, ExploiterConfig{strategy}).move.has_value(),
                "every strategy must return a move for white");
    }

    bool rejected = false;
    try {
        validate_exploiter_config(ExploiterConfig{ExploitStrategy::CheckSequence, 4});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "check depth 4 must be rejected");

    const auto bench =
        run_seesaw_benchmark({start}, 4, SeesawPolicyConfig{}, weights, ExploiterConfig{ExploitStrategy::OneWing});
    require(bench.samples == 1 && bench.average_left_right_imbalance >= 0.0 &&
                bench.average_left_right_imbalance <= 1.0,
            "strategy benchmark must report imbalance");
}

/*
{
  "責務": {
    "test_special_series": "特別対局の先後入れ替え・勝敗・rating差・相手の接続口と overlay の候補比較を検証する"
  },
  "処理": [
    "1: 詰み局面の系列で1勝1敗・rating差0を検査する",
    "2: 投了する相手は全勝で rating差なし、非合法手を返す相手は例外を検査する",
    "3: ダイナミックマシンと exploiter を相手に対局できることを検査する",
    "4: overlay の候補比較と利きの左右を検査する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "検査失敗で std::runtime_error"
  ]
}
*/
void test_special_series() {
    using namespace kadoka::specialty::seesaw;
    const SeesawPolicyConfig config{};
    const auto resign = [](const Position&) -> std::optional<Move> { return std::nullopt; };

    // 後手玉が詰んでいる局面は、先後を入れ替えると1勝1敗になる
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const SpecialSeries decided = run_special_series({mated}, 4, config, resign);
    require(decided.wins == 1 && decided.losses == 1 && decided.unfinished == 0, "mate must be scored by color");
    require(decided.rating_difference.has_value() && near(*decided.rating_difference, 0.0), "even score is 0");

    const SpecialSeries resigned = run_special_series({symmetric_base()}, 4, config, resign);
    require(resigned.wins == 2 && !resigned.rating_difference.has_value(), "all wins has no finite rating");
    require(resigned.games.front().stop_reason == "opponent_resigned", "resignation must be recorded");

    bool rejected = false;
    try {
        const auto illegal = [](const Position&) -> std::optional<Move> { return Move{}; };
        static_cast<void>(run_special_series({symmetric_base()}, 2, config, illegal));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "illegal opponent move must be rejected");

    kadoka::dynamic_machine::DynamicMachine machine;
    const SpecialSeries dynamic = run_special_series({symmetric_base()}, 4, config, engine_opponent(machine));
    require(dynamic.games.size() == 2 && dynamic.unfinished == 2, "dynamic machine series must play both colors");
    require(dynamic.games.front().totals.size() == 4 && dynamic.average_symmetry > 0.0, "plies must be recorded");

    ExploiterConfig one_wing;
    one_wing.strategy = ExploitStrategy::OneWing;
    const SpecialSeries wing =
        run_special_series({symmetric_base()}, 4, config, exploiter_opponent(SymmetryWeights{}, one_wing));
    require(wing.games.size() == 2 && wing.unfinished == 2, "one-wing series must play both colors");

    const Position base = symmetric_base();
    const std::string json =
        build_symmetry_overlay_json(base, select_seesaw_move(base, config), Move{}, SymmetryWeights{});
    require(json.find("\"most_symmetric\":{\"move\":") != std::string::npos, "overlay needs candidates");
    require(json.find("\"general_best\":null") != std::string::npos, "illegal general best must be null");
    require(json.find("\"black_control\":[") != std::string::npos, "overlay needs control asymmetry");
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
        current = "recovery";
        test_recovery_search();
        current = "anti";
        test_anti_symmetry_and_objective();
        current = "registry";
        test_registry();
        current = "match";
        test_match_and_benchmark();
        current = "tactics";
        test_exploit_tactics();
        current = "registration";
        test_registration();
        current = "balance";
        test_balance();
        current = "strategies";
        test_exploit_strategies();
        current = "special";
        test_special_series();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_seesaw_test failed in " << current << ": " << error.what() << "\n";
        return 1;
    }
    std::cout << "kadoka_seesaw_test passed\n";
    return 0;
}
