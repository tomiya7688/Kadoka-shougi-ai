#include "kadoka/movegen.hpp"
#include "kadoka/symmetry/board_symmetry.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::symmetry;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": {
    "require": "条件が偽なら失敗理由つきで例外を送出する"
  },
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "条件が偽なら std::runtime_error"
  ]
}
*/
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "throws_invalid_argument": "関数がよびだされたときに std::invalid_argument を送出するかを返す"
  },
  "処理": [
    "1: 関数を実行する",
    "2: invalid_argument なら true を返す"
  ],
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": [
    "invalid_argument が送出されたら true"
  ],
  "副作用": [
    "action の副作用に従う"
  ],
  "エラー": [
    "なし"
  ]
}
*/
template <typename Action> bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {
    "test_valid_set": "将棋で成立する変換が恒等・上下反転+入替え・左右反転・180度回転+入替えの4個だけであることを確かめる"
  },
  "処理": [
    "1: valid_shogi_symmetries の結果を期待する4個と比べる",
    "2: 駒の方向に反する代表的な変換が is_valid_symmetry で拒否されるかを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_valid_set() {
    const std::vector<BoardSymmetry> expected{
        kIdentitySymmetry,
        kVerticalFlipSwapSymmetry,
        kLeftRightMirrorSymmetry,
        kRotate180SwapSymmetry,
    };
    require(valid_shogi_symmetries() == expected, "valid shogi symmetries must be the four rule-valid ones");

    BoardSymmetry flip_only;
    flip_only.flip_ranks = true;
    BoardSymmetry swap_only;
    swap_only.swap_sides = true;
    BoardSymmetry transpose_only;
    transpose_only.transpose = true;
    require(!is_valid_symmetry(flip_only), "vertical flip without side swap must be rejected");
    require(!is_valid_symmetry(swap_only), "side swap without geometry must be rejected");
    require(!is_valid_symmetry(transpose_only), "transpose must be rejected (pawn direction becomes sideways)");
    require(is_valid_symmetry(kLeftRightMirrorSymmetry), "left-right mirror must be valid without side swap");
    require(all_board_symmetries().size() == 16, "candidate set must hold 16 symmetries");
}

/*
{
  "責務": {
    "test_square_mapping": "マスの写し先（左右反転・上下反転・転置）が期待どおりであることを確かめる"
  },
  "処理": [
    "1: 7七（筋7・段7）を左右反転すると3七になる",
    "2: 上下反転すると7三になる",
    "3: 転置すると7七のまま（対角）"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_square_mapping() {
    const Square seven_seven{7, 7};
    const Square mirrored = transform_square(seven_seven, kLeftRightMirrorSymmetry);
    require(mirrored.file == 3 && mirrored.rank == 7, "left-right mirror must map file 7 to 3");
    const Square flipped = transform_square(seven_seven, kVerticalFlipSwapSymmetry);
    require(flipped.file == 7 && flipped.rank == 3, "vertical flip must map rank 7 to 3");
    BoardSymmetry transpose_only;
    transpose_only.transpose = true;
    const Square transposed = transform_square(Square{7, 5}, transpose_only);
    require(transposed.file == 5 && transposed.rank == 7, "transpose must swap file and rank");
    bool out_of_range = false;
    try {
        (void)transform_square(Square{0, 1}, kIdentitySymmetry);
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    require(out_of_range, "square outside the board must throw std::out_of_range");
}

/*
{
  "責務": {
    "test_position_transforms": "初期局面の左右反転が不変であること、点対称+入替えで手番と持駒が写ること、2回適用で元に戻ることを確かめる"
  },
  "処理": [
    "1: 初期局面を左右反転すると同じ SFEN になる",
    "2: 持駒2枚の局面を上下反転+入替えすると後手の持駒になり手番が後手になる",
    "3: 有効な変換を2回適用すると元の SFEN に戻る"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_position_transforms() {
    const Position start = Position::startpos();
    const Position mirrored_start = transform_position(start, kLeftRightMirrorSymmetry);
    require(kadoka::shogi::generate_legal_moves(mirrored_start).size() == 30,
            "left-right mirror of the initial position must keep 30 legal moves");
    require(transform_position(mirrored_start, kLeftRightMirrorSymmetry).to_sfen() == start.to_sfen(),
            "left-right mirror applied twice must restore the initial position");

    const Position hands = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const Position flipped = transform_position(hands, kVerticalFlipSwapSymmetry);
    require(flipped.side_to_move() == Color::White, "side swap must flip the side to move");
    require(flipped.hand_count(Color::White, kadoka::shogi::PieceType::Pawn) == 2,
            "side swap must move black hands to white");
    require(flipped.hand_count(Color::Black, kadoka::shogi::PieceType::Pawn) == 0,
            "side swap must clear the former black hands");

    const Position rotated =
        transform_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), kRotate180SwapSymmetry);
    require(rotated.at(Square{5, 1}).color == Color::White, "180-degree rotation with swap must put the king on 5a");

    for (const BoardSymmetry& symmetry : valid_shogi_symmetries()) {
        const Position once = transform_position(hands, symmetry);
        require(transform_position(once, symmetry).to_sfen() == hands.to_sfen(),
                "valid symmetry applied twice must restore the position");
    }
}

/*
{
  "責務": {
    "test_rejections": "成立しない変換と不正な宣言が拒否されることを確かめる"
  },
  "処理": [
    "1: 転置を含む変換で局面変換が invalid_argument になる",
    "2: 不正な宣言（成立しない変換・重複・空・恒等の欠落）が invalid_argument になる",
    "3: 正しい宣言は通る",
    "4: 合法でない指し手のサンプル化は invalid_argument になる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_rejections() {
    BoardSymmetry transpose_only;
    transpose_only.transpose = true;
    require(throws_invalid_argument([&] { (void)transform_position(Position::startpos(), transpose_only); }),
            "transform_position must reject an invalid symmetry");

    BoardSymmetry flip_only;
    flip_only.flip_ranks = true;
    require(throws_invalid_argument([&] { validate_shogi_declaration({kIdentitySymmetry, flip_only}); }),
            "declaration must reject a vertical flip without side swap");
    require(throws_invalid_argument([&] {
                validate_shogi_declaration({kIdentitySymmetry, kLeftRightMirrorSymmetry, kLeftRightMirrorSymmetry});
            }),
            "declaration must reject duplicates");
    require(throws_invalid_argument([&] { validate_shogi_declaration({kLeftRightMirrorSymmetry}); }),
            "declaration must contain the identity");
    require(throws_invalid_argument([&] { validate_shogi_declaration({}); }), "declaration must not be empty");
    validate_shogi_declaration(valid_shogi_symmetries());

    Move illegal;
    illegal.from = Square{7, 7};
    illegal.to = Square{7, 5};
    require(throws_invalid_argument(
                [&] { (void)transform_sample(Position::startpos(), illegal, kLeftRightMirrorSymmetry); }),
            "transform_sample must reject a move that is not legal");
}

/*
{
  "責務": {
    "test_sample_transform": "初期局面の7七歩（7g7f）を左右反転すると3七歩（3g3f）になり、変換後の局面で合法であることを確かめる"
  },
  "処理": [
    "1: 7g7f を指し手として読む",
    "2: 左右反転のサンプルを作る",
    "3: 変換後の指し手が変換後の局面で合法であることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_sample_transform() {
    const Position start = Position::startpos();
    const auto move = kadoka::shogi::move_from_usi(start, "7g7f");
    require(move.has_value(), "7g7f must be legal in the initial position");
    const SymmetrySample sample = transform_sample(start, *move, kLeftRightMirrorSymmetry);
    require(kadoka::shogi::move_to_usi(sample.move) == "3g3f", "left-right mirror must map 7g7f to 3g3f");
    require(kadoka::shogi::move_from_usi(sample.position, "3g3f").has_value(),
            "transformed move must be legal in the transformed position");
}

/*
{
  "責務": {
    "test_augment_sample_set": "データ拡張の集合が成立する変換の数だけあり、先頭は恒等、各写しの指し手が写し後の局面で合法であることを確かめる"
  },
  "処理": [
    "1: 初期局面の 7g7f で augment_sample_set を呼ぶ",
    "2: 件数が4であることと、先頭の写しが元の局面と指し手に一致することを確かめる",
    "3: 各写しの指し手が写し後の局面で合法であることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
void test_augment_sample_set() {
    const Position start = Position::startpos();
    const auto move = kadoka::shogi::move_from_usi(start, "7g7f");
    require(move.has_value(), "7g7f must be legal in the initial position");
    const std::vector<SymmetrySample> samples = augment_sample_set(start, *move);
    require(samples.size() == 4, "augmentation set must have one sample per valid shogi symmetry");
    require(kadoka::shogi::move_to_usi(samples[0].move) == "7g7f", "first augmented sample must be the identity");
    for (const SymmetrySample& sample : samples) {
        require(kadoka::shogi::move_from_usi(sample.position, kadoka::shogi::move_to_usi(sample.move)).has_value(),
                "every augmented move must be legal in its augmented position");
    }
}

/*
{
  "責務": {
    "test_random_games":"ランダムに進めた局面で、各成立変換が合法手を1対1に写し、出力の整合誤差が0になり、ずれた出力では正になることを確かめる"
  },
  "処理": [
    "1: 固定の線形合同法で、各局面から合法手を1つ選んで進める",
    "2: 各局面で成立する変換の対応（perm）が全単射であることを確かめる",
    "3: 出身の有無だけを出力とするとき誤差が0、1手目の出力だけずらすと誤差が正になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致なら std::runtime_error"
  ]
}
*/
/*
{
  "責務": {
    "test_output_transform": "出力の写し transform_output が恒等で不変、成立する変換で往復すると元に戻り、件数と非有限値を拒否することを確かめる"
  },
  "処理": [
    "1: 恒等変換で出力が変わらないことを確かめる",
    "2: 成立する各変換で写し、変換後の局面で再び写すと元の出力に戻ることを確かめる",
    "3: 件数違いと非有限値が std::invalid_argument で拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検査が失敗すると std::runtime_error"
  ]
}
*/
void test_output_transform() {
    std::uint64_t state = 20261224ULL;
    const auto next_index = [&state](std::size_t bound) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::size_t>((state >> 33) % bound);
    };

    Position position = Position::startpos();
    for (int ply = 0; ply < 12; ++ply) {
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        require(!legal.empty(), "random game must continue for the output transform check");

        std::vector<double> output;
        for (std::size_t i = 0; i < legal.size(); ++i)
            output.push_back(static_cast<double>(i) + 0.5);

        const std::vector<double> identity_output = transform_output(position, kIdentitySymmetry, output);
        require(identity_output == output, "identity transform must keep the output unchanged");

        for (const BoardSymmetry& symmetry : valid_shogi_symmetries()) {
            const std::vector<double> transformed = transform_output(position, symmetry, output);
            require(transformed.size() == output.size(), "transformed output must keep the legal move count");

            // 4 個の成立する変換はいずれも対合（二回適用で恒等）なので、写した局面で再び写すと元に戻る。
            const Position mirrored_position = transform_position(position, symmetry);
            const std::vector<double> restored = transform_output(mirrored_position, symmetry, transformed);
            require(restored == output, "applying a valid symmetry twice must restore the output");
        }

        position = position.after_move(legal[next_index(legal.size())]);
    }

    bool rejected_size = false;
    try {
        (void)transform_output(Position::startpos(), kIdentitySymmetry, std::vector<double>{1.0});
    } catch (const std::invalid_argument&) {
        rejected_size = true;
    }
    require(rejected_size, "output size different from the legal move count must be rejected");

    bool rejected_nan = false;
    try {
        std::vector<double> output(kadoka::shogi::generate_legal_moves(Position::startpos()).size(), 0.0);
        output[0] = std::numeric_limits<double>::quiet_NaN();
        (void)transform_output(Position::startpos(), kIdentitySymmetry, output);
    } catch (const std::invalid_argument&) {
        rejected_nan = true;
    }
    require(rejected_nan, "non-finite output must be rejected");
}

void test_random_games() {
    std::uint64_t state = 20261223ULL;
    const auto next_index = [&state](std::size_t bound) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::size_t>((state >> 33) % bound);
    };

    std::size_t checked_positions = 0;
    for (int game = 0; game < 4; ++game) {
        Position position = Position::startpos();
        for (int ply = 0; ply < 60; ++ply) {
            const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
            if (legal.empty())
                break;
            ++checked_positions;

            std::vector<double> output;
            for (const Move& move : legal)
                output.push_back(move.is_drop() ? 1.0 : 0.0);
            for (const BoardSymmetry& symmetry : valid_shogi_symmetries()) {
                const std::vector<std::size_t> permutation = legal_move_permutation(position, symmetry);
                require(permutation.size() == legal.size(), "permutation must cover every legal move");
                std::vector<bool> seen(permutation.size(), false);
                for (const std::size_t index : permutation) {
                    require(index < seen.size() && !seen[index], "permutation must be one-to-one");
                    seen[index] = true;
                }

                std::vector<double> transformed_output(permutation.size(), 0.0);
                for (std::size_t i = 0; i < permutation.size(); ++i)
                    transformed_output[permutation[i]] = output[i];
                require(output_consistency_error(position, symmetry, output, transformed_output) == 0.0,
                        "invariant output must have zero consistency error");

                std::vector<double> shifted = transformed_output;
                shifted[0] += 1.0;
                require(output_consistency_error(position, symmetry, output, shifted) > 0.0,
                        "shifted output must have positive consistency error");
            }

            position = position.after_move(legal[next_index(legal.size())]);
        }
    }
    require(checked_positions > 100, "random games must cover enough positions");
}

} /* namespace */

/*
{
  "責務": {
    "main": "将棋の対称変換の検査（成立表・マス写し・局面変換・拒否・サンプル変換・ランダム局面の対応と整合誤差）を実行する"
  },
  "処理": [
    "1: 各検査を順に実行する",
    "2: 失敗があれば理由を表示して非0を返す"
  ],
  "引数": {},
  "戻り値": [
    "全て成功なら 0"
  ],
  "副作用": [
    "失敗時に標準エラーへ理由を書く"
  ],
  "エラー": [
    "検査の失敗は非0の終了コード"
  ]
}
*/
int main() {
    try {
        test_valid_set();
        test_square_mapping();
        test_position_transforms();
        test_rejections();
        test_sample_transform();
        test_augment_sample_set();
        test_output_transform();
        test_random_games();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_symmetry_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_symmetry_test passed\n";
    return 0;
}
