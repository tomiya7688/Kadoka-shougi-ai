#include "kadoka/adaptation/fast_adaptation.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::adaptation::adapt;
using kadoka::adaptation::AdaptationConfig;
using kadoka::adaptation::Episode;
using kadoka::adaptation::mean_log_loss;
using kadoka::adaptation::meta_train_reptile;
using kadoka::adaptation::predict;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "エラー": "[期待条件が偽ならruntime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの実数が許容差内で一致するかを判定する]",
  "処理": "[1: 差の絶対値が許容差以下なら真を返す]",
  "引数": "[a: 比較値] [b: 比較値] [tolerance: 許容差]",
  "戻り値": "[same: 許容差内なら真]"
} */
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "[expect_throw: 不正な入力が invalid_argument で拒否されることを確認する]",
  "処理": "[1: 関数を呼ぶ] [2: invalid_argument が送出されなければ失敗にする]",
  "引数": "[call: 不正入力で呼ぶ処理] [message: 失敗理由]",
  "戻り値": "[]",
  "エラー": "[拒否されなければruntime_error]"
} */
template <typename Call> void expect_invalid(Call call, const std::string& message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[make_episode: 特徴量・基礎スコア・結果を1件の episode にまとめる]",
  "処理": "[1: 値を Episode に詰める]",
  "引数": "[features: 特徴量] [base_score: 基礎スコア] [outcome: 結果]",
  "戻り値": "[episode: 作成した episode]"
} */
Episode make_episode(std::vector<double> features, const double base_score, const double outcome) {
    Episode episode;
    episode.features = std::move(features);
    episode.base_score = base_score;
    episode.outcome = outcome;
    return episode;
}

/* {
  "責務": "[test_predict: 適応器が無い時と、適応器の寄与が対数オッズに加わる時の確率を検証する]",
  "処理": "[1: 零の適応器では基礎スコアだけで確率が決まることを確認する] [2: 寄与の加算を確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_predict() {
    const std::vector<double> zero{0.0};
    const std::vector<double> features{2.0};
    require(near(predict(0.0, zero, features), 0.5), "零の適応器・基礎0では確率0.5のはず");
    const std::vector<double> adapter{1.0};
    require(near(predict(0.0, adapter, features), 1.0 / (1.0 + std::exp(-2.0))),
            "適応器の寄与が対数オッズに加わるはず");
    require(near(predict(-1.0, adapter, features), 1.0 / (1.0 + std::exp(-1.0))), "基礎スコアも加算されるはず");
    require(predict(800.0, zero, features) <= 1.0, "大きな値でも確率は1以下のはず");
}

/* {
  "責務": "[test_mean_log_loss: 平均交差エントロピーの既知値と不正入力の拒否を検証する]",
  "処理": "[1: 予測0.5で結果1の損失が ln2 になることを確認する] [2: 空の episode 群を拒否することを確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_mean_log_loss() {
    const std::vector<Episode> episodes{make_episode({1.0}, 0.0, 1.0)};
    const std::vector<double> zero{0.0};
    require(near(mean_log_loss(episodes, zero), std::log(2.0)), "予測0.5・結果1の損失は ln2 のはず");
    const std::vector<Episode> none;
    expect_invalid([&] { (void)mean_log_loss(none, zero); }, "空の episode 群は拒否されるはず");
}

/* {
  "責務": "[test_adapt_reduces_loss: 少数 episode の結果だけで損失が step ごとに下がり、同じ入力では同じ結果になることを検証する]",
  "処理": "[1: 相手の傾向を持つ episode を用意する] [2: steps を1から5まで増やし損失が下がることを確認する] [3: 同じ入力の2回の結果が一致することを確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_adapt_reduces_loss() {
    /* 相手は特徴量が正の局面で勝ちやすい。基礎モデルは中立（基礎スコア0）。 */
    std::vector<Episode> episodes;
    for (int i = 0; i < 4; ++i) {
        episodes.push_back(make_episode({1.0}, 0.0, 1.0));
        episodes.push_back(make_episode({-1.0}, 0.0, 0.0));
    }
    const std::vector<double> initial{0.0};
    double previous = mean_log_loss(episodes, initial);
    for (std::size_t steps = 1; steps <= 5; ++steps) {
        AdaptationConfig config;
        config.steps = steps;
        config.regularization = 0.0;
        const std::vector<double> adapted = adapt(initial, episodes, config);
        const double loss = mean_log_loss(episodes, adapted);
        require(loss < previous, "内側ループの step ごとに平均損失が下がるはず");
        previous = loss;
    }
    const AdaptationConfig config;
    const std::vector<double> first = adapt(initial, episodes, config);
    const std::vector<double> second = adapt(initial, episodes, config);
    require(first == second, "同じ入力では同じ適応器になるはず");
    require(first[0] > 0.0, "正の特徴量で勝つ傾向は正の重みになるはず");
}

/* {
  "責務": "[test_adapt_edge_cases: episode が無い時の不変性、正則化の効き、不正な設定の拒否を検証する]",
  "処理": "[1: episode が空なら初期値を返すことを確認する] [2: 強い正則化では移動量が小さくなることを確認する] [3: 不正な設定と入力を拒否することを確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_adapt_edge_cases() {
    const std::vector<double> initial{0.5, -0.5};
    const std::vector<Episode> none;
    const std::vector<double> unchanged = adapt(initial, none, AdaptationConfig{});
    require(unchanged == initial, "episode が無ければ初期値のまま返すはず");

    const std::vector<Episode> episodes{make_episode({1.0, 0.0}, 0.0, 1.0)};
    AdaptationConfig loose;
    loose.regularization = 0.0;
    AdaptationConfig tight = loose;
    tight.regularization = 5.0;
    const double loose_move = std::fabs(adapt(initial, episodes, loose)[0] - initial[0]);
    const double tight_move = std::fabs(adapt(initial, episodes, tight)[0] - initial[0]);
    require(tight_move < loose_move, "強い正則化では初期値から離れにくいはず");

    AdaptationConfig unstable = loose;
    unstable.regularization = 100.0;
    expect_invalid([&] { (void)adapt(initial, episodes, unstable); }, "安定条件を外れる学習率は拒否されるはず");

    AdaptationConfig zero_rate = loose;
    zero_rate.learning_rate = 0.0;
    expect_invalid([&] { (void)adapt(initial, episodes, zero_rate); }, "学習率0は拒否されるはず");
    AdaptationConfig negative_reg = loose;
    negative_reg.regularization = -1.0;
    expect_invalid([&] { (void)adapt(initial, episodes, negative_reg); }, "負の正則化は拒否されるはず");
    const std::vector<double> empty_initial;
    expect_invalid([&] { (void)adapt(empty_initial, episodes, loose); }, "空の初期値は拒否されるはず");
    const std::vector<Episode> wrong_size{make_episode({1.0}, 0.0, 1.0)};
    expect_invalid([&] { (void)adapt(initial, wrong_size, loose); }, "特徴量の長さ違いは拒否されるはず");
    const std::vector<Episode> bad_outcome{make_episode({1.0, 0.0}, 0.0, 1.5)};
    expect_invalid([&] { (void)adapt(initial, bad_outcome, loose); }, "結果が[0,1]外は拒否されるはず");
}

/* {
  "責務": "[test_reptile: 外側ループで学んだ初期値が、新しい task の少数 episode で元の初期値より良く適応することを検証する]",
  "処理": "[1: 共通の傾き（正）を持つ task 群で初期値を学ぶ] [2: 学んだ初期値の正の値を確認する] [3: 新しい task で、学んだ初期値からの適応が零初期値からより損失を下げることを確認する] [4: 外側回数0なら初期値のままになることを確認する] [5: 不正な task と更新率を拒否する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_reptile() {
    /* 各 task は結果の目標だけが違う（0.8 と 0.9）。特徴量は1次元の定数1。 */
    const std::vector<std::vector<Episode>> tasks{
        {make_episode({1.0}, 0.0, 0.8), make_episode({1.0}, 0.0, 0.8)},
        {make_episode({1.0}, 0.0, 0.9), make_episode({1.0}, 0.0, 0.9)},
    };
    const std::vector<double> zero{0.0};
    AdaptationConfig inner;
    inner.steps = 5;
    inner.regularization = 0.0;
    const std::vector<double> meta = meta_train_reptile(tasks, zero, 50, 0.5, inner);
    require(meta[0] > 0.5, "共通の傾きを学ぶと初期値は正になるはず");

    const std::vector<Episode> fresh{make_episode({1.0}, 0.0, 0.85), make_episode({1.0}, 0.0, 0.85)};
    const double from_meta = mean_log_loss(fresh, adapt(meta, fresh, inner));
    const double from_zero = mean_log_loss(fresh, adapt(zero, fresh, inner));
    require(from_meta < from_zero, "学んだ初期値は零初期値より少数 episode で良く適応するはず");

    require(meta_train_reptile(tasks, zero, 0, 0.5, inner)[0] == 0.0, "外側回数0なら初期値のままのはず");
    const std::vector<std::vector<Episode>> none;
    expect_invalid([&] { (void)meta_train_reptile(none, zero, 1, 0.5, inner); }, "task が空は拒否されるはず");
    const std::vector<std::vector<Episode>> empty_task{{}};
    expect_invalid([&] { (void)meta_train_reptile(empty_task, zero, 1, 0.5, inner); }, "空の task は拒否されるはず");
    expect_invalid([&] { (void)meta_train_reptile(tasks, zero, 1, 0.0, inner); }, "更新率0は拒否されるはず");
    expect_invalid([&] { (void)meta_train_reptile(tasks, zero, 1, 1.5, inner); }, "更新率1超は拒否されるはず");
}

/* {
  "責務": "[test_gain_and_judgement: 改善量が零の適応器との差で求まり、最低改善量による判定と不正入力の拒否が正しいかを検証する]",
  "処理": "[1: 零の適応器の改善量が0になることを確認する] [2: 学習後の適応器の改善量が正になることを確認する] [3: 判定の境界と不正入力の拒否を確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_gain_and_judgement() {
    const std::vector<Episode> query{make_episode({1.0}, 0.0, 0.85), make_episode({1.0}, 0.0, 0.85)};
    const std::vector<double> zero{0.0};
    require(near(kadoka::adaptation::adaptation_gain(query, zero), 0.0), "零の適応器の改善量は0のはず");
    const std::vector<double> better{1.0};
    require(kadoka::adaptation::adaptation_gain(query, better) > 0.0, "結果に合う適応器の改善量は正のはず");
    const std::vector<double> worse{-1.0};
    require(kadoka::adaptation::adaptation_gain(query, worse) < 0.0, "結果に合わない適応器の改善量は負のはず");

    require(kadoka::adaptation::is_adaptation_improved(0.2, 0.1), "改善量が最低値以上なら改善のはず");
    require(kadoka::adaptation::is_adaptation_improved(0.1, 0.1), "改善量が最低値と等しければ改善のはず");
    require(!kadoka::adaptation::is_adaptation_improved(0.05, 0.1), "改善量が最低値未満なら改善でないはず");
    require(!kadoka::adaptation::is_adaptation_improved(-0.3, 0.0), "悪化は改善でないはず");
    expect_invalid([&] { (void)kadoka::adaptation::is_adaptation_improved(0.2, -0.1); },
                   "最低改善量が負は拒否されるはず");
    expect_invalid([&] { (void)kadoka::adaptation::is_adaptation_improved(std::nan(""), 0.0); },
                   "改善量が非有限は拒否されるはず");
    const std::vector<Episode> none;
    expect_invalid([&] { (void)kadoka::adaptation::adaptation_gain(none, zero); }, "評価 episode が空は拒否されるはず");
}

/* {
  "責務": "[test_unseen_task_evaluation: 未見 task の評価手順が、支援での適応と評価用の改善量・判定を正しく組み合わせ、不正入力を拒否することを検証する]",
  "処理": "[1: Reptile で学んだ初期値から支援 episode で適応し、結果が個別の手順と一致することを確認する] [2: 改善量と判定が最低改善量と整合することを確認する] [3: 不正入力の拒否を確認する]",
  "引数": "[]",
  "戻り値": "[]"
} */
void test_unseen_task_evaluation() {
    const std::vector<std::vector<Episode>> tasks{
        {make_episode({1.0}, 0.0, 0.8), make_episode({1.0}, 0.0, 0.8)},
        {make_episode({1.0}, 0.0, 0.9), make_episode({1.0}, 0.0, 0.9)},
    };
    const std::vector<double> zero{0.0};
    AdaptationConfig inner;
    inner.steps = 5;
    inner.regularization = 0.0;
    const std::vector<double> meta = meta_train_reptile(tasks, zero, 50, 0.5, inner);

    /* 未見 task は結果 0.85。支援 episode と評価用 episode は別々に用意する。 */
    const std::vector<Episode> support{make_episode({1.0}, 0.0, 0.85)};
    const std::vector<Episode> query{make_episode({1.0}, 0.0, 0.85), make_episode({1.0}, 0.0, 0.85)};
    const auto result = kadoka::adaptation::evaluate_unseen_task(meta, support, query, inner, 0.0);
    const std::vector<double> expected_adapter = adapt(meta, support, inner);
    require(result.adapter.size() == 1 && near(result.adapter[0], expected_adapter[0]),
            "評価の適応器は支援 episode での適応と一致するはず");
    require(near(result.gain, kadoka::adaptation::adaptation_gain(query, expected_adapter)),
            "評価の改善量は評価用 episode での改善量と一致するはず");
    require(result.gain > 0.0 && result.improved, "学んだ初期値からの適応は改善と判定されるはず");

    const auto strict = kadoka::adaptation::evaluate_unseen_task(meta, support, query, inner, 10.0);
    require(!strict.improved, "最低改善量を大きくすると改善と判定されないはず");

    const std::vector<Episode> none;
    expect_invalid([&] { (void)kadoka::adaptation::evaluate_unseen_task(meta, support, none, inner, 0.0); },
                   "評価用 episode が空は拒否されるはず");
    expect_invalid([&] { (void)kadoka::adaptation::evaluate_unseen_task(meta, support, query, inner, -0.1); },
                   "最低改善量が負は拒否されるはず");
    expect_invalid([&] { (void)kadoka::adaptation::evaluate_unseen_task(meta, support, query, inner, std::nan("")); },
                   "最低改善量が非有限は拒否されるはず");
    const std::vector<double> wrong_dim{0.0, 0.0};
    expect_invalid([&] { (void)kadoka::adaptation::evaluate_unseen_task(wrong_dim, support, query, inner, 0.0); },
                   "次元違いの初期値は拒否されるはず");
}

} // namespace

int main() {
    try {
        test_predict();
        test_mean_log_loss();
        test_adapt_reduces_loss();
        test_adapt_edge_cases();
        test_reptile();
        test_gain_and_judgement();
        test_unseen_task_evaluation();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_fast_adaptation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_fast_adaptation_test passed\n";
    return 0;
}
