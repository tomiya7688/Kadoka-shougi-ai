#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_best_first/core_engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_best_first::make_registry_participant;
using kadoka::pure_best_first::PureBestFirstConfig;
using kadoka::pure_best_first::PureBestFirstSearchEngine;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;
using kadoka::shogi::SearchResult;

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

/*
{
  "責務": { "is_legal_text": "返された手が、局面の合法手の USI 文字列と一致するかを判定する" },
  "処理": ["合法手を生成し、各手の USI 文字列と比べる"],
  "引数": {
    "position": "局面",
    "move": "判定する手"
  },
  "戻り値": { "legal": "合法手の中にあれば true" },
  "副作用": "なし"
}
*/
bool is_legal_text(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(legal) == kadoka::shogi::move_to_usi(move))
            return true;
    }
    return false;
}

/*
{
  "責務": { "test_startpos_returns_legal_move": "平手の初期局面で、制限内の合法手を返すことを確かめる" },
  "処理": [
    "展開回数200の制限で探索する",
    "返す手が合法手の中にあり、消費量が上限を超えないことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_startpos_returns_legal_move() {
    PureBestFirstSearchEngine engine;
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 200;
    const SearchResult result = engine.search(position, limits);
    require(is_legal_text(position, result.best_move), "startpos best move must be legal");
    require(result.nodes <= 200, "expansions must not exceed the node limit");
    require(result.info.find("stop=node_budget") != std::string::npos, "node budget stop must be reported");
}

/*
{
  "責務": { "test_repeat_is_deterministic": "同じ局面と制限で、手・評価値・消費量が毎回同じになることを確かめる" },
  "処理": ["同じ設定で2回探索し、手・評価値・消費量を比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_repeat_is_deterministic() {
    PureBestFirstSearchEngine engine;
    const Position position = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 150;
    const SearchResult first = engine.search(position, limits);
    const SearchResult second = engine.search(position, limits);
    require(kadoka::shogi::move_to_usi(first.best_move) == kadoka::shogi::move_to_usi(second.best_move),
            "repeated search must pick the same move");
    require(first.score_cp == second.score_cp && first.nodes == second.nodes,
            "repeated search must return the same value and work");
}

/*
{
  "責務": { "test_identity_and_history_validation": "名前と履歴つきの対応、履歴の不正の拒否を確かめる" },
  "処理": [
    "名前が pure_best_first_search で、履歴つき探索を行うことを確かめる",
    "空の履歴と末尾が局面と違う履歴を例外で拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_identity_and_history_validation() {
    PureBestFirstSearchEngine engine;
    require(engine.name() == "pure_best_first_search", "engine name must be pure_best_first_search");
    require(engine.history_aware(), "engine must be history aware");

    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 10;
    bool empty_rejected = false;
    try {
        (void)engine.search(SearchRequest{start, limits, SearchHistoryView{}});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    require(empty_rejected, "empty history must be rejected");

    const Position moved = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    const std::vector<Position> history{start};
    bool mismatch_rejected = false;
    try {
        (void)engine.search(SearchRequest{moved, limits, SearchHistoryView{std::span<const Position>(history)}});
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    require(mismatch_rejected, "history not ending at the searched position must be rejected");
}

/*
{
  "責務": { "test_mated_root_has_no_move": "合法手の無い局面（詰み）で、手を返さず展開もしないことを確かめる" },
  "処理": [
    "詰んでいる局面を探索し、消費量0・停止理由 exhausted を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_mated_root_has_no_move() {
    PureBestFirstSearchEngine engine;
    // 後手玉1一が詰んでいる局面（alpha_beta の既存テストと同じ）
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(mated).empty(), "test position must be mate");
    const SearchResult result = engine.search(mated, SearchLimits{});
    require(result.nodes == 0, "mated root must not expand any node");
    require(result.info.find("stop=exhausted") != std::string::npos, "mated root must stop as exhausted");
}

/*
{
  "責務": { "test_limits_mapping": "時間上限0の即時打ち切りと深さ制限の変換を確かめる" },
  "処理": [
    "時間上限0で合法な fallback を返し、停止理由 deadline を確かめる",
    "深さ制限2で設定上限が info に 2 と残り、完全探索深度が上限を超えないことを確かめる。深さ制限0は拒否されることを確かめる",
    "2^31 以上の深さ制限が拒否されず、設定の上限4で切られることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_limits_mapping() {
    PureBestFirstSearchEngine engine;
    const Position position = Position::startpos();
    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(0);
    const SearchResult deadline = engine.search(position, timed);
    require(is_legal_text(position, deadline.best_move), "deadline fallback must be legal");
    require(deadline.info.find("stop=deadline") != std::string::npos, "zero time limit must stop as deadline");

    SearchLimits shallow;
    shallow.depth_limit = 2;
    shallow.node_limit = 50;
    const SearchResult shallow_result = engine.search(position, shallow);
    require(shallow_result.depth <= 2, "complete depth must not exceed the depth limit");
    require(shallow_result.info.find(" max_depth=2 ") != std::string::npos, "depth limit must be recorded in info");

    SearchLimits zero_depth;
    zero_depth.depth_limit = 0;
    bool rejected = false;
    try {
        (void)engine.search(position, zero_depth);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "depth limit 0 must be rejected");

    // 2^31 以上の深さ制限は int への変換で負にならず、設定の上限で切られて拒否されない
    SearchLimits huge_depth;
    huge_depth.depth_limit = 4294967295u;
    huge_depth.node_limit = 50;
    const SearchResult huge_result = engine.search(position, huge_depth);
    require(huge_result.info.find(" max_depth=4 ") != std::string::npos,
            "huge depth limit must be capped by max_depth");
    require(huge_result.depth <= 4, "complete depth must not exceed max_depth");
}

/*
{
  "責務": { "test_invalid_config_and_registry": "不正な深さ上限の拒否と、Registry への登録と検索を確かめる" },
  "処理": [
    "深さ上限が範囲外の設定を例外で拒否する",
    "参加者情報を作り、同じ設定から同じ ID になることと、Registry に登録して検索できることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし（Registry は一時的な値）"
}
*/
void test_invalid_config_and_registry() {
    PureBestFirstConfig too_deep;
    too_deep.max_depth = 5;
    bool rejected = false;
    try {
        PureBestFirstSearchEngine rejected_engine(too_deep);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_depth above 4 must be rejected");

    const PureBestFirstConfig config;
    const auto first = make_registry_participant(config);
    const auto second = make_registry_participant(config);
    require(first.id == second.id, "same config must give the same participant id");
    require(first.family == "pure_best_first_search", "family must be pure_best_first_search");
    require(first.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 identifier");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(first);
    require(registry.find(first.id) != nullptr, "registered participant must be found by id");

    // 永続文書（kadoka.participant_registry.v1）へ書き出し、復元しても同じ個体が得られることを確かめる
    const std::string serialized = kadoka::best::serialize_registry(registry);
    const auto restored = kadoka::best::deserialize_registry(serialized);
    require(restored.find(first.id) != nullptr, "serialized registry must restore the participant");

    // 実行設定が1つでも違えば、別の個体 ID になる（#540）
    PureBestFirstConfig full_repetition;
    full_repetition.incremental_repetition = false;
    PureBestFirstConfig shallow_config;
    shallow_config.max_depth = 2;
    PureBestFirstConfig small_budget;
    small_budget.expansion_budget = 100;
    for (const auto& other : {full_repetition, shallow_config, small_budget}) {
        const auto participant = make_registry_participant(other);
        require(participant.search_config_hash != first.search_config_hash && participant.id != first.id,
                "a different search config must give a different participant id");
    }
    require(kadoka::best::serialize_registry(restored) == serialized, "registry serialization must be stable");
    require(serialized.find("pure_best_first_search") != std::string::npos, "serialized registry must name the family");
}

/*
{
  "責務": { "play_usi": "局面に USI 文字列の手を合法手から探して指し、次の局面を返す" },
  "処理": ["合法手の USI 文字列と一致する手を探し、無ければ例外にする", "after_move で次の局面を作る"],
  "引数": { "position": "局面", "usi": "USI 形式の手" },
  "戻り値": { "next": "次の局面" },
  "エラー": { "std::runtime_error": "合法手に無い時" }
}
*/
Position play_usi(const Position& position, const std::string& usi) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(legal) == usi)
            return position.after_move(legal);
    }
    throw std::runtime_error("fixture move is not legal: " + usi);
}

/*
{
  "責務": { "cycle_history": "王手の循環手順を3周させた履歴（4回目の同一局面の直前まで）を作る" },
  "処理": ["初期局面から、4手の循環手順を3周（12手）指して履歴へ積み、最後の1手の局面を除く"],
  "引数": { "sfen": "初期局面", "cycle": "4手の循環手順（USI）" },
  "戻り値": { "history": "初期局面から11手後までの局面列（12個）" }
}
*/
std::vector<Position> cycle_history(const std::string& sfen, const std::vector<std::string>& cycle) {
    std::vector<Position> history{Position::from_sfen(sfen)};
    for (int round = 0; round < 3; ++round) {
        for (const auto& usi : cycle)
            history.push_back(play_usi(history.back(), usi));
    }
    // 最後の1手が4回目の同一局面を作るので、その直前（11手後）までを返す
    history.pop_back();
    return history;
}

/*
{
  "責務": { "expect_perpetual_check_avoided": "連続王手の反則側が、循環を完成させる手を選ばないことを確かめる" },
  "処理": [
    "履歴の次の手として循環を完成させる手が合法であることを確かめる",
    "差分判定と履歴全体の判定の両方で、その手が最善手に選ばれないことを確かめる",
    "両方の判定で最善手と評価値が一致することを確かめる"
  ],
  "引数": { "history": "3周した履歴", "losing_move": "4回目の同一局面を作る、反則負けになる手（USI）" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "反則側の手を選んだ時" }
}
*/
void expect_perpetual_check_avoided(const std::vector<Position>& history, const std::string& losing_move) {
    const Position& root = history.back();
    const auto legal = kadoka::shogi::generate_legal_moves(root);
    require(std::any_of(legal.begin(), legal.end(),
                        [&](const Move& move) { return kadoka::shogi::move_to_usi(move) == losing_move; }),
            "perpetual check move must be legal at the root");
    require(kadoka::shogi::adjudicate_repetition(std::vector<Position>(history.begin(), history.end())).status ==
                kadoka::shogi::RepetitionStatus::None,
            "history before the fourth occurrence must not be adjudicated");

    SearchLimits limits;
    limits.node_limit = 200;
    limits.depth_limit = 2;
    SearchResult results[2];
    for (int mode = 0; mode < 2; ++mode) {
        PureBestFirstConfig config;
        config.incremental_repetition = mode == 0;
        PureBestFirstSearchEngine engine(config);
        const SearchRequest request{root, limits, SearchHistoryView{std::span<const Position>(history)}};
        results[mode] = engine.search(request);
        require(is_legal_text(root, results[mode].best_move), "best move must be legal");
        require(kadoka::shogi::move_to_usi(results[mode].best_move) != losing_move,
                "the perpetual check side must not complete the fourth occurrence");
    }
    require(kadoka::shogi::move_to_usi(results[0].best_move) == kadoka::shogi::move_to_usi(results[1].best_move),
            "incremental and full repetition checks must choose the same move");
    require(results[0].score_cp == results[1].score_cp, "incremental and full repetition checks must score the same");
    require(results[0].nodes == results[1].nodes, "incremental and full repetition checks must expand the same nodes");
}

/*
{
  "責務": { "test_perpetual_check_loser_is_avoided": "連続王手の反則側（先手・後手の両方）が、循環を完成させる手を避けることを直接確かめる" },
  "処理": [
    "先手の飛車が後手玉へ王手し続ける循環で、先手の根が反則手を避けることを確かめる",
    "後手の飛車が先手玉へ王手し続ける循環で、後手の根が反則手を避けることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_perpetual_check_loser_is_avoided() {
    // 先手が反則側: 後手玉 1一/2一 と先手飛車 1五/2五 の4手循環
    const auto black_history = cycle_history("8k/9/9/9/8R/9/9/9/K8 w - 1", {"1a2a", "1e2e", "2a1a", "2e1e"});
    expect_perpetual_check_avoided(black_history, "2e1e");
    // 後手が反則側: 先手玉 9九/8九 と後手飛車 9五/8五 の4手循環
    const auto white_history = cycle_history("8k/9/9/9/r8/9/9/9/K8 b - 1", {"9i8i", "9e8e", "8i9i", "8e9e"});
    expect_perpetual_check_avoided(white_history, "8e9e");
}

/*
{
  "責務": { "info_count": "info 文字列の key=value から整数値を取り出す" },
  "引数": { "info": "info 文字列", "key": "キー名（= を含めない）" },
  "戻り値": { "value": "整数値。見つからなければ例外" }
}
*/
std::uint64_t info_count(const std::string& info, const std::string& key) {
    const auto position = info.find(" " + key + "=");
    if (position == std::string::npos)
        throw std::runtime_error("info key not found: " + key);
    return std::stoull(info.substr(position + key.size() + 2));
}

/*
{
  "責務": { "test_incremental_repetition_reduces_full_checks": "差分判定が結果を変えず、履歴全体の千日手判定の呼び出しを減らすことを測定して確かめる" },
  "処理": [
    "初手から長い履歴（60手）を作り、同じ要求を差分判定と履歴全体の判定で探索する",
    "最善手・評価値・展開回数が一致することを確かめる",
    "履歴全体の判定の回数が差分判定で減ること、両者の時間を標準出力に書く"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "標準出力へ測定値を書く"
}
*/
void test_incremental_repetition_reduces_full_checks() {
    std::vector<Position> history{Position::startpos()};
    PureBestFirstSearchEngine builder;
    SearchLimits small;
    small.node_limit = 20;
    for (int ply = 0; ply < 60; ++ply) {
        const SearchRequest request{history.back(), small, SearchHistoryView{std::span<const Position>(history)}};
        history.push_back(history.back().after_move(builder.search(request).best_move));
    }
    SearchLimits limits;
    limits.node_limit = 1500;
    SearchResult results[2];
    double elapsed_ms[2] = {0.0, 0.0};
    for (int mode = 0; mode < 2; ++mode) {
        PureBestFirstConfig config;
        config.incremental_repetition = mode == 0;
        PureBestFirstSearchEngine engine(config);
        const SearchRequest request{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};
        const auto start = std::chrono::steady_clock::now();
        results[mode] = engine.search(request);
        elapsed_ms[mode] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    require(kadoka::shogi::move_to_usi(results[0].best_move) == kadoka::shogi::move_to_usi(results[1].best_move),
            "incremental repetition must not change the best move");
    require(results[0].score_cp == results[1].score_cp && results[0].nodes == results[1].nodes,
            "incremental repetition must not change score or expansions");
    const auto incremental_full = info_count(results[0].info, "repetition_full_checks");
    const auto legacy_full = info_count(results[1].info, "repetition_full_checks");
    require(incremental_full < legacy_full, "incremental repetition must reduce full history checks");
    std::cout << "repetition_measure history=" << history.size() << " expansions=" << results[0].nodes
              << " full_checks_incremental=" << incremental_full << " full_checks_legacy=" << legacy_full
              << " skipped=" << info_count(results[0].info, "repetition_skipped")
              << " time_ms_incremental=" << elapsed_ms[0] << " time_ms_legacy=" << elapsed_ms[1] << '\n';
}

/*
{
  "責務": { "test_incremental_repetition_equivalence_on_several_histories": "差分判定と履歴全体の判定が、複数の履歴長と予算で同じ最善手・評価値・展開回数になることを確かめる" },
  "処理": [
    "初手から40手の履歴を作り、その先頭8手・24手・40手の接頭辞を試験の履歴にする",
    "各履歴と予算（200・600ノード）の組で、差分判定と履歴全体の判定を同じ要求で探索する",
    "組ごとに最善手・評価値・展開回数が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_incremental_repetition_equivalence_on_several_histories() {
    std::vector<Position> full_history{Position::startpos()};
    PureBestFirstSearchEngine builder;
    SearchLimits small;
    small.node_limit = 20;
    for (int ply = 0; ply < 40; ++ply) {
        const SearchRequest request{full_history.back(), small,
                                    SearchHistoryView{std::span<const Position>(full_history)}};
        full_history.push_back(full_history.back().after_move(builder.search(request).best_move));
    }
    for (const int plies : {8, 24, 40}) {
        // 接頭辞は、元の対局の途中までの有効な履歴になる
        const std::vector<Position> history(full_history.begin(), full_history.begin() + plies + 1);
        for (const int budget : {200, 600}) {
            SearchLimits limits;
            limits.node_limit = budget;
            SearchResult results[2];
            for (int mode = 0; mode < 2; ++mode) {
                PureBestFirstConfig config;
                config.incremental_repetition = mode == 0;
                PureBestFirstSearchEngine engine(config);
                const SearchRequest request{history.back(), limits,
                                            SearchHistoryView{std::span<const Position>(history)}};
                results[mode] = engine.search(request);
            }
            require(kadoka::shogi::move_to_usi(results[0].best_move) ==
                        kadoka::shogi::move_to_usi(results[1].best_move),
                    "incremental and full repetition checks must choose the same move on every history");
            require(results[0].score_cp == results[1].score_cp,
                    "incremental and full repetition checks must score the same on every history");
            require(results[0].nodes == results[1].nodes,
                    "incremental and full repetition checks must expand the same nodes on every history");
        }
    }
}

/*
{
  "責務": { "test_draw_repetition_equivalence": "通常の千日手を完成させる手を、差分判定と履歴全体の判定が同じく引き分けと扱うことを確かめる" },
  "処理": [
    "飛車の分だけ不利な先手の根で、4回目の同一局面を作る玉の往復手が残る履歴を作る",
    "両方の判定がその手を選び、評価値が引き分けの0になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_draw_repetition_equivalence() {
    const auto history = cycle_history("8k/4r4/9/9/9/9/9/9/K8 w - 1", {"1a2a", "9i8i", "2a1a", "8i9i"});
    SearchLimits limits;
    limits.node_limit = 200;
    limits.depth_limit = 2;
    for (const bool incremental : {true, false}) {
        PureBestFirstConfig config;
        config.incremental_repetition = incremental;
        PureBestFirstSearchEngine engine(config);
        const SearchRequest request{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};
        const SearchResult result = engine.search(request);
        require(kadoka::shogi::move_to_usi(result.best_move) == "8i9i", "the losing side must take the draw");
        require(result.score_cp == 0, "a completed repetition must score as a draw");
    }
}

/*
{
  "責務": { "test_reached_depth_reporting": "短時間制限・根のみ・予算打ち切り・深さ上限到達で、結果の深さが実到達深度になることを確かめる" },
  "処理": [
    "時間上限0と展開上限0では、展開0で根の子だけを評価した深さ1になり、停止理由が区別されることを確かめる",
    "深さ上限1では展開せずに尽き、深さ1になることを確かめる",
    "展開5回の打ち切りでは設定上限4より浅い深さ1になることを確かめる",
    "深さ上限2を全展開すると深さ2になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_reached_depth_reporting() {
    const Position position = Position::startpos();
    const auto run = [&position](const SearchLimits& limits) {
        PureBestFirstSearchEngine engine;
        return engine.search(position, limits);
    };
    const auto has = [](const SearchResult& result, const std::string& text) {
        return result.info.find(" " + text + " ") != std::string::npos;
    };

    SearchLimits no_time;
    no_time.time_limit = std::chrono::milliseconds(0);
    const SearchResult timed_out = run(no_time);
    require(timed_out.depth == 1 && timed_out.nodes == 0 && has(timed_out, "stop=deadline"),
            "zero time must report depth 1 with no expansion");

    SearchLimits no_budget;
    no_budget.node_limit = 0;
    const SearchResult root_only = run(no_budget);
    require(root_only.depth == 1 && root_only.nodes == 0 && has(root_only, "stop=node_budget"),
            "zero budget must report depth 1 with no expansion");

    SearchLimits one_ply;
    one_ply.depth_limit = 1;
    const SearchResult shallow = run(one_ply);
    require(shallow.depth == 1 && shallow.nodes == 0 && has(shallow, "stop=exhausted"),
            "depth limit 1 must be exhausted at depth 1");

    SearchLimits early;
    early.node_limit = 5;
    const SearchResult interrupted = run(early);
    require(interrupted.depth == 1 && interrupted.nodes == 5 && has(interrupted, "max_depth=4"),
            "an early stop must report less than the configured depth");

    SearchLimits two_ply;
    two_ply.depth_limit = 2;
    two_ply.node_limit = 1000;
    const SearchResult complete = run(two_ply);
    require(complete.depth == 2 && has(complete, "stop=exhausted") && has(complete, "max_expanded_depth=1"),
            "a fully expanded depth limit must report that depth");
}

} // namespace

int main() {
    try {
        test_startpos_returns_legal_move();
        test_repeat_is_deterministic();
        test_identity_and_history_validation();
        test_mated_root_has_no_move();
        test_limits_mapping();
        test_invalid_config_and_registry();
        test_perpetual_check_loser_is_avoided();
        test_incremental_repetition_reduces_full_checks();
        test_incremental_repetition_equivalence_on_several_histories();
        test_draw_repetition_equivalence();
        test_reached_depth_reporting();
    } catch (const std::exception& error) {
        std::cerr << "pure best first core test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure best first core tests passed\n";
    return 0;
}
