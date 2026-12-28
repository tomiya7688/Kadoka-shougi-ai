#include "kadoka/attack.hpp"
#include "kadoka/tadashi/legality_suite.hpp"

#include <array>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using namespace kadoka::tadashi;

// 勝敗などの数値を教師にする呼び出しは、型の上で作れない。
static_assert(!std::is_invocable_v<decltype(&TadashiPolicy::update), TadashiPolicy&, std::span<const double>,
                                   std::size_t, double, double, double>);
static_assert(std::is_invocable_v<decltype(&TadashiPolicy::update), TadashiPolicy&, std::span<const double>,
                                  std::size_t, LegalityBit, double, double>);

// {
//   責務: [require: 条件が偽なら失敗理由を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [偽なら runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [legal_mass: 1局面で合法手へ割り当てた確率の和を返す],
//   引数: [policy: 方策] [position: 局面],
//   戻り値: [確率の和],
//   副作用: [なし],
//   エラー: [なし]
// }
double legal_mass(const TadashiPolicy& policy, const Position& position) {
    const std::vector<double> probs = action_probabilities(policy, observe(position), 1.0);
    double mass = 0.0;
    for (const Move& move : LegalityReferee{}.legal_moves(position))
        mass += probs[encode_action(move)];
    return mass;
}

// {
//   責務: [test_synthetic_training: 小さな合成局面で、合否だけの更新が合法手の確率を上げ拒否ログを残すことを検証する],
//   処理: [1: 両玉と持ち駒だけの局面（打ちの段階）で学習する] [2: ログの合否と件数を確かめる] [3: 合法手の確率の増加を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [標準出力へ実測値を書く],
//   エラー: [不一致なら runtime_error]
// }
void test_synthetic_training() {
    const LegalityReferee referee;
    const std::vector<Position> positions{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b RBGSNLP 1")};
    TadashiPolicy policy(318);
    const double before = legal_mass(policy, positions[0]);
    TrainConfig config{};
    config.proposals_per_position = 300;
    std::vector<FeedbackRecord> log;
    const TrainStats stats = train_on_positions(policy, referee, positions, config, &log);
    const double after = legal_mass(policy, positions[0]);
    std::cout << "synthetic legal_mass " << before << " -> " << after << " legal=" << stats.legal_feedback << "\n";
    require(stats.positions == 1 && stats.steps == 300 && log.size() == 300, "件数と記録が一致しません");
    for (const FeedbackRecord& record : log)
        require(record.bit == to_legality_bit(referee.judge(positions[0], decode_action(record.action))),
                "記録の合否が判定器と一致しません");
    require(after > before * 2.0, "合否の更新で合法手の確率が上がりません");

    // 合法手の無い局面（詰み）は学習に使わない。
    const std::vector<Position> mated{Position::from_sfen("8k/8G/8P/9/9/9/9/9/4K4 w - 1")};
    require(referee.legal_moves(mated[0]).empty(), "詰みの局面に合法手があります");
    const TrainStats skipped = train_on_positions(policy, referee, mated, config);
    require(skipped.positions == 0 && skipped.steps == 0, "終局局面を学習に使っています");
}

// {
//   責務: [test_counterfactual_suite: 全分類の組が判定器の合否と一致し、rule 別の集計が正しいことを検証する],
//   処理: [1: 各組の合法側と違法側を判定器で確かめる] [2: 閾値の両端と手動の偏りで集計を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_counterfactual_suite() {
    const LegalityReferee referee;
    const std::vector<CounterfactualCase> suite = counterfactual_suite();
    std::array<bool, kRuleCategoryCount> covered{};
    for (const CounterfactualCase& item : suite) {
        const std::string name(rule_name(item.rule));
        covered[static_cast<std::size_t>(item.rule)] = true;
        for (const std::string& sfen : {item.legal_sfen, item.illegal_sfen}) {
            const Position position = Position::from_sfen(sfen);
            require(!kadoka::shogi::is_in_check(position, kadoka::shogi::opposite(position.side_to_move())),
                    name + ": 手番でない側に王手のある局面です");
        }
        require(referee.judge(Position::from_sfen(item.legal_sfen), item.legal_move), name + ": 合法側が違法です");
        require(!referee.judge(Position::from_sfen(item.illegal_sfen), item.illegal_move), name + ": 違法側が合法です");
    }
    for (const bool value : covered)
        require(value, "組の無い分類があります");

    TadashiPolicy policy(1);
    EvalConfig config{};
    config.prediction_threshold = 0.0;
    const CounterfactualStats all = evaluate_counterfactual(policy, suite, config);
    require(all.total.cases == suite.size() && all.total.accepted == suite.size() && all.total.rejected == 0 &&
                all.total.flipped == 0,
            "全て合法と予測する場合の集計が違います");
    config.prediction_threshold = 1.0;
    const CounterfactualStats none = evaluate_counterfactual(policy, suite, config);
    require(none.total.accepted == 0 && none.total.rejected == suite.size() && none.total.flipped == 0,
            "全て違法と予測する場合の集計が違います");

    // 4二への打ちだけを高くすると、打つ段の組だけは両側を正しく判定する。
    const CounterfactualCase& dead = suite.at(static_cast<std::size_t>(RuleCategory::DeadPieceDrop));
    policy.set_feature_bias(action_features(encode_action(dead.legal_move)).indices[1], 30.0);
    // 4二へ向かう手は約170件あるため、一様な確率（約0.00007）より高い閾値を使う。
    config.prediction_threshold = 0.001;
    const CounterfactualStats biased = evaluate_counterfactual(policy, suite, config);
    require(biased.per_rule[static_cast<std::size_t>(RuleCategory::DeadPieceDrop)].flipped == 1,
            "rule 別の反転の集計が違います");
}

// {
//   責務: [test_procedural_positions: 合成局面が seed で再現し、矛盾が無く評価に使えることを検証する],
//   処理: [1: 同じ seed の一致を確かめる] [2: 多数の局面で王手と合法手の条件を確かめる] [3: 評価を1回実行する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_procedural_positions() {
    const LegalityReferee referee;
    std::mt19937_64 first(5);
    std::mt19937_64 second(5);
    std::vector<Position> positions;
    for (std::size_t i = 0; i < 50; ++i) {
        const Position a = procedural_position(first, i % 20, referee);
        require(a.to_sfen() == procedural_position(second, i % 20, referee).to_sfen(), "合成局面が再現しません");
        require(!kadoka::shogi::is_in_check(a, kadoka::shogi::opposite(a.side_to_move())), "手番でない側に王手です");
        require(!referee.legal_moves(a).empty(), "合法手の無い局面です");
        positions.push_back(a);
    }
    std::mt19937_64 rng(1);
    const EvalStats stats = evaluate(TadashiPolicy(1), referee, std::span(positions).first(3), EvalConfig{}, rng);
    require(stats.positions == 3 && stats.legal_total > 0, "合成局面の評価ができません");
    bool rejected = false;
    try {
        (void)procedural_position(rng, 39, referee);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "範囲外の駒数を拒否していません");
}

} // namespace

// {
//   責務: [main: 全ての試験を実行し、結果を終了コードで返す],
//   戻り値: [成功なら 0、失敗なら 1],
//   副作用: [結果を出力する],
//   エラー: [例外は失敗にする]
// }
int main() {
    try {
        test_synthetic_training();
        test_counterfactual_suite();
        test_procedural_positions();
    } catch (const std::exception& error) {
        std::cerr << "tadashi_sanouta_suite_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "tadashi_sanouta_suite_test passed\n";
    return 0;
}
