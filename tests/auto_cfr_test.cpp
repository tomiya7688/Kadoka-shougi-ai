#include "kadoka/auto_cfr/auto_cfr.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::auto_cfr::active_rule;
using kadoka::auto_cfr::Adoption;
using kadoka::auto_cfr::CandidateWeighting;
using kadoka::auto_cfr::Field;
using kadoka::auto_cfr::from_manifest_json;
using kadoka::auto_cfr::GameEvaluator;
using kadoka::auto_cfr::option_count;
using kadoka::auto_cfr::option_index;
using kadoka::auto_cfr::option_name;
using kadoka::auto_cfr::propose_candidate;
using kadoka::auto_cfr::RegretUpdateRule;
using kadoka::auto_cfr::RuleManifest;
using kadoka::auto_cfr::RuleSet;
using kadoka::auto_cfr::run_meta_search;
using kadoka::auto_cfr::SearchConfig;
using kadoka::auto_cfr::to_manifest_json;
using kadoka::auto_cfr::validate_rule_set;
using kadoka::auto_cfr::with_option;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件、message: 失敗理由",
  "戻り値": "",
  "エラー": "期待条件が偽ならruntime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "require_throws: 指定した例外型が送出されることを確かめる",
  "処理": "1: 関数を実行する、2: 型Eの例外が出なければ失敗にする",
  "引数": "action: 実行する処理、message: 失敗理由",
  "戻り値": "",
  "エラー": "例外が出ない、または別の型ならruntime_error"
} */
template <typename E> void require_throws(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const E&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "games: 接頭辞つきのゲーム識別子の一覧を作る",
  "処理": "1: prefix-000 から順に count 件作る",
  "引数": "prefix: 接頭辞、count: 件数",
  "戻り値": "ids: 識別子の一覧"
} */
std::vector<std::string> games(const std::string& prefix, const std::size_t count) {
    std::vector<std::string> ids;
    for (std::size_t index = 0; index < count; ++index) {
        ids.push_back(prefix + "-" + std::to_string(index));
    }
    return ids;
}

/* {
  "責務": "preferred_score: 好みのルールに近いほど高い勝率を返す評価器を作る（接頭辞の対局だけで評価する）",
  "処理": "1: 基準0.5から、cfr_plus・visit_count・倍率2.0で加点する、2: 0以上1以下に収める",
  "引数": "prefix_filter: この接頭辞の対局を持つ時だけ加点する空でない接頭辞（空なら常に加点）",
  "戻り値": "evaluator: ゲーム評価器"
} */
GameEvaluator preferred_evaluator(const std::string& prefix_filter) {
    return [prefix_filter](const RuleSet& rule, std::span<const std::string> game_ids) {
        double score = 0.5;
        if (!prefix_filter.empty()) {
            bool matched = true;
            for (const std::string& id : game_ids) {
                matched = matched && id.rfind(prefix_filter, 0) == 0;
            }
            if (!matched) {
                return 0.5;
            }
        }
        if (rule.regret_update_rule == RegretUpdateRule::cfr_plus) {
            score += 0.1;
        }
        if (rule.candidate_weighting == CandidateWeighting::visit_count) {
            score += 0.1;
        }
        if (rule.dataset_sampling_weight == 2.0) {
            score += 0.05;
        }
        return std::min(1.0, std::max(0.0, score));
    };
}

/* {
  "責務": "test_option_space: 探索空間の候補数・名前・既定値を検査する",
  "処理": "1: 各項目の候補数を確かめる、2: 既定ルールの候補番号が0と1.0の位置になることを確かめる、3: 重みの名前を確かめる"
} */
void test_option_space() {
    require(option_count(Field::regret_update_rule) == 3, "後悔の更新則は3候補");
    require(option_count(Field::time_allocation) == 2, "時間配分は2候補");
    require(option_count(Field::dataset_sampling_weight) == 5, "サンプリング重みは5候補");
    const RuleSet defaults{};
    validate_rule_set(defaults);
    require(option_index(defaults, Field::dataset_sampling_weight) == 2, "既定の重み1.0は格子の中央");
    require(option_name(Field::dataset_sampling_weight, 0) == "0.25", "重みの名前は最短表記");
    require(option_name(Field::dataset_sampling_weight, 2) == "1", "1.0 の名前は 1");
}

/* {
  "責務": "test_with_option_changes_one_field: 候補の置き換えが対象の項目だけを変えることを確かめる",
  "処理": "1: 後悔の更新則を cfr_plus にする、2: 他の項目が既定のままであることを確かめる"
} */
void test_with_option_changes_one_field() {
    const RuleSet next = with_option(RuleSet{}, Field::regret_update_rule, 1);
    require(next.regret_update_rule == RegretUpdateRule::cfr_plus, "後悔の更新則が変わる");
    require(next.candidate_weighting == CandidateWeighting::uniform, "他の項目は変わらない");
    require(next.dataset_sampling_weight == 1.0, "重みは変わらない");
    require_throws<std::invalid_argument>([] { (void)with_option(RuleSet{}, Field::time_allocation, 2); },
                                          "範囲外の候補番号は拒否する");
}

/* {
  "責務": "test_validation_rejects_out_of_grid: 探索空間の外の値を拒否することを確かめる",
  "処理": "1: 格子の外の重みを拒否する、2: NaN を拒否する"
} */
void test_validation_rejects_out_of_grid() {
    RuleSet rule{};
    rule.dataset_sampling_weight = 3.0;
    require_throws<std::invalid_argument>([&] { validate_rule_set(rule); }, "格子の外の重みは拒否する");
    rule.dataset_sampling_weight = std::numeric_limits<double>::quiet_NaN();
    require_throws<std::invalid_argument>([&] { validate_rule_set(rule); }, "NaN の重みは拒否する");
}

/* {
  "責務": "test_propose_changes_exactly_one_field: 候補は現在のルールから1項目だけ異なり、同じ seed で同じ列になることを確かめる",
  "処理": "1: 200回の候補がいずれも1項目だけ異なることを確かめる、2: 同じ seed の2列が一致することを確かめる"
} */
void test_propose_changes_exactly_one_field() {
    const RuleSet base{};
    const std::array<std::size_t, kadoka::auto_cfr::kFieldCount> counts{3, 0, 1, 0, 2};
    std::mt19937_64 first(7);
    std::mt19937_64 second(7);
    for (int trial = 0; trial < 200; ++trial) {
        const RuleSet a = propose_candidate(base, counts, first);
        const RuleSet b = propose_candidate(base, counts, second);
        require(a == b, "同じ seed の候補列は一致する");
        int changed = 0;
        for (std::size_t index = 0; index < kadoka::auto_cfr::kFieldCount; ++index) {
            const Field field = static_cast<Field>(index);
            if (option_index(a, field) != option_index(base, field)) {
                ++changed;
            }
        }
        require(changed == 1, "候補は現在のルールから1項目だけ変える");
    }
}

/* {
  "責務": "test_search_accepts_heldout_gain: 訓練と held-out の両方で良いルールは採用されることを確かめる",
  "処理": "1: 探索を実行する、2: 採用と held-out の改善を確かめる、3: 採用された項目が記録されることを確かめる"
} */
void test_search_accepts_heldout_gain() {
    const SearchConfig config{};
    const auto training = games("train", 6);
    const auto held_out = games("heldout", 4);
    const GameEvaluator evaluate = preferred_evaluator("");
    const RuleManifest manifest = run_meta_search(config, training, held_out, evaluate);

    require(manifest.accepted, "held-out でも改善するので採用される");
    require(manifest.candidate_held_out_score > manifest.baseline_held_out_score, "held-out で基準を上回る");
    require(manifest.training_score > 0.5, "訓練で基準を上回る");
    require(!manifest.adoptions.empty(), "採用の経験が記録される");
    require(active_rule(manifest) == manifest.candidate, "採用時は候補を使う");
    require(manifest.evaluations >= 1 && manifest.evaluations <= 1 + config.rounds * config.candidates_per_round,
            "評価回数は予算の内側");
}

/* {
  "責務": "test_heldout_gate_rejects_overfit: 訓練だけで良く見えて held-out で改善しないルールは採用されないことを確かめる",
  "処理": "1: 訓練ゲームだけで加点する評価器で探索する、2: 不採用と既定ルールの使用を確かめる"
} */
void test_heldout_gate_rejects_overfit() {
    const auto training = games("train", 6);
    const auto held_out = games("heldout", 4);
    const GameEvaluator evaluate = preferred_evaluator("train");
    const RuleManifest manifest = run_meta_search(SearchConfig{}, training, held_out, evaluate);

    require(!manifest.adoptions.empty(), "訓練では改善が見える");
    require(!manifest.accepted, "held-out で改善しないので不採用");
    require(active_rule(manifest) == RuleSet{}, "不採用なら既定のルールを使う");
}

/* {
  "責務": "test_search_guards: 不正な入力と評価値の範囲外を拒否することを確かめる",
  "処理": "1: held-out が空を拒否する、2: 訓練と held-out の重なりを拒否する、3: 範囲外の評価値を拒否する、4: 候補数0を拒否する"
} */
void test_search_guards() {
    const auto training = games("train", 3);
    const std::vector<std::string> empty;
    const GameEvaluator evaluate = preferred_evaluator("");
    require_throws<std::invalid_argument>([&] { (void)run_meta_search(SearchConfig{}, training, empty, evaluate); },
                                          "held-out が空は拒否する");

    const std::vector<std::string> overlapping{"train-1", "heldout-0"};
    require_throws<std::invalid_argument>(
        [&] { (void)run_meta_search(SearchConfig{}, training, overlapping, evaluate); }, "重なりは拒否する");

    const GameEvaluator too_high = [](const RuleSet&, std::span<const std::string>) { return 1.5; };
    require_throws<std::runtime_error>(
        [&] { (void)run_meta_search(SearchConfig{}, training, games("heldout", 2), too_high); },
        "1を超える評価値は拒否する");

    SearchConfig no_candidates{};
    no_candidates.candidates_per_round = 0;
    require_throws<std::invalid_argument>(
        [&] { (void)run_meta_search(no_candidates, training, games("heldout", 2), evaluate); }, "候補数0は拒否する");
}

/* {
  "責務": "test_manifest_round_trip: manifest を JSON にして読み戻すと同じ内容になることを確かめる",
  "処理": "1: 特殊文字を含む識別子で保存する、2: 読み戻して各項目を比べる、3: 採用の記録が残ることを確かめる"
} */
void test_manifest_round_trip() {
    const std::vector<std::string> training = games("train", 6);
    std::vector<std::string> held_out = games("heldout", 3);
    held_out.push_back("quote\"back\\slash\nnew\x01line");
    const RuleManifest original = run_meta_search(SearchConfig{}, training, held_out, preferred_evaluator(""));

    const std::string text = to_manifest_json(original);
    const RuleManifest restored = from_manifest_json(text);
    require(restored.schema_version == original.schema_version, "版が一致する");
    require(restored.config.seed == original.config.seed, "seed が一致する");
    require(restored.config.min_gain == original.config.min_gain, "min_gain が一致する");
    require(restored.training_game_count == original.training_game_count, "訓練数が一致する");
    require(restored.held_out_game_ids == original.held_out_game_ids, "held-out の識別子が一致する");
    require(restored.candidate == original.candidate, "候補のルールが一致する");
    require(restored.accepted == original.accepted, "採否が一致する");
    require(restored.training_score == original.training_score, "訓練の評価値が一致する");
    require(restored.candidate_held_out_score == original.candidate_held_out_score, "held-out の評価値が一致する");
    require(restored.baseline_held_out_score == original.baseline_held_out_score, "基準の評価値が一致する");
    require(restored.evaluations == original.evaluations, "評価回数が一致する");
    require(restored.adoptions.size() == original.adoptions.size(), "採用の件数が一致する");
    for (std::size_t index = 0; index < original.adoptions.size(); ++index) {
        const Adoption& a = original.adoptions[index];
        const Adoption& b = restored.adoptions[index];
        require(a.round == b.round && a.field == b.field && a.training_score == b.training_score,
                "採用の記録が一致する");
    }
    require(text.find("\"regret_update_rule\"") != std::string::npos, "項目は名前で書かれる");
}

/* {
  "責務": "test_manifest_rejects_bad_input: 版違いと未知の候補名を拒否することを確かめる",
  "処理": "1: 版を2にして拒否されることを確かめる、2: 未知の候補名で拒否されることを確かめる"
} */
void test_manifest_rejects_bad_input() {
    const RuleManifest manifest =
        run_meta_search(SearchConfig{}, games("train", 4), games("heldout", 2), preferred_evaluator(""));
    std::string text = to_manifest_json(manifest);

    std::string future = text;
    future.replace(future.find("\"schema_version\": 1"), 19, "\"schema_version\": 2");
    require_throws<std::runtime_error>([&] { (void)from_manifest_json(future); }, "未対応の版は拒否する");

    std::string unknown = text;
    const std::size_t at = unknown.find("\"candidate\": {");
    const std::size_t value = unknown.find("\"regret_update_rule\": \"", at) + 23;
    unknown.insert(value, "zz");
    require_throws<std::runtime_error>([&] { (void)from_manifest_json(unknown); }, "未知の候補名は拒否する");
}

} /* namespace */

int main() {
    struct Case {
        const char* name;
        void (*run)();
    };
    const Case cases[] = {
        {"option_space", test_option_space},
        {"with_option_changes_one_field", test_with_option_changes_one_field},
        {"validation_rejects_out_of_grid", test_validation_rejects_out_of_grid},
        {"propose_changes_exactly_one_field", test_propose_changes_exactly_one_field},
        {"search_accepts_heldout_gain", test_search_accepts_heldout_gain},
        {"heldout_gate_rejects_overfit", test_heldout_gate_rejects_overfit},
        {"search_guards", test_search_guards},
        {"manifest_round_trip", test_manifest_round_trip},
        {"manifest_rejects_bad_input", test_manifest_rejects_bad_input},
    };
    int failures = 0;
    for (const Case& test : cases) {
        try {
            test.run();
            std::cout << "ok " << test.name << "\n";
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAILED " << test.name << ": " << error.what() << "\n";
        }
    }
    return failures == 0 ? 0 : 1;
}
