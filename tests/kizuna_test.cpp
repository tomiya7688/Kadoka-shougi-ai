#include "kadoka/kizuna/dataset.hpp"
#include "kadoka/kizuna/kizuna.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::kizuna;

/*
{
  "責務": {
    "check": "条件が false ならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: false なら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": {
    "make_candidates": "手番と候補の数から、決定的な候補の特徴量の列を作る"
  },
  "処理": [
    "1: 候補ごとに、特徴量を手番と番号から決まる値（-1 から 1）にする",
    "2: 基準評価は全候補で同じ 0 とする"
  ],
  "引数": {
    "turn": "手番",
    "count": "候補の数",
    "base": "全候補の基準評価"
  },
  "戻り値": {
    "candidates": "候補の特徴量の列"
  }
}
*/
std::vector<CandidateFeatures> make_candidates(int turn, std::size_t count, double base) {
    std::vector<CandidateFeatures> out(count);
    for (std::size_t j = 0; j < count; ++j) {
        for (std::size_t f = 0; f < kFeatureCount; ++f) {
            const int v = static_cast<int>((static_cast<std::size_t>(turn) + j * 3 + f * 7) % 5);
            out[j].features[f] = (static_cast<double>(v) - 2.0) / 2.0;
        }
        out[j].base_score = base;
    }
    return out;
}

/*
{
  "責務": {
    "test_genome_score_is_linear": "採点が特性の重みと特徴量の積の和になることを検査する"
  },
  "処理": [
    "1: 物質の特性 1.0（重み 1）と物質の特徴量 2.0 の積は 2 になる",
    "2: 危険の特性 0.0（重み -1）と危険の特徴量 1.0 の積は、採点から引かれて 1 になる",
    "3: 雑音は Randomness 0.0 のとき効かない"
  ]
}
*/
void test_genome_score_is_linear() {
    Genome g{};
    g.traits.fill(0.5);
    g.traits[static_cast<std::size_t>(Trait::Material)] = 1.0;
    g.traits[static_cast<std::size_t>(Trait::Randomness)] = 0.0;
    g.traits[static_cast<std::size_t>(Trait::Risk)] = 0.0;
    CandidateFeatures c{};
    c.features[static_cast<std::size_t>(Feature::Material)] = 2.0;
    check(std::abs(genome_score(g, c, 0.9) - 2.0) < 1e-12, "物質の重みと特徴量の積が一致しません");
    c.features[static_cast<std::size_t>(Feature::Danger)] = 1.0;
    check(std::abs(genome_score(g, c, 0.9) - 1.0) < 1e-12, "危険の減点が一致しません");
}

/*
{
  "責務": {
    "test_mutation_is_bounded": "突然変異が1つか2つの特性だけを動かし、値を 0 から 1 に保つことを検査する"
  },
  "処理": [
    "1: 多数回の突然変異で、変わった特性の数が2以下",
    "2: すべての値が [0, 1] の範囲"
  ]
}
*/
void test_mutation_is_bounded() {
    SplitMix64 rng(7);
    Genome base{};
    base.traits.fill(0.5);
    for (int trial = 0; trial < 500; ++trial) {
        const Genome m = mutate_genome(base, rng, 0.8);
        std::size_t changed = 0;
        for (std::size_t t = 0; t < kTraitCount; ++t) {
            check(m.traits[t] >= 0.0 && m.traits[t] <= 1.0, "突然変異後の特性が [0, 1] の外です");
            if (m.traits[t] != base.traits[t]) {
                ++changed;
            }
        }
        check(changed <= 2, "動く特性が2つを超えました");
    }
}

/*
{
  "責務": {
    "test_candidate_validation": "候補が空・上限超えのとき例外になることを検査する"
  },
  "処理": [
    "1: 空の候補は invalid_argument",
    "2: 上限（8）を超える候補は invalid_argument"
  ]
}
*/
void test_candidate_validation() {
    EcosystemState state(InitialPopulationManifest{}, official_v0_config());
    bool threw_empty = false;
    try {
        (void)state.evaluate({});
    } catch (const std::invalid_argument&) {
        threw_empty = true;
    }
    check(threw_empty, "空の候補で例外が出ません");
    bool threw_over = false;
    try {
        (void)state.evaluate(make_candidates(1, 9, 0.0));
    } catch (const std::invalid_argument&) {
        threw_over = true;
    }
    check(threw_over, "上限を超える候補で例外が出ません");
}

/*
{
  "責務": {
    "test_evaluate_does_not_change_state": "評価が状態を変えず、同じ入力から同じ判断になることを検査する"
  },
  "処理": [
    "1: 評価の前後で状態のハッシュが同じ",
    "2: 2回の評価の結果が同じ"
  ]
}
*/
void test_evaluate_does_not_change_state() {
    EcosystemState state(InitialPopulationManifest{}, official_v0_config());
    const auto before = state.state_hash();
    const auto cands = make_candidates(3, 4, 0.0);
    const EcoDecision a = state.evaluate(cands);
    const EcoDecision b = state.evaluate(cands);
    check(state.state_hash() == before, "評価が状態を変えました");
    check(a.selected_index == b.selected_index && a.eco_vote == b.eco_vote, "同じ入力で判断が変わりました");
}

/*
{
  "責務": {
    "test_safe_floor_excludes_unsafe_moves": "安全候補の床が効き、床の外の手が選ばれないことを検査する"
  },
  "処理": [
    "1: 候補1は基準評価が最善より大きく低く、床の外",
    "2: 床が有効なら候補0が選ばれ、floor_applied が true",
    "3: 床が無効（pure）なら床の判定は行われない"
  ]
}
*/
void test_safe_floor_excludes_unsafe_moves() {
    std::vector<CandidateFeatures> cands = make_candidates(2, 2, 0.0);
    cands[1].base_score = -5.0;
    for (auto& f : cands[1].features) {
        f = 1.0;
    }
    EcosystemState floored(InitialPopulationManifest{}, official_v0_config());
    const EcoDecision d = floored.evaluate(cands);
    check(d.selected_index == 0, "床の外の手が選ばれました");
    check(d.floor_applied, "floor_applied が true になりません");

    EcosystemState pure(InitialPopulationManifest{.population_size = 8}, pure_ecovote_v1_config());
    const EcoDecision p = pure.evaluate(cands);
    check(!p.floor_applied, "pure で床が効いています");
}

/*
{
  "責務": { "test_pure_presets": "Pure 5件の設定差と、niche と共生が効くことを検査する" },
  "処理": [
    "1: 全プリセットが床なし・上限 8 で、対象の機構だけが異なることを確かめる",
    "2: niche は争点の軸が合う種で高く、空の候補は 0",
    "3: 共生の bonus がある集団は、成功時の energy の合計が bonus なしより大きい",
    "4: 負の niche_strength は例外"
  ]
}
*/
void test_pure_presets() {
    for (const EcoConfig& c :
         {pure_birth_death_population_v1_config(), pure_mutation_population_v1_config(),
          pure_niche_selection_v1_config(), pure_density_competition_v1_config(), pure_symbiosis_credit_v1_config()}) {
        check(!c.use_safe_floor && c.population_cap == 8, "Pure の床か上限が違います");
    }
    check(pure_birth_death_population_v1_config().mutation_rate == 0.0, "birth_death で突然変異します");
    check(pure_mutation_population_v1_config().mutation_rate == 1.0, "mutation の確率が 1 ではありません");
    check(pure_density_competition_v1_config().density_penalty > 0.0, "density の罰がありません");
    check(pure_niche_selection_v1_config().niche_strength > 0.0, "niche が無効です");
    check(pure_symbiosis_credit_v1_config().symbiosis_bonus > 0.0, "共生が無効です");

    std::vector<CandidateFeatures> mobile(2);
    for (auto& c : mobile) {
        c.features[static_cast<std::size_t>(Feature::Mobility)] = 1.0;
    }
    check(niche_affinity(Species::Mobility, mobile) > niche_affinity(Species::Defender, mobile), "niche が効きません");
    check(niche_affinity(Species::Mobility, {}) == 0.0, "空の候補の niche が 0 ではありません");

    EcoConfig with = pure_symbiosis_credit_v1_config();
    EcoConfig without = with;
    without.symbiosis_bonus = 0.0;
    const InitialPopulationManifest manifest{.population_size = 7};
    EcosystemState a(manifest, with);
    EcosystemState b(manifest, without);
    const std::vector<CandidateFeatures> one(1);
    (void)a.commit_transition(a.evaluate(one), one, 1.0);
    (void)b.commit_transition(b.evaluate(one), one, 1.0);
    double energy_a = 0.0;
    double energy_b = 0.0;
    for (const auto& o : a.organisms()) {
        energy_a += o.energy;
    }
    for (const auto& o : b.organisms()) {
        energy_b += o.energy;
    }
    check(energy_a > energy_b, "共生の energy が配られていません");

    EcoConfig bad = official_v0_config();
    bad.niche_strength = -1.0;
    bool threw = false;
    try {
        EcosystemState state(InitialPopulationManifest{}, bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "負の niche_strength で例外が出ません");
}

/*
{
  "責務": { "test_dataset_lines": "Dataset の3種の行に必須の項目が出ること、誤った使い方が例外になることを検査する" },
  "処理": [
    "1: 開始行・手番行・結果行を作り、主要なキーを確かめる",
    "2: 同じ入力からは同じ行になる",
    "3: 確定前の手番行と、手番後の開始行は例外"
  ]
}
*/
void test_dataset_lines() {
    const InitialPopulationManifest manifest{};
    const EcoConfig config = official_v0_config();
    const auto cands = make_candidates(1, 3, 0.0);
    EcosystemState state(manifest, config);
    const std::string header = dataset_header_line(state, manifest, config, {"g\"1", "self_play", "kizuna"});
    check(header.find("\"schema\":\"kadoka.kizuna.dataset\"") != std::string::npos, "schema がありません");
    check(header.find("\"game_id\":\"g\\\"1\"") != std::string::npos, "文字列がエスケープされていません");
    check(header.find('\n') == std::string::npos, "開始行が1行ではありません");

    const EcoDecision d = state.evaluate(cands);
    bool threw_early = false;
    try {
        (void)dataset_turn_line(state, d, cands, 0.5);
    } catch (const std::logic_error&) {
        threw_early = true;
    }
    check(threw_early, "確定前の手番行で例外が出ません");

    (void)state.commit_transition(d, cands, 0.5);
    const std::string turn = dataset_turn_line(state, d, cands, 0.5);
    for (const char* key : {"\"type\":\"turn\"", "\"proposals\"", "\"organisms\"", "\"fitness\"", "\"eco_vote\"",
                            "\"selected_index\"", "\"events\"", "\"lineage\"", "\"state_hash\""}) {
        check(turn.find(key) != std::string::npos, std::string("手番行に項目がありません: ") + key);
    }
    check(turn == dataset_turn_line(state, d, cands, 0.5), "同じ入力で行が変わりました");
    const std::string result = dataset_result_line(state, GameResult::Win);
    check(result.find("\"result\":\"win\"") != std::string::npos, "結果がありません");
    check(result.find("\"survivors\"") != std::string::npos, "生存系統がありません");

    bool threw_late = false;
    try {
        (void)dataset_header_line(state, manifest, config, {});
    } catch (const std::logic_error&) {
        threw_late = true;
    }
    check(threw_late, "手番後の開始行で例外が出ません");
}

/*
{
  "責務": {
    "test_ties_choose_smallest_index": "EcoVote の最大の候補のうち番号の小さい方が選ばれることを検査する"
  },
  "処理": ["1: EcoVote の最大のうち番号が最小の候補が選ばれることを確かめる"]
}
*/
void test_ties_choose_smallest_index() {
    const auto cands = make_candidates(4, 3, 0.0);
    EcosystemState state(InitialPopulationManifest{}, official_v0_config());
    const EcoDecision d = state.evaluate(cands);
    std::size_t first_max = 0;
    for (std::size_t j = 1; j < d.eco_vote.size(); ++j) {
        if (d.eco_vote[j] > d.eco_vote[first_max]) {
            first_max = j;
        }
    }
    check(d.selected_index == first_max, "EcoVote の最大の中で番号の小さい方が選ばれません");
}

/*
{
  "責務": {
    "test_replay_is_deterministic": "同じ manifest と入力列から、毎手の状態ハッシュと判断が同じになることを検査する"
  },
  "処理": [
    "1: 2つの状態を同じ入力で40手進める",
    "2: 各手の状態ハッシュと選択を比べる"
  ]
}
*/
void test_replay_is_deterministic() {
    InitialPopulationManifest m{};
    m.seed = 12345;
    EcosystemState a(m, official_v0_config());
    EcosystemState b(m, official_v0_config());
    for (int t = 0; t < 40; ++t) {
        const auto cands = make_candidates(t, 4, 0.0);
        const EcoDecision da = a.evaluate(cands);
        const EcoDecision db = b.evaluate(cands);
        check(da.selected_index == db.selected_index, "再現で選択が変わりました");
        a.commit_transition(da, cands, 0.1);
        b.commit_transition(db, cands, 0.1);
        check(a.state_hash() == b.state_hash(), "再現で状態が変わりました");
    }
}

/*
{
  "責務": {
    "test_population_growth_and_lineage": "繁殖・突然変異・系譜が記録され、集団の上限と energy の範囲が守られることを検査する"
  },
  "処理": [
    "1: 全候補の基準評価が同じで、差分が0なら、適応度の信号が正になり繁殖が起きる",
    "2: 200手の後も集団は上限以下、energy は 0 から energy_cap の範囲",
    "3: 系譜の親は子より前の番号で、繁殖と突然変異が記録されている"
  ]
}
*/
void test_population_growth_and_lineage() {
    InitialPopulationManifest m{};
    m.seed = 99;
    const EcoConfig config = official_v0_config();
    EcosystemState state(m, config);
    std::size_t births = 0;
    std::size_t mutations = 0;
    for (int t = 0; t < 200; ++t) {
        const auto cands = make_candidates(t, 3, 0.0);
        const EcoDecision d = state.evaluate(cands);
        const TurnRecord r = state.commit_transition(d, cands, 0.0);
        births += r.births;
        mutations += r.mutations;
        check(state.organisms().size() <= config.population_cap, "集団が上限を超えました");
        for (const auto& o : state.organisms()) {
            check(o.energy >= 0.0 && o.energy <= config.energy_cap, "energy が範囲外です");
        }
    }
    check(births > 0, "繁殖が起きません");
    check(mutations > 0, "突然変異が起きません");
    check(!state.lineage().empty(), "系譜が記録されていません");
    for (const auto& l : state.lineage()) {
        check(l.parent_id < l.child_id, "系譜の親が子より後の番号です");
    }
    check(state.turn() == 200, "手番の数が一致しません");
}

/*
{
  "責務": {
    "test_extinction_and_emergency_restore": "種が消えたこと、集団が空なら種子バンクから復元されることを検査する"
  },
  "処理": [
    "1: 代謝を大きくして、全個体の energy を 0 にする（rare_species_floor は 0）",
    "2: Extinction と EmergencyRestore の事象が記録され、集団は1体に戻る"
  ]
}
*/
void test_extinction_and_emergency_restore() {
    InitialPopulationManifest m{};
    m.population_size = 1;
    m.species_minimum = {1, 0, 0, 0, 0, 0, 0};
    EcoConfig config = official_v0_config();
    config.metabolism = 1.0;
    config.rare_species_floor = 0;
    EcosystemState state(m, config);
    const auto cands = make_candidates(1, 2, 0.0);
    const EcoDecision d = state.evaluate(cands);
    state.commit_transition(d, cands, 0.0);
    bool extinct = false;
    bool restored = false;
    for (const auto& e : state.events()) {
        extinct = extinct || e.kind == EcoEventKind::Extinction;
        restored = restored || e.kind == EcoEventKind::EmergencyRestore;
    }
    check(extinct, "Extinction が記録されていません");
    check(restored, "EmergencyRestore が記録されていません");
    check(state.organisms().size() == 1, "復元後の集団の大きさが一致しません");
}

/*
{
  "責務": {
    "test_rare_species_protection": "個体数が rare_species_floor 以下の種は、死で減らないことを検査する"
  },
  "処理": [
    "1: Explorer を1体、Attacker を3体にし、代謝で全員の energy を 0 にする（希少種の保護は 1）",
    "2: Attacker は 1 体まで減り、Explorer は残る"
  ]
}
*/
void test_rare_species_protection() {
    InitialPopulationManifest m{};
    m.population_size = 4;
    m.species_minimum = {3, 0, 0, 0, 0, 0, 1};
    EcoConfig config = official_v0_config();
    config.metabolism = 1.0;
    config.rare_species_floor = 1;
    EcosystemState state(m, config);
    const auto cands = make_candidates(1, 2, 0.0);
    const EcoDecision d = state.evaluate(cands);
    state.commit_transition(d, cands, 0.0);
    const auto counts = state.species_counts();
    check(counts[static_cast<std::size_t>(Species::Explorer)] == 1, "希少種が死で消えました");
    check(counts[static_cast<std::size_t>(Species::Attacker)] == 1, "同種の死の数が想定と違います");
}

/*
{
  "責務": {
    "test_metrics": "多様性の指標（richness・Shannon・dominance）を既知の集団で検査する"
  },
  "処理": [
    "1: 1種だけの集団は richness 1、dominance 1、Shannon 0",
    "2: 2種が等数なら Shannon は ln 2 で、dominance は 0.5"
  ]
}
*/
void test_metrics() {
    std::vector<Organism> one(3);
    for (auto& o : one) {
        o.species = Species::Attacker;
    }
    const BiodiversityMetrics a = compute_metrics(one);
    check(a.richness == 1 && std::abs(a.dominance - 1.0) < 1e-12 && std::abs(a.shannon) < 1e-12,
          "単一種の指標が一致しません");

    std::vector<Organism> two(2);
    two[0].species = Species::Attacker;
    two[1].species = Species::Defender;
    const BiodiversityMetrics b = compute_metrics(two);
    check(b.richness == 2 && std::abs(b.dominance - 0.5) < 1e-12, "2種の指標が一致しません");
    check(std::abs(b.shannon - std::log(2.0)) < 1e-12, "Shannon が ln 2 と一致しません");
}

/*
{
  "責務": {
    "test_presets": "プリセットの床と集団の上限を検査する"
  },
  "処理": [
    "1: official_v0 は床が有効で上限が 64",
    "2: pure_ecovote_v1 は床が無効で上限が 8"
  ]
}
*/
void test_presets() {
    check(official_v0_config().use_safe_floor && official_v0_config().population_cap == 64,
          "official_v0 の設定が一致しません");
    check(!pure_ecovote_v1_config().use_safe_floor && pure_ecovote_v1_config().population_cap == 8,
          "pure_ecovote_v1 の設定が一致しません");
}

} // namespace

/*
{
  "責務": {
    "main": "命絆 v0 の試験を順に実行し、失敗があれば終了コードを 1 にする"
  },
  "処理": [
    "1: 各試験を実行する",
    "2: 例外が出たら失敗として表示する"
  ],
  "戻り値": {
    "exit_code": "全て成功なら 0、失敗があれば 1"
  }
}
*/
int main() {
    int failures = 0;
    const std::vector<std::pair<std::string, void (*)()>> tests = {
        {"genome_score_is_linear", test_genome_score_is_linear},
        {"mutation_is_bounded", test_mutation_is_bounded},
        {"candidate_validation", test_candidate_validation},
        {"evaluate_does_not_change_state", test_evaluate_does_not_change_state},
        {"safe_floor_excludes_unsafe_moves", test_safe_floor_excludes_unsafe_moves},
        {"ties_choose_smallest_index", test_ties_choose_smallest_index},
        {"replay_is_deterministic", test_replay_is_deterministic},
        {"population_growth_and_lineage", test_population_growth_and_lineage},
        {"extinction_and_emergency_restore", test_extinction_and_emergency_restore},
        {"rare_species_protection", test_rare_species_protection},
        {"metrics", test_metrics},
        {"presets", test_presets},
        {"pure_presets", test_pure_presets},
        {"dataset_lines", test_dataset_lines},
    };
    for (const auto& [name, fn] : tests) {
        try {
            fn();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cout << "FAIL " << name << ": " << e.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
