#include "kadoka/ssm/selective_state_model.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ssm::SelectiveStateConfig;
using kadoka::ssm::SelectiveStateModel;
using kadoka::ssm::SelectiveStateSnapshot;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_input: 決定的な入力特徴を作る],
//   処理: [1: 手番indexと要素indexから規則的な値を作る],
//   引数: [dim: 入力次元] [step_index: 手番のindex] [salt: 系列を区別する値],
//   戻り値: [入力特徴]
// }
std::vector<double> make_input(const std::size_t dim, const std::size_t step_index, const double salt) {
    std::vector<double> input(dim);
    for (std::size_t j = 0; j < dim; ++j)
        input[j] = std::sin(0.37 * static_cast<double>(step_index + 1) + 0.91 * static_cast<double>(j) + salt);
    return input;
}

// {
//   責務: [feed: モデルへ系列を順に入力する],
//   処理: [1: 各手番の入力を作って step へ渡す],
//   引数: [model: 更新するモデル] [begin: 開始手番] [count: 入力数] [salt: 系列を区別する値],
//   戻り値: [],
//   副作用: [modelの状態を更新する]
// }
void feed(SelectiveStateModel& model, const std::size_t begin, const std::size_t count, const double salt) {
    for (std::size_t t = begin; t < begin + count; ++t) {
        const auto input = make_input(model.config().input_dim, t, salt);
        model.step(input);
    }
}

// {
//   責務: [same_state: 2つの状態が要素ごとに完全に一致するかを判定する],
//   処理: [1: 長さを比べる] [2: 要素を厳密に比べる],
//   引数: [a: 比較する状態] [b: 比較する状態],
//   戻り値: [一致すればtrue],
//   副作用: [なし]
// }
bool same_state(std::span<const double> a, std::span<const double> b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

// {
//   責務: [expect_throws: 関数が指定の例外を送出することを確認する],
//   処理: [1: 関数を実行する] [2: invalid_argument が出なければ失敗にする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [例外が出なければruntime_error]
// }
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_config_validation: 不正な次元を拒否し、正しい次元を受け入れる],
//   処理: [1: state_dim=0 と input_dim=0 を拒否する] [2: 正の次元で構築できる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_config_validation() {
    expect_throws([] { SelectiveStateModel m(SelectiveStateConfig{0, 8, 1}); }, "state_dim=0 must be rejected");
    expect_throws([] { SelectiveStateModel m(SelectiveStateConfig{16, 0, 1}); }, "input_dim=0 must be rejected");
    SelectiveStateModel ok(SelectiveStateConfig{4, 3, 1});
    require(ok.state().size() == 4, "state size must equal state_dim");
}

// {
//   責務: [test_fixed_size_state: 入力数によらず状態の次元とバイト数が変わらないことを確認する],
//   処理: [1: 初期状態が0であることを確認する] [2: 多数の入力後も状態次元とバイト数が同じであることを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_fixed_size_state() {
    SelectiveStateModel model(SelectiveStateConfig{16, 8, 550});
    const std::size_t bytes_before = model.state_bytes();
    for (const double v : model.state())
        require(v == 0.0, "initial state must be zero");
    feed(model, 0, 500, 0.0);
    require(model.state().size() == 16, "state size must stay fixed after many steps");
    require(model.state_bytes() == bytes_before, "state bytes must not depend on history length");
    require(model.steps() == 500, "steps must count every input");
}

// {
//   責務: [test_determinism: 同じseedと入力なら同じ状態になり、seedが違えば状態が変わることを確認する],
//   処理: [1: 同じ設定の2モデルへ同じ系列を入力して比較する] [2: seedだけ違うモデルの結果が異なることを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_determinism() {
    SelectiveStateModel a(SelectiveStateConfig{12, 6, 7});
    SelectiveStateModel b(SelectiveStateConfig{12, 6, 7});
    SelectiveStateModel c(SelectiveStateConfig{12, 6, 8});
    feed(a, 0, 40, 0.1);
    feed(b, 0, 40, 0.1);
    feed(c, 0, 40, 0.1);
    require(same_state(a.state(), b.state()), "same seed and input must give identical state");
    require(!same_state(a.state(), c.state()), "different seed must give a different state");
}

// {
//   責務: [test_causality: 未来の入力が過去の状態に影響しないことを確認する],
//   処理: [1: 同じ接頭辞の後で入力を変えたモデルを作る] [2: 接頭辞時点の状態が一致することを確認する] [3: その後は状態が分かれることを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_causality() {
    const SelectiveStateConfig config{10, 5, 3};
    SelectiveStateModel prefix_only(config);
    SelectiveStateModel with_future_a(config);
    SelectiveStateModel with_future_b(config);
    feed(prefix_only, 0, 20, 0.2);
    feed(with_future_a, 0, 20, 0.2);
    feed(with_future_b, 0, 20, 0.2);
    const std::vector<double> at_prefix(prefix_only.state().begin(), prefix_only.state().end());
    require(same_state(with_future_a.state(), at_prefix), "state at prefix must not depend on later input");

    feed(with_future_a, 20, 5, 0.5);
    feed(with_future_b, 20, 5, 0.9);
    require(!same_state(with_future_a.state(), with_future_b.state()), "different future inputs must diverge");
}

// {
//   責務: [test_branch_clone: 分岐点で状態をコピーすると、枝ごとに独立して進むことを確認する],
//   処理: [1: 分岐点で本体をコピーする] [2: 両方へ別の入力を与える] [3: 本体の分岐前状態が変わらないことと枝の独立を確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_branch_clone() {
    SelectiveStateModel base(SelectiveStateConfig{8, 4, 11});
    feed(base, 0, 15, 0.3);
    const std::vector<double> branch_point(base.state().begin(), base.state().end());

    SelectiveStateModel branch = base; // 値のコピーが分岐（clone）になる
    feed(branch, 15, 6, 0.7);
    require(same_state(base.state(), branch_point), "clone must not change the original state");

    feed(base, 15, 6, 0.1);
    require(!same_state(base.state(), branch.state()), "branches with different inputs must stay independent");
}

// {
//   責務: [test_snapshot_restore: 保存した時点へ戻し、同じ入力で同じ状態を再現できることを確認する],
//   処理: [1: 分岐点で保存する] [2: 続きを入力して結果を記録する] [3: 復元して同じ続きを入力し一致を確認する] [4: 次元違いの復元を拒否する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_snapshot_restore() {
    SelectiveStateModel model(SelectiveStateConfig{9, 5, 21});
    feed(model, 0, 12, 0.4);
    const SelectiveStateSnapshot saved = model.snapshot();

    feed(model, 12, 10, 0.6);
    const std::vector<double> first_run(model.state().begin(), model.state().end());
    const std::uint64_t first_steps = model.steps();

    model.restore(saved);
    require(model.steps() == 12, "restore must reset the step count");
    feed(model, 12, 10, 0.6);
    require(same_state(model.state(), first_run), "replay after restore must reproduce the state");
    require(model.steps() == first_steps, "replay after restore must reproduce the step count");

    SelectiveStateModel other(SelectiveStateConfig{5, 5, 21});
    expect_throws([&] { other.restore(saved); }, "restore with a different state size must be rejected");
}

// {
//   責務: [test_missing_history_reset: 履歴が欠損した時の reset が初期状態と一致することを確認する],
//   処理: [1: 入力後に reset する] [2: 新規モデルと状態・更新回数が一致することを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_missing_history_reset() {
    const SelectiveStateConfig config{6, 4, 5};
    SelectiveStateModel used(config);
    feed(used, 0, 9, 0.8);
    used.reset();
    SelectiveStateModel fresh(config);
    require(same_state(used.state(), fresh.state()), "reset must match a fresh model state");
    require(used.steps() == 0, "reset must clear the step count");
}

// {
//   責務: [test_history_order: 同じ入力集合でも順序が違えば状態が分かれ、履歴が状態に残ることを確認する],
//   処理: [1: 同じ2入力を逆順に与える] [2: 状態が一致しないことを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_history_order() {
    const SelectiveStateConfig config{8, 4, 13};
    const auto x = make_input(4, 0, 0.0);
    const auto y = make_input(4, 1, 0.0);
    SelectiveStateModel xy(config);
    SelectiveStateModel yx(config);
    xy.step(x);
    xy.step(y);
    yx.step(y);
    yx.step(x);
    require(!same_state(xy.state(), yx.state()), "different history order must give different state");
}

// {
//   責務: [test_long_dependency: 十分前の入力が減衰しつつも状態に残ることを確認する],
//   処理: [1: 先頭入力だけ変えた2系列を作る] [2: 長い後続入力の後も状態が一致しないことを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_long_dependency() {
    const SelectiveStateConfig config{8, 4, 17};
    SelectiveStateModel a(config);
    SelectiveStateModel b(config);
    a.step(make_input(4, 0, 0.0));
    b.step(make_input(4, 0, 1.0));
    feed(a, 1, 60, 0.2);
    feed(b, 1, 60, 0.2);
    require(!same_state(a.state(), b.state()), "earlier input must still influence the state after many steps");
    for (const double v : a.state())
        require(std::isfinite(v), "state must stay finite over long sequences");
}

// {
//   責務: [test_input_validation: 入力次元の違いと非有限値を拒否し、拒否時に状態が変わらないことを確認する],
//   処理: [1: 次元違いを拒否する] [2: NaNとinfを拒否する] [3: 拒否後の状態が変わらないことを確認する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と違えばruntime_error]
// }
void test_input_validation() {
    SelectiveStateModel model(SelectiveStateConfig{5, 3, 2});
    feed(model, 0, 4, 0.0);
    const std::vector<double> before(model.state().begin(), model.state().end());
    const std::vector<double> wrong_size(2, 0.5);
    expect_throws([&] { model.step(wrong_size); }, "input size mismatch must be rejected");
    const std::vector<double> nan_input{0.1, std::numeric_limits<double>::quiet_NaN(), 0.2};
    expect_throws([&] { model.step(nan_input); }, "NaN input must be rejected");
    const std::vector<double> inf_input{0.1, std::numeric_limits<double>::infinity(), 0.2};
    expect_throws([&] { model.step(inf_input); }, "infinite input must be rejected");
    require(same_state(model.state(), before), "rejected input must not change the state");
    require(model.steps() == 4, "rejected input must not count as a step");
}

} // namespace

int main() {
    try {
        test_config_validation();
        test_fixed_size_state();
        test_determinism();
        test_causality();
        test_branch_clone();
        test_snapshot_restore();
        test_missing_history_reset();
        test_history_order();
        test_long_dependency();
        test_input_validation();
    } catch (const std::exception& e) {
        std::cerr << "ssm_state_model_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "ssm_state_model_test passed\n";
    return 0;
}
