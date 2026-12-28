#undef NDEBUG
#include "kadoka/kazeyomi/kazeyomi_engine.hpp"
#include "kadoka/movegen.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kazeyomi;

namespace {

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "contains_move": "合法手の列に指定の手があるかを判定する" },
  "引数": { "moves": "合法手の列", "move": "探す手" },
  "戻り値": { "contained": "含まれれば true" }
}
*/
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "board_move": "盤上の駒の移動を作る" },
  "引数": { "from_file": "元の筋", "from_rank": "元の段", "to_file": "先の筋", "to_rank": "先の段" },
  "戻り値": { "move": "成らない盤上の手" }
}
*/
Move board_move(std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file, std::uint8_t to_rank) {
    return Move{Square{from_file, from_rank}, Square{to_file, to_rank}, PieceType::None, false};
}

/*
{
  "責務": { "near": "2つの実数が許容誤差で等しいかを判定する" },
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値" },
  "戻り値": { "equal": "差が 1e-9 以下なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": { "make_history": "初期局面から先手・後手の各1手を指した3局面の履歴を作る" },
  "引数": { "positions": "出力。履歴の3局面を入れる" },
  "戻り値": { "root_side": "末尾の局面の手番（先手）" }
}
*/
Color make_history(std::vector<Position>& positions) {
    const Position start = Position::startpos();
    const Move black_first = board_move(7, 7, 7, 6);
    const Position after_black = start.after_move(black_first);
    const std::vector<Move> white_moves = generate_legal_moves(after_black);
    const Position after_white = after_black.after_move(white_moves.front());
    positions = {start, after_black, after_white};
    return after_white.side_to_move();
}

} // namespace

int main() {
    const Position start = Position::startpos();

    // 1. 先手の7六歩は前進 1/8、中央の着地 1、捕獲と駒打ちは 0
    {
        const Move pawn = board_move(7, 7, 7, 6);
        assert(contains_move(generate_legal_moves(start), pawn));
        const FeatureVector features = move_features(start, pawn);
        assert(near(features[0], 0.0));
        assert(near(features[1], 0.0));
        assert(near(features[2], 0.0));
        assert(near(features[3], 1.0 / 8.0));
        assert(near(features[4], 1.0));
    }

    // 2. 先後の視点は揃う。後手の3四歩（前進 1/8）も同じ特徴になる
    {
        const Position after_black = start.after_move(board_move(7, 7, 7, 6));
        assert(after_black.side_to_move() == Color::White);
        const FeatureVector white_push = move_features(after_black, board_move(3, 3, 3, 4));
        const FeatureVector black_push = move_features(start, board_move(7, 7, 7, 6));
        assert(near(white_push[3], black_push[3]));
        assert(near(white_push[4], black_push[4]));
    }

    // 3. 履歴が1局面だけなら支持集合は空で、適応は theta0 のまま 0 ステップ
    {
        const std::vector<Position> single{start};
        const std::vector<Observation> support = collect_support(single, Color::Black, 8);
        assert(support.empty());
        const KazeyomiConfig config;
        const std::atomic<bool> cancel{false};
        const AdaptResult result = adapt_weights(support, config, cancel, std::nullopt);
        assert(result.steps == 0);
        assert(result.evaluations == 0);
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            assert(near(result.theta[k], config.theta0[k]));
        }
    }

    // 4. 相手の手（後手の2手目）だけが支持集合になる。自分の手は読まない
    std::vector<Position> history;
    const Color root = make_history(history);
    const std::vector<Observation> support = collect_support(history, root, 8);
    assert(support.size() == 1);
    assert(support.front().position.side_to_move() == Color::White);

    // 5. 1 ステップの適応で、相手の手の負の対数尤度が下がる
    {
        KazeyomiConfig config;
        config.adapt_steps = 1;
        const std::atomic<bool> cancel{false};
        const AdaptResult adapted = adapt_weights(support, config, cancel, std::nullopt);
        assert(adapted.steps == 1);
        assert(adapted.evaluations > 0);
        const double before = support_nll(config.theta0, support);
        const double after = support_nll(adapted.theta, support);
        assert(after < before);
    }

    // 6. 適応ステップ数 0 は ablation として theta0 のまま採点する（info に adapt_steps=0）
    {
        KazeyomiConfig config;
        config.adapt_steps = 0;
        KazeyomiMetaEngine engine(config);
        const SearchHistoryView view{std::span<const Position>(history)};
        const Position& last = history.back();
        SearchRequest request{last, SearchLimits{}, view};
        const SearchResult result = engine.search(request);
        assert(contains_move(generate_legal_moves(last), result.best_move));
        assert(result.info.find("adapt_steps=0") != std::string::npos);
    }

    // 7. 履歴つき探索は合法手を返し、適応費用を nodes に入れる
    {
        KazeyomiMetaEngine engine;
        const SearchHistoryView view{std::span<const Position>(history)};
        const Position& last = history.back();
        SearchRequest request{last, SearchLimits{}, view};
        const SearchResult result = engine.search(request);
        assert(contains_move(generate_legal_moves(last), result.best_move));
        assert(result.nodes > 0);
        assert(result.info.find("stop=done") != std::string::npos);
        assert(result.info.find("support=1") != std::string::npos);
        // モデル版は info に書かれ、結果を版ごとに区別できる（Issue #558）
        assert(result.info.find("model=v" + std::to_string(kModelVersion)) != std::string::npos);
        assert(engine.history_aware());
        assert(engine.name() == "kazeyomi_meta_learning");
    }

    // 8. 中断要求が立っていれば、適応せず fallback の合法手を返す
    {
        KazeyomiMetaEngine engine;
        engine.request_cancel();
        assert(engine.cancel_requested());
        const SearchResult result = engine.search(start, SearchLimits{});
        assert(contains_move(generate_legal_moves(start), result.best_move));
        assert(result.info.find("stop=cancel") != std::string::npos);
        engine.clear_cancel();
        assert(!engine.cancel_requested());
    }

    // 9. 時間上限 0 では適応を 0 ステップで止め、途中の重み（theta0）で採点する
    {
        KazeyomiMetaEngine engine;
        SearchLimits limits;
        limits.time_limit = std::chrono::milliseconds(0);
        const SearchHistoryView view{std::span<const Position>(history)};
        const Position& last = history.back();
        SearchRequest request{last, limits, view};
        const SearchResult result = engine.search(request);
        assert(contains_move(generate_legal_moves(last), result.best_move));
        assert(result.info.find("stop=time_limit") != std::string::npos);
        assert(result.info.find("adapt_steps=0") != std::string::npos);
    }

    // 10. 履歴の末尾が探索対象と一致しなければ std::invalid_argument
    {
        KazeyomiMetaEngine engine;
        const std::vector<Position> wrong{start};
        const SearchHistoryView view{std::span<const Position>(wrong)};
        const Position& last = history.back();
        SearchRequest request{last, SearchLimits{}, view};
        bool thrown = false;
        try {
            (void)engine.search(request);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    // 11. 履歴から支持集合と問い合わせ集合に分ける。観測が1件なら問い合わせは空（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const SupportQuerySplit split = split_support_query(history, root, 1, 1);
        assert(split.support.size() == 1);
        assert(split.query.empty());
        const SupportQuerySplit none = split_support_query(history, root, 0, 1);
        assert(none.support.empty());
        assert(none.query.size() == 1);
    }

    // 12. task が空なら外側ループは theta0 を変えず、反復だけを数える（#558）
    {
        const KazeyomiConfig config;
        const OuterConfig outer;
        const std::atomic<bool> cancel{false};
        const OuterResult result = outer_update(std::span<const KazeyomiTask>{}, config, outer, cancel, std::nullopt);
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            assert(near(result.theta0[k], config.theta0[k]));
        }
        assert(result.tasks_used == 0);
        assert(result.steps == outer.outer_steps);
        assert(!result.cancelled);
        assert(!result.timed_out);
    }

    // 13. 外側ループ1反復で、適応後の重みの支持集合の NLL が下がる（一次近似の確認。同じ観測を支持と問い合わせに使う）（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const std::vector<Observation> observations = collect_support(history, root, 1);
        assert(observations.size() == 1);
        const KazeyomiTask task{"t", "opponent", "style", 60000, observations, observations};
        const KazeyomiConfig config;
        const OuterConfig outer{1, 0.1};
        const std::atomic<bool> cancel{false};
        const OuterResult result =
            outer_update(std::span<const KazeyomiTask>(&task, 1), config, outer, cancel, std::nullopt);
        assert(result.steps == 1);
        assert(result.tasks_used == 1);
        assert(result.evaluations > 0);
        assert(!result.cancelled);
        assert(!result.timed_out);
        KazeyomiConfig updated = config;
        updated.theta0 = result.theta0;
        const AdaptResult before = adapt_weights(observations, config, cancel, std::nullopt);
        const AdaptResult after = adapt_weights(observations, updated, cancel, std::nullopt);
        assert(support_nll(after.theta, observations) < support_nll(before.theta, observations));
    }

    // 14. 同じ入力なら外側ループの結果は同じ（乱数を使わない）（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const std::vector<Observation> observations = collect_support(history, root, 1);
        const KazeyomiTask task{"t", "opponent", "style", 60000, observations, observations};
        const KazeyomiConfig config;
        const OuterConfig outer{2, 0.1};
        const std::atomic<bool> cancel{false};
        const OuterResult first =
            outer_update(std::span<const KazeyomiTask>(&task, 1), config, outer, cancel, std::nullopt);
        const OuterResult second =
            outer_update(std::span<const KazeyomiTask>(&task, 1), config, outer, cancel, std::nullopt);
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            assert(first.theta0[k] == second.theta0[k]);
        }
        assert(first.steps == 2);
        assert(first.evaluations == second.evaluations);
    }

    // 15. 中断旗が立っていれば外側ループは更新せずに止まる（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const std::vector<Observation> observations = collect_support(history, root, 1);
        const KazeyomiTask task{"t", "opponent", "style", 60000, observations, observations};
        const KazeyomiConfig config;
        const std::atomic<bool> cancel{true};
        const OuterResult result =
            outer_update(std::span<const KazeyomiTask>(&task, 1), config, OuterConfig{}, cancel, std::nullopt);
        assert(result.cancelled);
        assert(result.steps == 0);
        assert(result.tasks_used == 0);
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            assert(near(result.theta0[k], config.theta0[k]));
        }
    }

    // 16. 全体の時間上限に当たると、その反復の更新を捨てて止まる（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const std::vector<Observation> observations = collect_support(history, root, 1);
        const KazeyomiTask task{"t", "opponent", "style", 60000, observations, observations};
        const KazeyomiConfig config;
        const std::atomic<bool> cancel{false};
        const OuterResult result = outer_update(std::span<const KazeyomiTask>(&task, 1), config, OuterConfig{}, cancel,
                                                std::chrono::steady_clock::now());
        assert(result.timed_out);
        assert(result.steps == 0);
        assert(result.tasks_used == 0);
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            assert(near(result.theta0[k], config.theta0[k]));
        }
    }

    // 17. task の時間上限が 0 なら適応は 0 ステップで、theta0 での問い合わせ勾配だけで更新する（#558）
    {
        std::vector<Position> history;
        const Color root = make_history(history);
        const std::vector<Observation> observations = collect_support(history, root, 1);
        const KazeyomiTask task{"t", "opponent", "style", 0, observations, observations};
        const KazeyomiConfig config;
        const std::atomic<bool> cancel{false};
        const OuterResult result =
            outer_update(std::span<const KazeyomiTask>(&task, 1), config, OuterConfig{1, 0.1}, cancel, std::nullopt);
        assert(!result.timed_out);
        assert(!result.cancelled);
        assert(result.tasks_used == 1);
        bool changed = false;
        for (std::size_t k = 0; k < kFeatureCount; ++k) {
            changed = changed || !near(result.theta0[k], config.theta0[k]);
        }
        assert(changed);
    }

    // 18. 対局記録は1局1 task になり、相手の手が足りない局は除外して数える（#558）
    {
        std::vector<Position> long_history;
        const Color self = make_history(long_history);
        const Position after_reply = long_history.back().after_move(generate_legal_moves(long_history.back()).front());
        long_history.push_back(after_reply);
        long_history.push_back(after_reply.after_move(generate_legal_moves(after_reply).front()));
        std::vector<Position> short_history;
        make_history(short_history);
        const std::vector<KazeyomiGameRecord> games{{"g1", "seen_opponent", "static_rook", 60000, self, long_history},
                                                    {"g2", "seen_opponent", "static_rook", 60000, self, short_history}};
        const TaskBuildResult built = build_tasks(games, 1, 8);
        assert(built.skipped == 1);
        assert(built.tasks.size() == 1);
        assert(built.tasks[0].id == "g1");
        assert(built.tasks[0].support.size() == 1);
        assert(built.tasks[0].query.size() == 1);

        // 19. 相手・戦型・時間予算のどれかが指定に当たる task は未見側になる（#558）
        std::vector<KazeyomiTask> tasks(4, built.tasks[0]);
        tasks[1].opponent = "new_opponent";
        tasks[2].style = "new_style";
        tasks[3].time_budget_ms = 100;
        const TaskPartition partition = partition_tasks(tasks, TaskHoldout{{"new_opponent"}, {"new_style"}, {100}});
        assert(partition.seen.size() == 1);
        assert(partition.unseen.size() == 3);

        // 20. 適応前後の指標は、手1件あたりの負の対数尤度と過適応の差と費用を返す（#558）
        const KazeyomiConfig config;
        const std::atomic<bool> running{false};
        const AdaptEvaluation evaluation = evaluate_adaptation(built.tasks, config, running, std::nullopt);
        assert(evaluation.tasks == 1);
        assert(near(evaluation.support_nll_before, support_nll(config.theta0, built.tasks[0].support)));
        assert(near(evaluation.query_nll_before, support_nll(config.theta0, built.tasks[0].query)));
        assert(evaluation.support_nll_after < evaluation.support_nll_before);
        assert(near(evaluation.overfit_gap, (evaluation.support_nll_before - evaluation.support_nll_after) -
                                                (evaluation.query_nll_before - evaluation.query_nll_after)));
        assert(evaluation.shift > 0.0);
        assert(evaluation.evaluations > 0);
        assert(evaluation.timed_out_tasks == 0);

        // 21. 適応なし（ablation）は前後が同じで、費用は 0（#558）
        KazeyomiConfig no_adapt;
        no_adapt.adapt_steps = 0;
        const AdaptEvaluation ablation = evaluate_adaptation(built.tasks, no_adapt, running, std::nullopt);
        assert(near(ablation.query_nll_after, ablation.query_nll_before));
        assert(near(ablation.shift, 0.0));
        assert(ablation.evaluations == 0);

        // 22. 中断と全体の時間上限は、平均に task を入れずに止まる（#558）
        const std::atomic<bool> cancelled{true};
        const AdaptEvaluation stopped = evaluate_adaptation(built.tasks, config, cancelled, std::nullopt);
        assert(stopped.cancelled);
        assert(stopped.tasks == 0);
        const AdaptEvaluation late =
            evaluate_adaptation(built.tasks, config, running, std::chrono::steady_clock::now());
        assert(late.timed_out);
        assert(late.tasks == 0);
    }

    // 23. 速度の記録: 支持集合を使う探索を繰り返し、1回あたりの時間を出力する（合否には使わない、#558）
    {
        std::vector<Position> long_history;
        make_history(long_history);
        // 支持集合が上限の 8 件になるまで、合法手の先頭を指して履歴を伸ばす
        while (long_history.size() < 19) {
            const Position& last = long_history.back();
            long_history.push_back(last.after_move(generate_legal_moves(last).front()));
        }
        KazeyomiMetaEngine engine;
        const SearchRequest request{long_history.back(), SearchLimits{},
                                    SearchHistoryView{std::span<const Position>(long_history)}};
        constexpr int kRepeats = 1000;
        std::uint64_t nodes = 0;
        const auto started = std::chrono::steady_clock::now();
        for (int i = 0; i < kRepeats; ++i) {
            const SearchResult result = engine.search(request);
            assert(result.info.find("support=8") != std::string::npos);
            nodes = result.nodes;
        }
        const std::chrono::duration<double, std::micro> elapsed = std::chrono::steady_clock::now() - started;
        std::printf("kazeyomi search: %.1f us/search, nodes=%llu, support=8\n", elapsed.count() / kRepeats,
                    static_cast<unsigned long long>(nodes));
    }

    return 0;
}
