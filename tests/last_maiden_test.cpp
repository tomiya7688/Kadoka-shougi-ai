#include "kadoka/last_maiden/last_maiden_engine.hpp"
#include "kadoka/last_maiden/last_maiden_league.hpp"
#include "kadoka/last_maiden/rarity_model.hpp"
#include "kadoka/last_maiden/selection.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka::shogi;
using namespace kadoka::shogi::last_maiden;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [position_key_of: テストで局面キーを作る（SFEN の先頭3欄）],
//   引数: [position: 局面],
//   戻り値: [key: 局面キー],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string position_key_of(const Position& position) {
    const std::string sfen = position.to_sfen();
    std::size_t spaces = 0;
    for (std::size_t i = 0; i < sfen.size(); ++i) {
        if (sfen[i] == ' ' && ++spaces == 3) {
            return sfen.substr(0, i);
        }
    }
    return sfen;
}

// {
//   責務: [candidate_by_key: 解析結果から着手キーの候補を探す],
//   引数: [roots: 解析結果] [key: 着手キー],
//   戻り値: [candidate: 候補への参照],
//   副作用: [なし],
//   エラー: [見つからなければ runtime_error]
// }
const Candidate& candidate_by_key(const std::vector<RootAnalysis>& roots, const std::string& key) {
    for (const RootAnalysis& root : roots) {
        if (root.candidate.move_key == key) {
            return root.candidate;
        }
    }
    throw std::runtime_error("move key not found");
}

// {
//   責務: [make_candidate: テスト用の候補を作る],
//   引数: [key: 着手キー] [score: 評価値] [rarity: 希少度] [probability: 確率] [downstream: 未踏の割合],
//   戻り値: [candidate: 候補],
//   副作用: [なし],
//   エラー: [なし]
// }
Candidate make_candidate(const std::string& key, int score, double rarity, double probability, double downstream) {
    Candidate candidate;
    candidate.move_key = key;
    candidate.score_cp = score;
    candidate.rarity = rarity;
    candidate.probability = probability;
    candidate.downstream_novelty = downstream;
    return candidate;
}

// {
//   責務: [test_rarity_unobserved: 標本が無い時は一様の事前になり、確率が 1/合法手数 になることを確かめる],
//   処理: [空の表で推定し、basis・確率・希少度を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_rarity_unobserved() {
    const FrequencyTable table;
    const RarityConfig config;
    const RarityEstimate estimate = estimate_rarity(table, config, "p", "7g7f", "move:1", 30);
    expect(estimate.basis == Basis::Unobserved, "empty table must be unobserved");
    expect(std::abs(estimate.probability - 1.0 / 30.0) < 1e-12, "uniform prior must be 1/legal");
    expect(std::abs(estimate.rarity - (-std::log(1.0 / 30.0 + config.epsilon))) < 1e-9, "rarity must use -log");
    expect(discovery_eligible(1, config) && !discovery_eligible(0, config), "discovery credit bounds");
}

// {
//   責務: [test_rarity_exact_and_decay: 局面の標本から希少度を出し、件数が増えると希少度が下がること（decay）を確かめる],
//   処理: [割当件数を入れて Exact の確率を求め、同じ手の件数を増やして希少度が下がることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_rarity_exact_and_decay() {
    FrequencyTable table;
    const RarityConfig config;
    for (int i = 0; i < 9; ++i) {
        table.observe_assigned("P", "a", "move:1");
    }
    table.observe_assigned("P", "b", "move:1");
    const RarityEstimate common = estimate_rarity(table, config, "P", "a", "move:1", 4);
    const RarityEstimate rare = estimate_rarity(table, config, "P", "b", "move:1", 4);
    expect(common.basis == Basis::Exact && rare.basis == Basis::Exact, "position with samples must be exact");
    expect(rare.rarity > common.rarity, "less frequent move must be rarer");
    expect(std::abs(rare.probability - (1.0 + 1.0) / (10.0 + 4.0)) < 1e-12, "Dirichlet smoothing");

    for (int i = 0; i < 50; ++i) {
        table.observe_assigned("P", "b", "move:1");
    }
    const RarityEstimate later = estimate_rarity(table, config, "P", "b", "move:1", 4);
    expect(later.rarity < rare.rarity, "adoption of a move must decay its rarity");
}

// {
//   責務: [test_self_generated: 自己生成が頻度に入り、希少度を下げ、発見 credit は初期数回だけになることを確かめる],
//   処理: [自己生成を積み、希少度と credit を確かめる] [割当と自己生成の状態を分けて見る],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_self_generated() {
    FrequencyTable table;
    const RarityConfig config;
    table.observe_assigned("P", "a", "move:1", 9);
    table.observe_assigned("P", "b", "move:1", 1);
    const double before = estimate_rarity(table, config, "P", "b", "move:1", 3).rarity;
    for (int i = 0; i < 5; ++i) {
        table.observe_self("P", "b", "move:1");
    }
    const RarityEstimate after = estimate_rarity(table, config, "P", "b", "move:1", 3);
    expect(table.self_count("P", "b") == 5, "self count must be recorded");
    expect(table.move_count("P", "b") == 1, "assigned count must stay separate");
    expect(after.rarity < before, "repeated self-play must reduce rarity");
    expect(!discovery_eligible(table.self_count("P", "b"), config), "credit only for the first few discoveries");
}

// {
//   責務: [test_coverage_states: 被覆状態の分類（VIRGIN・DEEP_VIRGIN・DISCOVERED・COLONIZED など）を確かめる],
//   処理: [代表的な推定を作って状態を分類する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_coverage_states() {
    FrequencyTable table;
    const RarityConfig config;
    table.observe_assigned("P", "a", "move:1", 20); // 仮の値 #350（UnplayedCandidate の標本数）
    const RarityEstimate unseen = estimate_rarity(table, config, "P", "z", "move:1", 5);
    expect(classify_coverage(unseen, false, config) == CoverageState::Virgin, "unseen edge in known position");
    expect(classify_coverage(unseen, true, config) == CoverageState::DeepVirgin, "unseen child makes deep virgin");

    const RarityEstimate common = estimate_rarity(table, config, "P", "a", "move:1", 5);
    expect(classify_coverage(common, false, config) == CoverageState::Common, "frequent move is common");

    table.observe_self("P", "y", "move:1");
    const RarityEstimate discovered = estimate_rarity(table, config, "P", "y", "move:1", 5);
    expect(classify_coverage(discovered, false, config) == CoverageState::Discovered, "self only is discovered");

    for (int i = 0; i < 5; ++i) {
        table.observe_assigned("P", "y", "move:1");
    }
    const RarityEstimate colonized = estimate_rarity(table, config, "P", "y", "move:1", 5);
    expect(classify_coverage(colonized, false, config) == CoverageState::Colonized, "adopted by others");
    expect(std::string(coverage_state_name(CoverageState::DeepVirgin)) == "deep_virgin", "state name");
}

// {
//   責務: [test_quality_floor: 品質の床（致命的損失・壊滅的評価・最善からの下落）を確かめる],
//   処理: [床の境界を持つ候補を作って通過を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_quality_floor() {
    const PresetParams params = preset_params(Preset::Rare);
    expect(passes_quality_floor(make_candidate("a", 100, 1, 0.5, 0), 100, params), "best must pass");
    expect(!passes_quality_floor(make_candidate("b", -200, 1, 0.5, 0), 100, params), "dropout must fail");
    Candidate mated = make_candidate("c", 100, 1, 0.5, 0);
    mated.mate_loss = true;
    expect(!passes_quality_floor(mated, 100, params), "mate loss must fail");
    expect(!passes_quality_floor(make_candidate("d", -900, 1, 0.5, 0), -900, params), "catastrophic must fail");
    Candidate unevaluated = make_candidate("e", 100, 1, 0.5, 0);
    unevaluated.evaluated = false;
    expect(!passes_quality_floor(unevaluated, 100, params), "unevaluated must fail");
}

// {
//   責務: [test_select_rare_strong: 強い手の許容幅の中で最も珍しい手を選び、床と許容幅で除外することを確かめる],
//   処理: [A 最善・B 許容幅内で希少・C 床の外で最も希少・D 許容幅の外で希少 を置いて選択を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_select_rare_strong() {
    const std::vector<Candidate> candidates = {
        make_candidate("A", 100, 1.0, 0.5, 0.0),
        make_candidate("B", 90, 5.0, 0.01, 0.0),
        make_candidate("C", -200, 20.0, 0.0001, 0.0),
        make_candidate("D", 40, 9.0, 0.005, 0.0),
    };
    const auto rare = select_rare_strong(candidates, Preset::Rare, 1);
    expect(rare && candidates[*rare].move_key == "D", "rarest move inside the win band must be chosen");
    const auto safe = select_rare_strong(candidates, Preset::SafeRare, 1);
    expect(safe && candidates[*safe].move_key == "B", "safe preset must drop move D by floor");

    const std::vector<Candidate> none = {make_candidate("X", -900, 1.0, 0.5, 0.0)};
    expect(!select_rare_strong(none, Preset::Rare, 1).has_value(), "catastrophic-only candidates must yield empty");
}

// {
//   責務: [test_classification: 分類（DEAD_END・GOLDEN_NOVELTY・PLAYABLE_RARE・NEUTRAL_RARE・COMMON）を確かめる],
//   処理: [希少・床・許容幅・未踏の割合の組み合わせを作って分類を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_classification() {
    const PresetParams params = preset_params(Preset::Rare);
    const RarityConfig config;
    expect(classify_candidate(make_candidate("a", 100, 1.0, 0.5, 0.9), 100, true, params, config) ==
               Classification::Common,
           "frequent move is common");
    expect(classify_candidate(make_candidate("b", -300, 9.0, 0.001, 0.9), 100, true, params, config) ==
               Classification::DeadEnd,
           "rare floor failure is dead end");
    expect(classify_candidate(make_candidate("c", 90, 9.0, 0.001, 0.9), 100, true, params, config) ==
               Classification::GoldenNovelty,
           "rare, in set, unexplored branch is golden");
    expect(classify_candidate(make_candidate("d", 90, 9.0, 0.001, 0.1), 100, true, params, config) ==
               Classification::PlayableRare,
           "rare, in set, known branch is playable");
    expect(classify_candidate(make_candidate("e", 90, 9.0, 0.001, 0.9), 100, false, params, config) ==
               Classification::NeutralRare,
           "rare outside the win band is neutral");
    expect(std::string(classification_name(Classification::GoldenNovelty)) == "golden_novelty", "name");
}

// {
//   責務: [test_pure_references: 比較用の純粋な規則の選び方（床・許容幅・金の新規性）を確かめる],
//   処理: [同じ候補集合に各規則を適用し、選ばれる手と無い時の空を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_pure_references() {
    const std::vector<Candidate> candidates = {
        make_candidate("A", 100, 1.0, 0.5, 0.0),
        make_candidate("B", 90, 5.0, 0.01, 0.2),
        make_candidate("C", -200, 20.0, 0.0001, 0.9),
    };
    const auto inverse = select_pure_reference(PureReference::InverseFrequencyPolicy, candidates, Preset::Rare, 1);
    expect(inverse && candidates[*inverse].move_key == "C", "inverse frequency ignores the floor");
    const auto rare = select_pure_reference(PureReference::RareMoveSelector, candidates, Preset::Rare, 1);
    expect(rare && candidates[*rare].move_key == "B", "rare selector respects the floor");
    const auto downstream = select_pure_reference(PureReference::DownstreamNovelty, candidates, Preset::Rare, 1);
    expect(downstream && candidates[*downstream].move_key == "B", "downstream respects the floor");
    const auto golden = select_pure_reference(PureReference::GoldenNoveltyFilter, candidates, Preset::Rare, 1);
    expect(!golden.has_value(), "no golden candidate must yield empty");
    expect(std::string(pure_reference_name(PureReference::CoverageDirected)) == "pure_coverage_directed_exploration_v1",
           "reference name");
}

// {
//   責務: [test_engine_legal_and_budget: 合法手を返すことと、予算・中断・履歴の扱いを確かめる],
//   処理: [空の表で startpos を探索し、合法手・予算切れ・中断・履歴の不一致を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_engine_legal_and_budget() {
    LastMaidenOptions options;
    LastMaidenEngine engine(options, std::make_shared<FrequencyTable>());
    expect(engine.name() == "last_maiden", "registry name");
    expect(engine.history_aware(), "history aware");
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);

    const SearchResult full = engine.search(start, SearchLimits{});
    expect(std::find_if(legal.begin(), legal.end(),
                        [&](const Move& m) { return move_to_usi(m) == move_to_usi(full.best_move); }) != legal.end(),
           "result must be legal");
    expect(full.info.find("stop=complete") != std::string::npos, "complete search");
    const SearchResult again = engine.search(start, SearchLimits{});
    expect(move_to_usi(again.best_move) == move_to_usi(full.best_move), "deterministic result");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult budget = engine.search(start, tiny);
    expect(std::find_if(legal.begin(), legal.end(),
                        [&](const Move& m) { return move_to_usi(m) == move_to_usi(budget.best_move); }) != legal.end(),
           "budget exhaustion must still return legal move");
    expect(budget.info.find("budget_exhausted") != std::string::npos, "budget stop reason");

    engine.request_cancel();
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    expect(cancelled.info.find("budget_exhausted") != std::string::npos, "cancel must stop analysis");
    expect(std::find_if(legal.begin(), legal.end(),
                        [&](const Move& m) { return move_to_usi(m) == move_to_usi(cancelled.best_move); }) !=
               legal.end(),
           "cancel must return legal move");
    engine.clear_cancel();

    bool rejected = false;
    try {
        (void)engine.search(SearchRequest{start, SearchLimits{}, {}});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "empty history must be rejected");

    const Position history_positions[] = {start};
    const SearchResult with_history = engine.search(
        SearchRequest{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history_positions, 1)}});
    expect(with_history.info.find("last_maiden") == 0, "history search returns the same adapter");
}

// {
//   責務: [test_engine_selects_within_floor: 選ばれた手は床を通り、分類が DEAD_END でないことを確かめる],
//   処理: [解析で求めた候補の希少度を表で偏らせ、選択が床の外へ出ないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_engine_selects_within_floor() {
    const Position start = Position::startpos();
    auto table = std::make_shared<FrequencyTable>();
    const std::string key = position_key_of(start);
    const std::vector<Move> legal = generate_legal_moves(start);
    // 最初の合法手を大量に観測させ、他の手を希少にする
    for (std::size_t i = 1; i < legal.size(); ++i) {
        table->observe_assigned(key, move_to_usi(legal[i]), "move:1", 1);
    }
    table->observe_assigned(key, move_to_usi(legal.front()), "move:1", 30);

    LastMaidenOptions options;
    options.preset = Preset::Rare;
    LastMaidenEngine engine(options, table);
    const std::vector<RootAnalysis> roots = engine.analyze(start, SearchLimits{}, {}).roots;
    expect(roots.size() == legal.size(), "every legal move must be analyzed");
    const SearchResult result = engine.search(start, SearchLimits{});
    const Candidate& chosen = candidate_by_key(roots, move_to_usi(result.best_move));
    const auto best = best_score([&] {
        std::vector<Candidate> facts;
        for (const RootAnalysis& root : roots) {
            facts.push_back(root.candidate);
        }
        return facts;
    }());
    expect(best.has_value(), "best score must exist");
    expect(passes_quality_floor(chosen, *best, preset_params(Preset::Rare)), "chosen move must pass the floor");
}

// {
//   責務: [test_engine_novelty_fields: 着手後の未踏度・NoveltyHorizon・相手応手の希少度・Virgin 辺の被覆を解析で確かめる],
//   処理: [既知の局面で1手だけ観測し、その子を未観測にした時の値を確かめる] [未観測の辺が VIRGIN になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_engine_novelty_fields() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    const Move known = legal.front();
    auto table = std::make_shared<FrequencyTable>();
    table->observe_assigned(position_key_of(start), move_to_usi(known), "move:1", 5);
    table->observe_assigned(position_key_of(start), move_to_usi(legal.back()), "move:1", 1);
    table->observe_assigned(position_key_of(start), move_to_usi(legal[2]), "move:1",
                            14); // 仮の値 #350（標本数 20 を満たす）

    LastMaidenEngine engine(LastMaidenOptions{}, table);
    const std::vector<RootAnalysis> roots = engine.analyze(start, SearchLimits{}, {}).roots;
    const Candidate& on_known = candidate_by_key(roots, move_to_usi(known));
    expect(on_known.coverage == CoverageState::Uncommon, "observed edge with p of about 0.17 is uncommon");
    expect(on_known.novelty_horizon == 0.0 && on_known.downstream_novelty == 1.0,
           "unobserved child must give full downstream novelty");
    expect(on_known.opponent_response_rarity > 0.0, "unknown reply must have a positive expected rarity");

    const Candidate& on_unseen = candidate_by_key(roots, move_to_usi(legal[1]));
    expect(on_unseen.coverage == CoverageState::DeepVirgin,
           "unseen edge whose child is also unobserved must be deep virgin");
    expect(on_unseen.rarity > on_known.rarity, "virgin edge must be rarer than the frequent move");
}

// {
//   責務: [test_engine_terminal: 終局の局面では指さずに終えることを確かめる],
//   処理: [白玉が詰んでいる局面で探索し、指し手が無く info が終局を示すことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_engine_terminal() {
    const Position mated = Position::from_sfen("k8/RG7/9/9/9/9/9/9/4K4 w - 1");
    const TerminalPositionResult terminal = adjudicate_terminal_position(mated);
    expect(terminal.status != TerminalPositionStatus::Ongoing, "fixture must be terminal");
    LastMaidenEngine engine(LastMaidenOptions{}, std::make_shared<FrequencyTable>());
    const SearchResult out = engine.search(mated, SearchLimits{});
    expect(out.info == "last_maiden terminal", "terminal position must not select a move");
}

// {
//   責務: [test_options_and_registry: 設定の検証・個体 ID の再現・表の指紋・重複登録の拒否を確かめる],
//   処理: [不正な設定を拒否し、同じ設定で同じ ID、表や preset が変わると ID が変わることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_options_and_registry() {
    LastMaidenOptions bad;
    bad.reanalysis_depth = 0;
    bool rejected = false;
    try {
        validate_options(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "depth 0 must be rejected");

    FrequencyTable table;
    table.observe_assigned("P", "a", "move:1");
    FrequencyTable other = table;
    other.observe_assigned("P", "b", "move:1");
    expect(table.fingerprint() != other.fingerprint(), "fingerprint must follow the table");
    expect(table.fingerprint() == FrequencyTable(table).fingerprint(), "fingerprint must be stable");

    const LastMaidenOptions options;
    const auto first = make_last_maiden_participant(options, table);
    const auto again = make_last_maiden_participant(options, table);
    expect(first.id.value == again.id.value, "same config must give the same id");
    const auto changed = make_last_maiden_participant(options, other);
    expect(first.id.value != changed.id.value, "table change must change the id");
    LastMaidenOptions safe = options;
    safe.preset = Preset::SafeRare;
    expect(first.id.value != make_last_maiden_participant(safe, table).id.value, "preset change");

    kadoka::best::ParticipantRegistry registry;
    register_last_maiden_participant(registry, options, table);
    bool duplicate = false;
    try {
        register_last_maiden_participant(registry, options, table);
    } catch (const std::invalid_argument&) {
        duplicate = true;
    }
    expect(duplicate, "duplicate registration must be rejected");
}

/*
{
  "責務": { "test_novelty_and_coverage_summary": "NoveltyAmplification の和と負の項の切り上げ、被覆状態の件数集約を確かめる（#350）" },
  "処理": [
    "3 項の和が増幅の値になることを確かめる",
    "負の項が 0 に切り上げられることを確かめる",
    "被覆状態の件数が状態ごとに数えられ、空の候補が全て 0 になることを確かめる"
  ],
  "引数": { "なし": "なし" },
  "戻り値": { "なし": "なし" },
  "副作用": ["なし"],
  "エラー": ["検証失敗で runtime_error"]
}
*/
void test_novelty_and_coverage_summary() {
    Candidate candidate;
    candidate.rarity = 2.0;
    candidate.opponent_response_rarity = 1.5;
    candidate.downstream_novelty = 0.5;
    expect(std::abs(novelty_amplification(candidate) - 4.0) < 1e-9, "amplification must be the sum of three terms");
    candidate.downstream_novelty = -1.0;
    expect(std::abs(novelty_amplification(candidate) - 3.5) < 1e-9, "negative term must be clamped to zero");

    std::vector<Candidate> candidates(3);
    candidates[0].coverage = CoverageState::Virgin;
    candidates[1].coverage = CoverageState::Virgin;
    candidates[2].coverage = CoverageState::Colonized;
    const CoverageSummary summary = summarize_coverage(candidates);
    expect(summary.counts[static_cast<std::size_t>(CoverageState::Virgin)] == 2, "two virgin edges");
    expect(summary.counts[static_cast<std::size_t>(CoverageState::Colonized)] == 1, "one colonized edge");
    expect(summary.counts[static_cast<std::size_t>(CoverageState::Common)] == 0, "other states are zero");
    expect(summarize_coverage({}).counts[0] == 0, "empty candidates must give zeros");
}

// {
//   責務: [test_global_frequency: 表全体での着手の出現割合が局面を問わず合算され、空の表で 0 になることを確かめる],
//   処理: [複数局面に同じ着手を積み、件数・合計・割合を確かめる] [未観測の着手と空の表を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_global_frequency() {
    FrequencyTable table;
    table.observe_assigned("P1", "a", "move:1", 3);
    table.observe_self("P2", "a", "move:1");
    table.observe_assigned("P2", "b", "move:1", 4);
    expect(table.grand_total() == 8, "grand total must add assigned and self counts");
    expect(table.move_count_anywhere("a") == 4, "move count must sum over positions and self counts");

    const GlobalFrequency a = global_move_frequency(table, "a");
    expect(a.count == 4 && a.total == 8, "global frequency must carry count and total");
    expect(std::abs(a.share - 0.5) < 1e-12, "global share must be count over total");
    const GlobalFrequency unseen = global_move_frequency(table, "z");
    expect(unseen.count == 0 && unseen.share == 0.0, "unseen move must have zero global frequency");

    const GlobalFrequency empty = global_move_frequency(FrequencyTable{}, "a");
    expect(empty.total == 0 && empty.share == 0.0, "empty table must give zero share");
}

// {
//   責務: [test_table_coverage: 頻度表全体の局面と辺の密度の件数が正しく数えられ、空の表で 0 になることを確かめる],
//   処理: [局面 P1 は標本が足り辺が 2 本、P2 は標本不足の辺が 1 本の表を作る] [件数を検証する] [空の表を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_table_coverage() {
    FrequencyTable table;
    table.observe_assigned("P1", "a", "move:1", 3);
    table.observe_self("P1", "b", "move:1");
    table.observe_assigned("P2", "c", "move:1");
    const RarityConfig config;

    const TableCoverage coverage = summarize_table_coverage(table, config);
    expect(coverage.positions == 2, "table coverage must count observed positions");
    expect(coverage.sparse_positions == 1, "position under min_samples must be sparse");
    expect(coverage.edges == 3, "table coverage must count observed edges");
    expect(coverage.singleton_edges == 2, "edges with total count one must be singletons");
    expect(coverage.self_only_edges == 1, "self-only edges must be counted");

    const TableCoverage empty = summarize_table_coverage(FrequencyTable{}, config);
    expect(empty.positions == 0 && empty.edges == 0 && empty.sparse_positions == 0, "empty table must give zeros");
}

// {
//   責務: [test_unplayed_candidate: exact 文脈の標本が標本数の下限以上の時だけ件数 0 の合法手を UnplayedCandidate と判定することを確かめる（#350）],
//   処理: [標本 19 では判定しない] [標本 20 で判定する] [指された手・自己生成の手・標本の無い局面は判定しない],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_unplayed_candidate() {
    FrequencyTable table;
    const RarityConfig config;
    table.observe_assigned("P", "a", "move:1", 19);
    expect(!is_unplayed_candidate(table, config, "P", "z"), "19 samples is below the floor (#350)");
    const RarityEstimate below = estimate_rarity(table, config, "P", "z", "move:1", 5);
    expect(classify_coverage(below, false, config) != CoverageState::Virgin, "below the floor must not be virgin");

    table.observe_assigned("P", "a", "move:1");
    expect(is_unplayed_candidate(table, config, "P", "z"), "20 samples with zero count is unplayed (#350)");
    expect(!is_unplayed_candidate(table, config, "P", "a"), "played move is not unplayed");
    expect(!is_unplayed_candidate(table, config, "Q", "z"), "empty position is not exact");

    table.observe_self("P", "y", "move:1");
    expect(!is_unplayed_candidate(table, config, "P", "y"), "self-generated move is played");
}

// {
//   責務: [test_full_coverage: 表の全局面で合法手と未観測の合法手、UnplayedCandidate、不整合の着手を数えることを確かめる（#350）],
//   処理: [固定の合法手一覧を返す関数で集計する] [空の表で 0 になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_full_coverage() {
    FrequencyTable table;
    const RarityConfig config;
    table.observe_assigned("P", "a", "move:1", 19);
    table.observe_assigned("P", "q", "move:1");
    table.observe_assigned("Q", "x", "move:1");
    const LegalMoveLister lister = [](std::string_view key) -> std::vector<std::string> {
        if (key == "P") {
            return {"a", "b", "c", "d"};
        }
        if (key == "Q") {
            return {"x", "y"};
        }
        return {};
    };

    const FullCoverage coverage = summarize_full_coverage(table, config, lister);
    expect(coverage.observed.positions == 2, "full coverage must count observed positions");
    expect(coverage.legal_moves == 6, "legal moves must be summed over observed positions");
    expect(coverage.unobserved_legal_moves == 4, "unobserved legal moves are b, c, d and y");
    expect(coverage.unplayed_candidates == 3, "only exact position P (20 samples) gives unplayed candidates");
    expect(coverage.mismatched_moves == 1, "a move that is not legal must be counted as mismatch");

    const FullCoverage empty = summarize_full_coverage(FrequencyTable{}, config, lister);
    expect(empty.legal_moves == 0 && empty.unobserved_legal_moves == 0 && empty.unplayed_candidates == 0,
           "empty table must give zeros");
    expect(empty.mismatched_moves == 0, "empty table must have no mismatch");
}

// {
//   責務: [test_legal_move_keys: Core の合法手列挙で全局面の未観測の合法手を数えることを確かめる（#350）],
//   処理: [平手の合法手数を Core と比べる] [1手だけ 20 件観測し、残りが未観測の合法手として数えられることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_legal_move_keys() {
    const Position start = Position::startpos();
    const std::vector<std::string> keys = legal_move_keys(position_key_of(start));
    expect(keys.size() == generate_legal_moves(start).size(), "legal move keys must match the core count");

    FrequencyTable table;
    table.observe_assigned(position_key_of(start), keys.front(), "move:1", 20);
    const FullCoverage coverage = summarize_full_coverage(table, RarityConfig{});
    expect(coverage.legal_moves == keys.size(), "legal moves of the observed start position");
    expect(coverage.unobserved_legal_moves == keys.size() - 1, "all other legal moves are unobserved");
    expect(coverage.unplayed_candidates == keys.size() - 1, "20 samples make the unobserved moves unplayed");
    expect(coverage.mismatched_moves == 0, "core legal moves must contain the observed move");
}

// {
//   責務: [test_novelty_tie: 希少度が同点の時、相手の新規性を含む amplification が大きい手を選ぶことを確かめる（#350）],
//   処理: [希少度と勝率が同じ2手を両方の並びで選ぶ] [希少度が大きい手は新規性に関係なく選ばれることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証失敗で runtime_error]
// }
void test_novelty_tie() {
    Candidate low = make_candidate("a", 0, 2.0, 0.1, 0.0);
    low.opponent_response_rarity = 0.1;
    Candidate high = make_candidate("b", 0, 2.0, 0.1, 0.0);
    high.opponent_response_rarity = 1.0;
    const std::vector<Candidate> forward{low, high};
    const std::vector<Candidate> backward{high, low};
    expect(select_rare_strong(forward, Preset::Rare, 1) == std::optional<std::size_t>(1),
           "tie must prefer larger novelty amplification");
    expect(select_rare_strong(backward, Preset::Rare, 1) == std::optional<std::size_t>(0),
           "tie must not depend on candidate order");

    Candidate rarer = make_candidate("c", 0, 2.5, 0.1, 0.0);
    rarer.opponent_response_rarity = 0.0;
    const std::vector<Candidate> with_rarer{low, high, rarer};
    expect(select_rare_strong(with_rarer, Preset::Rare, 1) == std::optional<std::size_t>(2),
           "rarity must stay the primary key");
}

} // namespace

int main() {
    try {
        test_rarity_unobserved();
        test_rarity_exact_and_decay();
        test_self_generated();
        test_coverage_states();
        test_quality_floor();
        test_select_rare_strong();
        test_classification();
        test_pure_references();
        test_engine_legal_and_budget();
        test_engine_selects_within_floor();
        test_engine_novelty_fields();
        test_engine_terminal();
        test_options_and_registry();
        test_novelty_and_coverage_summary();
        test_global_frequency();
        test_table_coverage();
        test_unplayed_candidate();
        test_full_coverage();
        test_legal_move_keys();
        test_novelty_tie();
    } catch (const std::exception& error) {
        std::cerr << "last_maiden_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "last_maiden_test passed\n";
    return 0;
}
