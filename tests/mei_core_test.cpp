/*
{
  "責務": {
    "mei_core_test": "Core 盤面から作る成り候補・PromotionDelta・侵入路・圧力・効用の各項と、固定条件の着手決定・Registry 登録を検証する"
  },
  "補足": [
    "期待値は盤面から手で数えた値を使う（例: 成り銀の移動先は6、失う利きは2）",
    "失敗は標準エラーに出し、終了コードは失敗件数に従う"
  ]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/mei/core_adapter.hpp"
#include "kadoka/mei/mei_decision.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::mei;
namespace shogi = kadoka::shogi;

int failures = 0;

/*
{
  "責務": {
    "check": "条件が偽なら失敗を数えて標準エラーに出す"
  },
  "引数": {
    "ok": "検査する条件",
    "what": "条件の文字列",
    "line": "行番号"
  },
  "処理": [
    "1: 偽なら失敗数を増やし場所を出す"
  ]
}
*/
void check(bool ok, const char* what, int line) {
    if (!ok) {
        ++failures;
        std::cerr << "FAILED line " << line << ": " << what << '\n';
    }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

// 手番側の玉が5i、相手の玉が5a。成りの候補は5段目の歩・銀などで作る
const char* kPawnPosition = "4k4/9/9/4P4/9/9/9/9/4K4 b - 1";
const char* kSilverPosition = "4k4/9/9/4S4/9/9/9/9/4K4 b - 1";
const char* kMandatoryPosition = "4k4/6P2/9/9/9/9/9/9/4K4 b - 1";
const char* kWhiteSilverPosition = "4k4/9/9/9/9/4s4/9/9/4K4 w - 1";
const char* kSupportedSilverPosition = "4k4/3G5/9/4S4/9/9/9/9/4K4 b - 1";
const char* kMatePosition = "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1";

/*
{
  "責務": { "candidate_to": "成り候補のうち、移動先が指定したマスのものを探す" },
  "引数": { "candidates": "成り候補の一覧", "file": "移動先の筋", "rank": "移動先の段" },
  "戻り値": { "candidate": "見つかった候補。無ければ empty" },
  "処理": ["1: 移動先を筋と段で比べ、最初に一致した候補を返す"]
}
*/
std::optional<PromotionCandidate> candidate_to(const std::vector<PromotionCandidate>& candidates, int file, int rank) {
    for (const PromotionCandidate& candidate : candidates) {
        if (candidate.to.file == file && candidate.to.rank == rank) {
            return candidate;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "find_trace": "評価一覧から USI の手に一致する項目を探す"
  },
  "引数": {
    "decision": "着手決定の結果",
    "usi": "探す手の USI 表記"
  },
  "戻り値": [
    "見つかった項目。無ければ empty"
  ],
  "処理": [
    "1: trace を先頭から比べる"
  ]
}
*/
std::optional<MeiTraceEntry> find_trace(const MeiDecision& decision, const std::string& usi) {
    for (const MeiTraceEntry& entry : decision.trace) {
        if (entry.move == usi) {
            return entry;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "base_request": "固定条件の入力の既定値を作る（評価器は一定値を返す）"
  },
  "戻り値": [
    "既定の入力"
  ],
  "処理": [
    "1: STANDARD の重みと seed 0 を入れる",
    "2: WinValue と危険を0にする"
  ]
}
*/
MeiDecisionRequest base_request() {
    MeiDecisionRequest request;
    request.version = "test-v1";
    request.preference = make_preset(Preset::Standard);
    request.seed = 0;
    request.candidate_budget = 1000;
    request.win_value = [](const shogi::Position&, shogi::Color) { return 0.0; };
    request.catastrophic_risk = [](const shogi::Position&, shogi::Color) { return 0.0; };
    return request;
}

/*
{
  "責務": {
    "test_candidates": "成り候補の区分（任意・強制）と成り駒の種類を Core の規則から検査する"
  },
  "処理": [
    "1: 平手に候補が無いことを見る",
    "2: 歩と銀の任意の成りを見る",
    "3: 強制成りの候補に成らない手が無いことを見る",
    "4: 擬似合法手と候補の区分が一致することを見る"
  ]
}
*/
void test_candidates() {
    CHECK(promotion_candidates(shogi::Position::startpos()).empty());

    const auto pawn = promotion_candidates(shogi::Position::from_sfen(kPawnPosition));
    CHECK(pawn.size() == 1);
    if (pawn.size() == 1) {
        CHECK(pawn[0].rule == PromotionRule::Optional);
        CHECK(pawn[0].kind == PromotedKind::Tokin);
        CHECK(pawn[0].nonpromote_move.has_value());
        CHECK(pawn[0].to.rank == 3 && pawn[0].to.file == 5);
    }

    // 銀は前と斜め前が敵陣へ入るので、3つの成り候補になる
    const auto silver = promotion_candidates(shogi::Position::from_sfen(kSilverPosition));
    CHECK(silver.size() == 3);
    const auto silver_forward = candidate_to(silver, 5, 3);
    CHECK(silver_forward.has_value());
    if (silver_forward) {
        CHECK(silver_forward->kind == PromotedKind::PromotedSilver);
        CHECK(silver_forward->rule == PromotionRule::Optional);
    }

    // 3段目へ行く歩は、1段目へ行く歩と違い成らない手が生成される。2段目から1段目への歩は強制成り
    const auto mandatory = promotion_candidates(shogi::Position::from_sfen(kMandatoryPosition));
    CHECK(mandatory.size() == 1);
    if (mandatory.size() == 1) {
        CHECK(mandatory[0].rule == PromotionRule::Mandatory);
        CHECK(!mandatory[0].nonpromote_move.has_value());
    }

    // 規則の確認: 強制成りの歩には、Core の擬似合法手の段階で成らない手が無い
    const auto pseudo = shogi::generate_pseudo_legal_moves(shogi::Position::from_sfen(kMandatoryPosition));
    int plain_to_last_rank = 0;
    for (const shogi::Move& move : pseudo) {
        if (!move.is_drop() && !move.promote && move.to.rank == 1 && move.to.file == 3) {
            ++plain_to_last_rank;
        }
    }
    CHECK(plain_to_last_rank == 0);
}

/*
{
  "責務": {
    "test_delta": "銀の成りの前後の機能差（PromotionDelta）を手で数えた値と比べる"
  },
  "処理": [
    "1: 機動力の増減を見る",
    "2: 失う利き（銀の斜め後ろ）を見る",
    "3: 玉への増分と生存を見る"
  ]
}
*/
void test_delta() {
    const shogi::Position position = shogi::Position::from_sfen(kSilverPosition);
    const auto candidates = promotion_candidates(position);
    const auto target = candidate_to(candidates, 5, 3);
    CHECK(target.has_value());
    if (!target) {
        return;
    }
    const PromotionDeltaFeatures delta = promotion_delta_features(position, *target);
    // 銀の移動先は前3・後斜め2（to を除く）。成ると金の動きで、増えるのは (5,2),(4,2),(6,2),(5,4)
    CHECK(delta.mobility_gain == 4.0);
    // 失うのは銀の後ろ斜めの利き (4,5),(6,5)
    CHECK(delta.lost_native_movement == 2.0);
    CHECK(delta.control_gain == 2.0);
    CHECK(delta.tactical_gain == 0.0);
    // 玉 (5,1) の周囲に入るのは (5,2),(4,2),(6,2)
    CHECK(delta.king_pressure_gain == 3.0);
    // 成駒の移動先 (5,3) は敵の利きに入らない
    CHECK(delta.survival_gain == 1.0);
}

/*
{
  "責務": {
    "test_corridor": "侵入路・潜在（Potential）の指標を手で数えた値と比べる"
  },
  "処理": [
    "1: 1手の侵入路の到達数と敵陣の数を見る",
    "2: 安全な侵入点から Potential の指標を見る",
    "3: 味方の支えを動く駒を除いて数えることを見る"
  ]
}
*/
void test_corridor() {
    const shogi::Position position = shogi::Position::from_sfen(kSilverPosition);
    const CorridorFeatures one = promotion_corridor_features(position, shogi::Square{5, 4}, 1);
    // 銀の1手の移動先は5つ。そのうち敵陣（3段目）は3つ、敵の利きに入らないので安全な侵入点も3つ
    CHECK(one.reachable_squares == 5);
    CHECK(one.zone_squares == 3);
    CHECK(one.safe_entry_points == 3);
    CHECK(one.forced_promotion_squares == 0);
    CHECK(one.defended_squares == 0);
    CHECK(one.sacrifice_required_squares == 0);
    CHECK(one.blocked_squares == 0);
    CHECK(promotion_potential_probability(one) == 1.0);

    CorridorFeatures none;
    CHECK(promotion_potential_probability(none) == 0.0);

    // 金 (6,2) が銀の到達先 (6,3) を支える。動く銀自身の利きは数えない
    const shogi::Position supported = shogi::Position::from_sfen(kSupportedSilverPosition);
    const CorridorFeatures support = promotion_corridor_features(supported, shogi::Square{5, 4}, 1);
    CHECK(support.defended_squares == 1);
    // 敵陣（2段目）にある自分の金は、侵入路を塞ぐ
    CHECK(support.blocked_squares == 1);

    bool rejected = false;
    try {
        (void)promotion_corridor_features(position, shogi::Square{5, 4}, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

/*
{
  "責務": {
    "test_wave": "成りの波（PromotionWave）の入力を手で数えた値と比べる"
  },
  "処理": [
    "1: 銀2枚が敵陣の同じ2マスへ届くことを重なりとして見る",
    "2: 敵の歩が1マスの利きを持つと、その重なりが守備駒の過負荷になることを見る",
    "3: 1駒・候補なし・地平線 0 の場合を見る"
  ]
}
*/
void test_wave() {
    /* 期待値は1手の侵入路で数える（Standard の地平線は既定で4手のため、ここでは1手に固定する） */
    PromotionPreference preference = make_preset(Preset::Standard);
    preference.potential_horizon = 1;

    /* 銀 (5,4) と (6,4) は、ともに敵陣の (5,3) と (6,3) へ届く。敵の利きは無い */
    const shogi::Position pair = shogi::Position::from_sfen("4k4/9/9/3SS4/9/9/9/9/4K4 b - 1");
    const WaveFeatures two = promotion_wave_features(pair, promotion_candidates(pair), preference);
    CHECK(two.viable_candidates == 2);
    CHECK(two.corridor_overlap == 2);
    CHECK(two.defender_overload == 0);
    CHECK(two.chain_synergy == 1.0);

    /* 敵の歩 (5,2) は (5,3) を利きに入れる。重なり2のうち1マスが守備駒の過負荷になる */
    const shogi::Position guarded = shogi::Position::from_sfen("4k4/4p4/9/3SS4/9/9/9/9/4K4 b - 1");
    const WaveFeatures pressed = promotion_wave_features(guarded, promotion_candidates(guarded), preference);
    CHECK(pressed.viable_candidates == 2);
    CHECK(pressed.corridor_overlap == 2);
    CHECK(pressed.defender_overload == 1);
    CHECK(pressed.chain_synergy == 1.0);

    /* 銀1枚では重なりが無く、比も 0 になる */
    const shogi::Position single = shogi::Position::from_sfen(kSilverPosition);
    const WaveFeatures one = promotion_wave_features(single, promotion_candidates(single), preference);
    CHECK(one.viable_candidates == 1);
    CHECK(one.corridor_overlap == 0);
    CHECK(one.chain_synergy == 0.0);

    /* 候補が無ければ全て 0 */
    const WaveFeatures none = promotion_wave_features(shogi::Position::startpos(), {}, preference);
    CHECK(none.viable_candidates == 0);
    CHECK(none.corridor_overlap == 0);
    CHECK(none.chain_synergy == 0.0);

    /* 地平線が 0 の場合は侵入路の検査で invalid_argument になる */
    PromotionPreference bad = preference;
    bad.potential_horizon = 0;
    bool rejected = false;
    try {
        (void)promotion_wave_features(single, promotion_candidates(single), bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

/*
{
  "責務": {
    "test_pressure": "成りの圧力（PromotionPressure）の入力を手で数えた値と比べる"
  },
  "処理": [
    "1: 安全な侵入点の割合を見る",
    "2: 成った後に利きが入る敵陣のマス数と増分を見る",
    "3: 代わりの脅しの数を見る"
  ]
}
*/
void test_pressure() {
    const shogi::Position position = shogi::Position::from_sfen(kSilverPosition);
    const auto candidates = promotion_candidates(position);
    const auto target = candidate_to(candidates, 5, 3);
    CHECK(target.has_value());
    if (!target) {
        return;
    }
    const CorridorFeatures corridor = promotion_corridor_features(position, target->from, 1);
    const PressureFeatures pressure = promotion_pressure_features(position, *target, corridor, candidates.size());
    CHECK(pressure.threat_credibility == 1.0);
    // 成る前の銀は敵陣3マスに利く。成った後は (5,2),(4,2),(6,2),(4,3),(6,3) の5マス
    CHECK(pressure.opponent_defense_cost == 5.0);
    CHECK(pressure.territory_gain == 2.0);
    // 同じ局面の他の成り候補は (4,3) と (6,3) の2つ
    CHECK(pressure.alternative_threats == 2.0);
}

/*
{
  "責務": {
    "test_utility_terms": "成る手と成らない手の PromotionUtility の各項を検査する"
  },
  "処理": [
    "1: 成る手の実現価値・生存・罠を見る",
    "2: 成らない手の成り機会を、移動後の位置から作ることを見る",
    "3: 強制成りの成らない側が0であることを見る"
  ]
}
*/
void test_utility_terms() {
    const shogi::Position position = shogi::Position::from_sfen(kSilverPosition);
    const auto candidates = promotion_candidates(position);
    const auto target = candidate_to(candidates, 5, 3);
    CHECK(target.has_value());
    if (!target) {
        return;
    }
    const PromotionPreference preference = make_preset(Preset::Standard);

    const PromotionUtilityTerms promote = promotion_utility_terms(position, *target, candidates, preference, true);
    CHECK(promote.realized == realized_promotion_value(PromotedKind::PromotedSilver, preference));
    CHECK(promote.survival_probability == 1.0);
    CHECK(promote.trap_risk == 0.0);
    CHECK(promote.overextension == 0.0);
    // 成駒 (5,3) の移動先に、他の候補 (4,3)(6,3) が入るので連鎖は2
    CHECK(promote.chain == promotion_chain(2.0, preference));
    CHECK(promote.potential == 0.0);

    // 成らない手は、移動先 (5,3) の銀の侵入路（horizon は preference）で Potential を作る
    const PromotionUtilityTerms plain = promotion_utility_terms(position, *target, candidates, preference, false);
    CHECK(plain.realized == 0.0);
    const shogi::Position after = after_move_for_mover(position, *target->nonpromote_move);
    const double expected = promotion_potential(promotion_potential_probability(promotion_corridor_features(
                                                    after, shogi::Square{5, 3}, preference.potential_horizon)),
                                                preference);
    CHECK(plain.potential == expected);

    // 強制成りの候補（成らない手なし）の成らない側は0
    const auto mandatory = promotion_candidates(shogi::Position::from_sfen(kMandatoryPosition));
    CHECK(mandatory.size() == 1);
    if (mandatory.size() == 1) {
        const PromotionUtilityTerms none = promotion_utility_terms(shogi::Position::from_sfen(kMandatoryPosition),
                                                                   mandatory[0], mandatory, preference, false);
        CHECK(none.potential == 0.0);
    }

    // 手番は指し手の側（先手）に戻っている
    CHECK(after.side_to_move() == shogi::Color::Black);
}

/*
{
  "責務": {
    "test_decision": "固定条件の着手決定（取消・予算・終局・強制成り・先後反転・決定性）を検査する"
  },
  "処理": [
    "1: 終局と取消と予算の停止理由を見る",
    "2: 強制成りが trace で区別されることを見る",
    "3: 後手番で成り候補が出ることを見る",
    "4: 同じ入力で同じ結果になることを見る"
  ]
}
*/
void test_decision() {
    // 終局の局面は着手を返さない
    {
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kMatePosition), base_request());
        CHECK(decision.stop_reason == MeiStopReason::Terminal);
        CHECK(!decision.move.has_value());
        CHECK(decision.trace.empty());
    }

    // 取消要求が来たら、評価を始めずに止める
    {
        MeiDecisionRequest request = base_request();
        request.is_cancelled = [] { return true; };
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kSilverPosition), request);
        CHECK(decision.stop_reason == MeiStopReason::Cancelled);
        CHECK(!decision.move.has_value());
        CHECK(decision.trace.empty());
    }

    // 1候補後に取消なら、評価済みの最善の手を返す
    {
        MeiDecisionRequest request = base_request();
        int calls = 0;
        request.is_cancelled = [&calls] { return ++calls > 1; };
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kSilverPosition), request);
        CHECK(decision.stop_reason == MeiStopReason::Cancelled);
        CHECK(decision.trace.size() == 1);
        CHECK(decision.move.has_value());
    }

    // 予算が足りなければ BudgetExhausted
    {
        MeiDecisionRequest request = base_request();
        request.candidate_budget = 1;
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kSilverPosition), request);
        CHECK(decision.stop_reason == MeiStopReason::BudgetExhausted);
        CHECK(decision.trace.size() == 1);
        CHECK(decision.move.has_value());
    }

    // 銀の成り候補は任意の成り判断として記録される（強制ではない）
    {
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kSilverPosition), base_request());
        CHECK(decision.stop_reason == MeiStopReason::Completed);
        CHECK(decision.move.has_value());
        const auto entry = find_trace(decision, "5d5c+");
        CHECK(entry.has_value());
        if (entry) {
            CHECK(entry->rule == PromotionRule::Optional);
            CHECK(!entry->mandatory);
            CHECK(entry->optional_decision);
            CHECK(entry->decision == PromotionDecision::Promote);
        }
        // 任意の成り判断は候補の組ごとに数える（3組）。成った数は trace の決定と一致する
        int promoted_in_trace = 0;
        for (const MeiTraceEntry& entry : decision.trace) {
            if (entry.optional_decision && entry.decision == PromotionDecision::Promote) {
                ++promoted_in_trace;
            }
        }
        CHECK(decision.counters.opportunities == 3);
        CHECK(decision.counters.optional_decisions == 3);
        CHECK(decision.counters.optional_promotions == static_cast<std::uint64_t>(promoted_in_trace));
    }

    // 強制成りは mandatory として区別し、任意の判断の母数に入れない
    {
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kMandatoryPosition), base_request());
        const auto entry = find_trace(decision, "3b3a+");
        CHECK(entry.has_value());
        if (entry) {
            CHECK(entry->rule == PromotionRule::Mandatory);
            CHECK(entry->mandatory);
            CHECK(!entry->optional_decision);
            CHECK(entry->decision == PromotionDecision::Promote);
        }
        CHECK(decision.counters.optional_decisions == 0);
        CHECK(decision.counters.optional_promotions == 0);
    }

    // 後手番でも成り候補が出る（先後反転）
    {
        const MeiDecision decision = decide_fixed(shogi::Position::from_sfen(kWhiteSilverPosition), base_request());
        CHECK(decision.stop_reason == MeiStopReason::Completed);
        const auto entry = find_trace(decision, "5f5g+");
        CHECK(entry.has_value());
        if (entry) {
            CHECK(entry->rule == PromotionRule::Optional);
        }
    }

    // 同じ入力なら同じ結果
    {
        const MeiDecision first = decide_fixed(shogi::Position::from_sfen(kSilverPosition), base_request());
        const MeiDecision second = decide_fixed(shogi::Position::from_sfen(kSilverPosition), base_request());
        CHECK(first.move.has_value() && second.move.has_value());
        if (first.move && second.move) {
            CHECK(shogi::move_to_usi(*first.move) == shogi::move_to_usi(*second.move));
        }
        CHECK(first.trace.size() == second.trace.size());
    }

    // 不正な入力は例外
    {
        MeiDecisionRequest request = base_request();
        request.candidate_budget = 0;
        bool rejected = false;
        try {
            (void)decide_fixed(shogi::Position::from_sfen(kSilverPosition), request);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        CHECK(rejected);
    }
    {
        MeiDecisionRequest request = base_request();
        request.win_value = nullptr;
        bool rejected = false;
        try {
            (void)decide_fixed(shogi::Position::from_sfen(kSilverPosition), request);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        CHECK(rejected);
    }
}

/*
{
  "責務": {
    "test_registry": "3プリセットの Registry 登録と重複の拒否を検査する"
  },
  "処理": [
    "1: 3つの個体が登録されることを見る",
    "2: 同じ版の再登録が拒否されることを見る"
  ]
}
*/
void test_registry() {
    kadoka::best::ParticipantRegistry registry;
    register_mei_presets(registry, "test-v1");
    CHECK(registry.participants().size() == 3);
    for (const auto& [id, participant] : registry.participants()) {
        CHECK(participant.family == "mei");
        CHECK(participant.model_version == "test-v1");
        CHECK(registry.find(participant.id) != nullptr);
    }

    bool rejected = false;
    try {
        register_mei_presets(registry, "test-v1");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

// 後手の金(5b)の利きに入らない3段目の成駒2枚（と金 7c と竜 6c）と、離れた成銀 1c
const char* kChainPosition = "4k4/9/2+R+P4+S/9/9/9/9/9/4K4 b - 1";
// 先手の歩(5d)の成りを、後手の打ち歩で塞ぐ
const char* kBlockPosition = "4k4/9/9/4P4/9/9/9/9/4K4 w p 1";

/*
{
  "責務": { "usi_move": "USI の手を、その局面の合法手として取り出す" },
  "引数": { "position": "局面", "text": "USI 表記" },
  "戻り値": { "move": "合法手" },
  "エラー": { "bad_optional_access": "合法手に無い場合" }
}
*/
shogi::Move usi_move(const shogi::Position& position, const char* text) {
    return shogi::move_from_usi(position, text).value();
}

/*
{
  "責務": { "test_census": "成駒・侵入・連鎖の数を手で数えた値と比べる" },
  "処理": [
    "1: 支え合う成駒2枚と孤立した1枚を数える",
    "2: 後手番の側と平手は0になることを見る",
    "3: identity metrics への加算を見る"
  ]
}
*/
void test_census() {
    const shogi::Position position = shogi::Position::from_sfen(kChainPosition);
    const PromotionCensus census = promotion_census(position, shogi::Color::Black);
    CHECK(census.promoted_pieces == 3);
    CHECK(census.zone_pieces == 3);
    CHECK(census.promoted_zone_pieces == 3);
    // 竜(7c)と と金(6c) は互いに利く。成銀(1c) は と金にも竜の横利き（間の駒で遮られる）にも届かない
    CHECK(census.support_links == 2);
    CHECK(census.longest_chain == 2);
    const PromotionCensus start = promotion_census(shogi::Position::startpos(), shogi::Color::White);
    CHECK(start.promoted_pieces == 0 && start.zone_pieces == 0 && start.longest_chain == 0);

    IdentityCounters counters;
    record_census(counters, census);
    record_census(counters, start);
    CHECK(counters.zone_occupancy_plies == 1);
    CHECK(counters.promotion_chains == 1);
}

/*
{
  "責務": { "test_wave_gain": "波の増分は正規化され、減少は0になることを検査する" },
  "処理": [
    "1: 増分を手計算の値と比べる",
    "2: 減少が0になることを見る",
    "3: 効用に波の項が足されることを見る"
  ]
}
*/
void test_wave_gain() {
    const PromotionPreference preference = make_preset(Preset::Standard);
    const WaveFeatures before{1, 0, 0, 0.0};
    const WaveFeatures after{2, 18, 9, 0.0};
    // (2 + 27/27 - 1) * 0.6
    CHECK(std::abs(promotion_wave_gain(before, after, preference) - 1.2) < 1e-12);
    CHECK(promotion_wave_gain(after, before, preference) == 0.0);
    PromotionUtilityTerms terms;
    terms.wave = 1.5;
    CHECK(promotion_utility(terms) == 1.5);
}

/*
{
  "責務": { "test_anti": "妨害の応手の判定と exploiter の選択を検査する" },
  "処理": [
    "1: 歩を打って成り先を塞ぐ手を判定する",
    "2: 関係ない手は妨げないことを見る",
    "3: exploiter が点のある手を返し、成れる駒が無ければ返さないことを見る"
  ]
}
*/
void test_anti() {
    const shogi::Position position = shogi::Position::from_sfen(kBlockPosition);
    const PromotionPreference preference = make_preset(Preset::Standard);
    const auto block = usi_move(position, "P*5c");
    const AntiPromotionReplyFeatures features = anti_promotion_reply_features(position, block, preference);
    // 打った歩は先手の歩(5d)の利きに入るので、捨て駒の受けになる
    CHECK(features.interception);
    CHECK(!features.blockade);
    CHECK(!features.exchange_before_promotion);
    const AntiPromotionReplyFeatures quiet =
        anti_promotion_reply_features(position, usi_move(position, "5a4a"), preference);
    CHECK(anti_promotion_score(quiet) == 0.0);
    const auto chosen = choose_anti_promotion_move(position, preference);
    CHECK(chosen.has_value());
    if (chosen) {
        CHECK(anti_promotion_score(anti_promotion_reply_features(position, *chosen, preference)) > 0.0);
    }
    CHECK(
        !choose_anti_promotion_move(shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1"), preference).has_value());
}

/*
{
  "責務": { "test_tags": "指した手からデータセットのタグの事実を作ることを検査する" },
  "処理": [
    "1: 安全な成りは成功と生存になることを見る",
    "2: 取られる成りは即時の取り返しになることを見る",
    "3: 塞ぐ打ち歩は妨害の応手になることを見る"
  ]
}
*/
void test_tags() {
    const PromotionPreference preference = make_preset(Preset::Standard);
    const TagFacts safe = promotion_tag_facts(shogi::Position::from_sfen(kPawnPosition),
                                              usi_move(shogi::Position::from_sfen(kPawnPosition), "5d5c+"), preference);
    CHECK(safe.opportunity && safe.promote_pair && safe.delta_present);
    CHECK(safe.successful_entry && !safe.failed_entry);
    CHECK(safe.surviving_promotion && !safe.immediate_recapture);
    CHECK(!safe.promotion_chain && !safe.anti_promotion_response);

    const shogi::Position guarded = shogi::Position::from_sfen("4k4/3g5/9/4P4/9/9/9/9/4K4 b - 1");
    const TagFacts taken = promotion_tag_facts(guarded, usi_move(guarded, "5d5c+"), preference);
    CHECK(taken.immediate_recapture && !taken.surviving_promotion && taken.failed_entry);

    const shogi::Position drop = shogi::Position::from_sfen(kBlockPosition);
    const TagFacts block = promotion_tag_facts(drop, usi_move(drop, "P*5c"), preference);
    CHECK(block.anti_promotion_response);
    CHECK(!block.delta_present);
}

/*
{
  "責務": { "test_pure_registry": "Pure参照5種の登録と、Pure参照の重みで着手できることを検査する" },
  "処理": ["1: 5個体の登録を見る", "2: 同じ版の再登録を拒否する", "3: 波の重み0でも決定できることを見る"]
}
*/
void test_pure_registry() {
    kadoka::best::ParticipantRegistry registry;
    register_mei_presets(registry, "test-v1");
    register_mei_pure_references(registry, "test-v1");
    CHECK(registry.participants().size() == 8);
    bool rejected = false;
    try {
        register_mei_pure_references(registry, "test-v1");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
    MeiDecisionRequest request = base_request();
    request.preference = make_pure_reference(PureReference::PromotionPreferenceV1);
    CHECK(decide_fixed(shogi::Position::from_sfen(kSilverPosition), request).move.has_value());
}

} // namespace

int main() {
    test_candidates();
    test_delta();
    test_corridor();
    test_wave();
    test_pressure();
    test_utility_terms();
    test_decision();
    test_registry();
    test_census();
    test_wave_gain();
    test_anti();
    test_tags();
    test_pure_registry();
    if (failures != 0) {
        std::cerr << failures << " mei_core checks failed\n";
        return 1;
    }
    std::cout << "mei_core_test: all checks passed\n";
    return 0;
}
