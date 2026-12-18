// エゴギターマシーンの実局面ベンチ。
// 使い方:
//   real_position_bench eval [weights.txt]   … 保留局面で最善手一致率・自己対局・バッチ同値性を測る
//   real_position_bench emit <out.tsv>       … 学習用の教師データ（特徴量・探索訪問分布）を書く
//   real_position_bench tune                 … 訓練局面で c_visit と c_scale の組を比べ、一致率の高い組を表示する
// 局面は engine の合法手生成で作った固定 seed の自己対局の局面（人間の棋譜ではない）。
// 評価は駒得の静的評価と相手応手の確率的サンプルによる1回のシミュレーションで、NN ではない（#498）。

#include "kadoka/ego_guitar/ego_guitar_search.hpp"
#include "kadoka/ego_guitar/shogi_adapter.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ego_guitar::BatchLimits;
using kadoka::ego_guitar::GumbelConfig;
using kadoka::ego_guitar::GumbelRootSearch;
using kadoka::ego_guitar::PuctRootBaseline;
using kadoka::ego_guitar::SearchResult;
using kadoka::ego_guitar::shogi::kMoveFeatureCount;
using kadoka::ego_guitar::shogi::MoveFeatures;
using kadoka::ego_guitar::shogi::RootChildren;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

constexpr std::size_t kCorpusSize = 200;
constexpr std::size_t kTrainCount = 150;
constexpr std::uint32_t kMinPly = 20;
constexpr std::uint32_t kMaxPly = 120;
constexpr std::uint32_t kStride = 5;
constexpr double kPuctExploration = 1.5;
constexpr std::uint64_t kBudgets[] = {10, 16, 32, 64, 128, 256};
constexpr int kRepeats = 2;
constexpr std::size_t kMatchGames = 40;
constexpr int kMatchPlies = 80;
constexpr std::uint64_t kMatchBudgets[] = {16, 32, 64, 128};

// {
//   責務: [require: 条件が偽なら失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [mix: 複数の値から再現可能な seed を作る],
//   処理: [1: splitmix64 の混合を値ごとに行う],
//   引数: [values: 混ぜる値],
//   戻り値: [seed: 混合した seed],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t mix(std::initializer_list<std::uint64_t> values) {
    std::uint64_t state = 0x9e3779b97f4a7c15ULL;
    for (const std::uint64_t value : values) {
        state += value + 0x9e3779b97f4a7c15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        state = z ^ (z >> 31);
    }
    return state;
}

using LinearWeights = kadoka::ego_guitar::shogi::LinearPriorCheckpoint;

// {
//   責務: [load_weights: 学習済み重みのチェックポイントを読む（版と特徴量数の検証は接続層が行う）],
//   処理: [1: 接続層の load_linear_prior に委ねる],
//   引数: [path: 重みファイル],
//   戻り値: [weights: 読み込んだチェックポイント],
//   副作用: [ファイルを読む],
//   エラー: [接続層の検証違反は runtime_error]
// }
LinearWeights load_weights(const std::string& path) {
    return kadoka::ego_guitar::shogi::load_linear_prior(path);
}

// {
//   責務: [priors_for: 根の事前確率を作る（重みが無ければ駒得の softmax、あれば学習済みの線形 softmax）],
//   処理: [1: 重みが無ければ rc の事前確率を返す] [2: 重みがあれば接続層の線形 softmax を返す],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [weights: 学習済み重み（無ければ null）],
//   戻り値: [priors: 根の合法手ごとの事前確率],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> priors_for(const Position& root, const RootChildren& children, const LinearWeights* weights) {
    if (weights == nullptr)
        return children.priors;
    return kadoka::ego_guitar::shogi::linear_prior_priors(root, children, weights->weights);
}

// {
//   責務: [SearchOutcome: 1回の探索の結果と経過時間（ミリ秒）を保持する],
//   フィールド: [result: 探索結果] [ms: 探索に使った時間（ミリ秒）]
// }
struct SearchOutcome {
    SearchResult result;
    double ms = 0.0;
};

// {
//   責務: [timed_ms: 関数の実行時間をミリ秒で返す],
//   処理: [1: 開始時刻を取る] [2: 関数を実行する] [3: 経過時間を返す],
//   引数: [work: 実行する処理],
//   戻り値: [ms: 経過時間（ミリ秒）],
//   副作用: [work を実行する],
//   エラー: [work の例外をそのまま送出する]
// }
template <typename Work> double timed_ms(Work&& work) {
    const auto start = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// {
//   責務: [run_gumbel: 根の合法手の中から Gumbel 根探索で手を選ぶ（forced は戦術救済の候補）],
//   処理: [1: 乱数器を seed から作る] [2: シミュレーションを駒得の確率サンプルで行う] [3: 探索して時間を計る],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [priors: 事前確率] [forced: 強制候補] [budget: シミュレーション数] [seed: 乱数seed] [config: Gumbel の設定値],
//   戻り値: [outcome: 結果と時間],
//   副作用: [なし],
//   エラー: [探索の入力エラーは invalid_argument]
// }
SearchOutcome run_gumbel(const Position& root, const RootChildren& children, const std::vector<double>& priors,
                         const std::vector<std::size_t>& forced, std::uint64_t budget, std::uint64_t seed,
                         const GumbelConfig& config = GumbelConfig{}) {
    const GumbelRootSearch search{config};
    std::mt19937_64 rng(seed);
    const Color side = root.side_to_move();
    const double root_value = kadoka::ego_guitar::shogi::position_value(root, side);
    const kadoka::ego_guitar::SimulateFn simulate = [&](std::size_t index) {
        return kadoka::ego_guitar::shogi::sampled_child_value(children, index, side, rng);
    };
    SearchOutcome outcome;
    outcome.ms = timed_ms([&] { outcome.result = search.search(priors, forced, root_value, budget, seed, simulate); });
    return outcome;
}

// {
//   責務: [run_puct: 同じ入出力の PUCT 根探索で手を選ぶ（比較用）],
//   処理: [1: 乱数器を seed から作る] [2: 同じシミュレーションで探索する] [3: 時間を計る],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [priors: 事前確率] [budget: シミュレーション数] [seed: 乱数seed],
//   戻り値: [outcome: 結果と時間],
//   副作用: [なし],
//   エラー: [探索の入力エラーは invalid_argument]
// }
SearchOutcome run_puct(const Position& root, const RootChildren& children, const std::vector<double>& priors,
                       std::uint64_t budget, std::uint64_t seed) {
    const PuctRootBaseline search{kPuctExploration};
    std::mt19937_64 rng(seed);
    const Color side = root.side_to_move();
    const double root_value = kadoka::ego_guitar::shogi::position_value(root, side);
    const kadoka::ego_guitar::SimulateFn simulate = [&](std::size_t index) {
        return kadoka::ego_guitar::shogi::sampled_child_value(children, index, side, rng);
    };
    SearchOutcome outcome;
    outcome.ms = timed_ms([&] { outcome.result = search.search(priors, root_value, budget, simulate); });
    return outcome;
}

// {
//   責務: [eval_agreement: 保留局面で、各方式が教師の最善手と一致した割合と平均時間を出す],
//   処理: [1: 保留局面ごとに教師の最善手を求める] [2: 予算ごとに Gumbel・Gumbel+戦術救済・PUCT を繰り返し探索する] [3: 一致率と平均時間を表にする],
//   引数: [corpus: 局面の列] [weights: 学習済み重み（無ければ null）],
//   戻り値: [],
//   副作用: [標準出力へ表を書く],
//   エラー: [なし]
// }
void eval_agreement(const std::vector<Position>& corpus, const LinearWeights* weights) {
    std::cout << "## 最善手一致率（保留局面）\n\n";
    struct Prepared {
        std::size_t id;
        Position root;
        RootChildren children;
        std::vector<double> priors;
        std::size_t teacher;
        std::vector<std::size_t> tactical;
    };
    std::vector<Prepared> cases;
    for (std::size_t id = kTrainCount; id < corpus.size(); ++id) {
        const Position& root = corpus[id];
        RootChildren children = kadoka::ego_guitar::shogi::root_children(root);
        const auto teacher = kadoka::ego_guitar::shogi::teacher_best_index(root, children);
        if (!teacher.has_value())
            continue;
        Prepared item{id,       root,
                      children, priors_for(root, children, weights),
                      *teacher, kadoka::ego_guitar::shogi::tactical_candidates(root, children)};
        cases.push_back(std::move(item));
    }
    std::cout << "保留局面数: " << cases.size() << "\n\n";
    std::cout << "| sim | Gumbel | Gumbel+戦術救済 | PUCT | 教師手が候補に入った率 | Gumbel ms | PUCT ms | 試行 |\n";
    std::cout << "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
    for (const std::uint64_t budget : kBudgets) {
        int total = 0;
        int hit_gumbel = 0;
        int hit_tactical = 0;
        int hit_puct = 0;
        int in_candidates = 0;
        double ms_gumbel = 0.0;
        double ms_puct = 0.0;
        for (const Prepared& item : cases) {
            for (int rep = 0; rep < kRepeats; ++rep) {
                const std::uint64_t seed = mix({item.id, static_cast<std::uint64_t>(rep), budget});
                const SearchOutcome g = run_gumbel(item.root, item.children, item.priors, {}, budget, seed);
                const SearchOutcome gt = run_gumbel(item.root, item.children, item.priors, item.tactical, budget, seed);
                const SearchOutcome p = run_puct(item.root, item.children, item.priors, budget, seed);
                ++total;
                hit_gumbel += g.result.selected == item.teacher ? 1 : 0;
                hit_tactical += gt.result.selected == item.teacher ? 1 : 0;
                hit_puct += p.result.selected == item.teacher ? 1 : 0;
                for (const auto& candidate : g.result.candidates)
                    in_candidates += candidate.index == item.teacher ? 1 : 0;
                ms_gumbel += g.ms;
                ms_puct += p.ms;
            }
        }
        const double n = total > 0 ? static_cast<double>(total) : 1.0;
        std::printf("| %llu | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %d |\n",
                    static_cast<unsigned long long>(budget), hit_gumbel / n, hit_tactical / n, hit_puct / n,
                    in_candidates / n, ms_gumbel / n, ms_puct / n, total);
    }
    std::cout << "\n";
}

// {
//   責務: [eval_batch_equivalence: 逐次の探索とバッチの探索が同じ結果になるかを保留局面で確かめる],
//   処理: [1: 保留局面ごとに同じ seed で逐次版とバッチ版を実行する] [2: 選んだ手・使用回数が一致するかを数える] [3: 平均のバッチ幅（訪問数÷推論回数）を出す],
//   引数: [corpus: 局面の列] [weights: 学習済み重み（無ければ null）],
//   戻り値: [mismatches: 一致しなかった件数],
//   副作用: [標準出力へ結果を書く],
//   エラー: [探索の入力エラーは invalid_argument]
// }
int eval_batch_equivalence(const std::vector<Position>& corpus, const LinearWeights* weights) {
    int mismatches = 0;
    int cases = 0;
    double visits = 0.0;
    double calls = 0.0;
    const BatchLimits limits{32, 2.0};
    for (std::size_t id = kTrainCount; id < corpus.size(); ++id) {
        const Position& root = corpus[id];
        const RootChildren children = kadoka::ego_guitar::shogi::root_children(root);
        if (children.moves.empty())
            continue;
        const std::vector<double> priors = priors_for(root, children, weights);
        const Color side = root.side_to_move();
        const double root_value = kadoka::ego_guitar::shogi::position_value(root, side);
        const std::uint64_t seed = mix({id, 77});
        const GumbelRootSearch search{GumbelConfig{}};
        std::mt19937_64 rng_seq(seed);
        const kadoka::ego_guitar::SimulateFn one = [&](std::size_t index) {
            return kadoka::ego_guitar::shogi::sampled_child_value(children, index, side, rng_seq);
        };
        const SearchResult sequential = search.search(priors, {}, root_value, 64, seed, one);
        std::mt19937_64 rng_batch(seed);
        const kadoka::ego_guitar::BatchSimulateFn many = [&](std::span<const std::size_t> indices) {
            std::vector<double> values;
            values.reserve(indices.size());
            for (const std::size_t index : indices)
                values.push_back(kadoka::ego_guitar::shogi::sampled_child_value(children, index, side, rng_batch));
            return values;
        };
        const SearchResult batched = search.search_batched(priors, {}, root_value, 64, seed, many, limits, 0.5);
        ++cases;
        const bool same = sequential.selected == batched.selected &&
                          sequential.simulations_used == batched.simulations_used &&
                          sequential.completed_rounds == batched.completed_rounds;
        mismatches += same ? 0 : 1;
        visits += static_cast<double>(batched.simulations_used);
        calls += static_cast<double>(batched.evaluate_calls);
    }
    std::printf("## バッチ同値性（予算 64）\n\n保留局面 %d 件、不一致 %d 件、平均バッチ幅 %.2f（訪問 %.0f / "
                "推論呼び出し %.0f）\n\n",
                cases, mismatches, calls > 0.0 ? visits / calls : 0.0, visits, calls);
    return mismatches;
}

// {
//   責務: [play_match: 保留局面から始めた自己対局で、Gumbel 側と PUCT 側の勝敗を数える（同じ評価・同じ予算）],
//   処理: [1: 手番ごとにどちらの方式かを決めて探索する] [2: 終局または打ち切りで勝敗を決める（打ち切りは駒得の符号、差が2未満は引き分け）] [3: 勝ち・引き分け・負けと時間を返す],
//   引数: [corpus: 局面の列] [budget: 両方式のシミュレーション数] [weights: 学習済み重み（無ければ null）],
//   戻り値: [tally: 勝ち・引き分け・負け（Gumbel側視点）と平均時間],
//   副作用: [なし],
//   エラー: [探索の入力エラーは invalid_argument]
// }
struct MatchTally {
    int wins = 0;
    int draws = 0;
    int losses = 0;
    double gumbel_ms = 0.0;
    double gumbel_moves = 0.0;
    double puct_ms = 0.0;
    double puct_moves = 0.0;
};

MatchTally play_match(const std::vector<Position>& corpus, const std::uint64_t budget, const LinearWeights* weights) {
    MatchTally tally;
    const std::size_t openings = corpus.size() - kTrainCount;
    for (std::size_t game = 0; game < kMatchGames; ++game) {
        const Position start = corpus[kTrainCount + game % openings];
        const Color gumbel_side = game % 2 == 0 ? Color::Black : Color::White;
        Position position = start;
        int result = 0; // +1 Gumbel 勝ち, 0 引き分け, -1 Gumbel 負け
        bool decided = false;
        for (int ply = 0; ply < kMatchPlies && !decided; ++ply) {
            const auto status = kadoka::shogi::adjudicate_terminal_position(position);
            if (status.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
                if (status.winner.has_value())
                    result = *status.winner == gumbel_side ? 1 : -1;
                decided = true;
                break;
            }
            const RootChildren children = kadoka::ego_guitar::shogi::root_children(position);
            if (children.moves.empty()) {
                result = position.side_to_move() == gumbel_side ? -1 : 1;
                decided = true;
                break;
            }
            const std::vector<double> priors = priors_for(position, children, weights);
            const std::uint64_t seed = mix({game, static_cast<std::uint64_t>(ply), budget});
            const bool gumbel_moves = position.side_to_move() == gumbel_side;
            const SearchOutcome outcome = gumbel_moves ? run_gumbel(position, children, priors, {}, budget, seed)
                                                       : run_puct(position, children, priors, budget, seed);
            if (gumbel_moves) {
                tally.gumbel_ms += outcome.ms;
                tally.gumbel_moves += 1.0;
            } else {
                tally.puct_ms += outcome.ms;
                tally.puct_moves += 1.0;
            }
            if (!outcome.result.selected.has_value())
                throw std::runtime_error("search returned no move for a position with legal moves");
            position = position.after_move(children.moves[*outcome.result.selected]);
        }
        if (!decided) {
            const int balance = static_cast<int>(kadoka::ego_guitar::shogi::material_balance(position, gumbel_side));
            result = balance >= 2 ? 1 : (balance <= -2 ? -1 : 0);
        }
        if (result > 0)
            ++tally.wins;
        else if (result < 0)
            ++tally.losses;
        else
            ++tally.draws;
    }
    return tally;
}

// {
//   責務: [sign_test_p: 勝ち数と負け数の両側符号検定の p 値を返す（引き分けは除く）],
//   処理: [1: 二項分布 B(n, 1/2) で、min(勝ち, 負け) 以下となる確率を2倍する] [2: 1 を上限にする],
//   引数: [wins: 勝ち数] [losses: 負け数],
//   戻り値: [p: 両側の p 値（0〜1）],
//   副作用: [なし],
//   エラー: [なし]
// }
double sign_test_p(const int wins, const int losses) {
    const int n = wins + losses;
    if (n == 0)
        return 1.0;
    const int low = std::min(wins, losses);
    double tail = 0.0;
    for (int k = 0; k <= low; ++k) {
        // C(n,k) / 2^n を対数で作る（大きな n でも桁あふれしない）。
        const double log_term =
            std::lgamma(n + 1.0) - std::lgamma(k + 1.0) - std::lgamma(n - k + 1.0) - n * std::log(2.0);
        tail += std::exp(log_term);
    }
    return std::min(1.0, 2.0 * tail);
}

// {
//   責務: [eval_matches: 同じ評価・同じ予算の Gumbel 対 PUCT の自己対局を、予算ごとに行い、平均時間とあわせて表にする],
//   処理: [1: 予算ごとに play_match を行う] [2: 勝ち・引き分け・負けと手ごとの平均時間を表にする],
//   引数: [corpus: 局面の列] [weights: 学習済み重み（無ければ null）],
//   戻り値: [],
//   副作用: [標準出力へ表を書く],
//   エラー: [なし]
// }
void eval_matches(const std::vector<Position>& corpus, const LinearWeights* weights) {
    std::cout << "## 同一予算の自己対局（Gumbel 対 PUCT、各 " << kMatchGames << " 局、" << kMatchPlies
              << " 手打ち切り）\n\n";
    std::cout << "| sim | Gumbel 勝 | 分 | 負 | 勝率 | 符号検定 p | Gumbel ms/手 | PUCT ms/手 |\n";
    std::cout << "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
    for (const std::uint64_t budget : kMatchBudgets) {
        const MatchTally t = play_match(corpus, budget, weights);
        const double games = static_cast<double>(t.wins + t.draws + t.losses);
        const double rate = games > 0.0 ? (t.wins + 0.5 * t.draws) / games : 0.0;
        std::printf("| %llu | %d | %d | %d | %.3f | %.3f | %.3f | %.3f |\n", static_cast<unsigned long long>(budget),
                    t.wins, t.draws, t.losses, rate, sign_test_p(t.wins, t.losses),
                    t.gumbel_moves > 0.0 ? t.gumbel_ms / t.gumbel_moves : 0.0,
                    t.puct_moves > 0.0 ? t.puct_ms / t.puct_moves : 0.0);
    }
    std::cout << "\n";
}

// {
//   責務: [emit_dataset: 学習用の教師データを TSV で書く（1行 = 1局面の1合法手）],
//   処理: [1: 訓練・保留の各局面で、256 シミュレーションの Gumbel 探索を4回行い、訪問回数の分布を目標とする] [2: 手ごとに特徴量と目標確率と教師手フラグを書く],
//   引数: [corpus: 局面の列] [path: 出力先],
//   戻り値: [],
//   副作用: [ファイルへ書く],
//   エラー: [ファイルを開けない時は runtime_error]
// }
void emit_dataset(const std::vector<Position>& corpus, const std::string& path) {
    std::ofstream out(path);
    if (!out)
        throw std::runtime_error("cannot write dataset: " + path);
    out << "pos\tsplit\tmove\tgain\tcapture\tdrop\tpromote\tmate\tadvance\ttarget\tteacher\n";
    std::size_t written_positions = 0;
    for (std::size_t id = 0; id < corpus.size(); ++id) {
        const Position& root = corpus[id];
        const RootChildren children = kadoka::ego_guitar::shogi::root_children(root);
        const auto teacher = kadoka::ego_guitar::shogi::teacher_best_index(root, children);
        if (!teacher.has_value())
            continue;
        std::vector<double> target(children.moves.size(), 0.0);
        const Color side = root.side_to_move();
        const double root_value = kadoka::ego_guitar::shogi::position_value(root, side);
        const GumbelRootSearch search{GumbelConfig{}};
        for (std::uint64_t rep = 0; rep < 4; ++rep) {
            const std::uint64_t seed = mix({id, rep, 256});
            std::mt19937_64 rng(seed);
            const kadoka::ego_guitar::SimulateFn simulate = [&](std::size_t index) {
                return kadoka::ego_guitar::shogi::sampled_child_value(children, index, side, rng);
            };
            const SearchResult result = search.search(children.priors, {}, root_value, 256, seed, simulate);
            for (const auto& item : result.candidates)
                target[item.index] += static_cast<double>(item.visits);
        }
        double total = 0.0;
        for (const double value : target)
            total += value;
        for (std::size_t i = 0; i < target.size(); ++i) {
            if (total > 0.0)
                target[i] /= total;
            else
                target[i] = 1.0 / static_cast<double>(target.size());
        }
        const std::string split = id < kTrainCount ? "train" : "holdout";
        for (std::size_t i = 0; i < children.moves.size(); ++i) {
            const MoveFeatures f = kadoka::ego_guitar::shogi::move_features(root, children, i);
            out << id << '\t' << split << '\t' << i;
            for (std::size_t k = 0; k < kMoveFeatureCount; ++k)
                out << '\t' << f[k];
            out << '\t' << target[i] << '\t' << (i == *teacher ? 1 : 0) << '\n';
        }
        ++written_positions;
    }
    std::cout << "wrote " << written_positions << " positions to " << path << "\n";
}

// {
//   責務: [tune_gumbel: 訓練局面で c_visit と c_scale の組を比べ、教師手との一致が最も高い組を選んで表示する（保留局面は使わない）],
//   処理: [1: 組ごと・予算ごとに訓練局面で Gumbel を繰り返し探索する] [2: 教師手との一致数を数える] [3: 合計が最大の組を表示する（同点は既定値を優先）],
//   引数: [corpus: 局面の列],
//   戻り値: [],
//   副作用: [標準出力へ表を書く],
//   エラー: [探索の入力エラーは invalid_argument]
// }
void tune_gumbel(const std::vector<Position>& corpus) {
    struct Candidate {
        std::size_t candidate_count;
        double c_visit;
        double c_scale;
        bool final_noise;
    };
    const std::vector<Candidate> grid{{32, 50.0, 1.0, true},   {16, 50.0, 1.0, true},  {8, 50.0, 1.0, true},
                                      {32, 50.0, 1.0, false},  {16, 50.0, 1.0, false}, {32, 5.0, 1.0, false},
                                      {32, 500.0, 1.0, false}, {32, 50.0, 0.1, false}, {32, 50.0, 10.0, false}};
    constexpr std::uint64_t kTuneBudgets[] = {16, 32};
    std::cout << "## 候補数・c_visit・c_scale の選択（訓練局面、教師手との一致）\n\n";
    std::cout << "| 候補数 | c_visit | c_scale | 最終手に雑音 | sim 16 | sim 32 | 合計 |\n| --- | --- | --- | --- | "
                 "--- | --- | --- |\n";
    std::vector<RootChildren> children_list;
    std::vector<Position> roots;
    std::vector<std::size_t> teachers;
    std::vector<std::vector<double>> priors_list;
    for (std::size_t id = 0; id < kTrainCount; ++id) {
        RootChildren children = kadoka::ego_guitar::shogi::root_children(corpus[id]);
        const auto teacher = kadoka::ego_guitar::shogi::teacher_best_index(corpus[id], children);
        if (!teacher.has_value())
            continue;
        roots.push_back(corpus[id]);
        teachers.push_back(*teacher);
        priors_list.push_back(children.priors);
        children_list.push_back(std::move(children));
    }
    double best_total = -1.0;
    Candidate best = grid.front();
    for (const Candidate& candidate : grid) {
        GumbelConfig config;
        config.candidate_count = candidate.candidate_count;
        config.c_visit = candidate.c_visit;
        config.c_scale = candidate.c_scale;
        config.final_gumbel_noise = candidate.final_noise;
        std::vector<int> hits(std::size(kTuneBudgets), 0);
        for (std::size_t k = 0; k < roots.size(); ++k) {
            for (std::size_t b = 0; b < std::size(kTuneBudgets); ++b) {
                for (int rep = 0; rep < kRepeats; ++rep) {
                    const std::uint64_t seed = mix({k, static_cast<std::uint64_t>(rep), kTuneBudgets[b], 11});
                    const SearchOutcome g =
                        run_gumbel(roots[k], children_list[k], priors_list[k], {}, kTuneBudgets[b], seed, config);
                    hits[b] += g.result.selected == teachers[k] ? 1 : 0;
                }
            }
        }
        const double denom = static_cast<double>(roots.size() * kRepeats);
        const double total = (hits[0] + hits[1]) / (2.0 * denom);
        std::printf("| %zu | %.1f | %.1f | %s | %.3f | %.3f | %.3f |\n", candidate.candidate_count, candidate.c_visit,
                    candidate.c_scale, candidate.final_noise ? "あり" : "なし", hits[0] / denom, hits[1] / denom,
                    total);
        if (total > best_total) {
            best_total = total;
            best = candidate;
        }
    }
    std::printf("\n選んだ組: 候補数=%zu c_visit=%.1f c_scale=%.1f 最終手の雑音=%s（合計一致率 %.3f）\n\n",
                best.candidate_count, best.c_visit, best.c_scale, best.final_noise ? "あり" : "なし", best_total);
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc >= 2 ? argv[1] : "eval";
        const std::vector<Position> corpus =
            kadoka::ego_guitar::shogi::build_corpus(20261218, kCorpusSize, kMinPly, kMaxPly, kStride);
        require(corpus.size() == kCorpusSize, "corpus must contain the requested number of positions");
        if (mode == "emit") {
            require(argc >= 3, "emit needs an output path");
            emit_dataset(corpus, argv[2]);
            return 0;
        }
        if (mode == "tune") {
            tune_gumbel(corpus);
            return 0;
        }
        if (mode != "eval")
            throw std::runtime_error("unknown mode: " + mode);
        LinearWeights loaded;
        const LinearWeights* weights = nullptr;
        if (argc >= 3) {
            loaded = load_weights(argv[2]);
            weights = &loaded;
            std::cout << "weights: " << argv[2] << " fingerprint=" << loaded.fingerprint << "\n\n";
        } else {
            std::cout << "weights: none（駒得の softmax を事前確率に使う）\n\n";
        }
        eval_agreement(corpus, weights);
        const int mismatches = eval_batch_equivalence(corpus, weights);
        eval_matches(corpus, weights);
        return mismatches == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
