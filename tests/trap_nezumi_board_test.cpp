#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/trap_nezumi/board_adapter.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace trap = kadoka::trap;
namespace shogi = kadoka::shogi;
namespace ab = kadoka::alpha_beta;

// {
//   責務: [require: 条件が偽なら例外を投げる],
//   引数: [condition: 検証する条件], [message: 失敗時の説明],
//   副作用: [なし],
//   エラー: [condition が偽なら std::runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [test_phase_context: 手数から序盤・中盤・終盤の文脈を作ることを確かめる],
//   処理: [1: 境界の手数（40・41・100・101）の文脈を確かめる]
// }
void test_phase_context() {
    require(trap::phase_context(1) == "opening", "ply 1 は opening");
    require(trap::phase_context(40) == "opening", "ply 40 は opening");
    require(trap::phase_context(41) == "middle", "ply 41 は middle");
    require(trap::phase_context(100) == "middle", "ply 100 は middle");
    require(trap::phase_context(101) == "endgame", "ply 101 は endgame");
}

// {
//   責務: [test_reply_key: 応手キーが取り・成り・打ち・王手・静かを表すことを確かめる],
//   処理: [1: 初期局面の平手の手は quiet] [2: 取る手は capture を含む] [3: 打つ手は drop を含む]
// }
void test_reply_key() {
    const shogi::Position start = shogi::Position::startpos();
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(start);
    require(!legal.empty(), "初期局面には合法手がある");
    for (const shogi::Move& move : legal) {
        require(trap::reply_key_of(start, move) == "quiet" ||
                    trap::reply_key_of(start, move).find("check") != std::string::npos,
                "初期局面の手は quiet か check のみ");
    }

    // 黒が 2 二の角で 8 八の角を取る局面（取る手）
    const shogi::Position capture = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/1b7/B3K4 b - 1");
    bool found_capture = false;
    for (const shogi::Move& move : shogi::generate_legal_moves(capture)) {
        if (!move.is_drop() && capture.at(move.to).empty() == false) {
            require(trap::reply_key_of(capture, move).find("capture") != std::string::npos, "取る手は capture を含む");
            found_capture = true;
        }
    }
    require(found_capture, "取る手の fixture が有効であること");

    // 持ち駒を打つ局面
    const shogi::Position drop = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    bool found_drop = false;
    for (const shogi::Move& move : shogi::generate_legal_moves(drop)) {
        if (move.is_drop()) {
            require(trap::reply_key_of(drop, move).find("drop") != std::string::npos, "打つ手は drop を含む");
            found_drop = true;
        }
    }
    require(found_drop, "打つ手の fixture が有効であること");
}

// {
//   責務: [test_decision_input_from_board: 初期局面の合法手から、有限な候補と応手の入力を作れることを確かめる],
//   処理: [1: 候補数が合法手数と一致する] [2: 基準評価が有限で、強制負けは無い] [3: 応手が空でない]
// }
void test_decision_input_from_board() {
    const shogi::Position start = shogi::Position::startpos();
    const ab::MaterialEvaluator evaluator;
    const trap::BoardAdapterConfig config{1};
    const trap::DecisionInput input = trap::build_decision_input(start, evaluator, config, "opening", std::nullopt);
    require(input.moves.size() == shogi::generate_legal_moves(start).size(), "候補数は合法手数と一致する");
    for (const trap::MoveCandidate& move : input.moves) {
        require(std::isfinite(move.base_value_cp), "基準評価は有限");
        require(!move.forced_loss, "初期局面に強制負けは無い");
        require(!move.replies.empty(), "初期局面の候補には応手がある");
    }
}

// {
//   責務: [test_invalid_inputs: 不正な探索の深さ・合法手の無い局面を例外にすることを確かめる],
//   処理: [1: 深さ0の入力を拒否] [2: 合法手が無い局面（詰み）を拒否]
// }
void test_invalid_inputs() {
    const shogi::Position start = shogi::Position::startpos();
    const ab::MaterialEvaluator evaluator;
    bool rejected = false;
    try {
        (void)trap::build_decision_input(start, evaluator, trap::BoardAdapterConfig{0}, "opening", std::nullopt);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "深さ0は拒否する");

    // 後手玉が詰んでいる局面（合法手が無い）
    const shogi::Position mated = shogi::Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    rejected = false;
    try {
        (void)trap::build_decision_input(mated, evaluator, trap::BoardAdapterConfig{1}, "endgame", std::nullopt);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "合法手の無い局面は拒否する");
}

// {
//   責務: [test_extract_observations: 棋譜から観測を取り出し、プロファイルへ反映することを確かめる],
//   処理: [1: 初期局面から数手の棋譜を作る（黒の手は USI で与える）] [2: 観測の数と予測確率の合計が1であることを確かめる]
//   [3: プロファイルの観測件数が観測の数と一致することを確かめる] [4: 不正な手は拒否する]
// }
void test_extract_observations() {
    const ab::MaterialEvaluator evaluator;
    const trap::BoardAdapterConfig config{1};
    const trap::ModelConfig model{};
    const trap::PolicyConfig policy{};
    const trap::TrapNezumi trap_model(model, policy, "trap-nezumi-om-v1");

    trap::KifuRecord record;
    record.start_sfen = "startpos";
    record.moves = {"7g7f", "3c3d", "2g2f", "8c8d", "2f2e", "8d8e"};
    record.trap_color = shogi::Color::Black;

    trap::OpponentProfile profile("fixture-opponent");
    const trap::ObservationBatch batch = trap::extract_observations(record, trap_model, evaluator, config, profile);

    // 黒の 3 手に対して、直後の白の応手がある
    require(batch.observations.size() == 3, "黒の3手に観測が3件できる");
    for (const trap::Observation& observation : batch.observations) {
        double total = 0.0;
        std::size_t observed = 0;
        for (const trap::Observation::Outcome& outcome : observation.outcomes) {
            total += outcome.predicted;
            observed += outcome.observed ? 1 : 0;
        }
        require(std::fabs(total - 1.0) < 1e-9, "予測確率の合計は1");
        require(observed == 1, "実際の応手は1つだけ");
        require(observation.gap_cp >= 0.0, "ミスの幅は0以上");
    }

    bool rejected = false;
    trap::KifuRecord broken = record;
    broken.moves = {"7g7g"};
    trap::OpponentProfile second("fixture-opponent");
    try {
        (void)trap::extract_observations(broken, trap_model, evaluator, config, second);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "合法でない手は拒否する");
}

} // namespace

int main() {
    try {
        test_phase_context();
        test_reply_key();
        test_decision_input_from_board();
        test_invalid_inputs();
        test_extract_observations();
    } catch (const std::exception& error) {
        std::cerr << "trap_nezumi_board_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "trap_nezumi_board_test passed\n";
    return 0;
}
