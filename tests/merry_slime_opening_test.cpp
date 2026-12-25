#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/opening/opening_provider.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka;
using merry_slime::MerrySlimeConfig;
using merry_slime::MerrySlimeEngine;
using merry_slime::RootScorer;
using opening::InMemoryOpeningProvider;
using opening::OpeningCandidate;
using opening::OpeningProvider;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 移動元・移動先・打つ駒・成りが全て同じならtrue]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [CountingScorer: 呼ばれた回数を数え、一律の値を返す部品。定跡が探索を省いたかの確認に使う],
//   フィールド: [calls_: 評価が呼ばれた回数]
// }
class CountingScorer final : public RootScorer {
  public:
    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: 固定の部品名]
    // }
    [[nodiscard]] std::string name() const override {
        return "counting";
    }

    // {
    //   責務: [score: 呼び出しを数え、値0の入力を返す],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 未使用] [node_limit: 未使用],
    //   戻り値: [input: 値0・scale=1・weight=1の入力],
    //   副作用: [calls_を増やす]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position&, const shogi::Move&, int,
                                                  std::int64_t) const override {
        ++calls_;
        score_fusion::FusionInput input;
        input.value = 0.0;
        return input;
    }

    // {
    //   責務: [calls: 評価が呼ばれた回数を返す],
    //   戻り値: [calls: 呼び出し回数]
    // }
    [[nodiscard]] std::size_t calls() const {
        return calls_;
    }

  private:
    mutable std::size_t calls_ = 0;
};

// {
//   責務: [ThrowingOpening: 必ず例外を投げる定跡。障害隔離の試験に使う],
//   処理: [1: name で名前を返す] [2: candidates で例外を投げる]
// }
class ThrowingOpening final : public OpeningProvider {
  public:
    // {
    //   責務: [name: 供給源の名前を返す],
    //   戻り値: [name: 固定の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return "throwing_opening";
    }

    // {
    //   責務: [candidates: 常に例外を投げ、定跡の障害を模擬する],
    //   エラー: [std::runtime_error: 常に送出する]
    // }
    [[nodiscard]] std::vector<OpeningCandidate> candidates(std::string_view) const override {
        throw std::runtime_error("opening failure");
    }
};

// {
//   責務: [legal_moves_of: 局面の合法手を返す],
//   引数: [position: 対象の局面],
//   戻り値: [moves: 合法手の列]
// }
std::vector<shogi::Move> legal_moves_of(const shogi::Position& position) {
    return shogi::generate_legal_moves(position);
}

// {
//   責務: [test_book_hit_skips_search: 定跡に合法手があれば、信頼度×重みが最大の手を選び、探索部品を呼ばないことを確かめる],
//   処理: [1: 2手を登録した定跡を接続する] [2: 探索して定跡の手が選ばれることを確かめる] [3: 部品が呼ばれないことと出所を確かめる]
// }
void test_book_hit_skips_search() {
    const shogi::Position pos = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const auto moves = legal_moves_of(pos);
    require(moves.size() >= 2, "the test position needs at least two legal moves");

    auto book = std::make_shared<InMemoryOpeningProvider>();
    // 手A（信頼度0.5・重み1=0.5）より手B（信頼度0.9・重み1=0.9）を選ぶ。
    book->add(pos.to_sfen(), {OpeningCandidate{moves[0], 0.5, 1.0}, OpeningCandidate{moves[1], 0.9, 1.0}});

    auto scorer = std::make_shared<CountingScorer>();
    MerrySlimeEngine engine({}, {scorer});
    engine.set_opening_book(book);
    const shogi::SearchResult result = engine.search(pos, shogi::SearchLimits{});

    require(same_move(result.best_move, moves[1]), "the book move with the highest confidence*weight must be chosen");
    require(scorer->calls() == 0, "a book hit must not call the search components");
    require(engine.telemetry().opening_used, "the telemetry must record the book hit");
    require(engine.telemetry().stop_reason == "opening", "the stop reason must be opening");
}

// {
//   責務: [test_book_miss_falls_back: 定跡に登録が無い局面では通常の探索へ戻り、部品が呼ばれることを確かめる],
//   処理: [1: 空の定跡を接続する] [2: 探索する] [3: 部品が呼ばれ、出所が探索であることを確かめる]
// }
void test_book_miss_falls_back() {
    const shogi::Position pos = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    auto scorer = std::make_shared<CountingScorer>();
    MerrySlimeEngine engine({}, {scorer});
    engine.set_opening_book(std::make_shared<InMemoryOpeningProvider>());
    const shogi::SearchResult result = engine.search(pos, shogi::SearchLimits{});

    require(scorer->calls() > 0, "a book miss must run the search components");
    require(!engine.telemetry().opening_used, "a book miss must not record opening use");
    require(engine.telemetry().stop_reason == "complete", "a book miss must end with the normal stop reason");
    require(!result.info.empty(), "the search result must carry its info");
}

// {
//   責務: [test_illegal_book_move_is_ignored: 定跡の手が現局面で合法でなければ採用せず、探索へ戻すことを確かめる],
//   処理: [1: 白番の合法手（黒番の現局面では不正な手）を定跡に登録する] [2: 探索する] [3: 定跡が採用されず部品が呼ばれることを確かめる]
// }
void test_illegal_book_move_is_ignored() {
    const shogi::Position pos = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const shogi::Position white = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1");
    const auto white_moves = legal_moves_of(white);
    require(!white_moves.empty(), "the white position needs a legal move");
    // 白の手は黒番の現局面では合法でない（手番側の駒の移動元が違う）。
    const shogi::Move illegal = white_moves.front();
    for (const auto& m : legal_moves_of(pos))
        require(!same_move(m, illegal), "the premise is that the book move is illegal for black");

    auto book = std::make_shared<InMemoryOpeningProvider>();
    book->add(pos.to_sfen(), {OpeningCandidate{illegal, 1.0, 1.0}});
    auto scorer = std::make_shared<CountingScorer>();
    MerrySlimeEngine engine({}, {scorer});
    engine.set_opening_book(book);
    const shogi::SearchResult result = engine.search(pos, shogi::SearchLimits{});

    require(!engine.telemetry().opening_used, "an illegal book move must not be used");
    require(scorer->calls() > 0, "an illegal book move must fall back to the search");
    require(!same_move(result.best_move, illegal), "the chosen move must be legal");
}

// {
//   責務: [test_book_exception_is_isolated: 定跡が例外を投げても探索は止まらず、欠損として数えて部品で選ぶことを確かめる],
//   処理: [1: 例外を投げる定跡を接続する] [2: 探索する] [3: 探索が完了し、provider_failuresが1で部品が呼ばれたことを確かめる]
// }
void test_book_exception_is_isolated() {
    const shogi::Position pos = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    auto scorer = std::make_shared<CountingScorer>();
    MerrySlimeEngine engine({}, {scorer});
    engine.set_opening_book(std::make_shared<ThrowingOpening>());
    const shogi::SearchResult result = engine.search(pos, shogi::SearchLimits{});

    require(engine.telemetry().provider_failures == 1, "a book exception must be counted once as a failure");
    require(!engine.telemetry().opening_used, "a failing book must not be used");
    require(scorer->calls() > 0, "a failing book must fall back to the search");
    require(!result.info.empty(), "the search must complete after a book exception");
}

// {
//   責務: [test_book_changes_hash: 定跡の接続・切り離しが設定hashへ反映されることを確かめる],
//   処理: [1: 定跡なしと定跡ありのhashを比べる] [2: 切り離すと元のhashへ戻ることを確かめる]
// }
void test_book_changes_hash() {
    MerrySlimeEngine engine({}, {std::make_shared<CountingScorer>()});
    const std::string plain = engine.config_hash();
    engine.set_opening_book(std::make_shared<InMemoryOpeningProvider>());
    require(engine.config_hash() != plain, "connecting a book must change the config hash");
    engine.set_opening_book(nullptr);
    require(engine.config_hash() == plain, "disconnecting the book must restore the config hash");
}

} // namespace

int main() {
    try {
        test_book_hit_skips_search();
        test_book_miss_falls_back();
        test_illegal_book_move_is_ignored();
        test_book_exception_is_isolated();
        test_book_changes_hash();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_opening_test OK\n";
    return 0;
}
