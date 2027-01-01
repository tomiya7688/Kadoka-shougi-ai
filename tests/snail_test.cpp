#include "kadoka/movegen.hpp"
#include "kadoka/snail/snail_engine.hpp"
#include "kadoka/snail/snail_objective.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::snail::CandidateFacts;
using kadoka::snail::DelayClass;
using kadoka::snail::Outcome;
using kadoka::snail::RelabelVariant;
using kadoka::snail::SelectionContext;
using kadoka::snail::SnailOptions;
using kadoka::snail::SnailVariant;

/*
{
  "責務": "失敗した契約検証を、位置を示す例外としてテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら例外を送出する"],
  "戻り値": { "なし": "" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる",
  "引数": { "lhs": "一方の指し手", "rhs": "もう一方の指し手" },
  "戻り値": { "same": "全て一致すれば true" }
}
*/
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": "指し手が合法手の一覧に含まれるかを調べる",
  "引数": { "legal": "合法手の一覧", "move": "調べる指し手" },
  "戻り値": { "contains": "含まれれば true" }
}
*/
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    for (const auto& candidate : legal) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": "候補の判断材料を既定値で作る（テスト用の補助）",
  "引数": { "index": "候補の位置", "score": "評価値（cp）" },
  "戻り値": { "facts": "判断材料" }
}
*/
CandidateFacts make_facts(std::size_t index, int score) {
    CandidateFacts facts;
    facts.index = index;
    facts.score_cp = score;
    facts.root_cp = 0;
    return facts;
}

/*
{
  "責務": "報酬の順序と飽和、alpha の範囲外の拒否を検証する",
  "引数": { "なし": "" },
  "処理": [
    "勝ち > 引き分け > 負け の順になる",
    "bonus は alpha を超えず、長手数で飽和する",
    "alpha が1以上なら例外を投げる"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_reward_order_and_saturation() {
    SnailOptions options;
    const double win_short = kadoka::snail::reward(Outcome::Win, 10, options);
    const double win_long = kadoka::snail::reward(Outcome::Win, 100000, options);
    const double draw = kadoka::snail::reward(Outcome::Draw, 100000, options);
    const double loss = kadoka::snail::reward(Outcome::Loss, 1, options);
    expect(loss < draw && draw < win_short && win_short <= win_long, "reward must order loss < draw < win");
    expect(win_long < 1.0 + options.alpha + 1e-9, "long-game bonus must stay below alpha");
    expect(std::fabs(kadoka::snail::long_game_bonus(100000, options) - options.alpha) < 1e-9,
           "long-game bonus must saturate at alpha");
    expect(kadoka::snail::long_game_bonus(0, options) == 0.0, "bonus at ply 0 must be zero");

    bool rejected = false;
    SnailOptions wrong;
    wrong.alpha = 1.0;
    try {
        kadoka::snail::validate_options(wrong);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "alpha of 1 or more must be rejected so that loss is not reversed");
}

/*
{
  "責務": "Pwin の窓（epsilon）の外の手は、長期化の価値が大きくても選ばれないことを検証する",
  "処理": ["最大から epsilon 以上低い手は候補 C に入らない"],
  "戻り値": { "なし": "" }
}
*/
void test_epsilon_window_is_lexicographic_primary() {
    SnailOptions options;
    options.epsilon_win_cp = 50.0;
    std::vector<CandidateFacts> candidates{make_facts(0, 100), make_facts(1, 40)};
    candidates[1].escape = 10.0;
    candidates[1].novel = true;
    const auto chosen = kadoka::snail::select_snail_move(candidates, options, SelectionContext{20, 1.0});
    expect(chosen && *chosen == 0, "a move outside the epsilon window must not be chosen");

    candidates[1].score_cp = 60;
    const auto widened = kadoka::snail::select_snail_move(candidates, options, SelectionContext{20, 1.0});
    expect(widened && *widened == 1, "a move inside the window with more long-game value must be chosen");
}

/*
{
  "責務": "Useless Delay には長さ bonus を与えず、Strategic と Neutral の順に価値を与えることを検証する",
  "処理": [
    "進展のない手は Useless になる",
    "領域の離脱がある手は Strategic になる",
    "Useless の手の value は bonus を含まない"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_safe_delay_classifier() {
    SnailOptions options;
    CandidateFacts idle = make_facts(0, 0);
    expect(kadoka::snail::classify_delay(idle, options) == DelayClass::Useless,
           "a move without meaningful progress must be useless");

    CandidateFacts escape = make_facts(1, 0);
    escape.escape = 0.3;
    expect(kadoka::snail::classify_delay(escape, options) == DelayClass::Strategic,
           "a territory escape must be strategic");

    CandidateFacts novel = make_facts(2, 0);
    novel.novel = true;
    expect(kadoka::snail::classify_delay(novel, options) == DelayClass::Neutral,
           "a novel move without escape must be neutral");

    CandidateFacts mate = make_facts(3, 0);
    mate.escape = 0.5;
    mate.mate_postponed = true;
    expect(kadoka::snail::classify_delay(mate, options) == DelayClass::Useless,
           "a postponed mate must be useless even with escape");

    const SelectionContext context{100, 1.0};
    const double useless_value = kadoka::snail::long_game_value(idle, options, context);
    expect(std::fabs(useless_value) < 1e-12, "useless delay must receive no long-game bonus");
    const double strategic_value = kadoka::snail::long_game_value(escape, options, context);
    expect(strategic_value > 0.0, "strategic delay must receive positive value");
}

/*
{
  "責務": "駒の構成が変わる手（捕獲・打ち駒）が進展として数えられ、手番だけの違いは進展にならないことを検証する",
  "処理": [
    "持ち駒が1枚増えた局面は構成が変わったと判定する",
    "手番だけが違う同じ駒の配置は構成が変わらないと判定する",
    "構成が変わった候補は structure_changed だけでも遅延分類が Useless にならない"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_structure_change_counts_as_progress() {
    const auto root = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const auto captured = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 2");
    expect(kadoka::snail::material_structure_changed(root, captured),
           "a changed hand must count as a structure change");
    const auto flipped = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 2");
    expect(!kadoka::snail::material_structure_changed(root, flipped),
           "a side-to-move change alone must not count as a structure change");

    SnailOptions options;
    CandidateFacts structure = make_facts(4, 0);
    structure.structure_changed = true;
    expect(kadoka::snail::classify_delay(structure, options) == DelayClass::Neutral,
           "a structure change without escape must be neutral, not useless");
}

/*
{
  "責務": "進展のない window で bonus が減衰し、進展のある手は減衰しないことを検証する",
  "処理": ["進展フラグが無い手の value は、進展がある手より小さい"],
  "戻り値": { "なし": "" }
}
*/
void test_progress_constraint_decays_bonus() {
    SnailOptions options;
    CandidateFacts novel = make_facts(0, 0);
    novel.novel = true;
    CandidateFacts stale = make_facts(1, 0);
    const SelectionContext context{100, 1.0};
    const double with_progress = kadoka::snail::long_game_value(novel, options, context);
    const double without_progress = kadoka::snail::long_game_value(stale, options, context);
    expect(with_progress > without_progress, "a move without progress must get less bonus");

    const SelectionContext decayed{100, options.progress_decay};
    const double decayed_value = kadoka::snail::long_game_value(novel, options, decayed);
    expect(decayed_value < with_progress, "a stalled window must decay the bonus");
}

/*
{
  "責務": "AdvantageFloor が +1000 を +50 まで落とす手を失敗にすることを検証する",
  "処理": [
    "passes_advantage_floor が大きな評価低下を拒否する",
    "選択でも、有利を保つ手が残るなら低下した手を選ばない"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_advantage_floor_rejects_large_drop() {
    expect(!kadoka::snail::passes_advantage_floor(1000, 50, 300.0), "+1000 to +50 must fail the floor");
    expect(kadoka::snail::passes_advantage_floor(1000, 900, 300.0), "a small drop must pass the floor");
    expect(kadoka::snail::passes_advantage_floor(-100, -900, 300.0), "non-advantage roots are not guarded");

    SnailOptions options;
    options.epsilon_win_cp = 2000.0;
    std::vector<CandidateFacts> candidates{make_facts(0, 1000), make_facts(1, 50)};
    candidates[0].root_cp = 1000;
    candidates[1].root_cp = 1000;
    candidates[1].escape = 5.0;
    candidates[1].novel = true;
    const auto chosen = kadoka::snail::select_snail_move(candidates, options, SelectionContext{20, 1.0});
    expect(chosen && *chosen == 0, "the move that drops the advantage must not be chosen");
}

/*
{
  "責務": "引き分けと連続王手の負けが候補から外れることを検証する",
  "処理": [
    "引き分けでない手があれば引き分けの手は選ばれない",
    "連続王手で負ける手は、他に手があれば選ばれない"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_draw_and_perpetual_loss_are_excluded() {
    SnailOptions options;
    std::vector<CandidateFacts> candidates{make_facts(0, 100), make_facts(1, 90)};
    candidates[0].draw = true;
    const auto chosen = kadoka::snail::select_snail_move(candidates, options, SelectionContext{20, 1.0});
    expect(chosen && *chosen == 1, "a drawing move must not be chosen while a non-drawing move exists");

    std::vector<CandidateFacts> perpetual{make_facts(0, 100), make_facts(1, 90)};
    perpetual[0].perpetual_loss = true;
    const auto alive = kadoka::snail::select_snail_move(perpetual, options, SelectionContext{20, 1.0});
    expect(alive && *alive == 1, "a perpetual-check loss must not be chosen");

    const double draw_value = kadoka::snail::long_game_value(candidates[0], options, SelectionContext{20, 1.0});
    expect(draw_value < 0.0, "a draw must be penalized");
}

/*
{
  "責務": "全候補が引き分けでも、空の結果にせず選べることを検証する",
  "処理": ["候補が1つでも全部が無効な場合は、候補の中から選ぶ"],
  "戻り値": { "なし": "" }
}
*/
void test_selection_handles_empty_and_all_excluded() {
    SnailOptions options;
    expect(!kadoka::snail::select_snail_move({}, options, SelectionContext{}).has_value(),
           "empty candidates must give nullopt");
    std::vector<CandidateFacts> all_draws{make_facts(0, 10), make_facts(1, 20)};
    all_draws[0].draw = true;
    all_draws[1].draw = true;
    const auto chosen = kadoka::snail::select_snail_move(all_draws, options, SelectionContext{20, 1.0});
    expect(chosen.has_value(), "when every move draws, a move must still be chosen");
}

/*
{
  "責務": "variant ごとの項の有効・無効と、Pure 系の ID を検証する",
  "処理": ["Full は全項が有効", "各 Pure は自分の項だけを使う"],
  "戻り値": { "なし": "" }
}
*/
void test_variant_terms_and_ids() {
    const auto full = kadoka::snail::terms_for(SnailVariant::Full);
    expect(full.long_bonus && full.escape && full.familiarity && full.safe_delay && full.progress,
           "full variant must enable every term");
    const auto escape = kadoka::snail::terms_for(SnailVariant::DomainEscape);
    expect(escape.escape && !escape.familiarity && !escape.safe_delay, "domain escape variant must isolate escape");
    expect(kadoka::snail::snail_registry_id(SnailVariant::Full) == "snail_long_game_v1", "full id must be fixed");
    expect(kadoka::snail::snail_registry_id(SnailVariant::SafeDelay) == "pure_safe_delay_v1",
           "safe delay reference id must be fixed");
}

/*
{
  "責務": "反事実ラベルが、勝ちを保った有益な長期化を選ぶことを検証する",
  "処理": [
    "速い勝ち・危険な長い勝ち・引き分けの長い手より、有利を保った長い勝ちを選ぶ",
    "対象が無ければ nullopt"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_counterfactual_relabel_prefers_kept_long_win() {
    std::vector<RelabelVariant> variants{
        {true, false, 20, true},
        {true, false, 150, true},
        {true, false, 300, false},
        {false, true, 400, true},
    };
    const auto chosen = kadoka::snail::relabel_counterfactual(variants);
    expect(chosen && *chosen == 1, "relabel must choose the long win that keeps the advantage");
    expect(!kadoka::snail::relabel_counterfactual({{true, false, 300, false}}).has_value(),
           "a dangerous long win alone must not be a label");
}

/*
{
  "責務": "相手の系統ごとの長期化の重みと、知識モデルの値・既知度の減衰を検証する",
  "処理": [
    "データが無ければ 1",
    "長い対局の平均が短い対局以上なら 1、未満なら 0",
    "表の知識モデルは登録した値を返し、範囲外は拒否する"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_opponent_models() {
    kadoka::snail::OpponentBenefitLedger ledger;
    expect(ledger.weight("unknown") == 1.0, "no data must keep the bonus");
    ledger.record("specialist", 20, 0.5);
    ledger.record("specialist", 200, -1.0);
    expect(ledger.weight("specialist") == 0.0, "a long game that loses value must switch the bonus off");
    ledger.record("general", 20, -1.0);
    ledger.record("general", 200, 1.0);
    expect(ledger.weight("general") == 1.0, "a long game that gains value must keep the bonus");

    const auto start = kadoka::shogi::Position::startpos();
    kadoka::snail::TableKnowledgeModel table;
    table.set(start, 0.7, 0.4);
    expect(std::fabs(table.affinity(start) - 0.7) < 1e-12, "table must return the affinity");
    expect(std::fabs(table.familiarity(start) - 0.4) < 1e-12, "table must return the familiarity");
    expect(kadoka::snail::knowledge_exhaustion(0.9, 0.4) > 0.0, "exhaustion must grow when familiarity falls");
    bool rejected = false;
    try {
        table.set(start, 1.5, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "table must reject values outside [0, 1]");
}

/*
{
  "責務": "matched WinRate の条件式どおりに判定されることを検証する",
  "処理": ["勝率の許容差内かつ有益な勝ちが長い時だけ true"],
  "戻り値": { "なし": "" }
}
*/
void test_matched_win_gate() {
    expect(kadoka::snail::passes_matched_win_gate(0.50, 0.505, 0.01, 120.0, 100.0), "gate must pass within tolerance");
    expect(!kadoka::snail::passes_matched_win_gate(0.40, 0.50, 0.01, 120.0, 100.0), "gate must fail below tolerance");
    expect(!kadoka::snail::passes_matched_win_gate(0.50, 0.50, 0.01, 100.0, 100.0), "equal length must fail");
}

/*
{
  "責務": "専門AI との局の集計（離脱率・平均の有利の減少・距離との相関）と不正入力の拒否を検証する",
  "処理": [
    "離脱率と平均の減少を正しく求める",
    "距離が増えるほど有利の減少が増える局では相関が正",
    "件数1や分散0では相関を求めず nullopt",
    "空と範囲外の値は例外"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_specialist_escape_summary() {
    using kadoka::snail::SpecialistEscapeRecord;
    using kadoka::snail::summarize_specialist_escape;

    const std::vector<SpecialistEscapeRecord> rising = {
        {true, 2.0, 100.0, 90.0},
        {true, 4.0, 100.0, 70.0},
        {false, 6.0, 100.0, 50.0},
    };
    const auto summary = summarize_specialist_escape(rising);
    expect(summary.games == 3, "games must count all records");
    expect(std::abs(summary.escape_rate - 2.0 / 3.0) < 1e-9, "escape rate must be the exited fraction");
    expect(std::abs(summary.mean_advantage_drop_cp - 30.0) < 1e-9, "mean drop must average before minus after");
    expect(summary.distance_drop_correlation.has_value() && *summary.distance_drop_correlation > 0.9,
           "drop rising with distance must correlate positively");

    const std::vector<SpecialistEscapeRecord> single = {{true, 2.0, 100.0, 90.0}};
    expect(!summarize_specialist_escape(single).distance_drop_correlation.has_value(), "one game gives no correlation");

    const std::vector<SpecialistEscapeRecord> flat = {
        {true, 2.0, 100.0, 90.0},
        {true, 2.0, 100.0, 80.0},
    };
    expect(!summarize_specialist_escape(flat).distance_drop_correlation.has_value(),
           "zero distance variance gives no correlation");

    bool rejected_empty = false;
    try {
        (void)summarize_specialist_escape({});
    } catch (const std::invalid_argument&) {
        rejected_empty = true;
    }
    expect(rejected_empty, "empty records must be rejected");

    bool rejected_distance = false;
    try {
        (void)summarize_specialist_escape({{true, -1.0, 100.0, 90.0}});
    } catch (const std::invalid_argument&) {
        rejected_distance = true;
    }
    expect(rejected_distance, "negative distance must be rejected");
}

/*
{
  "責務": "Engine が合法手を返し、予算切れ・詰み・履歴の不一致でも落ちないことを検証する",
  "処理": [
    "開始局面で合法手を返す",
    "ノード上限1と時間0で合法 fallback を返す",
    "詰みの局面は合法手を捏造しない",
    "履歴の末尾が局面と違えば例外"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_engine_legality_and_budget() {
    const auto start = kadoka::shogi::Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    kadoka::snail::SnailEngine engine;
    const auto result = engine.search(start, kadoka::shogi::SearchLimits{});
    expect(is_legal_move(legal, result.best_move), "start position must return a legal move");
    expect(result.info.find("stop=completed") != std::string::npos, "a full search must report completion");

    kadoka::shogi::SearchLimits tiny;
    tiny.node_limit = 1;
    const auto budget = engine.search(start, tiny);
    expect(is_legal_move(legal, budget.best_move), "budget exhaustion must still return a legal move");

    kadoka::shogi::SearchLimits instant;
    instant.time_limit = std::chrono::milliseconds(0);
    const auto timed = engine.search(start, instant);
    expect(is_legal_move(legal, timed.best_move), "time exhaustion must still return a legal move");

    const auto mated = kadoka::shogi::Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const auto none = engine.search(mated, kadoka::shogi::SearchLimits{});
    expect(none.info.find("no_legal_moves") != std::string::npos, "a mated position must report no legal moves");

    const std::vector<kadoka::shogi::Position> wrong_history{mated};
    bool rejected = false;
    try {
        static_cast<void>(engine.search(kadoka::shogi::SearchRequest{start, kadoka::shogi::SearchLimits{},
                                                                     kadoka::shogi::SearchHistoryView{wrong_history}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "history that does not end at the position must be rejected");
}

/*
{
  "責務": "玉の安全度が大きく下がる手は、有利の維持（AdvantageFloor）の一部として除外されることを検証する",
  "処理": [
    "玉の安全度の低下が上限を超える候補は、長期化の価値が大きくても選ばれない",
    "玉の安全度の低下が 30 点（味方1枚）になる実際の局面を作り、低下量を確かめる"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_king_safety_gate_excludes_large_drop() {
    SnailOptions options;
    std::vector<CandidateFacts> candidates{make_facts(0, 100), make_facts(1, 100)};
    for (CandidateFacts& candidate : candidates) {
        candidate.root_cp = 100;
    }
    candidates[0].novel = true;
    candidates[0].king_safety_drop = options.king_safety_max_drop + 30;
    const auto chosen = kadoka::snail::select_snail_move(candidates, options, SelectionContext{20, 1.0});
    expect(chosen && *chosen == 1, "a move that weakens the king beyond the limit must not be chosen");

    const auto root = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/4G4/4K4 b - 1");
    const auto child = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 2");
    expect(kadoka::snail::king_safety_drop(root, child) == 30,
           "removing the guard beside the king must drop the king safety by 30");

    bool rejected = false;
    SnailOptions negative;
    negative.king_safety_max_drop = -1;
    try {
        kadoka::snail::validate_options(negative);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "a negative king safety limit must be rejected");
}

/*
{
  "責務": "同点の扱いを検証する。LongGameValue が同じなら score_cp が大きい方、それも同じなら位置が小さい方を選ぶ",
  "処理": [
    "score_cp が大きい候補を選ぶ",
    "score_cp も同じなら位置の小さい候補を選ぶ"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_tie_break_prefers_score_then_index() {
    SnailOptions options;
    const SelectionContext context{20, 1.0};
    std::vector<CandidateFacts> by_score{make_facts(0, 90), make_facts(1, 100)};
    const auto higher = kadoka::snail::select_snail_move(by_score, options, context);
    expect(higher && *higher == 1, "a tie in long game value must prefer the larger score_cp");

    std::vector<CandidateFacts> by_index{make_facts(0, 100), make_facts(1, 100)};
    const auto first = kadoka::snail::select_snail_move(by_index, options, context);
    expect(first && *first == 0, "a complete tie must prefer the smaller position");
}

/*
{
  "責務": "先後の反転に対して評価が対称であることを検証する。手番側の視点の評価値として、盤面を点対称にして手番と持ち駒の色を入れ替えた局面は同じ評価値になる",
  "処理": [
    "先手が角を持つ局面（持ち駒 R）と、その点対称で後手番にした局面を探索する",
    "両者の評価値（手番側の視点）が一致し、正であることを確かめる"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_side_flip_gives_symmetric_score() {
    kadoka::snail::SnailEngine engine;
    const auto black = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    const auto white = kadoka::shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w r 1");
    const auto black_result = engine.search(black, kadoka::shogi::SearchLimits{});
    const auto white_result = engine.search(white, kadoka::shogi::SearchLimits{});
    expect(black_result.score_cp == white_result.score_cp,
           "a color-mirrored position must give the same side-to-move score");
    expect(black_result.score_cp > 0, "the side holding the extra rook must see a positive score");
    expect(is_legal_move(kadoka::shogi::generate_legal_moves(black), black_result.best_move) &&
               is_legal_move(kadoka::shogi::generate_legal_moves(white), white_result.best_move),
           "both mirrored positions must return legal moves");
}

/*
{
  "責務": "取り消しフラグが立つと探索を打ち切り、合法手を返すことを検証する",
  "処理": [
    "フラグが立っていれば stop=cancel を報告し、合法手を返す",
    "フラグが下りていれば通常どおり完了する"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_cancel_stops_search_with_legal_move() {
    const auto start = kadoka::shogi::Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    std::atomic<bool> cancel{true};
    kadoka::snail::SnailEngineOptions options;
    options.cancel = &cancel;
    kadoka::snail::SnailEngine cancelled(options);
    const auto stopped = cancelled.search(start, kadoka::shogi::SearchLimits{});
    expect(stopped.info.find("reason=cancel") != std::string::npos, "a raised cancel flag must report reason=cancel");
    expect(is_legal_move(legal, stopped.best_move), "a cancelled search must still return a legal move");

    cancel.store(false);
    const auto resumed = cancelled.search(start, kadoka::shogi::SearchLimits{});
    expect(resumed.info.find("stop=completed") != std::string::npos,
           "a lowered cancel flag must let the search complete");
}

/*
{
  "責務": "探索が決定的であり、Registry に登録できる個体になることを検証する",
  "処理": [
    "同じ局面で2回探索すると同じ手と説明になる",
    "個体は検証を通り、ID で見つかり、重複は拒否される"
  ],
  "戻り値": { "なし": "" }
}
*/
void test_determinism_and_registry() {
    const auto start = kadoka::shogi::Position::startpos();
    kadoka::snail::SnailEngine first;
    kadoka::snail::SnailEngine second;
    const auto a = first.search(start, kadoka::shogi::SearchLimits{});
    const auto b = second.search(start, kadoka::shogi::SearchLimits{});
    expect(same_move(a.best_move, b.best_move) && a.info == b.info, "search must be deterministic");

    const auto participant = kadoka::snail::make_snail_participant(SnailVariant::Full);
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const auto* found = registry.find(participant.id);
    expect(found != nullptr && found->family == "snail_long_game_v1", "registry must find the snail participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");

    const auto reference = kadoka::snail::make_snail_participant(SnailVariant::SafeDelay);
    expect(reference.id != participant.id, "variants must have distinct participant ids");
}

} /* namespace */

int main() {
    try {
        test_reward_order_and_saturation();
        test_epsilon_window_is_lexicographic_primary();
        test_safe_delay_classifier();
        test_structure_change_counts_as_progress();
        test_progress_constraint_decays_bonus();
        test_advantage_floor_rejects_large_drop();
        test_draw_and_perpetual_loss_are_excluded();
        test_selection_handles_empty_and_all_excluded();
        test_variant_terms_and_ids();
        test_counterfactual_relabel_prefers_kept_long_win();
        test_opponent_models();
        test_matched_win_gate();
        test_specialist_escape_summary();
        test_engine_legality_and_budget();
        test_determinism_and_registry();
        test_king_safety_gate_excludes_large_drop();
        test_tie_break_prefers_score_then_index();
        test_side_flip_gives_symmetric_score();
        test_cancel_stops_search_with_legal_move();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_snail_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_snail_test passed\n";
    return 0;
}
