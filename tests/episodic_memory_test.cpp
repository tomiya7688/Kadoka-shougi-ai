#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/episodic_memory/episodic_memory.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::episodic_memory::AbSummary;
using kadoka::episodic_memory::AdoptionGate;
using kadoka::episodic_memory::Budget;
using kadoka::episodic_memory::Decision;
using kadoka::episodic_memory::DecisionOptions;
using kadoka::episodic_memory::DecisionReason;
using kadoka::episodic_memory::Degradation;
using kadoka::episodic_memory::EpisodicStore;
using kadoka::episodic_memory::MemoryEntry;
using kadoka::episodic_memory::Outcome;
using kadoka::episodic_memory::QueryOptions;
using kadoka::episodic_memory::Retrieved;
using kadoka::episodic_memory::Visibility;
using kadoka::shogi::Position;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "first_legal_move: 局面の合法手のうち先頭の手をUSIで返す", "処理": ["1: 合法手を生成する", "2: 先頭の手をUSIにする"], "引数": {"position": "局面"}, "戻り値": {"usi": "先頭の合法手のUSI"}, "副作用": "なし", "エラー": "合法手が無ければruntime_error"} */
std::string first_legal_move(const Position& position) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    require(!moves.empty(), "position has no legal move");
    return kadoka::shogi::move_to_usi(moves.front());
}

/* {"責務": "base_usi_of: Base（αβ探索、深さ3、MaterialEvaluator）の手をUSIで返す。記憶なしの比較の基準", "処理": ["1: 同じ設定で αβ 探索する", "2: 最善手をUSIにする"], "引数": {"position": "局面"}, "戻り値": {"usi": "Base の手"}, "副作用": "なし", "エラー": "合法手が無ければruntime_error"} */
std::string base_usi_of(const Position& position) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator{};
    const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = 3;
    options.node_limit = 200000;
    const auto result = search.search(position, options);
    require(result.best_move.has_value(), "base search found no move");
    return kadoka::shogi::move_to_usi(*result.best_move);
}

/* {"責務": "test_encoder: 埋め込みの決定性・次元・単位長・手番の反映・不正入力の拒否を検証する", "処理": ["1: 同じ局面は同じ埋め込み", "2: 次元と L2 ノルムを確かめる", "3: 手番を変えると埋め込みが変わる", "4: 空や不正な手番は拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_encoder() {
    const Position start = Position::startpos();
    const auto a = kadoka::episodic_memory::encode_position_v1(start.to_sfen());
    const auto b = kadoka::episodic_memory::encode_position_v1(start.to_sfen());
    require(a == b, "encoder must be deterministic");
    require(a.size() == kadoka::episodic_memory::kEmbeddingDim, "embedding dimension");
    double norm = 0.0;
    for (const float v : a)
        norm += static_cast<double>(v) * v;
    require(std::abs(std::sqrt(norm) - 1.0) < 1e-5, "embedding must be unit length");

    std::string flipped = start.to_sfen();
    const auto side = flipped.find(" b ");
    require(side != std::string::npos, "startpos sfen must have black to move");
    flipped.replace(side, 3, " w ");
    require(kadoka::episodic_memory::encode_position_v1(flipped) != a, "side to move must change embedding");

    bool rejected = false;
    try {
        (void)kadoka::episodic_memory::encode_position_v1("");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty sfen must be rejected");
}

/* {"責務": "test_exact_and_semantic: 完全一致は類似度1で exact、別局面は近似一致として返ることを検証する", "処理": ["1: 開始局面の記憶を作って保存する", "2: 同じ局面の検索は exact になる", "3: 1手進めた局面は近似一致として返る（下限0）"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_exact_and_semantic() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    EpisodicStore store(Budget::Standard, true);
    store.add(kadoka::episodic_memory::make_entry(start, move, {move}, 1, "game-a", 1, "m1", 1.0));

    QueryOptions options;
    options.model_version = "m1";
    const auto exact = store.query(start, options);
    require(exact.size() == 1, "exact query must find the entry");
    require(exact[0].exact && exact[0].similarity == 1.0, "exact match must have similarity 1");

    const Position next = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    options.min_similarity = 0.0;
    const auto semantic = store.query(next, options);
    require(semantic.size() == 1, "semantic query must find the entry above the floor");
    require(!semantic[0].exact, "a different state must not be exact");
    require(semantic[0].similarity < 1.0 && semantic[0].similarity > -1.0, "semantic similarity range");
}

/* {"責務": "test_leakage_and_source: 隠し情報を deploy-only の索引へ入れない・隠し情報を検索しない・同じ由来を除くことを検証する", "処理": ["1: deploy-only 索引へ隠し情報を入れると拒否する", "2: 隠し情報の記憶は検索されない", "3: exclude_source_game の記憶は検索されない"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_leakage_and_source() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    MemoryEntry hidden = kadoka::episodic_memory::make_entry(start, move, {move}, 1, "game-h", 1, "m1", 1.0);
    hidden.visibility = Visibility::HiddenInformation;

    EpisodicStore strict(Budget::Standard, true);
    bool rejected = false;
    try {
        strict.add(hidden);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "hidden information must be rejected by a deploy-only store");

    EpisodicStore loose(Budget::Standard, false);
    loose.add(hidden);
    QueryOptions options;
    options.model_version = "m1";
    require(loose.query(start, options).empty(), "hidden information must never be retrieved");

    EpisodicStore store(Budget::Standard, true);
    store.add(kadoka::episodic_memory::make_entry(start, move, {move}, 1, "game-a", 1, "m1", 1.0));
    options.exclude_source_game = "game-a";
    require(store.query(start, options).empty(), "entries from the excluded source game must be skipped");
}

/* {"責務": "test_version_migration: 古い版の埋め込みは検索されず、移行後は検索されることを検証する。未知の版は拒否する", "処理": ["1: 版0の記憶は検索されない", "2: migrate_embeddings(1) で再計算する", "3: 移行後は検索される", "4: 未知の版は拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_version_migration() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    MemoryEntry old = kadoka::episodic_memory::make_entry(start, move, {move}, 1, "game-a", 1, "m1", 1.0);
    old.embedding_version = 0;
    EpisodicStore store(Budget::Standard, true);
    store.add(old);

    QueryOptions options;
    options.model_version = "m1";
    require(store.query(start, options).empty(), "stale embedding version must not be retrieved");
    require(store.migrate_embeddings(kadoka::episodic_memory::kEncoderVersion) == 1, "one entry must migrate");
    require(store.query(start, options).size() == 1, "migrated entry must be retrieved");

    bool rejected = false;
    try {
        (void)store.migrate_embeddings(999);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "unknown encoder version must be rejected");
}

/* {"責務": "test_validator: 非合法手・寄与の小さい記憶は票にならず、正は推奨・負は回避の票になることを検証する", "処理": ["1: 現在局面で非合法の手は票にしない", "2: 信頼度が低い記憶は寄与が下限未満で捨てる", "3: 結果 +1 は正、-1 は負の票になる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_validator() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    QueryOptions query;
    query.model_version = "m1";
    const kadoka::episodic_memory::ValidatorConfig config{};

    auto illegal = kadoka::episodic_memory::make_entry(start, "1a1a", {}, 1, "g", 1, "m1", 1.0);
    require(kadoka::episodic_memory::validate_votes(start, {Retrieved{illegal, 1.0, true, 0}}, query, config).empty(),
            "illegal action must not vote");

    auto weak = kadoka::episodic_memory::make_entry(start, move, {}, 1, "g", 1, "m1", 0.01);
    require(kadoka::episodic_memory::validate_votes(start, {Retrieved{weak, 1.0, true, 0}}, query, config).empty(),
            "low confidence must be dropped");

    auto good = kadoka::episodic_memory::make_entry(start, move, {}, 1, "g", 1, "m1", 1.0);
    const auto positive =
        kadoka::episodic_memory::validate_votes(start, {Retrieved{good, 1.0, true, 0}}, query, config);
    require(positive.size() == 1 && positive[0].contribution > 0.0, "positive experience must recommend");

    auto bad = kadoka::episodic_memory::make_entry(start, move, {}, -1, "g", 1, "m1", 1.0);
    const auto negative = kadoka::episodic_memory::validate_votes(start, {Retrieved{bad, 1.0, true, 0}}, query, config);
    require(negative.size() == 1 && negative[0].contribution < 0.0, "negative experience must discourage");
}

/* {"責務": "test_store_capacity_and_outcomes: 容量を超えたら有用性の低い記憶を捨てること、有用性の記録と negative の抽出を検証する", "処理": ["1: Tiny の容量を超えて追加すると容量まで減る", "2: 害になった記録は negative_examples に入る", "3: 範囲外の記録は拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_store_capacity_and_outcomes() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    EpisodicStore store(Budget::Tiny, true);
    const auto cap = kadoka::episodic_memory::capacity_of(Budget::Tiny);
    for (std::size_t i = 0; i <= cap; ++i)
        store.add(
            kadoka::episodic_memory::make_entry(start, move, {}, 1, "g", static_cast<std::int64_t>(i), "m1", 1.0));
    require(store.size() == cap, "store must prune to capacity");

    store.record_outcome(0, Outcome::Harmed);
    store.record_outcome(0, Outcome::Harmed);
    store.record_outcome(1, Outcome::Helped);
    const auto negative = store.negative_examples();
    require(negative.size() == 1 && negative[0] == 0, "harmed entry must be a negative example");

    bool out_of_range = false;
    try {
        store.record_outcome(cap + 10, Outcome::Helped);
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    require(out_of_range, "out of range outcome must be rejected");
}

/* {"責務": "test_writer_and_gate: 書き込みの重要度と A/B 採用条件の境界を検証する", "処理": ["1: 信号が低ければ書かない", "2: 信号が高く重複が中程度なら書く", "3: 対局数不足と得点率の差不足は採用しない"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_writer_and_gate() {
    using namespace kadoka::episodic_memory;
    const WriterConfig config{};
    require(!should_write(WriterSignals{}, config), "empty signals must not write");

    WriterSignals high;
    high.novelty = 1.0;
    high.future_usefulness = 1.0;
    high.severity = 1.0;
    high.uncertainty = 1.0;
    high.redundancy = 1.0;
    require(should_write(high, config), "high signals must write even with redundancy");
    require(importance_score(high, config) <= 1.0 && importance_score(high, config) >= 0.0, "score range");

    const AdoptionGate gate{};
    require(!adopt_retrieval(AbSummary{10, 20, 0}, gate), "too few games must not adopt");
    require(adopt_retrieval(AbSummary{300, 400, 0}, gate), "clear margin must adopt");
    require(!adopt_retrieval(AbSummary{200, 200, 0}, gate), "equal results must not adopt");
}

/* {"責務": "test_choose_move_fallback: 索引が無い・予算が無い時は Base の手に戻り、理由を記録することを検証する", "処理": ["1: 空の索引は票が無く Base の手", "2: 索引が使えないと IndexUnavailable", "3: 予算 0 なら Off の Deadline で Base の手"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_choose_move_fallback() {
    const Position start = Position::startpos();
    const std::string base = base_usi_of(start);
    const EpisodicStore empty(Budget::Standard, true);

    DecisionOptions options;
    const Decision none = kadoka::episodic_memory::choose_move(start, empty, options);
    require(none.reason == DecisionReason::NoVotes && none.move_usi == base, "empty store must keep base");

    options.index_available = false;
    const Decision unavailable = kadoka::episodic_memory::choose_move(start, empty, options);
    require(unavailable.reason == DecisionReason::IndexUnavailable && unavailable.move_usi == base,
            "unavailable index must fall back to base");

    options.index_available = true;
    options.node_budget = 0;
    const Decision deadline = kadoka::episodic_memory::choose_move(start, empty, options);
    require(deadline.degradation == Degradation::Off && deadline.reason == DecisionReason::Deadline,
            "zero budget must turn retrieval off");
    require(deadline.move_usi == base, "deadline fallback must be base");
}

/* {"責務": "test_degradation_levels: ノード予算に応じて縮退段階が決まることを検証する", "処理": ["1: 大きい予算は Full", "2: 中程度は ReducedTopK", "3: 小さい予算は HotOnly"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_degradation_levels() {
    const Position start = Position::startpos();
    const EpisodicStore empty(Budget::Standard, true);
    DecisionOptions options;
    options.node_budget = 1000000;
    require(kadoka::episodic_memory::choose_move(start, empty, options).degradation == Degradation::Full,
            "large budget must be Full");
    options.node_budget = 100000;
    require(kadoka::episodic_memory::choose_move(start, empty, options).degradation == Degradation::ReducedTopK,
            "middle budget must reduce top-k");
    options.node_budget = 10000;
    require(kadoka::episodic_memory::choose_move(start, empty, options).degradation == Degradation::HotOnly,
            "small budget must use hot memory only");
}

/* {"責務": "test_fusion_safety: 記憶の票は1手読みの評価と guard で制御され、票が0なら Base を保つことを検証する", "処理": ["1: 正の票の手が bonus で基準手を上回れば採用する", "2: 基準手に負の票を付けて他に手が無ければ Base を保つ", "3: bonus が 0 なら票があっても Base を保つ"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_fusion_safety() {
    const Position start = Position::startpos();
    const std::string base = base_usi_of(start);
    std::string other;
    for (const auto& move : kadoka::shogi::generate_legal_moves(start)) {
        if (kadoka::shogi::move_to_usi(move) != base) {
            other = kadoka::shogi::move_to_usi(move);
            break;
        }
    }
    require(!other.empty(), "startpos must have a second legal move");

    EpisodicStore store(Budget::Standard, true);
    store.add(kadoka::episodic_memory::make_entry(start, other, {}, 1, "g", 1, "m1", 1.0));
    DecisionOptions options;
    options.query.model_version = "m1";
    options.fusion.bonus_cp = 10000;
    options.fusion.guard_cp = 1000000;
    const Decision adopted = kadoka::episodic_memory::choose_move(start, store, options);
    require(adopted.reason == DecisionReason::MemoryAdopted && adopted.move_usi == other,
            "strong positive vote must be adopted");
    require(!adopted.votes.empty() && adopted.votes[0].support_count == 1, "votes must be recorded");

    EpisodicStore harmful(Budget::Standard, true);
    harmful.add(kadoka::episodic_memory::make_entry(start, base, {}, -1, "g", 1, "m1", 1.0));
    const Decision kept = kadoka::episodic_memory::choose_move(start, harmful, options);
    require(kept.reason == DecisionReason::BaseKept && kept.move_usi == base,
            "a negative vote on base alone must keep base");

    options.fusion.bonus_cp = 0;
    const Decision zero = kadoka::episodic_memory::choose_move(start, store, options);
    require(zero.move_usi == base, "zero bonus must keep base even with votes");
}

/* {"責務": "test_hot_only_and_expert_report: 新しい順の検索とメリースライム向けの返却内容を検証する", "処理": ["1: hot_only は新しい記憶だけを見る", "2: 返却内容の推奨手・最大寄与・新規性・タグを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_hot_only_and_expert_report() {
    const Position start = Position::startpos();
    const std::string move = first_legal_move(start);
    EpisodicStore store(Budget::Standard, true);
    for (int i = 0; i < 3; ++i)
        store.add(kadoka::episodic_memory::make_entry(start, move, {}, 1, "g" + std::to_string(i), i, "m1", 1.0));

    QueryOptions options;
    options.model_version = "m1";
    options.hot_only = true;
    options.hot_window = 1;
    const auto hot = store.query(start, options);
    require(hot.size() == 1 && hot[0].index == 2, "hot only must see the newest entry");

    auto entry = kadoka::episodic_memory::make_entry(start, move, {}, 1, "g", 9, "m1", 1.0);
    entry.tags = {"opening", "opening"};
    const auto retrieved = std::vector<Retrieved>{Retrieved{entry, 0.95, false, 0}};
    const auto votes = kadoka::episodic_memory::validate_votes(start, retrieved, options, {});
    const auto report = kadoka::episodic_memory::build_expert_report(votes, retrieved, 150);
    require(!report.candidate_moves.empty() && report.candidate_moves[0] == move, "report must list the move");
    require(report.memory_value > 0.0, "report memory value must be positive");
    require(std::abs(report.retrieval_confidence - 0.95) < 1e-9, "retrieval confidence");
    require(std::abs(report.novelty - 0.05) < 1e-9, "novelty is 1 minus similarity");
    require(report.motifs.size() == 1 && report.motifs[0] == "opening", "motifs must be unique");
    require(report.estimated_gain_cp > 0.0, "estimated gain must be positive");
}

/* {"責務": "test_invalid_options: 不正な設定を拒否することを検証する", "処理": ["1: top_k が0の検索は拒否する", "2: base_depth が0の決定は拒否する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えばruntime_error"} */
void test_invalid_options() {
    const Position start = Position::startpos();
    const EpisodicStore store(Budget::Standard, true);
    QueryOptions query;
    query.top_k = 0;
    bool rejected = false;
    try {
        (void)store.query(start, query);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "top_k 0 must be rejected");

    DecisionOptions options;
    options.base_depth = 0;
    rejected = false;
    try {
        (void)kadoka::episodic_memory::choose_move(start, store, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "base_depth 0 must be rejected");
}

} // namespace

int main() {
    try {
        test_encoder();
        test_exact_and_semantic();
        test_leakage_and_source();
        test_version_migration();
        test_validator();
        test_store_capacity_and_outcomes();
        test_writer_and_gate();
        test_choose_move_fallback();
        test_degradation_levels();
        test_fusion_safety();
        test_hot_only_and_expert_report();
        test_invalid_options();
    } catch (const std::exception& error) {
        std::cerr << "episodic_memory_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "episodic_memory_test passed\n";
    return 0;
}
