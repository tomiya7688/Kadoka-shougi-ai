#include "kadoka/tadashi/tadashi_sanouta.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using namespace kadoka::tadashi;

// {
//   責務: [require: 回帰条件をReleaseでも評価し、失敗時に理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [board_move: 移動の指し手を作る（テスト用）],
//   引数: [from_file] [from_rank] [to_file] [to_rank] [promote]: 升と成りの指定],
//   戻り値: [指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move board_move(std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file, std::uint8_t to_rank,
                bool promote = false) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    move.promote = promote;
    return move;
}

// {
//   責務: [count_nonzero: 観測ベクトルの非零の数を数える],
//   引数: [values: 観測ベクトル],
//   戻り値: [非零の数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t count_nonzero(const std::vector<double>& values) {
    std::size_t count = 0;
    for (const double v : values)
        if (v != 0.0)
            ++count;
    return count;
}

// {
//   責務: [test_vocabulary: 行動語彙の変換が全番号で往復し、語彙数が一致することを検証する],
//   処理: [1: 全番号を指し手へ戻して符号化し直す] [2: 語彙数を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_vocabulary() {
    require(kActionCount == 13689, "行動語彙の数が想定と違います");
    for (std::size_t action = 0; action < kActionCount; ++action)
        require(encode_action(decode_action(action)) == action, "行動語彙の往復が一致しません");
    bool threw = false;
    try {
        (void)decode_action(kActionCount);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    require(threw, "範囲外の番号を拒否していません");
}

// {
//   責務: [test_observation_has_no_rule_feature: 観測が駒配置・持ち駒・手番の表現だけで、合法性の情報を含まないことを検証する],
//   処理: [1: 初期局面の観測の次元と非零の数（40 駒）を確かめる] [2: 持ち駒を持つ局面で持ち駒の位置だけが変わることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_observation_has_no_rule_feature() {
    const std::vector<double> start = observe(Position::startpos());
    require(start.size() == kObservationDim, "観測の次元が一致しません");
    require(count_nonzero(start) == 40, "初期局面の駒の one-hot が 40 件ではありません");
    // 先手の歩（7 七 = 7g）は自駒の歩クラス（1）として表される。
    const std::size_t seventh_g = 6 * 9 + 6;
    require(start[seventh_g * kPieceClassCount + 1] == 1.0, "自駒の歩の位置が正しくありません");
    const std::vector<double> hands = observe(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1"));
    require(count_nonzero(hands) == 3, "持ち駒の観測が想定と違います");
}

// {
//   責務: [test_referee_and_encoding: 正規の判定器が合法・違法を正しく返し、合法手の全てが判定で合法になることを検証する],
//   処理: [1: 初期局面の 7 七歩を合法と判定する] [2: 2 升進む歩を違法と判定する] [3: 合法手の全件が judge で合法になる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_referee_and_encoding() {
    const LegalityReferee referee;
    const Position start = Position::startpos();
    require(referee.judge(start, board_move(7, 7, 7, 6)), "7七歩が合法と判定されません");
    require(!referee.judge(start, board_move(7, 7, 7, 5)), "2 升進む歩が違法と判定されません");
    const std::vector<Move> legal = referee.legal_moves(start);
    require(legal.size() == 30, "初期局面の合法手数が 30 ではありません");
    for (const Move& move : legal)
        require(referee.judge(start, move), "合法手が judge で合法になりません");
}

// {
//   責務: [test_reward_and_random_walk: 報酬が合否の二値だけで決まり、局面生成が seed で再現することを検証する],
//   処理: [1: 合法 +1、違法 -1 を確かめる] [2: 同じ seed の局面生成が同じ局面になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_reward_and_random_walk() {
    require(legality_reward(LegalityBit::Legal) == 1.0, "合法の報酬が +1 ではありません");
    require(legality_reward(LegalityBit::Illegal) == -1.0, "違法の報酬が -1 ではありません");
    const LegalityReferee referee;
    std::mt19937_64 first(7);
    std::mt19937_64 second(7);
    const Position a = random_walk_position(first, 10, referee);
    const Position b = random_walk_position(second, 10, referee);
    require(a.to_sfen() == b.to_sfen(), "同じ seed の局面生成が一致しません");
}

// {
//   責務: [test_update_direction: 合法の報酬で提案の確率が上がり、違法の報酬で下がることを検証する],
//   処理: [1: 初期方策で提案の確率を測る] [2: 正の報酬で更新後に確率が上がることを確かめる] [3: 負の報酬で下がることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_update_direction() {
    const std::vector<double> obs = observe(Position::startpos());
    const std::size_t action = encode_action(board_move(7, 7, 7, 6));
    TadashiPolicy policy(1);
    const double before = std::exp(policy.forward(obs).logits[action]);
    policy.update(obs, action, LegalityBit::Legal, 0.1, 1.0);
    const double raised = std::exp(policy.forward(obs).logits[action]);
    require(raised > before, "合法の報酬で提案の確率が上がりません");
    policy.update(obs, action, LegalityBit::Illegal, 0.1, 1.0);
    policy.update(obs, action, LegalityBit::Illegal, 0.1, 1.0);
    const double lowered = std::exp(policy.forward(obs).logits[action]);
    require(lowered < raised, "違法の報酬で提案の確率が下がりません");
}

// {
//   責務: [evaluate_policy: 固定の局面集合で方策を評価する（学習の前後の比較に使う）],
//   処理: [1: 乱数の seed を固定して評価局面を作る] [2: 評価を行う],
//   引数: [policy: 評価する方策] [referee: 判定器] [threshold: 予測の閾値],
//   戻り値: [評価結果],
//   副作用: [なし],
//   エラー: [評価が失敗すれば例外]
// }
EvalStats evaluate_policy(const TadashiPolicy& policy, const LegalityReferee& referee, double threshold) {
    std::mt19937_64 rng(99);
    std::vector<Position> positions;
    for (const std::size_t plies : {0, 3, 8})
        positions.push_back(random_walk_position(rng, plies, referee));
    EvalConfig config{};
    config.prediction_threshold = threshold;
    config.samples_per_position = 16;
    std::mt19937_64 eval_rng(5);
    return evaluate(policy, referee, positions, config, eval_rng);
}

// {
//   責務: [test_training_improves_legality: 合否だけの学習で、固定局面集合の合法率が学習前より上がることを検証する],
//   処理: [1: 学習前の合法率を測る] [2: 合否だけの学習を行う] [3: 学習後の合法率と予測の指標を測る],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [改善しなければ runtime_error]
// }
void test_training_improves_legality() {
    const LegalityReferee referee;
    TadashiPolicy policy(318);
    const EvalStats before = evaluate_policy(policy, referee, 0.01);
    TrainConfig config{};
    const TrainStats trained = train(policy, referee, config);
    const EvalStats after = evaluate_policy(policy, referee, 0.01);
    std::cout << "train positions=" << trained.positions << " steps=" << trained.steps
              << " legal=" << trained.legal_feedback << " illegal=" << trained.illegal_feedback << "\n";
    std::cout << "legality before=" << before.legality_rate << " after=" << after.legality_rate
              << " precision=" << after.precision << " recall=" << after.recall
              << " illegal_rejection=" << after.illegal_rejection_rate << " legal_mass=" << after.legal_mass << "\n";
    require(trained.steps == trained.legal_feedback + trained.illegal_feedback, "報酬の件数が一致しません");
    require(after.legality_rate > before.legality_rate + 0.2, "学習で合法率が十分に上がりません");
    require(after.illegal_rejection_rate >= 0.9, "違法手の棄却率が 0.9 未満です");
    require(after.legal_mass > before.legal_mass + 0.1, "合法手への確率質量が十分に上がりません");
    require(after.recall >= 0.0 && after.recall <= 1.0 && after.precision >= 0.0 && after.precision <= 1.0,
            "precision と recall が範囲外です");
}

// {
//   責務: [test_raw_league_forfeits_illegal: RawLegality で違法手が反則として記録され、合法率に補いが混ざらないことを検証する],
//   処理: [1: 7 七から 7 五への違法手を最大の得点にする] [2: 貪欲な提案で反則になることを確かめる] [3: 生の統計に補いが無いことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_raw_league_forfeits_illegal() {
    const LegalityReferee referee;
    TadashiPolicy policy(3);
    const Move illegal = board_move(7, 7, 7, 5);
    const std::size_t action = encode_action(illegal);
    policy.set_feature_bias(action_features(action).indices[3], 50.0);
    LeagueConfig config{};
    config.mode = LeagueMode::RawLegality;
    config.selection.mode = SelectionMode::Greedy;
    std::mt19937_64 rng(1);
    const MoveDecision decision = decide_move(policy, referee, Position::startpos(), config, rng);
    require(!decision.move.has_value(), "違法手が指されています");
    require(decision.forfeit, "違法手が反則になっていません");
    require(decision.telemetry.size() == 1 && !decision.telemetry[0].legal, "提案の記録が一致しません");
    RawStats stats{};
    accumulate_raw(stats, decision);
    require(stats.proposals == 1 && stats.legal == 0 && stats.forfeits == 1 && stats.fallbacks == 0,
            "生の統計が一致しません");
}

// {
//   責務: [test_safe_adapter_falls_back_separately: SafeAdapter は予算内で再提案し、超過時だけ合法手で補い、補いを別に数えることを検証する],
//   処理: [1: 違法手を最大の得点にする] [2: 予算 2 で再提案が 3 回記録されることを確かめる] [3: 補いが合法で、生の合法率に入らないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_safe_adapter_falls_back_separately() {
    const LegalityReferee referee;
    TadashiPolicy policy(3);
    policy.set_feature_bias(action_features(encode_action(board_move(7, 7, 7, 5))).indices[3], 50.0);
    LeagueConfig config{};
    config.mode = LeagueMode::SafeAdapter;
    config.retry_budget = 2;
    config.selection.mode = SelectionMode::Greedy;
    std::mt19937_64 rng(1);
    const Position start = Position::startpos();
    const MoveDecision decision = decide_move(policy, referee, start, config, rng);
    require(decision.fallback_used, "予算超過で合法手による補いがありません");
    require(!decision.forfeit, "補いがあるのに反則になっています");
    require(decision.move.has_value() && referee.judge(start, *decision.move), "補いの手が合法ではありません");
    require(decision.telemetry.size() == 3, "再提案の記録が予算と一致しません");
    RawStats stats{};
    accumulate_raw(stats, decision);
    require(stats.proposals == 3 && stats.legal == 0 && stats.fallbacks == 1, "補いが生の合法率に混ざっています");
}

// {
//   責務: [test_checkpoint_roundtrip: チェックポイントの保存と読込で、方策の出力が完全に一致することを検証する],
//   処理: [1: 学習した方策を文字列へ保存する] [2: 読み直した方策の logit が一致することを確かめる] [3: 不正な形式を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_checkpoint_roundtrip() {
    TadashiPolicy policy(11);
    const std::vector<double> obs = observe(Position::startpos());
    policy.update(obs, encode_action(board_move(7, 7, 7, 6)), LegalityBit::Legal, 0.1, 1.0);
    const std::string text = serialize_checkpoint(policy);
    const TadashiPolicy restored = deserialize_checkpoint(text);
    require(restored.forward(obs).logits == policy.forward(obs).logits, "復元後の logit が一致しません");
    bool rejected = false;
    try {
        (void)deserialize_checkpoint("broken\n");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "不正なチェックポイントを拒否していません");
}

// {
//   責務: [test_invalid_inputs: 不正な温度・学習率・行動番号を拒否することを検証する],
//   処理: [1: 温度 0 の選択を拒否する] [2: 範囲外の行動の更新を拒否する] [3: 学習率が 0 の学習を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否しなければ runtime_error]
// }
void test_invalid_inputs() {
    TadashiPolicy policy(2);
    const std::vector<double> obs = observe(Position::startpos());
    std::mt19937_64 rng(1);
    auto expect_throw = [](auto&& fn, const char* message) {
        bool threw = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            threw = true;
        } catch (const std::out_of_range&) {
            threw = true;
        }
        require(threw, message);
    };
    expect_throw([&] { (void)select_action(policy, obs, SelectionConfig{SelectionMode::Sample, 0.0}, rng); },
                 "温度 0 を拒否していません");
    expect_throw([&] { policy.update(obs, kActionCount, LegalityBit::Legal, 0.1, 1.0); },
                 "範囲外の行動を拒否していません");
    expect_throw(
        [&] {
            TrainConfig config{};
            config.learning_rate = 0.0;
            (void)train(policy, LegalityReferee{}, config);
        },
        "学習率 0 を拒否していません");
}

} // namespace

int main() {
    try {
        test_vocabulary();
        test_observation_has_no_rule_feature();
        test_referee_and_encoding();
        test_reward_and_random_walk();
        test_update_direction();
        test_training_improves_legality();
        test_raw_league_forfeits_illegal();
        test_safe_adapter_falls_back_separately();
        test_checkpoint_roundtrip();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "tadashi_sanouta_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "tadashi_sanouta_test passed\n";
    return 0;
}
