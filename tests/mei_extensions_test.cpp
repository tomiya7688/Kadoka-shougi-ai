#include "kadoka/best/participant_registry.hpp"
#include "kadoka/mei/mei_decision.hpp"
#include "kadoka/mei/mei_extensions.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::mei;
namespace shogi = kadoka::shogi;

int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗を数えて場所を出す" },
  "引数": { "ok": "条件", "what": "条件の文字列", "line": "行番号" },
  "戻り値": { "なし": "失敗数を更新する" }
}
*/
void check(bool ok, const char* what, int line) {
    if (!ok) {
        ++failures;
        std::cerr << "FAILED line " << line << ": " << what << '\n';
    }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

const char* kSilver = "4k4/9/9/4S4/9/9/9/9/4K4 b - 1";
const char* kMandatory = "4k4/6P2/9/9/9/9/9/9/4K4 b - 1";

/*
{
  "責務": { "parse": "SFEN と USI の手を読み、手を返す" },
  "引数": { "position": "局面", "usi": "合法手の USI 表記" },
  "戻り値": { "move": "一致する合法手" },
  "エラー": { "runtime_error": "合法手に無い場合" }
}
*/
shogi::Move parse(const shogi::Position& position, const std::string& usi) {
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (shogi::move_to_usi(move) == usi) {
            return move;
        }
    }
    throw std::runtime_error("not legal: " + usi);
}

/*
{
  "責務": { "rejects": "呼び出しが invalid_argument を投げるかを返す" },
  "引数": { "call": "呼び出し" },
  "戻り値": { "rejected": "投げたら true" }
}
*/
template <typename Call> bool rejects(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_utility_wiring": "侵入路・圧力・波が効用へ入り、Pure参照が値を持つことを検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_utility_wiring() {
    const auto position = shogi::Position::from_sfen(kSilver);
    const auto candidates = promotion_candidates(position);
    const auto preference = make_preset(Preset::Standard);
    const auto terms = promotion_utility_terms(position, candidates.front(), candidates, preference, true);
    const auto corridor = promotion_corridor_features(position, candidates.front().from, preference.potential_horizon);
    CHECK(terms.pressure ==
          promotion_pressure(promotion_pressure_features(position, candidates.front(), corridor, candidates.size()),
                             preference));
    CHECK(terms.pressure > 0.0);

    const auto pair = shogi::Position::from_sfen("4k4/9/9/3SS4/9/9/9/9/4K4 b - 1");
    const auto plain = plain_move_utility_terms(pair, parse(pair, "5i5h"), preference);
    CHECK(plain.wave > 0.0);
    CHECK(plain.wave ==
          promotion_wave(promotion_wave_features(pair, promotion_candidates(pair), preference), preference));

    const auto reference = make_pure_reference(PureReference::PromotionCorridorV1);
    double total = 0.0;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        total += std::abs(promotion_preference_bonus(position, move, reference));
    }
    CHECK(total > 0.0);

    const auto& first = candidates.front().promote_move;
    CHECK(promotion_preference_bonus(position, first, preference) == preference.lambda * promotion_utility(terms));
}

/*
{
  "責務": { "test_anti": "妨害の各特徴と、妨害を選ぶ学習相手を手で作った局面で検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_anti() {
    const auto drop = shogi::Position::from_sfen("4k4/9/9/4S4/9/9/9/9/4K4 w p 1");
    const auto block = anti_promotion_reply_features(drop, parse(drop, "P*5c"));
    CHECK(block.blockade && block.interception && !block.exchange_before_promotion);

    const auto gold = shogi::Position::from_sfen("4k4/9/4g4/4S4/9/9/9/9/4K4 w - 1");
    const auto exchange = anti_promotion_reply_features(gold, parse(gold, "5c5d"));
    CHECK(exchange.exchange_before_promotion && exchange.closes_corridor && !exchange.blockade);

    const auto rook = shogi::Position::from_sfen("4k4/9/9/4S4/9/9/9/9/4K4 w r 1");
    CHECK(anti_promotion_reply_features(rook, parse(rook, "R*5e")).king_counterattack);

    const auto trap = shogi::Position::from_sfen("4k4/9/4+S4/9/9/9/9/9/4K4 w g 1");
    CHECK(anti_promotion_reply_features(trap, parse(trap, "G*5b")).traps_promoted_piece);

    const auto selected = select_anti_mei_move(gold);
    CHECK(selected.has_value());
    double best = 0.0;
    for (const auto& move : shogi::generate_legal_moves(gold)) {
        best = std::max(best, anti_promotion_score(anti_promotion_reply_features(gold, move)));
    }
    CHECK(best > 0.0);
    CHECK(anti_promotion_score(anti_promotion_reply_features(gold, *selected)) == best);

    const auto weighted = select_anti_mei_move(gold, [](const shogi::Position& next, shogi::Color) {
        return next.at(shogi::Square{4, 1}).empty() ? 0.0 : 1000.0;
    });
    CHECK(weighted && weighted->to == (shogi::Square{4, 1}));
}

/*
{
  "責務": { "test_component": "再利用部品の往復と不正入力の拒否を検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_component() {
    for (const Preset preset : {Preset::Light, Preset::Standard, Preset::Obsessed}) {
        const std::string text = format_preference_component(make_preset(preset));
        CHECK(format_preference_component(parse_preference_component(text)) == text);
    }
    const std::string text = format_preference_component(make_preset(Preset::Standard));
    CHECK(rejects([&] { (void)parse_preference_component(text + ";unknown=1"); }));
    CHECK(rejects([&] { (void)parse_preference_component(text + ";lambda=1"); }));
    CHECK(rejects([&] { (void)parse_preference_component(text.substr(text.find(';') + 1)); }));
    CHECK(rejects([&] { (void)parse_preference_component("lambda=x" + text.substr(text.find(';'))); }));
    CHECK(rejects([&] { (void)parse_preference_component("lambda=-1" + text.substr(text.find(';'))); }));
}

/*
{
  "責務": { "test_advice_and_detail": "専門家の助言と詳細表示のJSONを検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_advice_and_detail() {
    const auto preference = make_preset(Preset::Standard);
    const auto position = shogi::Position::from_sfen(kSilver);
    const auto advice = advise_promotions(position, preference);
    CHECK(advice.size() == 3);
    for (const auto& item : advice) {
        CHECK(item.recommendation.optional_decision);
        CHECK((item.recommendation.decision == PromotionDecision::Promote) ==
              (item.promote_bonus >= item.nonpromote_bonus - preference.epsilon_promotion));
    }
    const auto forced = advise_promotions(shogi::Position::from_sfen(kMandatory), preference);
    CHECK(!forced.empty() && forced.front().recommendation.mandatory && forced.front().nonpromote_bonus == 0.0);

    const std::string json = position_detail_json(position, preference, IdentityCounters{});
    for (const char* key : {"\"candidates\"", "\"promotion_utility\"", "\"mandatory\":false", "\"p_within_k\"",
                            "\"promote_value\"", "\"nonpromote_value\"", "\"optional_promotion_rate\""}) {
        CHECK(json.find(key) != std::string::npos);
    }
    const auto promoted = shogi::Position::from_sfen("4k4/9/4+S4/9/9/9/9/9/4K4 b - 1");
    CHECK(position_detail_json(promoted, preference, IdentityCounters{}).find("\"file\":5,\"rank\":3") !=
          std::string::npos);
}

/*
{
  "責務": { "test_dataset": "学習データのタグと JSON 行を検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_dataset() {
    const auto preference = make_preset(Preset::Standard);
    const auto position = shogi::Position::from_sfen(kSilver);
    const auto move = parse(position, "5d5c+");
    const TagFacts alone = promotion_tag_facts(position, move, preference);
    CHECK(alone.opportunity && alone.promote_pair && alone.delta_present && alone.corridor_present);
    CHECK(alone.successful_entry && !alone.failed_entry && !alone.surviving_promotion);
    // 後手が金を打ち、成った銀を守りの無い状態で攻める
    const auto armed = shogi::Position::from_sfen("4k4/9/9/4S4/9/9/9/9/4K4 b g 1");
    const auto first = parse(armed, "5d5c+");
    const TagFacts replied = promotion_tag_facts(armed, first, preference, parse(armed.after_move(first), "G*5b"));
    CHECK(replied.surviving_promotion && !replied.immediate_recapture && replied.anti_promotion_response);

    const auto guarded = shogi::Position::from_sfen("4k4/4g4/9/4S4/9/9/9/9/4K4 b - 1");
    const auto entry = parse(guarded, "5d5c+");
    const TagFacts taken = promotion_tag_facts(guarded, entry, preference, parse(guarded.after_move(entry), "5b5c"));
    CHECK(taken.failed_entry && taken.immediate_recapture && !taken.surviving_promotion);

    const std::string record = promotion_dataset_record(position, move, preference);
    CHECK(record.find("\"move\":\"5d5c+\",\"pair\":\"5d5c\"") != std::string::npos);
    CHECK(record.find(std::string(dataset_tag_name(DatasetTag::PromotePair))) != std::string::npos);
    shogi::Move illegal = move;
    illegal.to = shogi::Square{1, 1};
    CHECK(rejects([&] { (void)promotion_tag_facts(position, illegal, preference); }));
}

/*
{
  "責務": { "test_pure_registry": "Pure参照5種の登録と重複の拒否を検査する" },
  "戻り値": { "なし": "失敗は check が数える" }
}
*/
void test_pure_registry() {
    kadoka::best::ParticipantRegistry registry;
    register_mei_presets(registry, "test-v1");
    register_mei_pure_references(registry, "test-v1");
    CHECK(registry.participants().size() == 8);
    CHECK(rejects([&] { register_mei_pure_references(registry, "test-v1"); }));
}

} // namespace

/*
{
  "責務": { "main": "全検査を実行し、失敗があれば1を返す" },
  "戻り値": { "code": "0 は成功" }
}
*/
int main() {
    test_utility_wiring();
    test_anti();
    test_component();
    test_advice_and_detail();
    test_dataset();
    test_pure_registry();
    if (failures != 0) {
        std::cerr << failures << " mei_extensions checks failed\n";
        return 1;
    }
    std::cout << "mei_extensions_test: all checks passed\n";
    return 0;
}
