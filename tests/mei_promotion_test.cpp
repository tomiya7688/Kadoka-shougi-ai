#include "kadoka/mei/mei_promotion.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::mei;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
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
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差以下かを返す"
  ],
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容差"
  },
  "戻り値": {
    "bool": "許容差以内ならtrue"
  }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_throws_invalid": "関数が invalid_argument を投げることを確認する"
  },
  "処理": [
    "1: 関数を実行する",
    "2: invalid_argument が投げられなければ失敗にする"
  ],
  "引数": {
    "action": "実行する処理",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, message);
}

/*
{
  "責務": {
    "test_presets": "プリセットの検査済みの値と棋風の順序（LIGHT < STANDARD < OBSESSED）を検証する"
  },
  "処理": [
    "1: 各プリセットを作る",
    "2: lambda と epsilon の単調性を確認する",
    "3: 名前を確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_presets() {
    const auto light = make_preset(Preset::Light);
    const auto standard = make_preset(Preset::Standard);
    const auto obsessed = make_preset(Preset::Obsessed);
    check(light.lambda < standard.lambda && standard.lambda < obsessed.lambda, "lambda は LIGHT < STANDARD < OBSESSED");
    check(light.epsilon_promotion < standard.epsilon_promotion &&
              standard.epsilon_promotion < obsessed.epsilon_promotion,
          "epsilon は成りを優先する幅として LIGHT < STANDARD < OBSESSED");
    check(preset_name(Preset::Standard) == "STANDARD", "プリセット名");
    check(preset_name(Preset::Obsessed) == "OBSESSED", "プリセット名");
}

/*
{
  "責務": {
    "test_piece_values": "成駒の種類ごとに実現価値が分かれ、竜・馬が大きいことを検証する"
  },
  "処理": [
    "1: 6種の重みを取る",
    "2: と金と成銀が同じでないことを確認する",
    "3: 竜と馬が他より大きいことを確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_piece_values() {
    const auto standard = make_preset(Preset::Standard);
    const double tokin = realized_promotion_value(PromotedKind::Tokin, standard);
    const double silver = realized_promotion_value(PromotedKind::PromotedSilver, standard);
    const double dragon = realized_promotion_value(PromotedKind::Dragon, standard);
    const double horse = realized_promotion_value(PromotedKind::Horse, standard);
    check(!near(tokin, silver), "成駒は同価値ではない");
    check(dragon > tokin && dragon > silver && horse > tokin, "竜と馬は重く見る");
}

/*
{
  "責務": {
    "test_promotion_delta": "成る前後の機能差（銀の利き喪失を含む）が正しく引かれることを検証する"
  },
  "処理": [
    "1: 増分と失う利きを入れる",
    "2: 増分の和から失う利きを引いた値を確認する",
    "3: 非有限の入力を拒否することを確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_promotion_delta() {
    PromotionDeltaFeatures silver_features;
    silver_features.mobility_gain = 1.0;
    silver_features.king_pressure_gain = 0.5;
    silver_features.lost_native_movement = 2.0;
    check(near(promotion_delta(silver_features), -0.5), "銀の成りは失う利きで減点される");

    PromotionDeltaFeatures bad;
    bad.control_gain = std::nan("");
    expect_throws_invalid([&] { (void)promotion_delta(bad); }, "非有限の入力は拒否");
}

/*
{
  "責務": {
    "test_corridor_and_potential": "侵入路と成り機会が、安全な侵入と遮断に応じて評価されることを検証する"
  },
  "処理": [
    "1: 安全な侵入の多い侵入路と遮断の多い侵入路を比べる",
    "2: 成り機会の確率の丸めを確認する",
    "3: 負の件数を拒否する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_corridor_and_potential() {
    const auto standard = make_preset(Preset::Standard);
    CorridorFeatures open;
    open.reachable_squares = 4;
    open.safe_entry_points = 2;
    CorridorFeatures blocked;
    blocked.reachable_squares = 4;
    blocked.blocked_squares = 3;
    blocked.sacrifice_required_squares = 1;
    check(promotion_corridor(open, standard) > promotion_corridor(blocked, standard),
          "安全な侵入路は遮断された侵入路より高い");

    check(near(promotion_potential(1.5, standard), standard.potential_weight), "確率は1で丸める");
    check(near(promotion_potential(-0.5, standard), 0.0), "確率は0で丸める");

    CorridorFeatures negative;
    negative.reachable_squares = -1;
    expect_throws_invalid([&] { (void)promotion_corridor(negative, standard); }, "負の件数は拒否");
}

/*
{
  "責務": {
    "test_pressure_activity_survival_chain": "圧力・活動・生存・連鎖・過伸びの各項の値と拒否条件を検証する"
  },
  "処理": [
    "1: 各項を標準の重みで計算する",
    "2: 生存確率の丸めを確認する",
    "3: 範囲外の入力を拒否する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_pressure_activity_survival_chain() {
    const auto standard = make_preset(Preset::Standard);
    PressureFeatures pressure;
    pressure.threat_credibility = 0.5;
    pressure.alternative_threats = 1.0;
    check(near(promotion_pressure(pressure, standard), 1.5 * standard.pressure_weight), "圧力の和");

    ActivityFeatures activity;
    activity.mobility = 2.0;
    activity.king_pressure = 1.0;
    check(near(promoted_activity(activity, standard), 3.0 * standard.activity_weight), "活動の和");

    check(near(promotion_survival(2.0), 1.0), "生存確率は1で丸める");
    check(near(promotion_chain(-1.0, standard), 0.0), "負の連鎖は0");
    check(near(promotion_chain(2.0, standard), 2.0 * standard.chain_weight), "連鎖の重み");
    check(near(promotion_overextension(2, standard), 2.0 * standard.overextension_weight), "過伸びの罰");

    expect_throws_invalid([&] { (void)promotion_pressure(PressureFeatures{.threat_credibility = 2.0}, standard); },
                          "信憑性は0〜1");
    expect_throws_invalid([&] { (void)promotion_overextension(-1, standard); }, "負の動けない駒数は拒否");
}

/*
{
  "責務": {
    "test_wave_and_utility": "成りの波・PromotionUtility・MeiValue の式と生存の効果を検証する"
  },
  "処理": [
    "1: 波の和を確認する",
    "2: PromotionUtility の式（生存で実現価値を残す・罰を引く）を確認する",
    "3: lambda による MeiValue を確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_wave_and_utility() {
    const auto standard = make_preset(Preset::Standard);
    WaveFeatures wave;
    wave.viable_candidates = 2;
    wave.corridor_overlap = 1;
    wave.defender_overload = 1;
    wave.chain_synergy = 0.5;
    check(near(promotion_wave(wave, standard), 4.5 * standard.wave_weight), "波の和");

    PromotionUtilityTerms terms;
    terms.realized = 2.0;
    terms.potential = 0.5;
    terms.activity = 1.0;
    terms.survival_probability = 0.5;
    terms.chain = 0.25;
    terms.overextension = 0.5;
    terms.trap_risk = 0.25;
    // 2 + 0.5 + 1 + 0.5*2 + 0.25 - 0.5 - 0.25
    check(near(promotion_utility(terms), 4.0), "PromotionUtility の式");

    const double value = mei_value(10.0, 4.0, 1.5, standard);
    check(near(value, 10.0 + standard.lambda * 4.0 - 1.5), "MeiValue = Win + lambda*Utility - Risk");
    expect_throws_invalid([&] { (void)mei_value(0.0, 0.0, -1.0, standard); }, "負の致命的危険は拒否");
    terms.survival_probability = 1.5;
    expect_throws_invalid([&] { (void)promotion_utility(terms); }, "生存確率は0〜1");
}

/*
{
  "責務": {
    "test_promotion_choice": "成り/不成の比較・許容差・強制成りの扱いを検証する"
  },
  "処理": [
    "1: None・Mandatory・Optional の決定を確認する",
    "2: 許容差の内外で Optional の決定が変わることを確認する",
    "3: 強制成りは任意の母数にならないことを確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_promotion_choice() {
    const auto standard = make_preset(Preset::Standard);
    const auto none = choose_promotion({1.0, 0.0, PromotionRule::None}, standard);
    check(none.decision == PromotionDecision::NonPromote && !none.optional_decision, "成れない手は不成");

    const auto forced = choose_promotion({0.0, 1.0, PromotionRule::Mandatory}, standard);
    check(forced.decision == PromotionDecision::Promote && forced.mandatory && !forced.optional_decision,
          "強制成りは任意の判断ではない");

    // 差が許容差の内側なら成る
    const auto near_equal = choose_promotion({0.98, 1.0, PromotionRule::Optional}, standard);
    check(near_equal.decision == PromotionDecision::Promote && near_equal.optional_decision,
          "許容差の内側なら成りを優先する");
    // 差が許容差より大きいなら不成
    const auto clearly_worse = choose_promotion({0.5, 1.0, PromotionRule::Optional}, standard);
    check(clearly_worse.decision == PromotionDecision::NonPromote, "明らかに悪い成りは不成");

    // 不成が優位な銀の例（成りで利きを失う）
    const auto silver_keep = choose_promotion({-0.2, 0.3, PromotionRule::Optional}, standard);
    check(silver_keep.decision == PromotionDecision::NonPromote, "不成が優位なら不成");

    expect_throws_invalid([&] { (void)choose_promotion({std::nan(""), 0.0, PromotionRule::Optional}, standard); },
                          "非有限の評価値は拒否");
}

/*
{
  "責務": {
    "test_identity_metrics": "identity metrics が成った回数ではなく任意の判断の割合で測られることを検証する"
  },
  "処理": [
    "1: 強制成りと任意の判断を記録する",
    "2: 任意の成り率を確認する",
    "3: 母数0の率が0であることを確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_identity_metrics() {
    const auto standard = make_preset(Preset::Standard);
    IdentityCounters counters;
    check(near(optional_promotion_rate(counters), 0.0), "母数0の成り率は0");

    record_choice(counters, choose_promotion({0.0, 1.0, PromotionRule::Mandatory}, standard), true);
    record_choice(counters, choose_promotion({1.0, 0.0, PromotionRule::Optional}, standard), true);
    record_choice(counters, choose_promotion({0.0, 1.0, PromotionRule::Optional}, standard), false);
    check(counters.opportunities == 2, "機会は2（強制成りを含む機会は1つ、任意の判断は2つ）");
    check(counters.optional_decisions == 2, "強制成りを母数に入れない");
    check(counters.optional_promotions == 1, "任意の判断で成った数");
    check(near(optional_promotion_rate(counters), 0.5), "任意の成り率");
}

/*
{
  "責務": {
    "test_pure_references": "Pure参照が指定した評価項だけを有効にすることを検証する"
  },
  "処理": [
    "1: 各参照の重みを取る",
    "2: 対応する項だけが1で他が0であることを確認する",
    "3: 名前を確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_pure_references() {
    const auto corridor = make_pure_reference(PureReference::PromotionCorridorV1);
    check(near(corridor.corridor_weight, 1.0) && near(corridor.chain_weight, 0.0) &&
              near(corridor.activity_weight, 0.0),
          "corridor 参照は corridor だけ有効");
    const auto chain = make_pure_reference(PureReference::PromotionChainV1);
    check(near(chain.chain_weight, 1.0) && near(chain.corridor_weight, 0.0), "chain 参照は chain だけ有効");
    check(pure_reference_name(PureReference::PromotionPreferenceV1) == "pure_promotion_preference_v1",
          "Pure参照の名前");
}

/*
{
  "責務": {
    "test_anti_promotion_and_tags": "Anti-Promotion exploiter の選択とデータタグの順序を検証する"
  },
  "処理": [
    "1: 妨害の強い応手を選ぶ",
    "2: 空の入力は empty を返すことを確認する",
    "3: タグの順序と名前を確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_anti_promotion_and_tags() {
    AntiPromotionReplyFeatures quiet;
    AntiPromotionReplyFeatures trap;
    trap.traps_promoted_piece = true;
    AntiPromotionReplyFeatures blockade;
    blockade.blockade = true;
    const std::vector<AntiPromotionReplyFeatures> replies = {quiet, blockade, trap};
    const auto selected = select_anti_promotion_reply(replies);
    check(selected.has_value() && *selected == 2, "成駒を罠にかける応手を選ぶ");
    check(!select_anti_promotion_reply(std::span<const AntiPromotionReplyFeatures>{}).has_value(),
          "応手が無ければ empty");

    TagFacts facts;
    facts.opportunity = true;
    facts.promote_pair = true;
    facts.anti_promotion_response = true;
    const auto tags = classify_dataset_tags(facts);
    check(tags.size() == 3 && tags[0] == DatasetTag::PromotionOpportunity && tags[1] == DatasetTag::PromotePair &&
              tags[2] == DatasetTag::AntiPromotionResponse,
          "タグは DatasetTag の順");
    check(dataset_tag_name(DatasetTag::PromotePair) == "promote_nonpromote_pair", "タグ名");
}

/*
{
  "責務": {
    "test_tokin_major_identity_and_report": "と金ROI・大駒・レーティング差・詳細JSONを検証する"
  },
  "処理": [
    "1: と金ROIと大駒の値を確認する",
    "2: 識別コストの符号を確認する",
    "3: 詳細JSONのキーと値を確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_tokin_major_identity_and_report() {
    check(near(tokin_roi(1.0, 0.5, 0.5, 0.5, 0.25), 1.25), "と金ROIの式");
    check(near(major_promotion_value(2.0, 1.0, 0.5, 0.5), 3.0), "大駒の成りの価値");
    check(near(promotion_identity_cost(1500.0, 1450.0), 50.0), "レーティング差は一般基準から鳴を引く");

    PromotionUtilityTerms terms;
    terms.realized = 1.0;
    const auto report = build_detail_report(terms, 0.5, 0.25, 0.75, 0.5);
    check(near(report.promotion_utility, promotion_utility(terms)), "詳細は効用と一致");
    const std::string json = detail_report_json(report);
    check(json.find("\"promotion_utility\":1.000000") != std::string::npos, "詳細JSONに効用");
    check(json.find("\"optional_promotion_rate\":0.500000") != std::string::npos, "詳細JSONに成り率");
    check(json.front() == '{' && json.back() == '}', "詳細JSONは波括弧で囲む");
}

/*
{
  "責務": {
    "test_validation": "重みと地平線の範囲外の値を拒否することを検証する"
  },
  "処理": [
    "1: 負の lambda と0以下の地平線を作る",
    "2: validate_preference が拒否することを確認する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_validation() {
    auto bad_lambda = make_preset(Preset::Standard);
    bad_lambda.lambda = -1.0;
    expect_throws_invalid([&] { validate_preference(bad_lambda); }, "負の lambda は拒否");

    auto bad_horizon = make_preset(Preset::Standard);
    bad_horizon.potential_horizon = 0;
    expect_throws_invalid([&] { validate_preference(bad_horizon); }, "地平線0は拒否");
}

} // namespace

/*
{
  "責務": {
    "main": "鳴の成り特化評価の全検査を順に実行し、1つでも失敗すれば非0で終わる"
  },
  "処理": [
    "1: 各検査を実行する",
    "2: 例外があれば失敗を表示して非0を返す",
    "3: 全て通れば件数を表示する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": {
    "int": "成功なら0、失敗なら1"
  }
}
*/
int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"presets", test_presets},
        {"piece_values", test_piece_values},
        {"promotion_delta", test_promotion_delta},
        {"corridor_and_potential", test_corridor_and_potential},
        {"pressure_activity_survival_chain", test_pressure_activity_survival_chain},
        {"wave_and_utility", test_wave_and_utility},
        {"promotion_choice", test_promotion_choice},
        {"identity_metrics", test_identity_metrics},
        {"pure_references", test_pure_references},
        {"anti_promotion_and_tags", test_anti_promotion_and_tags},
        {"tokin_major_identity_and_report", test_tokin_major_identity_and_report},
        {"validation", test_validation},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "FAILED " << name << ": " << error.what() << '\n';
        }
    }
    if (failed != 0) {
        std::cerr << failed << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "mei_promotion_test: " << tests.size() << " 件の検査が成功しました\n";
    return 0;
}
