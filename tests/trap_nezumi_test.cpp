#include "kadoka/trap_nezumi/trap_nezumi.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::trap;

// {
//   責務: "require: Releaseでも条件を評価し、失敗理由を報告する",
//   処理: ["条件が偽なら runtime_error を送出する"],
//   引数: { "condition": "期待条件", "message": "失敗理由" },
//   戻り値: [],
//   エラー: { "std::runtime_error": "期待条件が偽" }
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: "expect_throws: 例外 std::invalid_argument が送出されることを確かめる",
//   処理: ["関数を呼び、invalid_argument なら成功とする", "例外が無ければ失敗とする"],
//   引数: { "action": "例外を期待する処理", "message": "失敗理由" },
//   戻り値: [],
//   エラー: { "std::runtime_error": "例外が送出されなかった、または別の例外" }
// }
void expect_throws(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: "reply: 応手1件を作る",
//   引数: { "id": "応手ID", "key": "応手キー", "value": "自分側の評価（cp）" },
//   戻り値: { "reply": "応手1件" }
// }
ReplyCandidate reply(const std::string& id, const std::string& key, const double value) {
    return ReplyCandidate{id, key, value};
}

// {
//   責務: "move: 候補手1つを作る",
//   引数: { "id": "手ID", "base": "基準評価（cp）", "forced": "強制負けか", "replies": "応手の一覧" },
//   戻り値: { "move": "候補手" }
// }
MoveCandidate move(const std::string& id, const double base, const bool forced, std::vector<ReplyCandidate> replies) {
    return MoveCandidate{id, base, forced, std::move(replies)};
}

// {
//   責務: "trap_fixture: 基準手（安全・評価80）と罠手（基準55、応手 refute=55 と miss=150）の候補を作る",
//   戻り値: { "moves": "2手の候補一覧" },
//   補足: ["罠手は相手が refute を外して miss を指すと利益が出る"]
// }
std::vector<MoveCandidate> trap_fixture() {
    return {
        move("a_safe", 80.0, false, {reply("quiet", "quiet", 80.0)}),
        move("b_trap", 55.0, false, {reply("refute", "refute", 55.0), reply("miss", "miss", 150.0)}),
    };
}

// {
//   責務: "observe_n: 相手が指定の応手キーを n 回指した観測を、プロファイルへ追加する",
//   引数: { "profile": "更新する相手", "config": "モデル設定", "key": "応手キー", "n": "回数", "context": "文脈", "gap": "評価差" },
//   戻り値: []
// }
void observe_n(OpponentProfile& profile, const ModelConfig& config, const std::string& key, const int n,
               const std::string& context, const double gap) {
    for (int index = 0; index < n; ++index) {
        Observation observation;
        observation.opponent_id = profile.opponent_id();
        observation.context = context;
        observation.observed_key = key;
        observation.gap_cp = gap;
        profile.observe(observation, config);
    }
}

// {
//   責務: "test_unknown_opponent_falls_back: 観測の無い相手では一般 prior に戻り、基準手を選ぶ",
//   処理: ["観測の無いプロファイルで decide する", "基準手と unknown_opponent を確かめる", "予測が一般 prior と一致するか確かめる"],
//   戻り値: []
// }
void test_unknown_opponent_falls_back() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "trap-nezumi-om-v1"};
    const OpponentProfile profile{"unknown-1"};
    const Decision decision = model.decide(DecisionInput{trap_fixture(), "quiet", std::nullopt}, profile);
    require(decision.move_id == "a_safe", "未知相手では基準手を選ぶ必要があります");
    require(decision.reason == SelectReason::unknown_opponent, "未知相手の理由が違います");
    require(!decision.exploit_used, "未知相手では搾取を使わない必要があります");
    require(decision.sample_count == 0, "未知相手の件数は0である必要があります");
    require(decision.model_version == "trap-nezumi-om-v1", "モデル版を trace に残す必要があります");

    // 観測が無ければ予測は prior と同じ（応手の評価が低い方が多く）
    const std::vector<double> probabilities = model.predict(trap_fixture()[1], profile, "");
    require(probabilities.size() == 2, "予測は応手と同じ数である必要があります");
    require(probabilities[0] > probabilities[1],
            "一般 prior は相手に有利な応手（評価が低い）を多く見積もる必要があります");
    require(std::abs(probabilities[0] + probabilities[1] - 1.0) < 1e-12, "予測の合計は1である必要があります");
}

// {
//   責務: "test_input_validation: 空の候補・NaN・重複する move_id を拒否する",
//   戻り値: []
// }
void test_input_validation() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "v1"};
    const OpponentProfile profile{"p"};
    expect_throws([&] { static_cast<void>(model.decide(DecisionInput{{}, "", std::nullopt}, profile)); },
                  "空の候補を拒否する必要があります");
    expect_throws(
        [&] {
            static_cast<void>(
                model.decide(DecisionInput{{move("x", std::nan(""), false, {})}, "", std::nullopt}, profile));
        },
        "NaN の基準評価を拒否する必要があります");
    expect_throws(
        [&] {
            static_cast<void>(model.decide(
                DecisionInput{{move("x", 1.0, false, {}), move("x", 2.0, false, {})}, "", std::nullopt}, profile));
        },
        "重複する move_id を拒否する必要があります");
    expect_throws([&] { static_cast<void>(OpponentProfile{"bad\tid"}); },
                  "区切り文字を含む相手 ID を拒否する必要があります");
    ModelConfig bad_model;
    bad_model.temperature_cp = 0.0;
    expect_throws([&] { static_cast<void>(TrapNezumi{bad_model, PolicyConfig{}, "v1"}); },
                  "温度0を拒否する必要があります");
}

// {
//   責務: "test_forced_loss_and_max_loss: 強制負けと許容損失を超える手は搾取の候補から外す",
//   処理: ["強制負けの手を含む候補で、その手が選ばれないことを確かめる", "全候補が強制負けなら all_forced_loss を確かめる", "許容損失を超える手が excluded に入ることを確かめる"],
//   戻り値: []
// }
void test_forced_loss_and_max_loss() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "v1"};
    OpponentProfile profile{"p"};
    observe_n(profile, ModelConfig{}, "miss", 40, "ctx", 0.0);

    // 強制負けの手は、他の手より効用が高くても選ばれない
    std::vector<MoveCandidate> moves = trap_fixture();
    moves.push_back(move("c_mate", 500.0, true, {reply("miss", "miss", 900.0)}));
    const Decision decision = model.decide(DecisionInput{moves, "ctx", std::nullopt}, profile);
    require(decision.move_id != "c_mate", "強制負けの手を選んではいけません");
    require(decision.excluded_moves == std::vector<std::string>{"c_mate"},
            "強制負けの手は excluded に入る必要があります");

    // 全候補が強制負けなら基準評価最大の手を返す
    const Decision all_forced = model.decide(
        DecisionInput{{move("x", 10.0, true, {}), move("y", 20.0, true, {})}, "ctx", std::nullopt}, profile);
    require(all_forced.reason == SelectReason::all_forced_loss, "全候補が強制負けの理由が違います");
    require(all_forced.move_id == "y", "全候補が強制負けなら基準評価最大の手を返す必要があります");

    // 許容損失（50cp）を超えて悪化する手は除外する
    const std::vector<MoveCandidate> loss = {
        move("good", 100.0, false, {reply("q", "q", 100.0)}),
        move("worse", 10.0, false, {reply("r", "r", 10.0)}),
    };
    const Decision loss_decision = model.decide(DecisionInput{loss, "ctx", std::nullopt}, profile);
    require(loss_decision.excluded_moves == std::vector<std::string>{"worse"},
            "許容損失を超える手を除外する必要があります");
    require(loss_decision.move_id == "good", "許容損失を超えない手から選ぶ必要があります");
}

// {
//   責務: "test_low_confidence_falls_back: 観測が少なく信頼度が低い時は基準手へ戻す",
//   処理: ["観測1件で decide する", "low_confidence と基準手を確かめる"],
//   戻り値: []
// }
void test_low_confidence_falls_back() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "v1"};
    OpponentProfile profile{"p"};
    observe_n(profile, ModelConfig{}, "miss", 1, "ctx", 0.0);
    const Decision decision = model.decide(DecisionInput{trap_fixture(), "ctx", std::nullopt}, profile);
    require(decision.reason == SelectReason::low_confidence, "信頼度が低い時は low_confidence である必要があります");
    require(decision.move_id == "a_safe" && !decision.exploit_used, "信頼度が低い時は基準手を選ぶ必要があります");
}

// {
//   責務: "test_exploit_selected: 観測が多く、相手が外しやすい時は安全な範囲で罠手を選ぶ",
//   処理: ["相手が miss を多く指す観測を入れる", "罠手が選ばれ exploit_used になることを確かめる", "利益が gain_cap 以下で、信頼度が 0 から 1 の範囲にあることを確かめる", "同じ入力・同じプロファイルで結果が再現することを確かめる"],
//   戻り値: []
// }
void test_exploit_selected() {
    const ModelConfig config;
    const TrapNezumi model{config, PolicyConfig{}, "v1"};
    OpponentProfile profile{"p"};
    observe_n(profile, config, "miss", 30, "ctx", 0.0);
    observe_n(profile, config, "refute", 2, "ctx", 60.0);
    const DecisionInput input{trap_fixture(), "ctx", std::nullopt};
    const Decision first = model.decide(input, profile);
    const Decision second = model.decide(input, profile);
    require(first.move_id == "b_trap", "十分な観測があれば罠手を選ぶ必要があります");
    require(first.exploit_used && first.reason == SelectReason::exploit_selected, "搾取の理由を記録する必要があります");
    require(first.baseline_move_id == "a_safe", "基準手を trace に残す必要があります");
    require(first.exploit_gain_cp > 0.0 && first.exploit_gain_cp <= PolicyConfig{}.gain_cap_cp,
            "搾取の利益は正で、gain_cap 以下である必要があります");
    require(first.confidence >= 0.0 && first.confidence <= 1.0, "信頼度は0以上1以下である必要があります");
    require(first.sample_count == 32 && first.opponent_id == "p", "件数と相手 ID を記録する必要があります");
    require(first.move_id == second.move_id && first.utility_cp == second.utility_cp,
            "同じ入力は同じ結果を返す必要があります");
}

// {
//   責務: "test_cancel_and_ties: 停止要求では基準手を返し、同点は move_id 昇順で選ぶ",
//   処理: ["停止要求が真なら cancelled を確かめる", "同じ評価の2手で move_id 昇順の手を選ぶことを確かめる"],
//   戻り値: []
// }
void test_cancel_and_ties() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "v1"};
    OpponentProfile profile{"p"};
    observe_n(profile, ModelConfig{}, "miss", 30, "ctx", 0.0);
    int calls = 0;
    const Decision cancelled = model.decide(DecisionInput{trap_fixture(), "ctx", std::nullopt}, profile, [&calls] {
        calls += 1;
        return calls > 1;
    });
    require(cancelled.reason == SelectReason::cancelled, "停止要求が真なら cancelled を返す必要があります");
    require(cancelled.move_id == "a_safe" && !cancelled.exploit_used, "停止時は基準手を返す必要があります");

    const std::vector<MoveCandidate> tie = {
        move("zeta", 70.0, false, {reply("q", "q", 70.0)}),
        move("alpha", 70.0, false, {reply("q", "q", 70.0)}),
    };
    const Decision tied = model.decide(DecisionInput{tie, "none", std::nullopt}, profile);
    require(tied.baseline_move_id == "alpha", "同点は move_id 昇順の手を基準手にする必要があります");
}

// {
//   責務: "test_timing_feature: 思考時間の特徴を有効にした時だけ文脈が分かれ、無効なら無視する",
//   処理: ["有効時に slow と fast が別の文脈になることを確かめる", "思考時間が無い観測は none になることを確かめる", "無効時は文脈キーが変わらないことを確かめる", "設定から config_hash が変わることを確かめる"],
//   戻り値: []
// }
void test_timing_feature() {
    ModelConfig timing;
    timing.use_timing = true;
    timing.timing_slow_ms = 1000.0;
    const TrapNezumi on{timing, PolicyConfig{}, "v1"};
    const TrapNezumi off{ModelConfig{}, PolicyConfig{}, "v1"};
    require(on.context_key("ctx", 2000.0) == "ctx|slow", "遅い思考は slow になる必要があります");
    require(on.context_key("ctx", 100.0) == "ctx|fast", "速い思考は fast になる必要があります");
    require(on.context_key("ctx", std::nullopt) == "ctx|none", "思考時間が無い時は none になる必要があります");
    require(off.context_key("ctx", 2000.0) == "ctx", "無効時は文脈を変えない必要があります");
    require(on.config_hash() != off.config_hash(), "timing の有無は config_hash に含める必要があります");
}

// {
//   責務: "test_calibration_and_weakness: 校正誤差と局面条件付きの弱点を集計する",
//   処理: ["予測0.9で必ず当たる観測を入れて ECE が0.1になることを確かめる", "ミスの確率と平均幅を確かめる", "件数の多い応手が likely_responses の先頭になることを確かめる"],
//   戻り値: []
// }
void test_calibration_and_weakness() {
    const ModelConfig config;
    const TrapNezumi model{config, PolicyConfig{}, "v1"};
    OpponentProfile profile{"p"};
    Observation hit;
    hit.opponent_id = "p";
    hit.context = "quiet";
    hit.observed_key = "miss";
    hit.gap_cp = 120.0;
    hit.outcomes = {{0.9, true}};
    profile.observe(hit, config);
    Observation normal = hit;
    normal.observed_key = "refute";
    normal.gap_cp = 0.0;
    normal.outcomes = {};
    profile.observe(normal, config);

    const std::optional<double> ece = profile.calibration().expected_calibration_error();
    require(ece.has_value() && std::abs(*ece - 0.1) < 1e-9, "校正誤差は 0.1 である必要があります");
    const OpponentWeakness weakness = model.weakness(profile, "quiet");
    require(std::abs(weakness.mistake_probability - 0.5) < 1e-12, "ミス確率は 0.5 である必要があります");
    require(std::abs(weakness.mistake_severity_cp - 120.0) < 1e-12, "ミスの平均幅は 120 である必要があります");
    require(weakness.likely_responses.size() == 2 && weakness.likely_responses[0] == "miss",
            "よく指す応手を件数順に並べる必要があります");
    require(weakness.sample_count == 2, "文脈内の観測数を記録する必要があります");
}

// {
//   責務: "test_persistence: 保存テキストから同じプロファイルを復元し、未知の版を拒否する",
//   処理: ["観測したプロファイルを保存して復元し、再保存が同じになることを確かめる", "版が違うテキストを拒否する"],
//   戻り値: []
// }
void test_persistence() {
    const ModelConfig config;
    OpponentProfile profile{"saved"};
    observe_n(profile, config, "miss", 3, "ctx", 60.0);
    const std::string text = profile.serialize();
    const OpponentProfile restored = OpponentProfile::parse(text);
    require(restored.serialize() == text, "復元したプロファイルは同じ内容を保存する必要があります");
    require(restored.find("ctx") != nullptr && restored.find("ctx")->mistakes == 3,
            "ミスの件数を復元する必要があります");
    expect_throws([] { static_cast<void>(OpponentProfile::parse("trap_nezumi_profile v9\n")); },
                  "未知の版を拒否する必要があります");
}

// {
//   責務: "test_config_hash_and_manifest: config_hash は既定値で固定の値になり、16桁の16進である",
//   処理: ["既定設定の hash が manifest の値と一致することを確かめる", "16桁の16進であることを確かめる"],
//   戻り値: []
// }
void test_config_hash_and_manifest() {
    const TrapNezumi model{ModelConfig{}, PolicyConfig{}, "trap-nezumi-om-v1"};
    const std::string hash = model.config_hash();
    require(hash.size() == 16, "config_hash は16桁である必要があります");
    require(hash.find_first_not_of("0123456789abcdef") == std::string::npos,
            "config_hash は小文字の16進である必要があります");
    require(hash == "b0b23648f3e456cc", "既定設定の config_hash が official/trap_nezumi/manifest.json と一致しません");
}

// {
//   責務: "test_adapt_risk: 形勢と持ち時間で搾取の方針を調整し、範囲外を拒否する",
//   処理: ["優勢で許容損失を半分にする", "劣勢で1.5倍にする", "持ち時間切迫で利益上限を0にする", "範囲外を拒否する"],
//   戻り値: []
// }
void test_adapt_risk() {
    const PolicyConfig base;
    require(adapt_risk(base, 400.0, 0.5).max_loss_cp == base.max_loss_cp * 0.5,
            "優勢では許容損失を半分にする必要があります");
    require(adapt_risk(base, -400.0, 0.5).gain_cap_cp == base.gain_cap_cp * 1.5,
            "劣勢では利益上限を1.5倍にする必要があります");
    require(adapt_risk(base, 0.0, 0.05).gain_cap_cp == 0.0, "持ち時間切迫では搾取を止める必要があります");
    expect_throws([&] { static_cast<void>(adapt_risk(base, 0.0, 1.5)); }, "残り割合の範囲外を拒否する必要があります");
    expect_throws([&] { static_cast<void>(adapt_risk(base, std::nan(""), 0.5)); },
                  "NaN の形勢を拒否する必要があります");
}

// {
//   責務: "test_expert_budget: Meta-AI の予算に対して telemetry の採用判定を行う",
//   処理: ["3条件を満たす時だけ採用する"],
//   戻り値: []
// }
void test_expert_budget() {
    ExpertTelemetry telemetry;
    telemetry.confidence = 0.5;
    telemetry.exploit_gain_cp = 30.0;
    telemetry.extra_latency_ms = 10.0;
    require(accept_expert_budget(telemetry, ExpertBudget{}), "条件を満たす telemetry は採用する必要があります");
    telemetry.extra_latency_ms = 1000.0;
    require(!accept_expert_budget(telemetry, ExpertBudget{}), "遅延が予算を超える時は採用しない必要があります");
}

// {
//   責務: "test_summary_and_heldout: matchup の利益・失敗率・回帰・held-out の分離を集計する",
//   処理: ["系統 A の gain が 0.5 になることを確かめる", "比較できない系統は comparable=false になることを確かめる", "held-out の重複を検出する", "搾取の失敗率を確かめる", "不正な得点を拒否する"],
//   戻り値: []
// }
void test_summary_and_heldout() {
    std::vector<MatchRecord> records;
    const double on_scores[] = {1.0, 1.0, 1.0, 0.0};
    const double off_scores[] = {0.0, 0.0, 1.0, 0.0};
    for (const double score : on_scores) {
        records.push_back(MatchRecord{"A", "a1", true, false, score, true, score == 0.0});
    }
    for (const double score : off_scores) {
        records.push_back(MatchRecord{"A", "a1", false, false, score, false, false});
    }
    records.push_back(MatchRecord{"B", "b1", true, true, 1.0, false, false});
    const EvaluationSummary summary = summarize(records, std::set<std::string>{"a1"});
    require(summary.families.size() == 2, "系統ごとに1行にする必要があります");
    const FamilySummary& family_a = summary.families[0];
    require(family_a.comparable && std::abs(family_a.gain - 0.5) < 1e-12, "系統 A の gain は 0.5 である必要があります");
    require(family_a.ci_low < family_a.gain && family_a.gain < family_a.ci_high, "95%区間は gain を含む必要があります");
    require(!summary.families[1].comparable, "OFF が無い系統は比較できないと記録する必要があります");
    require(std::abs(summary.trap_failure_rate - 0.25) < 1e-12, "搾取の失敗率は 0.25 である必要があります");
    require(summary.heldout_split_ok, "held-out が学習側と重ならなければ ok である必要があります");
    const EvaluationSummary leaked = summarize({MatchRecord{"B", "a1", true, true, 1.0, false, false}}, {"a1"});
    require(!leaked.heldout_split_ok, "held-out の ID が学習側と重なれば検出する必要があります");
    expect_throws([] { static_cast<void>(summarize({MatchRecord{"A", "a", true, false, 1.5, false, false}}, {})); },
                  "得点が範囲外なら拒否する必要があります");
}

} // namespace

// {
//   責務: "main: トラップネズミの全テストを順に実行し、失敗があれば非0で終了する",
//   戻り値: { "exit_code": "全テストが成功なら0" }
// }
int main() {
    try {
        test_unknown_opponent_falls_back();
        test_input_validation();
        test_forced_loss_and_max_loss();
        test_low_confidence_falls_back();
        test_exploit_selected();
        test_cancel_and_ties();
        test_timing_feature();
        test_calibration_and_weakness();
        test_persistence();
        test_config_hash_and_manifest();
        test_adapt_risk();
        test_expert_budget();
        test_summary_and_heldout();
    } catch (const std::exception& error) {
        std::cerr << "trap_nezumi_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "trap_nezumi_test: all tests passed\n";
    return 0;
}
