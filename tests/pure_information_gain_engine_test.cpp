#include "kadoka/information_gain/information_gain_engine.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": { "expect": "条件が偽なら例外を送出して検証の失敗を知らせる" },
  "引数": { "condition": "検証する条件", "message": "失敗時の説明" },
  "戻り値": { "なし": "条件が偽なら例外を送出する" },
  "副作用": "なし",
  "エラー": "condition が偽なら std::runtime_error"
} */
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "same_move": "2つの指し手が同じ移動かを調べる" },
  "引数": { "lhs": "一方の指し手", "rhs": "もう一方の指し手" },
  "戻り値": { "same": "移動元・移動先・打つ駒・成りが一致すれば真" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": { "is_legal_move": "指し手が合法手の一覧に含まれるかを調べる" },
  "引数": { "legal": "合法手の一覧", "move": "調べる指し手" },
  "戻り値": { "found": "含まれれば真" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    return std::any_of(legal.begin(), legal.end(),
                       [&move](const kadoka::shogi::Move& candidate) { return same_move(candidate, move); });
}

/* {
  "責務": { "test_engine_returns_legal_move": "開始局面で合法手を返し、ノード上限と決定性を守ることを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: 開始局面の合法手と探索器の名前を確認する",
    "2: ノード上限の内で合法手を返し、深さが既定値になることを確認する",
    "3: 同じ入力で同じ結果になることを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_engine_returns_legal_move() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;
    using shogi::generate_legal_moves;
    using shogi::Position;
    using shogi::SearchLimits;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    InformationGainPrioritySearchEngine engine;
    expect(engine.name() == "information_gain_priority_search", "engine name must be the provisional id (#555)");

    SearchLimits limits;
    limits.node_limit = 5000;
    const shogi::SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.nodes <= 5000, "nodes must not exceed node_limit");
    expect(result.depth == 2, "depth must be the configured minimax depth");
    expect(result.info.find("stop=") != std::string::npos, "info must report the stop reason");

    const shogi::SearchResult again = engine.search(start, limits);
    expect(same_move(again.best_move, result.best_move) && again.nodes == result.nodes && again.info == result.info &&
               again.score_cp == result.score_cp,
           "same position and limits must give the same result");
}

/* {
  "責務": { "test_fallback_on_tiny_budget": "予算が足りず評価が1つも得られない時に合法fallbackを返すことを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: ノード上限1で合法手の先頭が返ることを確認する",
    "2: 評価回数の上限0でも合法fallbackになることを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_fallback_on_tiny_budget() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;
    using shogi::generate_legal_moves;
    using shogi::Position;
    using shogi::SearchLimits;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    InformationGainPrioritySearchEngine engine;
    SearchLimits tiny;
    tiny.node_limit = 1;
    const shogi::SearchResult fallback = engine.search(start, tiny);
    expect(is_legal_move(legal, fallback.best_move), "fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "tiny budget must use the fallback");

    InformationGainPriorityOptions no_expansion;
    no_expansion.max_expansions = 0;
    InformationGainPrioritySearchEngine zero(no_expansion);
    SearchLimits limits;
    limits.node_limit = 5000;
    const shogi::SearchResult zero_result = zero.search(start, limits);
    expect(is_legal_move(legal, zero_result.best_move), "zero expansions must still return a legal move");
    expect(zero_result.info.find("stop=fallback") != std::string::npos, "zero expansions must use the fallback");
    expect(zero_result.nodes == 0, "zero expansions must not consume nodes");
}

/* {
  "責務": { "test_no_legal_moves": "合法手ゼロ（詰み）の局面で合法手を捏造せず、終局を示すことを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: 後手玉が詰んだ局面で合法手が空なのを確認する",
    "2: ノード上限を変えても空の結果と詰みの評価を返すのを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_no_legal_moves() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;
    using shogi::generate_legal_moves;
    using shogi::Position;
    using shogi::SearchLimits;

    // 後手の5一玉を、5二の金（5三の歩が支える）が詰ませている局面（tabu の #485 と同じ fixture）
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "fixture position must have no legal moves");

    InformationGainPrioritySearchEngine engine;
    for (const std::uint64_t nodes : {1ULL, 5000ULL, 20000ULL}) {
        SearchLimits limits;
        limits.node_limit = nodes;
        const shogi::SearchResult result = engine.search(mated, limits);
        expect(result.info.find("no_legal_moves") != std::string::npos, "mated position must report no_legal_moves");
        expect(result.nodes == 0, "mated position must not consume nodes");
        expect(result.score_cp < -20000, "mated side must get the mate score");
    }
}

/* {
  "責務": { "test_prefers_free_capture": "駒を取れる局面で、取る手の評価が正になり選ばれることを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: 白の飛車が黒の飛車と同じ筋にあり、黒が先に取れる局面を作る",
    "2: 十分な予算で最善の評価値が正になる（取る手が選ばれる）ことを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_prefers_free_capture() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;
    using shogi::generate_legal_moves;
    using shogi::Position;
    using shogi::SearchLimits;

    // 黒の飛車（9i）と白の飛車（1i）が同じ段で向かい合う。黒が先に取れる
    const Position position = Position::from_sfen("4k4/9/9/9/4K4/9/9/9/R7r b - 1");
    const auto legal = generate_legal_moves(position);
    expect(!legal.empty(), "fixture position must have legal moves");

    InformationGainPrioritySearchEngine engine;
    SearchLimits limits;
    limits.node_limit = 200000;
    const shogi::SearchResult result = engine.search(position, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.score_cp > 0, "the free capture must give a positive score");
}

/* {
  "責務": { "test_invalid_options": "不正な設定を構築時に拒否することを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: 固定深さ0、ノード上限0、事前分散0・NaN を渡すと invalid_argument になることを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_invalid_options() {
    using namespace kadoka::information_gain;

    const auto rejects = [](const InformationGainPriorityOptions& options) {
        try {
            InformationGainPrioritySearchEngine engine(options);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    InformationGainPriorityOptions depth_zero;
    depth_zero.minimax_depth = 0;
    expect(rejects(depth_zero), "minimax_depth below 1 must be rejected");

    InformationGainPriorityOptions node_zero;
    node_zero.default_node_limit = 0;
    expect(rejects(node_zero), "default_node_limit below 1 must be rejected");

    InformationGainPriorityOptions variance_zero;
    variance_zero.prior_variance = 0.0;
    expect(rejects(variance_zero), "prior_variance of 0 must be rejected");

    InformationGainPriorityOptions variance_nan;
    variance_nan.prior_variance = std::numeric_limits<double>::quiet_NaN();
    expect(rejects(variance_nan), "prior_variance of NaN must be rejected");
}

/* {
  "責務": { "test_refutation_and_ablation": "全応手を読むと固定深さのminimaxと一致し、ablation でも同じ値になり、取り返される駒取りを避けることを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "処理": [
    "1: 合法手が少ない局面を、十分な予算で2つの選び方で調べて all_explored と同じ値・ノード数を確認する",
    "2: 歩で守られた歩を飛車で取る手を選ばないことを確認する"
  ],
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_refutation_and_ablation() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;

    const shogi::Position small = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    shogi::SearchLimits limits;
    limits.node_limit = 1000000;

    InformationGainPrioritySearchEngine engine;
    InformationGainPriorityOptions ablation_options;
    ablation_options.selection = Selection::RoundRobin;
    InformationGainPrioritySearchEngine ablation(ablation_options);
    const shogi::SearchResult full = engine.search(small, limits);
    const shogi::SearchResult baseline = ablation.search(small, limits);
    expect(full.info.find("stop=all_explored") != std::string::npos, "small position must be fully explored");
    expect(baseline.info.find("stop=all_explored") != std::string::npos, "ablation must explore all replies");
    expect(full.score_cp == baseline.score_cp && full.nodes == baseline.nodes,
           "full exploration must not depend on the selection rule");

    // 黒の飛車（5八）が5四の歩を取れるが、5三の歩で取り返される
    const shogi::Position guarded = shogi::Position::from_sfen("k8/9/4p4/4p4/9/9/9/4R4/8K b - 1");
    const shogi::SearchResult safe = engine.search(guarded, limits);
    expect(!(safe.best_move.to.file == 5 && safe.best_move.to.rank == 4), "refuted capture must be avoided");
}

/* {
  "責務": { "test_cancel_and_participant": "中断時の合法fallbackと、設定が変わると個体IDが変わることを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "検証の失敗は例外で知らせる" },
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_cancel_and_participant() {
    using namespace kadoka::information_gain;
    namespace shogi = kadoka::shogi;

    const shogi::Position start = shogi::Position::startpos();
    InformationGainPrioritySearchEngine engine;
    engine.request_cancel();
    const shogi::SearchResult cancelled = engine.search(start, {});
    expect(cancelled.nodes == 0, "cancelled search must not consume nodes");
    expect(is_legal_move(shogi::generate_legal_moves(start), cancelled.best_move), "cancel must return a legal move");
    expect(cancelled.info.find("stop=cancelled") != std::string::npos, "cancel must be reported");
    engine.clear_cancel();
    shogi::SearchLimits limits;
    limits.node_limit = 5000;
    expect(engine.search(start, limits).nodes > 0, "clear_cancel must allow searching again");

    InformationGainPriorityOptions ablation;
    ablation.selection = Selection::RoundRobin;
    const auto base = make_information_gain_participant();
    expect(base.model_version == "v1" && !base.search_config_hash.empty(), "participant must carry version and hash");
    expect(base.id != make_information_gain_participant(ablation).id, "settings must change the participant id");
}

} // namespace

// {
//   責務: [main: 情報獲得優先度の探索のCore adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 合法手と決定性を検証する] [2: fallbackを検証する] [3: 詰みを検証する] [4: 駒取りの選択を検証する] [5: 設定の検査を検証する] [6: 反証とablationを検証する] [7: 中断と個体の版を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_engine_returns_legal_move();
        test_fallback_on_tiny_budget();
        test_no_legal_moves();
        test_prefers_free_capture();
        test_invalid_options();
        test_refutation_and_ablation();
        test_cancel_and_participant();
    } catch (const std::exception& error) {
        std::cerr << "pure_information_gain_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_information_gain_engine_test passed\n";
    return 0;
}
