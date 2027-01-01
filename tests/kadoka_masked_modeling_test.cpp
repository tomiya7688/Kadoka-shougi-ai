#include "kadoka/pretrain/masked_modeling.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pretrain::make_masked_sequence;
using kadoka::pretrain::make_observed_masked_sequence;
using kadoka::pretrain::masked_match_loss;
using kadoka::pretrain::MaskedSequence;
using kadoka::pretrain::MaskingPolicy;
using kadoka::pretrain::select_mask_positions;
using kadoka::pretrain::Token;

/* {
   "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
   "処理": ["1: 条件が偽なら例外を送出する"],
   "引数": {"condition": "期待条件", "message": "失敗理由"},
   "戻り値": [],
   "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
   "責務": {"expect_invalid_argument": "不正な入力が invalid_argument で拒否されることを確認する"},
   "処理": ["1: 関数を呼ぶ", "2: invalid_argument が送出されたことを確認する"],
   "引数": {"name": "検査名", "action": "不正入力で呼ぶ処理"},
   "戻り値": [],
   "エラー": {"runtime_error": "拒否されない、または別の例外が送出された場合"}
} */
template <typename Action> void expect_invalid_argument(const std::string& name, Action action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, name + " must be rejected with invalid_argument");
}

/* {
   "責務": {"sample_tokens": "テスト用の系列を作る。値は位置ごとに異なり、mask_token と衝突しない"},
   "処理": ["1: 長さ分の既知のトークンを昇順に作る"],
   "引数": {"length": "系列の長さ"},
   "戻り値": {"tokens": "テスト用の系列"}
} */
std::vector<Token> sample_tokens(const std::size_t length) {
    std::vector<Token> tokens;
    for (std::size_t index = 0; index < length; ++index)
        tokens.push_back(static_cast<Token>(100 + index));
    return tokens;
}

/* {
   "責務": {"test_positions_are_reproducible": "同じ seed なら同じ位置になり、異なる seed では位置が変わることを確認する"},
   "処理": ["1: 同じ入力を2回呼んで一致を比べる", "2: 別の seed で違う結果になることを確認する"],
   "引数": {},
   "戻り値": []
} */
void test_positions_are_reproducible() {
    const MaskingPolicy policy{.mask_probability = 0.3, .min_masked_count = 1};
    const auto first = select_mask_positions(200, 12345, policy);
    const auto second = select_mask_positions(200, 12345, policy);
    require(first == second, "the same seed must give the same positions");
    bool any_different = false;
    for (std::uint64_t seed = 1; seed <= 5 && !any_different; ++seed)
        any_different = select_mask_positions(200, seed, policy) != first;
    require(any_different, "different seeds must be able to give different positions");
}

/* {
   "責務": {"test_positions_are_sorted_unique_and_in_range": "位置が昇順・重複なし・系列内であることを確認する"},
   "処理": ["1: 複数の seed と確率で位置を作る", "2: 昇順・一意・範囲を検査する"],
   "引数": {},
   "戻り値": []
} */
void test_positions_are_sorted_unique_and_in_range() {
    for (const double probability : {0.0, 0.15, 0.5, 1.0}) {
        for (std::uint64_t seed = 0; seed < 20; ++seed) {
            const MaskingPolicy policy{.mask_probability = probability, .min_masked_count = 1};
            const auto positions = select_mask_positions(37, seed, policy);
            require(!positions.empty(), "min_masked_count=1 must always mask at least one position");
            for (std::size_t index = 0; index < positions.size(); ++index) {
                require(positions[index] < 37, "position must be inside the sequence");
                if (index > 0)
                    require(positions[index - 1] < positions[index], "positions must be strictly ascending");
            }
        }
    }
}

/* {
   "責務": {"test_probability_extremes": "確率0は最低数だけ、確率1は全位置を隠すことを確認する"},
   "処理": ["1: 確率0で最低数を確認する", "2: 確率1で全位置を確認する"],
   "引数": {},
   "戻り値": []
} */
void test_probability_extremes() {
    const auto none = select_mask_positions(50, 7, {.mask_probability = 0.0, .min_masked_count = 3});
    require(none.size() == 3, "probability 0 must mask exactly min_masked_count positions");

    const auto all = select_mask_positions(50, 7, {.mask_probability = 1.0, .min_masked_count = 1});
    require(all.size() == 50, "probability 1 must mask every position");
    for (std::size_t index = 0; index < all.size(); ++index)
        require(all[index] == index, "probability 1 must list positions 0..n-1");
}

/* {
   "責務": {"test_sequence_records_masked_positions": "マスク済み系列が隠した位置だけを変え、正解を記録することを確認する"},
   "処理": [
     "1: 元の系列とマスク記号を用意する",
     "2: マスク済み系列を作る",
     "3: 隠した位置が mask_token、それ以外が元の値であることを確かめる",
     "4: targets が元の値と一致することを確かめる"
   ],
   "引数": {},
   "戻り値": []
} */
void test_sequence_records_masked_positions() {
    const auto original = sample_tokens(40);
    const MaskingPolicy policy{.mask_probability = 0.25, .min_masked_count = 1};
    const MaskedSequence masked = make_masked_sequence(original, 99, policy);

    require(masked.tokens.size() == original.size(), "masked sequence must keep the length");
    require(masked.targets.size() == masked.masked_positions.size(), "targets must match the masked positions");

    std::size_t next = 0;
    for (std::size_t position = 0; position < original.size(); ++position) {
        const bool is_masked = next < masked.masked_positions.size() && masked.masked_positions[next] == position;
        if (is_masked) {
            require(masked.tokens[position] == policy.mask_token, "masked position must hold the mask token");
            require(masked.targets[next] == original[position], "target must be the original token");
            ++next;
        } else {
            require(masked.tokens[position] == original[position], "unmasked position must keep the original token");
        }
    }
    require(next == masked.masked_positions.size(), "every recorded position must be visited");
}

/* {
   "責務": {"test_default_policy_is_reproducible": "既定の方針でも同じ入力から同じ結果になることを確認する"},
   "処理": ["1: 既定の方針で2回作る", "2: 全項目が一致することを確かめる"],
   "引数": {},
   "戻り値": []
} */
void test_default_policy_is_reproducible() {
    const auto original = sample_tokens(64);
    const MaskedSequence first = make_masked_sequence(original, 2026);
    const MaskedSequence second = make_masked_sequence(original, 2026);
    require(first.tokens == second.tokens, "tokens must match for the same seed");
    require(first.masked_positions == second.masked_positions, "positions must match for the same seed");
    require(first.targets == second.targets, "targets must match for the same seed");
}

/* {
   "責務": {"test_loss_counts_only_masked_positions": "損失が隠した位置の不一致だけを数えることを確認する"},
   "処理": [
     "1: 隠した位置の予測を正解と一致させる",
     "2: 隠していない位置を誤らせても損失が0のままであることを確かめる",
     "3: 隠した位置を半分誤らせて0.5になることを確かめる"
   ],
   "引数": {},
   "戻り値": []
} */
void test_loss_counts_only_masked_positions() {
    const auto original = sample_tokens(10);
    const MaskedSequence masked = make_masked_sequence(original, 5, {.mask_probability = 0.5, .min_masked_count = 1});

    // 完全一致の予測では、隠していない位置の誤りを無視する。
    std::vector<Token> predictions = original;
    for (std::size_t position = 0; position < predictions.size(); ++position) {
        bool is_masked = false;
        for (const std::size_t masked_position : masked.masked_positions)
            is_masked = is_masked || masked_position == position;
        if (!is_masked)
            predictions[position] = 0xFFFFFFF0u;
    }
    const auto perfect = masked_match_loss(masked, predictions);
    require(perfect.loss == 0.0, "unmasked mistakes must not change the loss");
    require(perfect.mismatch_count == 0, "no masked position mismatches");
    require(perfect.masked_count == masked.masked_positions.size(), "masked_count must count masked positions");

    // 隠した位置の半分だけを誤らせる。
    std::vector<Token> half_wrong = original;
    for (std::size_t index = 0; index < masked.masked_positions.size(); index += 2)
        half_wrong[masked.masked_positions[index]] = 0xFFFFFFF0u;
    const auto half = masked_match_loss(masked, half_wrong);
    const std::size_t expected_mismatch = (masked.masked_positions.size() + 1) / 2;
    require(half.mismatch_count == expected_mismatch, "mismatch_count must count wrong masked positions");
    const double expected_loss =
        static_cast<double>(expected_mismatch) / static_cast<double>(masked.masked_positions.size());
    require(std::abs(half.loss - expected_loss) < 1e-12, "loss must be mismatch divided by masked count");
}

/* {
   "責務": {"test_loss_bounds": "全件誤りで損失が1になり、損失は0以上1以下であることを確認する"},
   "処理": ["1: 全隠し位置を誤らせて損失を確認する"],
   "引数": {},
   "戻り値": []
} */
void test_loss_bounds() {
    const auto original = sample_tokens(12);
    const MaskedSequence masked = make_masked_sequence(original, 11, {.mask_probability = 1.0, .min_masked_count = 1});
    std::vector<Token> all_wrong(original.size(), 0xFFFFFFF0u);
    const auto result = masked_match_loss(masked, all_wrong);
    require(result.loss == 1.0, "all masked positions wrong must give loss 1");
    require(result.loss >= 0.0 && result.loss <= 1.0, "loss must be within [0, 1]");
}

/* {
   "責務": {"test_invalid_inputs_are_rejected": "不正な入力と設定が invalid_argument で拒否されることを確認する"},
   "処理": [
     "1: 空の系列、マスク記号を含む系列、範囲外や非有限の確率、最低数超過を検査する",
     "2: 損失の件数不一致、隠した位置なし、位置の範囲外を検査する"
   ],
   "引数": {},
   "戻り値": []
} */
void test_invalid_inputs_are_rejected() {
    const std::vector<Token> empty;
    expect_invalid_argument("empty sequence", [&] { (void)make_masked_sequence(empty, 1); });
    expect_invalid_argument("empty length", [] { (void)select_mask_positions(0, 1); });

    const MaskingPolicy default_policy{};
    const std::vector<Token> with_mask = {1, default_policy.mask_token, 3};
    expect_invalid_argument("token equal to mask_token",
                            [&] { (void)make_masked_sequence(with_mask, 1, default_policy); });

    expect_invalid_argument("negative probability",
                            [] { (void)select_mask_positions(5, 1, {.mask_probability = -0.1}); });
    expect_invalid_argument("probability above one",
                            [] { (void)select_mask_positions(5, 1, {.mask_probability = 1.5}); });
    expect_invalid_argument("NaN probability", [] {
        (void)select_mask_positions(5, 1, {.mask_probability = std::numeric_limits<double>::quiet_NaN()});
    });
    expect_invalid_argument("infinite probability", [] {
        (void)select_mask_positions(5, 1, {.mask_probability = std::numeric_limits<double>::infinity()});
    });
    expect_invalid_argument("min_masked_count above length", [] {
        (void)select_mask_positions(5, 1, {.mask_probability = 0.5, .min_masked_count = 6});
    });

    const auto original = sample_tokens(4);
    const MaskedSequence masked = make_masked_sequence(original, 3, {.mask_probability = 0.0, .min_masked_count = 1});
    expect_invalid_argument("prediction length mismatch",
                            [&] { (void)masked_match_loss(masked, std::vector<Token>{1, 2}); });

    const MaskedSequence none{original, {}, {}};
    expect_invalid_argument("loss without masked positions", [&] { (void)masked_match_loss(none, original); });

    MaskedSequence broken = masked;
    broken.masked_positions = {99};
    expect_invalid_argument("position outside sequence", [&] { (void)masked_match_loss(broken, original); });
}

/* {
   "責務": {"test_invalid_input_does_not_change_seed_result": "拒否された呼び出しが後続の結果に影響しないことを確認する"},
   "処理": ["1: 不正入力を拒否させる", "2: 同じ seed の正常呼び出しが前後で一致することを確かめる"],
   "引数": {},
   "戻り値": []
} */
void test_invalid_input_does_not_change_seed_result() {
    const auto before = select_mask_positions(30, 77, {.mask_probability = 0.2});
    expect_invalid_argument("invalid probability",
                            [] { (void)select_mask_positions(30, 77, {.mask_probability = 2.0}); });
    const auto after = select_mask_positions(30, 77, {.mask_probability = 0.2});
    require(before == after, "a rejected call must not affect later results");
}

/* {
   "責務": {"test_observable_masking_hides_unobservable_positions": "観測できない位置が入力にも正解にも現れず、観測できる位置だけが隠される"},
   "処理": [
     "1: 観測できない位置を含む系列で、全確率のマスクを作る",
     "2: 観測できない位置が隠れず、入力に元の値が残らないことを確かめる",
     "3: 正解と隠した位置が観測できる位置だけであることを確かめる",
     "4: 観測できる位置が最低数に届かない、または値の衝突がある入力を拒否する"
   ],
   "引数": {},
   "戻り値": [],
   "エラー": {"runtime_error": "検査が失敗した場合"}
} */
void test_observable_masking_hides_unobservable_positions() {
    const std::vector<Token> tokens = sample_tokens(40);
    std::vector<bool> observable(tokens.size(), true);
    for (std::size_t index = 0; index < tokens.size(); index += 3)
        observable[index] = false;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        const MaskedSequence masked =
            make_observed_masked_sequence(tokens, observable, seed, {.mask_probability = 0.5});
        require(masked.tokens.size() == tokens.size(), "observable masking must keep the length");
        std::size_t target_index = 0;
        for (std::size_t index = 0; index < tokens.size(); ++index) {
            if (!observable[index]) {
                require(masked.tokens[index] == MaskingPolicy{}.mask_token,
                        "an unobservable position must not appear in the input");
                continue;
            }
            const bool is_masked =
                target_index < masked.masked_positions.size() && masked.masked_positions[target_index] == index;
            if (is_masked) {
                require(masked.tokens[index] == MaskingPolicy{}.mask_token,
                        "a masked observable position must be replaced in the input");
                require(masked.targets[target_index] == tokens[index], "targets must record the original value");
                ++target_index;
            } else {
                require(masked.tokens[index] == tokens[index], "an unmasked observable position must keep its value");
            }
        }
        require(target_index == masked.masked_positions.size(), "every masked position must be an observable one");
        for (const std::size_t position : masked.masked_positions)
            require(observable[position], "a hidden position must never be chosen as a target");
    }

    // 観測できる位置が最低数に届かなければ拒否する。
    std::vector<bool> mostly_hidden(tokens.size(), false);
    mostly_hidden[0] = true;
    expect_invalid_argument("observable positions below min_masked_count", [&] {
        (void)make_observed_masked_sequence(tokens, mostly_hidden, 1, {.min_masked_count = 2});
    });
    // observable の長さが一致しなければ拒否する。
    expect_invalid_argument("observable length mismatch",
                            [&] { (void)make_observed_masked_sequence(tokens, std::vector<bool>(3, true), 1); });
    // 観測できる位置が mask_token と同じ値なら拒否する。
    std::vector<Token> conflicting = sample_tokens(4);
    conflicting[2] = std::numeric_limits<Token>::max();
    expect_invalid_argument("observable mask-token conflict",
                            [&] { (void)make_observed_masked_sequence(conflicting, std::vector<bool>(4, true), 1); });
    // 観測できない位置の値が mask_token と同じでも、入力と見なさないので拒否しない。
    (void)make_observed_masked_sequence(conflicting, std::vector<bool>{true, true, false, true}, 1);
}

} // namespace

/* {
   "責務": {"main": "マスク位置・系列・損失の回帰テストを順に実行する"},
   "処理": ["1: 各検査を実行する", "2: 1件でも失敗すれば終了コードを1にする"],
   "引数": {},
   "戻り値": {"exit_code": "全件成功で0、失敗で1"}
} */
int main() {
    try {
        test_positions_are_reproducible();
        test_positions_are_sorted_unique_and_in_range();
        test_probability_extremes();
        test_sequence_records_masked_positions();
        test_default_policy_is_reproducible();
        test_loss_counts_only_masked_positions();
        test_loss_bounds();
        test_invalid_inputs_are_rejected();
        test_invalid_input_does_not_change_seed_result();
        test_observable_masking_hides_unobservable_positions();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_masked_modeling_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_masked_modeling_test passed\n";
    return 0;
}
