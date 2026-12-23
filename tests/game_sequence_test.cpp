#include "kadoka/sequence/game_sequence.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::sequence::causal_attention_mask;
using kadoka::sequence::encode_history;
using kadoka::sequence::EncodedSequence;
using kadoka::sequence::kPadToken;
using kadoka::sequence::mean_next_move_nll;
using kadoka::sequence::next_move_nll;
using kadoka::sequence::SequenceSpec;

/* {
  "責務": "require: 期待条件が偽なら失敗理由付きで例外を送出する（Release でも評価する）",
  "処理": ["条件が偽なら runtime_error を投げる"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid: 関数が std::invalid_argument を投げることを確かめる",
  "処理": ["関数を実行し、invalid_argument なら成功、それ以外は失敗にする"],
  "引数": { "action": "実行する処理", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "例外が投げられなかったとき" }
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_encode_short_history: 手が上限に満たない時の埋め草とマスクを検証する",
  "処理": ["手 2 件を max_length 4 で系列化し、トークン・マスク・実長を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_encode_short_history() {
    const SequenceSpec spec{.action_count = 10, .max_length = 4};
    const std::vector<std::uint32_t> actions{3, 7};
    const EncodedSequence encoded = encode_history(spec, actions);
    require(encoded.tokens == std::vector<std::uint32_t>({4, 8, kPadToken, kPadToken}),
            "short history tokens must be id + 1 and padded at the tail");
    require(encoded.padding_mask == std::vector<std::uint8_t>({1, 1, 0, 0}), "padding mask must mark only real tokens");
    require(encoded.real_length == 2, "real_length must count actions");
}

/* {
  "責務": "test_encode_truncates_to_latest: 上限を超えた時に最新の手だけを残すことを検証する",
  "処理": ["手 5 件を max_length 3 で系列化し、末尾 3 件だけが残ることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_encode_truncates_to_latest() {
    const SequenceSpec spec{.action_count = 10, .max_length = 3};
    const std::vector<std::uint32_t> actions{0, 1, 2, 3, 4};
    const EncodedSequence encoded = encode_history(spec, actions);
    require(encoded.tokens == std::vector<std::uint32_t>({3, 4, 5}),
            "truncation must keep the latest max_length actions in order");
    require(encoded.padding_mask == std::vector<std::uint8_t>({1, 1, 1}), "full history must have no padding");
    require(encoded.real_length == 3, "real_length must equal max_length after truncation");
}

/* {
  "責務": "test_encode_empty_history: 空の履歴が開始局面として扱われることを検証する",
  "処理": ["空の手列を系列化し、実長 0 と全埋め草を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_encode_empty_history() {
    const SequenceSpec spec{.action_count = 5, .max_length = 2};
    const EncodedSequence encoded = encode_history(spec, std::vector<std::uint32_t>{});
    require(encoded.real_length == 0, "empty history must have real_length 0");
    require(encoded.tokens == std::vector<std::uint32_t>({kPadToken, kPadToken}), "empty history must be all padding");
}

/* {
  "責務": "test_encode_rejects_invalid_input: 不正な設定と範囲外の手を拒否することを検証する",
  "処理": ["action_count 0、max_length 0、範囲外の手の各場合で invalid_argument を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
} */
void test_encode_rejects_invalid_input() {
    const std::vector<std::uint32_t> actions{1};
    expect_invalid([&] { encode_history(SequenceSpec{.action_count = 0, .max_length = 2}, actions); },
                   "action_count 0 must be rejected");
    expect_invalid([&] { encode_history(SequenceSpec{.action_count = 3, .max_length = 0}, actions); },
                   "max_length 0 must be rejected");
    expect_invalid(
        [&] { encode_history(SequenceSpec{.action_count = 3, .max_length = 2}, std::vector<std::uint32_t>{3}); },
        "action id equal to action_count must be rejected");
}

/* {
  "責務": "test_causal_mask: 因果的マスクが未来と埋め草を見ないことを検証する",
  "処理": ["実長 2・max_length 3 のマスクを作り、各行の 1 の位置を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_causal_mask() {
    const SequenceSpec spec{.action_count = 4, .max_length = 3};
    const EncodedSequence encoded = encode_history(spec, std::vector<std::uint32_t>{0, 1});
    const std::vector<std::uint8_t> mask = causal_attention_mask(encoded);
    const std::vector<std::uint8_t> expected{
        1, 0, 0, // 行 0 は自分だけ
        1, 1, 0, // 行 1 は 0 と自分
        1, 1, 0, // 行 2 は埋め草の列 2 を見ない
    };
    require(mask == expected, "causal mask must allow only earlier real tokens");
}

/* {
  "責務": "test_nll_value: 正解の確率から負の対数尤度を求めることを検証する",
  "処理": ["一様分布と確率 1 の分布で期待値を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_nll_value() {
    const std::vector<double> uniform(4, 0.25);
    const double loss = next_move_nll(uniform, 2);
    require(std::fabs(loss - std::log(4.0)) < 1e-12, "uniform loss must equal log(action_count)");
    const std::vector<double> certain{0.0, 1.0, 0.0};
    require(std::fabs(next_move_nll(certain, 1)) < 1e-12, "certain correct move must have zero loss");
}

/* {
  "責務": "test_nll_floor: 正解の確率が 0 でも有限な損失になることを検証する",
  "処理": ["確率 0 の正解で損失が有限かつ下限相当の値になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "損失が有限でないとき" }
} */
void test_nll_floor() {
    const std::vector<double> distribution{1.0, 0.0};
    const double loss = next_move_nll(distribution, 1);
    require(std::isfinite(loss), "zero probability must give a finite loss");
    require(std::fabs(loss + std::log(1e-12)) < 1e-9, "zero probability must use the 1e-12 floor");
}

/* {
  "責務": "test_nll_rejects_invalid: 不正な分布と範囲外の正解を拒否することを検証する",
  "処理": ["長さ違い、負の値、合計違い、正解の範囲外の各場合で invalid_argument を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
} */
void test_nll_rejects_invalid() {
    const std::vector<double> ok{0.5, 0.5};
    expect_invalid([&] { next_move_nll(std::vector<double>{}, 0); }, "empty distribution must be rejected");
    expect_invalid([&] { next_move_nll(std::vector<double>{-0.5, 1.5}, 0); }, "negative value must be rejected");
    expect_invalid([&] { next_move_nll(std::vector<double>{0.5, 0.6}, 0); }, "sum away from 1 must be rejected");
    expect_invalid([&] { next_move_nll(std::vector<double>{std::nan(""), 1.0}, 1); }, "NaN must be rejected");
    expect_invalid([&] { next_move_nll(ok, 2); }, "target out of range must be rejected");
}

/* {
  "責務": "test_mean_nll: 複数局面の平均と行列の大きさ検査を検証する",
  "処理": ["2 行の平均を確かめ、大きさの合わない入力を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
} */
void test_mean_nll() {
    const std::vector<double> rows{
        1.0, 0.0, // 正解 0 の損失は 0
        0.5, 0.5, // 正解 1 の損失は log 2
    };
    const std::vector<std::size_t> targets{0, 1};
    const double mean = mean_next_move_nll(2, rows, targets);
    require(std::fabs(mean - std::log(2.0) / 2.0) < 1e-12, "mean must average row losses");

    expect_invalid([&] { mean_next_move_nll(2, rows, std::vector<std::size_t>{0}); },
                   "row count mismatch must be rejected");
    expect_invalid([&] { mean_next_move_nll(2, rows, std::vector<std::size_t>{}); }, "empty targets must be rejected");
    expect_invalid([&] { mean_next_move_nll(0, rows, targets); }, "action_count 0 must be rejected");
}

} // namespace

int main() {
    try {
        test_encode_short_history();
        test_encode_truncates_to_latest();
        test_encode_empty_history();
        test_encode_rejects_invalid_input();
        test_causal_mask();
        test_nll_value();
        test_nll_floor();
        test_nll_rejects_invalid();
        test_mean_nll();
    } catch (const std::exception& error) {
        std::cerr << "game_sequence_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "game_sequence_test passed\n";
    return 0;
}
