#include "kadoka/engine.hpp"
#include "kadoka/mamba/mamba_engine.hpp"
#include "kadoka/mamba/mamba_model.hpp"
#include "kadoka/mamba/move_token.hpp"
#include "kadoka/mamba/ssm_cell.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::mamba::encode_board_token;
using kadoka::mamba::encode_move_token;
using kadoka::mamba::kBoardTokenDim;
using kadoka::mamba::kMoveTokenDim;
using kadoka::mamba::kStepTokenDim;
using kadoka::mamba::MambaConfig;
using kadoka::mamba::MambaEngine;
using kadoka::mamba::MambaModel;
using kadoka::mamba::SelectiveSsm;
using kadoka::mamba::SsmConfig;
using kadoka::mamba::SsmState;
using kadoka::mamba::WdlOutput;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/*
{
  "責務": { "expect": "条件が偽なら失敗を表す例外を投げる" },
  "引数": {
    "condition": "検査する条件",
    "message": "失敗時の説明"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "条件が偽の時" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "make_tokens": "テスト用の決定的な入力列を作る" },
  "処理": ["シードから作る擬似乱数で、各次元を [-1, 1) の値にする"],
  "引数": {
    "count": "作る入力の数",
    "dim": "1 入力の次元",
    "seed": "擬似乱数のシード"
  },
  "戻り値": { "tokens": "入力の列" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<std::vector<float>> make_tokens(std::size_t count, std::size_t dim, std::uint64_t seed) {
    std::uint64_t state = seed;
    std::vector<std::vector<float>> tokens(count, std::vector<float>(dim));
    for (auto& token : tokens) {
        for (float& value : token) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            value = static_cast<float>(static_cast<double>(state >> 11) / 4503599627370496.0 - 1.0);
        }
    }
    return tokens;
}

// 試験に使う SSM の大きさ（入力次元は本番と同じ）
SsmConfig test_config() {
    return SsmConfig{kStepTokenDim, 8, 8};
}

/*
{
  "責務": { "test_fixed_state_size": "状態の大きさが履歴の長さによらず一定であることを検証する" },
  "処理": ["0 手と 200 手の後で状態の要素数を比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "大きさが変わった時" }
}
*/
void test_fixed_state_size() {
    const SelectiveSsm ssm(test_config(), 550);
    SsmState state = ssm.initial_state();
    const std::size_t size = state.values().size();
    expect(size == 8 * 8, "initial state size must be channels x state_dim");
    const auto tokens = make_tokens(200, kStepTokenDim, 1);
    for (const auto& token : tokens) {
        (void)ssm.step(state, token);
    }
    expect(state.values().size() == size, "state size must not grow with history length");
}

/*
{
  "責務": { "test_causality": "後の入力を変えても、それより前の出力が変わらないことを検証する" },
  "処理": [
    "同じ接頭辞と異なる後続の入力を2系列で流す",
    "接頭辞の出力は完全に一致し、後続の出力は違う"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "接頭辞が一致しない、または後続が一致した時" }
}
*/
void test_causality() {
    const SelectiveSsm ssm(test_config(), 550);
    auto left = make_tokens(20, kStepTokenDim, 2);
    auto right = left;
    // 10 手目以降だけを変える
    const auto alternative = make_tokens(10, kStepTokenDim, 3);
    for (std::size_t t = 10; t < 20; ++t) {
        right[t] = alternative[t - 10];
    }
    SsmState a = ssm.initial_state();
    SsmState b = ssm.initial_state();
    bool suffix_differs = false;
    for (std::size_t t = 0; t < 20; ++t) {
        const auto out_a = ssm.step(a, left[t]);
        const auto out_b = ssm.step(b, right[t]);
        if (t < 10) {
            expect(out_a == out_b, "prefix outputs must not depend on later inputs");
        } else if (out_a != out_b) {
            suffix_differs = true;
        }
    }
    expect(suffix_differs, "suffix outputs must depend on the suffix inputs");
}

/*
{
  "責務": { "test_clone_branch": "状態を複製して分岐させても、互いの更新が影響しないことを検証する" },
  "処理": [
    "初期状態を1手進め、その複製と元をそれぞれ別の手で進める",
    "それぞれを同じ入力だけで作った参照の状態と比べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "分岐の結果が参照と一致しない時" }
}
*/
void test_clone_branch() {
    const SelectiveSsm ssm(test_config(), 550);
    const auto tokens = make_tokens(3, kStepTokenDim, 4);

    SsmState original = ssm.initial_state();
    (void)ssm.step(original, tokens[0]);
    SsmState branch = original;
    (void)ssm.step(original, tokens[1]);
    (void)ssm.step(branch, tokens[2]);

    SsmState ref_original = ssm.initial_state();
    (void)ssm.step(ref_original, tokens[0]);
    (void)ssm.step(ref_original, tokens[1]);
    SsmState ref_branch = ssm.initial_state();
    (void)ssm.step(ref_branch, tokens[0]);
    (void)ssm.step(ref_branch, tokens[2]);

    expect(original.values() == ref_original.values(), "original state must follow its own history");
    expect(branch.values() == ref_branch.values(), "cloned state must follow its own history");
    expect(original.hash() != branch.hash(), "branches with different inputs must differ");
}

/*
{
  "責務": { "test_restore": "保存した状態から復元すると、続きの出力と状態が元と一致することを検証する" },
  "処理": [
    "5 手進めた状態の実数列を保存して復元する",
    "同じ次の入力で進め、出力と状態のハッシュを比べる",
    "大きさが違う実数列の復元は拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "復元後の続きが一致しない、または不正な大きさが通った時" }
}
*/
void test_restore() {
    const SelectiveSsm ssm(test_config(), 550);
    const auto tokens = make_tokens(6, kStepTokenDim, 5);
    SsmState state = ssm.initial_state();
    for (std::size_t t = 0; t < 5; ++t) {
        (void)ssm.step(state, tokens[t]);
    }
    SsmState restored = ssm.restore_state(state.values());
    const auto out_original = ssm.step(state, tokens[5]);
    const auto out_restored = ssm.step(restored, tokens[5]);
    expect(out_original == out_restored, "restored state must reproduce the continuation output");
    expect(state.hash() == restored.hash(), "restored state must reproduce the continuation state");

    const std::vector<float> wrong(3, 0.0f);
    bool rejected = false;
    try {
        (void)ssm.restore_state(wrong);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "restore must reject a state of the wrong size");
}

/*
{
  "責務": { "test_long_range": "初期の入力が、十分後の出力にわずかでも残ることを検証する" },
  "処理": [
    "先頭だけが異なる2系列を 60 手流す",
    "最後の出力の差の最大値が閾値より大きいことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "差が閾値以下の時" }
}
*/
void test_long_range() {
    const SelectiveSsm ssm(test_config(), 550);
    auto left = make_tokens(60, kStepTokenDim, 6);
    auto right = left;
    right[0] = make_tokens(1, kStepTokenDim, 7)[0];
    SsmState a = ssm.initial_state();
    SsmState b = ssm.initial_state();
    std::vector<float> last_a;
    std::vector<float> last_b;
    for (std::size_t t = 0; t < 60; ++t) {
        last_a = ssm.step(a, left[t]);
        last_b = ssm.step(b, right[t]);
    }
    float diff = 0.0f;
    for (std::size_t c = 0; c < last_a.size(); ++c) {
        diff = std::max(diff, std::fabs(last_a[c] - last_b[c]));
    }
    expect(diff > 1e-6f, "an early input must remain visible after 60 steps");
}

/*
{
  "責務": { "test_determinism": "同じシードで同じ出力になり、シードが違えば違う出力になることを検証する" },
  "処理": ["同じ履歴を2つのモデルで再生して比べる", "シードの違うモデルで比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "同じシードで一致しない、または違うシードで一致した時" }
}
*/
void test_determinism() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start, start.after_move(kadoka::shogi::generate_legal_moves(start).front())};
    const MambaModel first(MambaConfig{});
    const MambaModel second(MambaConfig{});
    const MambaModel other(MambaConfig{.seed = 551});
    expect(first.replay(history).output == second.replay(history).output, "same seed must give the same output");
    expect(first.replay(history).output != other.replay(history).output, "different seeds must give different outputs");
}

/*
{
  "責務": { "test_same_position_different_history": "同じ局面でも履歴が違えば状態が違うことを検証する" },
  "処理": [
    "現局面だけの履歴と、1手前からの履歴で同じ局面に達する2通りを作る",
    "最後の状態のハッシュが違うことを確かめる",
    "同じ履歴の再生は同じ状態になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "状態の区別または再現性が成り立たない時" }
}
*/
void test_same_position_different_history() {
    const Position start = Position::startpos();
    const Position current = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    const MambaModel model(MambaConfig{});
    const std::vector<Position> only_current{current};
    const std::vector<Position> with_prefix{start, current};
    const SsmState alone = model.replay(only_current).state;
    const SsmState prefixed = model.replay(with_prefix).state;
    expect(alone.hash() != prefixed.hash(), "same position with different history must differ in state");
    expect(prefixed.hash() == model.replay(with_prefix).state.hash(), "same history must replay identically");
}

/*
{
  "責務": { "test_unlinked_history": "連続する局面を結ぶ合法手が無い履歴を拒否することを検証する" },
  "処理": ["初期局面と2手先の局面を並べた履歴を再生し、invalid_argument になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "拒否されなかった時" }
}
*/
void test_unlinked_history() {
    const Position start = Position::startpos();
    const Position one = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    const Position two = one.after_move(kadoka::shogi::generate_legal_moves(one).front());
    const MambaModel model(MambaConfig{});
    const std::vector<Position> broken{start, two};
    bool rejected = false;
    try {
        (void)model.replay(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "a history with no legal link must be rejected");
    bool empty_rejected = false;
    try {
        (void)model.replay(std::span<const Position>{});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    expect(empty_rejected, "an empty history must be rejected");
}

/*
{
  "責務": { "test_tokens": "着手と局面の入力の次元と、主要な one-hot の位置を検証する" },
  "処理": [
    "着手の特徴の次元と、動かした駒が 1 つだけ立つことを確かめる",
    "局面の要約の次元と、手番の one-hot を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "次元または one-hot が期待と違う時" }
}
*/
void test_tokens() {
    const Position start = Position::startpos();
    const Move move = kadoka::shogi::generate_legal_moves(start).front();
    const auto move_token = encode_move_token(start, move);
    expect(move_token.size() == kMoveTokenDim, "move token dimension");
    float moved_sum = 0.0f;
    for (std::size_t index = 0; index < 15; ++index) {
        moved_sum += move_token[index];
    }
    expect(moved_sum == 1.0f, "exactly one moved piece kind must be set");
    const auto board_token = encode_board_token(start);
    expect(board_token.size() == kBoardTokenDim, "board token dimension");
    expect(board_token[42] == 1.0f && board_token[43] == 0.0f, "black to move must be encoded");
}

/*
{
  "責務": { "test_invalid_inputs": "次元が 0 の設定と、大きさの違う入力を拒否することを検証する" },
  "処理": ["入力次元 0 の構築を拒否すること", "大きさの違う入力の step を拒否すること"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "拒否されなかった時" }
}
*/
void test_invalid_inputs() {
    bool zero_rejected = false;
    try {
        const SelectiveSsm bad(SsmConfig{0, 8, 8}, 550);
    } catch (const std::invalid_argument&) {
        zero_rejected = true;
    }
    expect(zero_rejected, "zero input dimension must be rejected");

    const SelectiveSsm ssm(test_config(), 550);
    SsmState state = ssm.initial_state();
    const std::vector<float> short_input(kStepTokenDim - 1, 0.0f);
    bool short_rejected = false;
    try {
        (void)ssm.step(state, short_input);
    } catch (const std::invalid_argument&) {
        short_rejected = true;
    }
    expect(short_rejected, "wrong input size must be rejected");
}

/*
{
  "責務": { "throws_invalid_argument": "与えた処理が invalid_argument を投げるかを調べる" },
  "処理": ["処理を実行し、invalid_argument を捕まえたら真を返す"],
  "引数": { "action": "調べる処理" },
  "戻り値": { "thrown": "invalid_argument が投げられたら真" },
  "副作用": { "action": "処理を実行する" },
  "エラー": { "runtime_error": "invalid_argument 以外の例外は外へ送る" }
}
*/
template <typename Action> bool throws_invalid_argument(Action&& action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_non_finite_inputs": "NaN と無限大の入力・復元値・WDL を拒否することを検証する" },
  "処理": [
    "NaN と無限大の入力の step を拒否することを確かめる",
    "NaN を含む復元値を拒否することを確かめる",
    "NaN と無限大の WDL の score_cp を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "拒否されなかった時" }
}
*/
void test_non_finite_inputs() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    const SelectiveSsm ssm(test_config(), 550);
    SsmState state = ssm.initial_state();
    std::vector<float> input(kStepTokenDim, 0.0f);
    input[3] = nan;
    expect(throws_invalid_argument([&] { (void)ssm.step(state, input); }), "NaN input must be rejected");
    input[3] = inf;
    expect(throws_invalid_argument([&] { (void)ssm.step(state, input); }), "infinite input must be rejected");

    std::vector<float> values(test_config().channels * test_config().state_dim, 0.0f);
    values[5] = nan;
    expect(throws_invalid_argument([&] { (void)ssm.restore_state(values); }), "NaN state must be rejected");

    const MambaModel model(MambaConfig{});
    expect(throws_invalid_argument([&] { (void)model.score_cp(WdlOutput{nan, 0.0f, 0.0f}); }),
           "NaN wdl must be rejected");
    expect(throws_invalid_argument([&] { (void)model.score_cp(WdlOutput{0.5f, 0.0f, inf}); }),
           "infinite wdl must be rejected");
}

/*
{
  "責務": { "test_empty_move_source": "移動元が空の升を指す着手を拒否することを検証する" },
  "処理": ["平手の初期局面で、駒の無い 5五 から 5四 への手を符号化し、拒否されることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "拒否されなかった時" }
}
*/
void test_empty_move_source() {
    const Position start = Position::startpos();
    Move move{};
    move.from = kadoka::shogi::Square{5, 5};
    move.to = kadoka::shogi::Square{5, 4};
    expect(throws_invalid_argument([&] { (void)encode_move_token(start, move); }),
           "move from an empty square must be rejected");
}

/*
{
  "責務": { "test_engine": "MambaEngine が履歴つき・履歴なしの両方で合法手を返すことを検証する" },
  "処理": [
    "履歴つき探索で、返した手が合法手であり、history_aware が true であることを確かめる",
    "履歴の末尾が違う要求を拒否することを確かめる",
    "履歴なし探索で合法手を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "合法性・拒否・履歴なしの結果が期待と違う時" }
}
*/
void test_engine() {
    const Position start = Position::startpos();
    const Position current = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    const std::vector<Position> history{start, current};
    MambaEngine engine;
    expect(engine.history_aware(), "MambaEngine must be history aware");
    expect(engine.name() == "mamba_ssm_v0", "engine name");

    const kadoka::shogi::SearchLimits limits{};
    const kadoka::shogi::SearchRequest request{current, limits, {history}};
    const auto result = engine.search(request);
    const auto legal = kadoka::shogi::generate_legal_moves(current);
    const bool is_legal = std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
        return move.from == result.best_move.from && move.to == result.best_move.to &&
               move.drop_piece == result.best_move.drop_piece && move.promote == result.best_move.promote;
    });
    expect(is_legal, "history-aware search must return a legal move");
    expect(result.action == kadoka::shogi::EngineAction::Move, "a move action is expected");

    bool mismatch_rejected = false;
    const kadoka::shogi::SearchRequest mismatch{start, limits, {history}};
    try {
        (void)engine.search(mismatch);
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    expect(mismatch_rejected, "history ending elsewhere must be rejected");

    const auto history_free = engine.search(start, limits);
    const auto start_legal = kadoka::shogi::generate_legal_moves(start);
    expect(history_free.nodes == start_legal.size(), "history-free search evaluates every legal move");
}

} // namespace

int main() {
    try {
        test_fixed_state_size();
        test_causality();
        test_clone_branch();
        test_restore();
        test_long_range();
        test_determinism();
        test_same_position_different_history();
        test_unlinked_history();
        test_tokens();
        test_invalid_inputs();
        test_non_finite_inputs();
        test_empty_move_source();
        test_engine();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_mamba_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_mamba_test passed\n";
    return 0;
}
