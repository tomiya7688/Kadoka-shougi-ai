#include "kadoka/opening/opening_provider.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::move_selector::ArgmaxSelector;
using kadoka::move_selector::MoveSelector;
using kadoka::move_selector::ScoredMove;
using kadoka::opening::choose_with_opening;
using kadoka::opening::InMemoryOpeningProvider;
using kadoka::opening::OpeningCandidate;
using kadoka::opening::OpeningSource;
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
//   責務: [FirstNothingSelector: 最初の呼び出しだけ手を返さない選択器（fallback検査用）],
//   処理: [1: 1回目はnulloptを返す] [2: 2回目以降は先頭の候補を返す],
//   フィールド: [calls_: 呼び出し回数]
// }
class FirstNothingSelector final : public MoveSelector {
  public:
    [[nodiscard]] std::string name() const override {
        return "first_nothing";
    }
    [[nodiscard]] std::optional<Move> select(std::span<const ScoredMove> candidates) override {
        calls_ += 1;
        if (calls_ == 1 || candidates.empty())
            return std::nullopt;
        return candidates.front().move;
    }

  private:
    int calls_ = 0;
};

// {
//   責務: [test_add_and_lookup: 登録と検索、未登録の空の結果、置き換えを確かめる],
//   処理: [1: 局面を登録して検索する] [2: 未登録の局面が空になるか確かめる] [3: 同じ局面の再登録で置き換わるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_add_and_lookup() {
    InMemoryOpeningProvider provider;
    provider.add("start", {{make_move(7, 6), 0.9, 1.0}, {make_move(2, 6), 0.5, 2.0}});
    require(provider.candidates("start").size() == 2, "registered candidates must be returned");
    require(provider.candidates("unknown").empty(), "unregistered position must give no candidates");
    require(provider.name() == "in_memory", "provider name");
    provider.add("start", {{make_move(5, 5), 0.4, 1.0}});
    require(provider.candidates("start").size() == 1, "re-adding must replace the candidates");
}

// {
//   責務: [test_invalid_inputs_rejected: 空の局面識別子と範囲外の信頼度・重みを拒否することを確かめる],
//   処理: [1: 不正な登録を試す] [2: いずれもinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_invalid_inputs_rejected() {
    InMemoryOpeningProvider provider;
    const auto rejects = [&provider](const std::string& key, const OpeningCandidate& candidate) {
        try {
            provider.add(key, {candidate});
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const Move move = make_move(1, 1);
    require(rejects("", {move, 0.5, 1.0}), "empty key must be rejected");
    require(rejects("k", {move, 1.5, 1.0}), "confidence above 1 must be rejected");
    require(rejects("k", {move, std::numeric_limits<double>::quiet_NaN(), 1.0}), "NaN confidence must be rejected");
    require(rejects("k", {move, 0.5, -1.0}), "negative weight must be rejected");
    require(provider.candidates("k").empty(), "rejected entries must not be stored");
}

// {
//   責務: [test_opening_preferred: 定跡があれば定跡の手を選ぶことを確かめる],
//   処理: [1: 信頼度×重みが最大の定跡手を登録する] [2: 探索側の候補と一緒に選ぶ] [3: 定跡の手と出所が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_opening_preferred() {
    InMemoryOpeningProvider provider;
    provider.add("start", {{make_move(7, 6), 0.9, 1.0}, {make_move(2, 6), 0.5, 2.0}});
    ArgmaxSelector selector;
    const std::vector<ScoredMove> engine{{make_move(9, 9), 0.99}};
    const auto choice = choose_with_opening(provider, "start", selector, engine);
    require(choice.has_value() && choice->source == OpeningSource::opening, "opening must be used when present");
    require(choice->move.to == Square{2, 6}, "highest confidence-times-weight opening move must be chosen");
}

// {
//   責務: [test_engine_fallback_when_no_opening: 定跡が無い局面では探索候補へ戻ることを確かめる],
//   処理: [1: 定跡の無い局面で探索候補を渡す] [2: 探索側の手と出所が返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_engine_fallback_when_no_opening() {
    InMemoryOpeningProvider provider;
    ArgmaxSelector selector;
    const std::vector<ScoredMove> engine{{make_move(1, 1), 0.2}, {make_move(4, 4), 0.8}};
    const auto choice = choose_with_opening(provider, "midgame", selector, engine);
    require(choice.has_value() && choice->source == OpeningSource::engine_fallback,
            "engine must answer without opening");
    require(choice->move.to == Square{4, 4}, "engine fallback must use the selector");
}

// {
//   責務: [test_selector_nothing_falls_back: 定跡側で選択器が手を返さないとき探索側へ戻ることを確かめる],
//   処理: [1: 1回目はnullを返す選択器を使う] [2: 探索側の手が出所付きで返るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_selector_nothing_falls_back() {
    InMemoryOpeningProvider provider;
    provider.add("start", {{make_move(7, 6), 0.9, 1.0}});
    FirstNothingSelector selector;
    const std::vector<ScoredMove> engine{{make_move(3, 3), 0.1}};
    const auto choice = choose_with_opening(provider, "start", selector, engine);
    require(choice.has_value() && choice->source == OpeningSource::engine_fallback,
            "selector returning nothing on the opening must fall back to the engine");
}

// {
//   責務: [test_nothing_anywhere: 定跡も探索候補も無いときnulloptを返すことを確かめる],
//   処理: [1: 両方とも空で呼ぶ] [2: nulloptになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_nothing_anywhere() {
    InMemoryOpeningProvider provider;
    ArgmaxSelector selector;
    const std::vector<ScoredMove> engine;
    require(!choose_with_opening(provider, "none", selector, engine).has_value(), "no source must give nullopt");
}

} // namespace

int main() {
    try {
        test_add_and_lookup();
        test_invalid_inputs_rejected();
        test_opening_preferred();
        test_engine_fallback_when_no_opening();
        test_selector_nothing_falls_back();
        test_nothing_anywhere();
    } catch (const std::exception& error) {
        std::cerr << "opening_provider_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
