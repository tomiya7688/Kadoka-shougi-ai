#include "kadoka/move_selector/move_selector.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::move_selector::ArgmaxSelector;
using kadoka::move_selector::FallbackSelector;
using kadoka::move_selector::MoveSelector;
using kadoka::move_selector::ScoredMove;
using kadoka::move_selector::TopKSelector;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_move: 行先のマスだけで区別できる指し手を作る],
//   処理: [1: 行先の筋と段を設定する],
//   引数: [file: 行先の筋] [rank: 行先の段],
//   戻り値: [move: 作った指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move make_move(const std::uint8_t file, const std::uint8_t rank) {
    Move move{};
    move.from = Square{7, 7};
    move.to = Square{file, rank};
    return move;
}

// {
//   責務: [same_move: 行先で2つの指し手が同じかを判定する],
//   処理: [1: 行先の筋と段を比べる],
//   引数: [lhs: 比較する手] [rhs: 比較する手],
//   戻り値: [same: 同じならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.to == rhs.to;
}

// {
//   責務: [test_argmax_picks_highest: 最高点の手を選ぶことを確かめる],
//   処理: [1: 最高点を含む候補を渡す] [2: 最高点の手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_argmax_picks_highest() {
    ArgmaxSelector selector;
    const std::vector<ScoredMove> candidates{
        {make_move(1, 1), 0.2},
        {make_move(2, 2), 0.9},
        {make_move(3, 3), 0.5},
    };
    const auto move = selector.select(candidates);
    require(move.has_value() && same_move(*move, make_move(2, 2)), "argmax must pick the highest score");
    require(selector.name() == "argmax", "argmax name");
}

// {
//   責務: [test_argmax_tie_keeps_first: 同点では先に並んだ手を選ぶことを確かめる],
//   処理: [1: 同点の候補を先頭と後方に置く] [2: 先頭の手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_argmax_tie_keeps_first() {
    ArgmaxSelector selector;
    const std::vector<ScoredMove> candidates{
        {make_move(4, 4), 0.7},
        {make_move(5, 5), 0.7},
    };
    const auto move = selector.select(candidates);
    require(move.has_value() && same_move(*move, make_move(4, 4)), "argmax tie must keep the first candidate");
}

// {
//   責務: [test_nan_and_infinity_are_excluded: 非有限のスコアが選ばれないことを確かめる],
//   処理: [1: NaNと無限大を最高位の位置に置く] [2: 有限の候補だけが選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_nan_and_infinity_are_excluded() {
    ArgmaxSelector argmax;
    TopKSelector top_k(3, 1);
    const std::vector<ScoredMove> candidates{
        {make_move(1, 1), std::numeric_limits<double>::quiet_NaN()},
        {make_move(2, 2), std::numeric_limits<double>::infinity()},
        {make_move(3, 3), -0.5},
    };
    const auto best = argmax.select(candidates);
    require(best.has_value() && same_move(*best, make_move(3, 3)), "argmax must skip NaN and infinity");
    const auto sampled = top_k.select(candidates);
    require(sampled.has_value() && same_move(*sampled, make_move(3, 3)), "top-k must skip NaN and infinity");
}

// {
//   責務: [test_empty_returns_nullopt: 有効な候補が無いときnulloptを返すことを確かめる],
//   処理: [1: 空の候補と全て非有限の候補で呼ぶ] [2: どちらもnulloptか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_empty_returns_nullopt() {
    ArgmaxSelector argmax;
    TopKSelector top_k(2, 9);
    const std::vector<ScoredMove> empty;
    const std::vector<ScoredMove> all_bad{{make_move(1, 1), std::nan("")}};
    require(!argmax.select(empty).has_value(), "argmax empty must be nullopt");
    require(!top_k.select(empty).has_value(), "top-k empty must be nullopt");
    require(!argmax.select(all_bad).has_value(), "argmax all-invalid must be nullopt");
    require(!top_k.select(all_bad).has_value(), "top-k all-invalid must be nullopt");
}

// {
//   責務: [test_topk_stays_within_top_k: 上位k手の外が選ばれないことを確かめる],
//   処理: [1: 10手を点数順に用意する] [2: k=3で多数回引き、選ばれた手が上位3つに限られるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外の手が出たらruntime_error]
// }
void test_topk_stays_within_top_k() {
    std::vector<ScoredMove> candidates;
    for (std::uint8_t i = 1; i <= 9; ++i)
        candidates.push_back({make_move(i, 1), static_cast<double>(i)});
    // 上位3つは筋9,8,7（点数9,8,7）。
    const std::set<std::uint8_t> allowed{7, 8, 9};
    TopKSelector selector(3, 42);
    std::set<std::uint8_t> seen;
    for (int trial = 0; trial < 300; ++trial) {
        const auto move = selector.select(candidates);
        require(move.has_value(), "top-k must return a move");
        require(allowed.count(move->to.file) == 1, "top-k must only pick from the top k");
        seen.insert(move->to.file);
    }
    require(seen.size() == allowed.size(), "top-k should reach every member of the pool over many draws");
}

// {
//   責務: [test_topk_same_seed_is_deterministic: 同じseedなら同じ手順で同じ手が出ることを確かめる],
//   処理: [1: 同じ候補・同じseedの2つの抽選器で同じ回数引く] [2: 出力列が一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_topk_same_seed_is_deterministic() {
    const std::vector<ScoredMove> candidates{
        {make_move(1, 1), 0.1}, {make_move(2, 2), 0.4}, {make_move(3, 3), 0.3},
        {make_move(4, 4), 0.9}, {make_move(5, 5), 0.8},
    };
    TopKSelector first(4, 2024);
    TopKSelector second(4, 2024);
    for (int trial = 0; trial < 50; ++trial) {
        const auto a = first.select(candidates);
        const auto b = second.select(candidates);
        require(a.has_value() && b.has_value() && same_move(*a, *b), "same seed must produce the same sequence");
    }
}

// {
//   責務: [test_topk_k_zero_rejected: k=0の抽選器が作られないことを確かめる],
//   処理: [1: k=0で作成を試みる] [2: invalid_argumentが出るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出なければruntime_error]
// }
void test_topk_k_zero_rejected() {
    bool thrown = false;
    try {
        TopKSelector invalid(0, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "k=0 must be rejected");
}

// {
//   責務: [test_fallback_used_when_primary_empty: 主が手を返さないとき代わりで指すことを確かめる],
//   処理: [1: 主をargmax・代わりをtop-kにする] [2: 全て非有限の候補で呼ぶ] [3: 代わりから手が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_fallback_used_when_primary_empty() {
    // 主が手を返さない条件を作るため、主の代わりに有効な候補だけを返す小さな選択器を使う。
    class NeverSelector final : public MoveSelector {
      public:
        [[nodiscard]] std::string name() const override {
            return "never";
        }
        [[nodiscard]] std::optional<Move> select(std::span<const ScoredMove>) override {
            return std::nullopt;
        }
    };
    FallbackSelector selector(std::make_unique<NeverSelector>(), std::make_unique<ArgmaxSelector>());
    const std::vector<ScoredMove> candidates{{make_move(6, 6), 0.3}, {make_move(7, 7), 0.6}};
    const auto move = selector.select(candidates);
    require(move.has_value() && same_move(*move, make_move(7, 7)), "fallback must answer when primary does not");
    require(selector.name() == "never+fallback(argmax)", "fallback name must combine both names");
}

// {
//   責務: [test_fallback_rejects_null: 空の選択器で組み合わせを作らないことを確かめる],
//   処理: [1: 片方をnullにして作成を試みる] [2: invalid_argumentが出るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出なければruntime_error]
// }
void test_fallback_rejects_null() {
    bool thrown = false;
    try {
        FallbackSelector invalid(nullptr, std::make_unique<ArgmaxSelector>());
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "null selector must be rejected");
}

// {
//   責務: [test_randomizer_clear_gap_is_argmax: 明確差（近似候補が1手）では散らさず最高点を返すことを確かめる],
//   処理: [1: 最高点だけが閾値内に残る候補を渡す] [2: 最高点が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_randomizer_clear_gap_is_argmax() {
    kadoka::move_selector::NearBestRandomizer randomizer(0.05, 1.0, 11);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.2}, {make_move(2, 2), 0.9}};
    for (int trial = 0; trial < 50; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value() && same_move(*move, make_move(2, 2)), "clear gap must keep the best move");
    }
    require(randomizer.name() == "near_best_randomizer", "randomizer name");
}

// {
//   責務: [test_randomizer_zero_rate_is_argmax: 確率0（zero mode）では常に最高点を返すことを確かめる],
//   処理: [1: 近似候補が複数ある状態で確率0の選択器を使う] [2: 常に最高点が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_randomizer_zero_rate_is_argmax() {
    kadoka::move_selector::NearBestRandomizer randomizer(0.5, 0.0, 3);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.80}, {make_move(2, 2), 0.82}, {make_move(3, 3), 0.81}};
    for (int trial = 0; trial < 50; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value() && same_move(*move, make_move(2, 2)), "zero mode must always return the best move");
    }
}

// {
//   責務: [test_randomizer_stays_within_near_set: 散らす場合も近似候補の中からだけ選ぶことを確かめる],
//   処理: [1: 閾値内の2手と閾値外の1手を置く] [2: 多数回引き、閾値外の手が出ないか確かめる] [3: 両方の近似候補が出るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外が出た場合やどちらかが出ない場合はruntime_error]
// }
void test_randomizer_stays_within_near_set() {
    kadoka::move_selector::NearBestRandomizer randomizer(0.1, 1.0, 77);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.95}, {make_move(2, 2), 0.90}, {make_move(3, 3), 0.40}};
    std::set<std::uint8_t> seen;
    for (int trial = 0; trial < 300; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value(), "randomizer must return a move");
        require(move->to.file == 1 || move->to.file == 2, "randomizer must stay within the near set");
        seen.insert(move->to.file);
    }
    require(seen.size() == 2, "randomizer should use both near candidates over many draws");
}

// {
//   責務: [test_randomizer_seed_replay: 同じseedと同じ呼び出し順なら同じ手順になることを確かめる],
//   処理: [1: 同じ条件の2つの選択器で同じ回数引く] [2: 出力列が一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_randomizer_seed_replay() {
    kadoka::move_selector::NearBestRandomizer first(0.2, 0.7, 2025);
    kadoka::move_selector::NearBestRandomizer second(0.2, 0.7, 2025);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.5}, {make_move(2, 2), 0.6}, {make_move(3, 3), 0.55}};
    for (int trial = 0; trial < 60; ++trial) {
        const auto a = first.select(candidates);
        const auto b = second.select(candidates);
        require(a.has_value() && b.has_value() && same_move(*a, *b), "same seed must replay the same sequence");
    }
}

// {
//   責務: [test_randomizer_rejects_bad_parameters: 閾値と確率の範囲外を拒否することを確かめる],
//   処理: [1: 負の閾値・範囲外の確率・非有限値で作成を試みる] [2: 全てinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_randomizer_rejects_bad_parameters() {
    const auto rejects = [](double threshold, double rate) {
        try {
            kadoka::move_selector::NearBestRandomizer invalid(threshold, rate, 1);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects(-0.1, 0.5), "negative threshold must be rejected");
    require(rejects(0.1, 1.5), "rate above 1 must be rejected");
    require(rejects(0.1, -0.2), "negative rate must be rejected");
    require(rejects(std::numeric_limits<double>::infinity(), 0.5), "infinite threshold must be rejected");
}

// {
//   責務: [test_randomizer_linear_gap_prefers_closer: linear_gap では最高点に近い候補ほど多く選ばれ、閾値外は出ないことを確かめる],
//   処理: [1: 最高点・差0.05・差0.09の近似候補と閾値外の手を置く] [2: 固定seedで3000回引く] [3: 件数の大小と閾値外の不在を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [件数の大小が崩れた場合や閾値外が出た場合はruntime_error]
// }
void test_randomizer_linear_gap_prefers_closer() {
    kadoka::move_selector::NearBestRandomizer randomizer(0.1, 1.0, 4242,
                                                         kadoka::move_selector::NearBestWeighting::linear_gap);
    const std::vector<ScoredMove> candidates{
        {make_move(1, 1), 0.95}, {make_move(2, 2), 0.90}, {make_move(3, 3), 0.86}, {make_move(4, 4), 0.40}};
    std::vector<int> counts(5, 0);
    for (int trial = 0; trial < 3000; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value(), "linear_gap randomizer must return a move");
        require(move->to.file >= 1 && move->to.file <= 3, "linear_gap must stay within the near set");
        ++counts[move->to.file];
    }
    require(counts[1] > counts[2] && counts[2] > counts[3] && counts[3] > 0,
            "linear_gap must favor the closer candidates");
    require(randomizer.name() == "near_best_randomizer_linear_gap", "linear_gap name");
}

// {
//   責務: [test_randomizer_linear_gap_zero_threshold_uses_ties: 閾値0の linear_gap は同点の候補だけを一様に選ぶことを確かめる],
//   処理: [1: 同点2手と低い1手を置き、閾値0で作る] [2: 多数回引く] [3: 同点2手だけが両方出るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [低い手が出た場合や片方の同点が出ない場合はruntime_error]
// }
void test_randomizer_linear_gap_zero_threshold_uses_ties() {
    kadoka::move_selector::NearBestRandomizer randomizer(0.0, 1.0, 9,
                                                         kadoka::move_selector::NearBestWeighting::linear_gap);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.7}, {make_move(2, 2), 0.7}, {make_move(3, 3), 0.5}};
    std::set<std::uint8_t> seen;
    for (int trial = 0; trial < 200; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value() && (move->to.file == 1 || move->to.file == 2), "zero threshold must only pick ties");
        seen.insert(move->to.file);
    }
    require(seen.size() == 2, "zero threshold should use both tied candidates");
}

// {
//   責務: [test_randomizer_seed_replay_linear_gap: linear_gap でも同じseedと同じ呼び出し順なら同じ手順になることを確かめる],
//   処理: [1: 同じ条件の2つの選択器で同じ回数引く] [2: 出力列が一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_randomizer_seed_replay_linear_gap() {
    kadoka::move_selector::NearBestRandomizer first(0.2, 0.7, 31, kadoka::move_selector::NearBestWeighting::linear_gap);
    kadoka::move_selector::NearBestRandomizer second(0.2, 0.7, 31,
                                                     kadoka::move_selector::NearBestWeighting::linear_gap);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.5}, {make_move(2, 2), 0.6}, {make_move(3, 3), 0.55}};
    for (int trial = 0; trial < 60; ++trial) {
        const auto a = first.select(candidates);
        const auto b = second.select(candidates);
        require(a.has_value() && b.has_value() && same_move(*a, *b), "linear_gap seed must replay the same sequence");
    }
}

// {
//   責務: [test_randomizer_defaults_are_zero_mode: 既定値は散らさない（rate 0）ことと、有効な範囲であることを確かめる],
//   処理: [1: 既定値で選択器を作る] [2: 近似候補が複数ある状態で最高点が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [既定値が範囲外、または最高点以外が返った場合はruntime_error]
// }
void test_randomizer_defaults_are_zero_mode() {
    require(kadoka::move_selector::kNearBestDefaultRate == 0.0, "default rate must be zero mode");
    require(std::isfinite(kadoka::move_selector::kNearBestDefaultThreshold) &&
                kadoka::move_selector::kNearBestDefaultThreshold >= 0.0,
            "default threshold must be finite and non-negative");
    kadoka::move_selector::NearBestRandomizer randomizer(kadoka::move_selector::kNearBestDefaultThreshold,
                                                         kadoka::move_selector::kNearBestDefaultRate, 1);
    const std::vector<ScoredMove> candidates{{make_move(1, 1), 0.908}, {make_move(2, 2), 0.91}};
    for (int trial = 0; trial < 20; ++trial) {
        const auto move = randomizer.select(candidates);
        require(move.has_value() && same_move(*move, make_move(2, 2)), "default zero mode must return the best move");
    }
}

} // namespace

int main() {
    try {
        test_argmax_picks_highest();
        test_argmax_tie_keeps_first();
        test_nan_and_infinity_are_excluded();
        test_empty_returns_nullopt();
        test_topk_stays_within_top_k();
        test_topk_same_seed_is_deterministic();
        test_topk_k_zero_rejected();
        test_fallback_used_when_primary_empty();
        test_fallback_rejects_null();
        test_randomizer_clear_gap_is_argmax();
        test_randomizer_zero_rate_is_argmax();
        test_randomizer_stays_within_near_set();
        test_randomizer_seed_replay();
        test_randomizer_rejects_bad_parameters();
        test_randomizer_linear_gap_prefers_closer();
        test_randomizer_linear_gap_zero_threshold_uses_ties();
        test_randomizer_seed_replay_linear_gap();
        test_randomizer_defaults_are_zero_mode();
    } catch (const std::exception& error) {
        std::cerr << "move_selector_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
