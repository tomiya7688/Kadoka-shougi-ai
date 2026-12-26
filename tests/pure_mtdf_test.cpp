#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/mtdf/mtdf_search.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [contains_move: 合法手の列に指定の手（移動元・移動先・打つ駒・成り）が含まれるかを調べる],
//   引数: [moves: 合法手の列] [move: 調べる指し手],
//   戻り値: [含まれていれば true],
//   処理: [1: 各合法手の移動元・移動先・打つ駒・成りを比べる],
//   副作用: [なし],
//   エラー: [なし]
// }
bool contains_move(const std::vector<kadoka::shogi::Move>& moves, const kadoka::shogi::Move& move) {
    for (const auto& candidate : moves) {
        if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
            candidate.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [reference_negamax: TTも枝刈りも使わない全幅のnegamaxで、同じ評価と詰みの規則の値を求める（検証の基準）],
//   引数: [position: 局面] [depth: 残り深さ] [ply: 根からの手数] [evaluator: 評価関数],
//   戻り値: [score: 手番側の視点の評価値],
//   処理: [1: 合法手が無ければ詰み点を返す] [2: 残り深さ0なら静的評価を返す] [3: 全ての子の最大を取る],
//   副作用: [なし],
//   エラー: [なし]
// }
int reference_negamax(const kadoka::shogi::Position& position, int depth, int ply,
                      const kadoka::alpha_beta::Evaluator& evaluator) {
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -kadoka::alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }
    int best = -kadoka::alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const int score = -reference_negamax(position.after_move(move), depth - 1, ply + 1, evaluator);
        if (score > best) {
            best = score;
        }
    }
    return best;
}

// {
//   責務: [make_position: 開始局面から先頭の合法手を指定回数進めた局面を作る（決定的な途中局面）],
//   引数: [steps: 進める手数],
//   戻り値: [position: 作った局面],
//   処理: [1: 開始局面を作る] [2: 合法手の先頭を steps 回指す],
//   副作用: [なし],
//   エラー: [合法手が無くなった時は runtime_error]
// }
kadoka::shogi::Position make_position(int steps) {
    auto position = kadoka::shogi::Position::startpos();
    for (int i = 0; i < steps; ++i) {
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        if (moves.empty()) {
            throw std::runtime_error("途中局面の作成中に合法手が無くなりました");
        }
        position = position.after_move(moves.front());
    }
    return position;
}

// {
//   責務: [test_matches_reference: MTD(f) の評価値が全幅negamaxと一致し、最善手が合法で、同じ入力で決定的であることを検証する],
//   処理: [1: 途中局面と深さ1〜3の組を巡る] [2: 探索の値を全幅negamaxと比べる] [3: 最善手の合法性と再実行の一致を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_matches_reference() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    for (const int steps : {0, 1, 4}) {
        const auto position = make_position(steps);
        const auto legal = kadoka::shogi::generate_legal_moves(position);
        for (int depth = 1; depth <= 3; ++depth) {
            kadoka::mtdf::MtdfOptions options;
            options.max_depth = depth;
            const auto result = search.search(position, options);
            expect(result.depth_reached == depth, "深さ上限まで完了しませんでした");
            expect(result.probes >= static_cast<std::uint64_t>(2 * depth),
                   "根の探索回数が各深さの最低回数（ゼロ幅と最終の窓）を下回りました");
            expect(result.best_move.has_value(), "最善手がありません");
            expect(contains_move(legal, *result.best_move), "最善手が合法手ではありません");
            expect(result.score == reference_negamax(position, depth, 0, evaluator),
                   "MTD(f) の評価値が全幅negamaxと一致しません");

            const auto again = search.search(position, options);
            expect(again.score == result.score && again.depth_reached == result.depth_reached,
                   "同じ入力で結果が変わりました");
            expect(again.best_move->to == result.best_move->to && again.best_move->from == result.best_move->from,
                   "同じ入力で最善手が変わりました");
        }
    }
}

// {
//   責務: [test_king_safety_evaluator: 別の評価関数（玉安全点つき）でも全幅negamaxと一致することを検証する],
//   処理: [1: KingSafetyEvaluator で探索する] [2: 全幅negamaxの値と比べる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_king_safety_evaluator() {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = make_position(2);
    kadoka::mtdf::MtdfOptions options;
    options.max_depth = 2;
    const auto result = search.search(position, options);
    expect(result.score == reference_negamax(position, 2, 0, evaluator),
           "玉安全点つきの評価で MTD(f) の値が全幅negamaxと一致しません");
}

// {
//   責務: [test_node_limit_fallback: ノード上限が極小のとき完了した深さが無くても合法fallbackを返すことを検証する],
//   処理: [1: node_limit を1にして探索する] [2: 完了深さが0で最善手が合法であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_node_limit_fallback() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = make_position(1);
    kadoka::mtdf::MtdfOptions options;
    options.max_depth = 4;
    options.node_limit = 1;
    const auto result = search.search(position, options);
    expect(result.depth_reached == 0, "予算切れの深さが完了として扱われました");
    expect(result.best_move.has_value(), "合法fallbackの手がありません");
    expect(contains_move(kadoka::shogi::generate_legal_moves(position), *result.best_move),
           "合法fallbackの手が合法手ではありません");
    expect(result.nodes <= 1, "ノード上限を超えて探索しました");
}

// {
//   責務: [test_time_limit: 時間上限が極小でも完了した結果（または合法fallback）を返し、深さが上限を超えないことを検証する],
//   処理: [1: time_limit_ms を1にして深さ8で探索する] [2: 最善手が合法で深さが上限以下であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_time_limit() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = kadoka::shogi::Position::startpos();
    kadoka::mtdf::MtdfOptions options;
    options.max_depth = 8;
    options.time_limit_ms = 1;
    const auto result = search.search(position, options);
    expect(result.depth_reached <= 8, "深さが上限を超えました");
    expect(result.best_move.has_value(), "最善手がありません");
    expect(contains_move(kadoka::shogi::generate_legal_moves(position), *result.best_move),
           "時間切れ時の手が合法手ではありません");
}

// {
//   責務: [test_cancel: 取消フラグが立っていれば探索を始めず合法fallbackを返し、立っていなければ結果が変わらないことを検証する],
//   処理: [1: 取消フラグを true にして探索しノードが0で合法手を返すことを確かめる] [2: 偽のフラグで全幅negamaxと一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_cancel() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = make_position(1);

    std::atomic<bool> cancelled{true};
    kadoka::mtdf::MtdfOptions options;
    options.max_depth = 3;
    options.cancel = &cancelled;
    const auto stopped = search.search(position, options);
    expect(stopped.depth_reached == 0, "取消済みの探索で深さが完了しました");
    expect(stopped.nodes == 0, "取消済みの探索がノードを探索しました");
    expect(stopped.best_move.has_value() &&
               contains_move(kadoka::shogi::generate_legal_moves(position), *stopped.best_move),
           "取消時の合法fallbackが合法手ではありません");

    std::atomic<bool> running{false};
    options.cancel = &running;
    options.max_depth = 2;
    const auto result = search.search(position, options);
    expect(result.depth_reached == 2, "取消フラグが偽の時に深さ2まで完了しませんでした");
    expect(result.score == reference_negamax(position, 2, 0, evaluator),
           "取消フラグが偽の時に評価値が全幅negamaxと一致しません");
}

// {
//   責務: [test_invalid_options: 0以下の上限が invalid_argument になることを検証する],
//   処理: [1: max_depth・node_limit・time_limit_ms をそれぞれ0にして探索する] [2: 3つとも例外になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [例外が出ない時は runtime_error]
// }
void test_invalid_options() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = kadoka::shogi::Position::startpos();

    kadoka::mtdf::MtdfOptions depth_zero;
    depth_zero.max_depth = 0;
    kadoka::mtdf::MtdfOptions node_zero;
    node_zero.node_limit = 0;
    kadoka::mtdf::MtdfOptions time_zero;
    time_zero.time_limit_ms = 0;

    for (const auto* options : {&depth_zero, &node_zero, &time_zero}) {
        bool thrown = false;
        try {
            static_cast<void>(search.search(position, *options));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        expect(thrown, "0以下の上限が invalid_argument になりませんでした");
    }
}

// {
//   責務: [test_checkmated_position: 合法手の無い詰みの固定局面で、最善手が無く評価値が詰み点になることを検証する],
//   処理: [1: 後手玉5a・先手金5b・先手飛5c・先手玉5iの局面を読む（後手は合法手が無い）] [2: 探索して最善手が無いことと評価値が -kMateScore であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [テスト失敗時は例外を送出する],
//   エラー: [不一致は runtime_error]
// }
void test_checkmated_position() {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const kadoka::mtdf::MtdfSearch search(evaluator);
    const auto position = kadoka::shogi::Position::from_sfen("4k4/4G4/4R4/9/9/9/9/9/4K4 w - 1");
    expect(kadoka::shogi::generate_legal_moves(position).empty(), "詰みの固定局面に合法手があります");
    kadoka::mtdf::MtdfOptions options;
    options.max_depth = 3;
    const auto result = search.search(position, options);
    expect(!result.best_move.has_value(), "合法手の無い局面で最善手が返りました");
    expect(result.score == -kadoka::alpha_beta::kMateScore, "詰みの評価値が -kMateScore になりません");
}

} // namespace

// {
//   責務: [main: MTD(f) 探索の検証を順に実行し、全て通れば0を返す],
//   引数: [なし],
//   戻り値: [終了コード: 全て成功で0、失敗で1],
//   処理: [1: 各検証を実行する] [2: 例外を失敗として表示する],
//   副作用: [標準出力と標準エラーに結果を書く]
// }
int main() {
    try {
        test_matches_reference();
        test_king_safety_evaluator();
        test_node_limit_fallback();
        test_time_limit();
        test_cancel();
        test_invalid_options();
        test_checkmated_position();
    } catch (const std::exception& error) {
        std::cerr << "pure_mtdf_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_mtdf_test passed\n";
    return 0;
}
