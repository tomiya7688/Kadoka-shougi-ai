#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/*
{
  "責務": { "HistoryRecordingEngine": "履歴つき search(request) を実装し、受け取った履歴の長さと末尾を記録する試験用の Engine" },
  "処理": [
    "search(request) で履歴の長さと末尾の局面（SFEN）を記録する",
    "局面の先頭の合法手を返す"
  ],
  "フィールド": {
    "history_sizes": "各呼び出しで受け取った履歴の長さ",
    "tails_match": "各呼び出しで履歴の末尾が探索対象の局面と一致したか",
    "legacy_calls": "レガシー search(position, limits) が呼ばれた回数（0 のままであること）"
  },
  "補足": ["履歴を使う AI として振る舞う。レガシー search は呼ばれないことを確かめる"]
}
*/
class HistoryRecordingEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "history-recording-test-engine";
    }

    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++legacy_calls;
        return SearchResult{};
    }

    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        history_sizes.push_back(request.history.positions.size());
        const bool tail_matches = !request.history.positions.empty() &&
                                  request.history.positions.back().to_sfen() == request.position.to_sfen();
        tails_match.push_back(tail_matches);

        SearchResult result{};
        const std::vector<Move> legal = generate_legal_moves(request.position);
        assert(!legal.empty());
        result.best_move = legal.front();
        return result;
    }

    std::vector<std::size_t> history_sizes{};
    std::vector<bool> tails_match{};
    int legacy_calls{0};
};

/*
{
  "責務": { "LegacyOnlyEngine": "レガシー search(position, limits) だけを実装する試験用の Engine" },
  "処理": ["局面の先頭の合法手を返す"],
  "補足": ["履歴つき search を override しないため、既定の互換アダプタが使われる"]
}
*/
class LegacyOnlyEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "legacy-only-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        SearchResult result{};
        result.best_move = generate_legal_moves(position).front();
        return result;
    }
};

} // namespace

int main() {
    const Position start = Position::startpos();

    // a. run_engine_turn に渡した履歴が、履歴つき search へそのまま届く（末尾は現在局面）
    {
        HistoryRecordingEngine engine;
        const std::vector<Position> history{start};
        const SearchRequest request{start, SearchLimits{}, SearchHistoryView{history}};
        const TurnResult turn = run_engine_turn(engine, request);
        assert(turn.status == TurnStatus::MoveApplied);
        assert(engine.history_sizes.size() == 1);
        assert(engine.history_sizes[0] == 1);
        assert(engine.tails_match[0]);
        assert(engine.legacy_calls == 0);
    }

    // b. 末尾が現在局面と一致しない履歴は、Engine 側の既定の検査で std::invalid_argument になる
    {
        LegacyOnlyEngine engine;
        const Position after = start.after_move(generate_legal_moves(start).front());
        const std::vector<Position> history{after};
        const SearchRequest request{start, SearchLimits{}, SearchHistoryView{history}};
        bool thrown = false;
        try {
            (void)run_engine_turn(engine, request);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    // c. 既存のレガシー Engine は、履歴つきの経路でも従来どおり動く（互換アダプタ）
    {
        LegacyOnlyEngine engine;
        const std::vector<Position> history{start};
        const SearchRequest request{start, SearchLimits{}, SearchHistoryView{history}};
        const TurnResult turn = run_engine_turn(engine, request);
        assert(turn.status == TurnStatus::MoveApplied);
    }

    // d. 対局の進行で、Runtime の履歴は 1 手ごとに伸び、末尾は現在局面と一致する
    {
        HistoryRecordingEngine black;
        HistoryRecordingEngine white;
        MatchLimits limits{};
        limits.max_plies = 4;
        const MatchResult result = run_headless_match(black, white, start, limits);
        assert(result.accepted_moves.size() == 4);

        // 先手と後手が交互に呼ばれ、履歴は 1, 2, 3, 4 の長さで渡される
        assert(black.history_sizes.size() == 2);
        assert(white.history_sizes.size() == 2);
        assert(black.history_sizes[0] == 1);
        assert(white.history_sizes[0] == 2);
        assert(black.history_sizes[1] == 3);
        assert(white.history_sizes[1] == 4);
        for (const bool matched : black.tails_match) {
            assert(matched);
        }
        for (const bool matched : white.tails_match) {
            assert(matched);
        }
        assert(black.legacy_calls == 0);
        assert(white.legacy_calls == 0);
    }

    return 0;
}
