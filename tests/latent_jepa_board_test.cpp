/* {
  "責務": {"latent_jepa_board_test": "局面・合法手の特徴量化 adapter の次元・one-hot・持ち駒・不正入力の拒否と、潜在予測器への接続（有限な損失）を検証する"},
  "依存": ["kadoka_shogi_latent_jepa_board", "kadoka_shogi_core"]
} */

#include "kadoka/latent_jepa/board_features.hpp"
#include "kadoka/latent_jepa/jepa_core.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::latent_jepa::encode_move;
using kadoka::latent_jepa::encode_position;
using kadoka::latent_jepa::kBoardActionDim;
using kadoka::latent_jepa::kBoardObservationDim;
using kadoka::latent_jepa::LatentJepa;
using kadoka::latent_jepa::LatentJepaConfig;
using kadoka::latent_jepa::Transition;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

int failures = 0;

/* 条件が偽なら失敗を数えて表示する */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message.c_str());
    }
}

/* 2つの値が許容誤差内で等しいか調べる */
bool near_equal(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-12;
}

/* 盤部分（81 マス × 29 チャネル）の one-hot 性を調べ、空マスの数を返す */
std::size_t check_board_one_hot(const std::vector<double>& features, const std::string& label) {
    std::size_t empty_squares = 0;
    for (std::size_t square = 0; square < 81; ++square) {
        double sum = 0.0;
        for (std::size_t channel = 0; channel < 29; ++channel) {
            const double value = features[square * 29 + channel];
            sum += value;
            if (channel == 0 && value == 1.0)
                ++empty_squares;
        }
        expect(sum == 1.0, label + ": 各マスは one-hot であるべき");
    }
    return empty_squares;
}

/* 初期局面の次元・盤の one-hot・持ち駒と手番を調べる */
void test_startpos_encoding() {
    const Position start = Position::startpos();
    const auto features = encode_position(start);
    expect(features.size() == kBoardObservationDim, "観測の次元が kBoardObservationDim と一致する");
    expect(check_board_one_hot(features, "startpos") == 81 - 40, "初期局面の空マスは 41 のはず（駒は 40 枚）");
    bool hands_zero = true;
    for (std::size_t i = 81 * 29; i < 81 * 29 + 14; ++i) {
        hands_zero = hands_zero && features[i] == 0.0;
    }
    expect(hands_zero, "初期局面の持ち駒は 0");
    expect(features.back() == 0.0, "先手番は 0");
}

/* 持ち駒の枚数を 18 で割った値と、後手番の符号化を調べる */
void test_hands_and_side_to_move() {
    // 先手の歩2枚、後手の金1枚、後手番
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2Pg 1");
    const auto features = encode_position(position);
    const std::size_t hand_offset = 81 * 29;
    expect(near_equal(features[hand_offset + 0], 2.0 / 18.0), "先手の歩の持ち駒は 2/18");
    expect(near_equal(features[hand_offset + 7 + 4], 1.0 / 18.0), "後手の金の持ち駒は 1/18");
    expect(features.back() == 1.0, "後手番は 1");
}

/* 合法手の特徴が次元どおりで、初期局面の30手が互いに異なることを調べる */
void test_legal_move_features() {
    const Position start = Position::startpos();
    const auto moves = kadoka::shogi::generate_legal_moves(start);
    expect(moves.size() == 30, "初期局面の合法手は 30 のはず");
    std::set<std::vector<double>> distinct;
    for (const Move& move : moves) {
        const auto features = encode_move(move);
        expect(features.size() == kBoardActionDim, "行動の次元が kBoardActionDim と一致する");
        double from_sum = 0.0;
        for (std::size_t i = 0; i < 81; ++i)
            from_sum += features[i];
        expect(from_sum == (move.is_drop() ? 0.0 : 1.0), "移動元は通常手だけ one-hot");
        double to_sum = 0.0;
        for (std::size_t i = 81; i < 162; ++i)
            to_sum += features[i];
        expect(to_sum == 1.0, "移動先は one-hot");
        distinct.insert(features);
    }
    expect(distinct.size() == moves.size(), "異なる合法手は異なる特徴になる");
}

/* 盤外のマスや範囲外の駒種を拒否することを調べる */
void test_invalid_moves_rejected() {
    Move bad_to{};
    bad_to.from = Square{7, 7};
    bad_to.to = Square{0, 1};
    bool threw = false;
    try {
        (void)encode_move(bad_to);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "盤外の移動先は std::invalid_argument で拒否する");

    Move bad_drop{};
    bad_drop.to = Square{5, 5};
    bad_drop.drop_piece = PieceType::King;
    threw = false;
    try {
        (void)encode_move(bad_drop);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "玉の持ち駒は std::invalid_argument で拒否する");
}

/* 合法手の遷移を潜在予測器に与えて、有限な損失で学習できることを調べる */
void test_connects_to_latent_jepa() {
    const Position start = Position::startpos();
    std::vector<Transition> batch;
    for (const Move& move : kadoka::shogi::generate_legal_moves(start)) {
        batch.push_back(Transition{
            encode_position(start),
            encode_move(move),
            encode_position(start.after_move(move)),
        });
    }

    LatentJepaConfig config;
    config.input_dim = kBoardObservationDim;
    config.latent_dim = 4;
    config.action_dim = kBoardActionDim;
    config.seed = 551;
    LatentJepa model(config);
    double last_total = 0.0;
    for (int step = 0; step < 3; ++step) {
        last_total = model.train_step(batch).total;
    }
    expect(std::isfinite(last_total), "合法手の遷移で学習した損失が有限である");
}

} // namespace

int main() {
    test_startpos_encoding();
    test_hands_and_side_to_move();
    test_legal_move_features();
    test_invalid_moves_rejected();
    test_connects_to_latent_jepa();
    if (failures != 0) {
        std::printf("latent_jepa_board_test: %d 件失敗\n", failures);
        return 1;
    }
    std::printf("latent_jepa_board_test: すべて成功\n");
    return 0;
}
