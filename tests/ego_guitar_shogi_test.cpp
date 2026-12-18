#include "kadoka/ego_guitar/ego_guitar_search.hpp"
#include "kadoka/ego_guitar/shogi_adapter.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ego_guitar::BatchLimits;
using kadoka::ego_guitar::BatchSimulateFn;
using kadoka::ego_guitar::GumbelConfig;
using kadoka::ego_guitar::GumbelRootSearch;
using kadoka::ego_guitar::SearchResult;
using kadoka::ego_guitar::shogi::build_corpus;
using kadoka::ego_guitar::shogi::find_mate_in_one;
using kadoka::ego_guitar::shogi::move_features;
using kadoka::ego_guitar::shogi::root_children;
using kadoka::ego_guitar::shogi::RootChildren;
using kadoka::ego_guitar::shogi::sampled_child_value;
using kadoka::ego_guitar::shogi::tactical_candidates;
using kadoka::ego_guitar::shogi::teacher_best_index;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_mate_in_one_is_found: 黒の持駒の金を5bへ打つ詰み1手を見つけ、戦術救済の先頭に入れることを確かめる],
//   処理: [1: 白玉5a・黒飛1b・黒玉9iの局面を作る] [2: 詰み1手の添字を探す] [3: 打ちの金5bであることと、救済候補の先頭になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_mate_in_one_is_found() {
    const Position root = Position::from_sfen("4k4/8R/9/9/9/9/9/9/K8 b G 1");
    const RootChildren children = root_children(root);
    const auto mate = find_mate_in_one(children, Color::Black);
    require(mate.has_value(), "mate in one must be found");
    const auto& move = children.moves[*mate];
    require(move.is_drop(), "the mating move must be a drop");
    require(move.to.file == 5 && move.to.rank == 2, "the gold must be dropped on 5b");
    const auto tactical = tactical_candidates(root, children);
    require(!tactical.empty() && tactical.front() == *mate, "the mate must come first in tactical candidates");
    const auto teacher = teacher_best_index(root, children);
    require(teacher.has_value() && *teacher == *mate, "the teacher must choose the mate");
    std::cout << "PASS mate_in_one_is_found\n";
}

// {
//   責務: [test_start_has_no_mate: 平手には詰み1手が無く、駒取りの候補も無いことを確かめる],
//   処理: [1: 平手の合法手と子局面を作る] [2: 詰み1手と戦術候補を調べる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_start_has_no_mate() {
    const Position root = Position::startpos();
    const RootChildren children = root_children(root);
    require(children.moves.size() == 30, "startpos must have 30 legal moves");
    require(!find_mate_in_one(children, Color::Black).has_value(), "startpos has no mate in one");
    require(tactical_candidates(root, children).empty(), "startpos has no capture");
    double total = 0.0;
    for (const double prior : children.priors)
        total += prior;
    require(std::fabs(total - 1.0) < 1e-9, "priors must sum to one");
    std::cout << "PASS start_has_no_mate\n";
}

// {
//   責務: [test_sampled_value_is_bounded_and_seeded: 確率的なシミュレーションの評価が -1〜1 で、同じ seed で再現することを確かめる],
//   処理: [1: 平手の全手について、同じ seed の2系列を作る] [2: 値の範囲と一致を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_sampled_value_is_bounded_and_seeded() {
    const Position root = Position::startpos();
    const RootChildren children = root_children(root);
    std::mt19937_64 first(5);
    std::mt19937_64 second(5);
    for (std::size_t i = 0; i < children.moves.size(); ++i) {
        const double a = sampled_child_value(children, i, Color::Black, first);
        const double b = sampled_child_value(children, i, Color::Black, second);
        require(a >= -1.0 && a <= 1.0, "sampled value must be in [-1, 1]");
        require(a == b, "same seed must give the same sampled value");
    }
    std::cout << "PASS sampled_value_is_bounded_and_seeded\n";
}

// {
//   責務: [test_corpus_is_deterministic_and_legal: 固定 seed の局面は再現し、すべて終局していないことを確かめる],
//   処理: [1: 同じ条件で2回作って一致を見る] [2: 各局面が終局していないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_corpus_is_deterministic_and_legal() {
    const auto first = build_corpus(20261218, 12, 20, 60, 5);
    const auto second = build_corpus(20261218, 12, 20, 60, 5);
    require(first.size() == 12, "corpus must contain the requested count");
    require(first.size() == second.size(), "corpus must be reproducible");
    for (std::size_t i = 0; i < first.size(); ++i) {
        require(first[i].to_sfen() == second[i].to_sfen(), "corpus positions must match for the same seed");
        require(!root_children(first[i]).moves.empty(), "corpus positions must have legal moves");
    }
    std::cout << "PASS corpus_is_deterministic_and_legal\n";
}

// {
//   責務: [test_move_features_are_signed: 前進量と駒取りの特徴量が手の向きに合うことを確かめる],
//   処理: [1: 平手の先手の手で前進量が正（先手は段の数字が小さくなる方へ進む）の手を見つける] [2: 特徴量の個数を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_move_features_are_signed() {
    const Position root = Position::startpos();
    const RootChildren children = root_children(root);
    bool found_forward = false;
    for (std::size_t i = 0; i < children.moves.size(); ++i) {
        const auto features = move_features(root, children, i);
        require(features.size() == kadoka::ego_guitar::shogi::kMoveFeatureCount, "feature count must match");
        const auto& move = children.moves[i];
        if (move.from.has_value() && move.from->rank > move.to.rank) {
            found_forward = true;
            require(features[5] > 0.0, "a forward move for black must have a positive advance");
        }
    }
    require(found_forward, "startpos must contain a forward move for black");
    std::cout << "PASS move_features_are_signed\n";
}

// {
//   責務: [test_batched_matches_sequential: 同じ順序で評価すれば、バッチ版と逐次版が同じ結果になり、推論回数が減ることを確かめる],
//   処理: [1: 決まった関数で評価する逐次版を実行する] [2: 同じ関数を分割のバッチで評価するバッチ版を実行する] [3: 選んだ手・使用回数・推論回数を比べる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_batched_matches_sequential() {
    const std::vector<double> priors{0.4, 0.3, 0.2, 0.1};
    const std::vector<std::size_t> forced{};
    const GumbelRootSearch search{GumbelConfig{}};
    std::uint64_t counter_one = 0;
    const kadoka::ego_guitar::SimulateFn one = [&](std::size_t index) {
        ++counter_one;
        return std::sin(static_cast<double>(counter_one * (index + 1))) * 0.5;
    };
    const SearchResult sequential = search.search(priors, forced, 0.1, 64, 9, one);
    std::uint64_t counter_many = 0;
    const BatchSimulateFn many = [&](std::span<const std::size_t> indices) {
        std::vector<double> values;
        for (const std::size_t index : indices) {
            ++counter_many;
            values.push_back(std::sin(static_cast<double>(counter_many * (index + 1))) * 0.5);
        }
        return values;
    };
    const SearchResult batched = search.search_batched(priors, forced, 0.1, 64, 9, many, BatchLimits{8, 2.0}, 0.5);
    require(sequential.selected == batched.selected, "batched search must select the same move");
    require(sequential.simulations_used == batched.simulations_used, "batched search must use the same visits");
    require(sequential.completed_rounds == batched.completed_rounds, "batched search must complete the same rounds");
    require(sequential.evaluate_calls == sequential.simulations_used, "sequential evaluation calls one per visit");
    require(batched.evaluate_calls < batched.simulations_used, "batching must reduce the number of inference calls");
    std::cout << "PASS batched_matches_sequential\n";
}

// {
//   責務: [test_batch_size_one_is_sequential: 推論の上限が1なら推論回数が訪問数と同じになることを確かめる],
//   処理: [1: 上限1のバッチ版を実行する] [2: 推論回数と訪問数を比べる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_batch_size_one_is_sequential() {
    const GumbelRootSearch search{GumbelConfig{}};
    const BatchSimulateFn many = [](std::span<const std::size_t> indices) {
        return std::vector<double>(indices.size(), 0.0);
    };
    const std::vector<double> half{0.5, 0.5};
    const SearchResult result = search.search_batched(half, {}, 0.0, 20, 3, many, BatchLimits{1, 2.0}, 0.5);
    require(result.evaluate_calls == result.simulations_used, "max_batch 1 must call inference once per visit");
    std::cout << "PASS batch_size_one_is_sequential\n";
}

// {
//   責務: [test_batch_rejects_wrong_length: 推論が長さの違う値を返したら拒否することを確かめる],
//   処理: [1: 長さを1つ足りなくして返す推論を渡す] [2: invalid_argument が出ることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [失敗時は runtime_error]
// }
void test_batch_rejects_wrong_length() {
    const GumbelRootSearch search{GumbelConfig{}};
    const BatchSimulateFn broken = [](std::span<const std::size_t> indices) {
        return std::vector<double>(indices.size() > 0 ? indices.size() - 1 : 0, 0.0);
    };
    bool rejected = false;
    try {
        const std::vector<double> half{0.5, 0.5};
        (void)search.search_batched(half, {}, 0.0, 8, 3, broken, BatchLimits{4, 2.0}, 0.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a batch with the wrong length must be rejected");
    std::cout << "PASS batch_rejects_wrong_length\n";
}

// {
//   責務: [write_text: テスト用のテキストファイルを作る],
//   処理: [1: 一時ディレクトリに名前を付けて書く],
//   引数: [name: ファイル名] [text: 内容],
//   戻り値: [path: 書いたファイルのパス],
//   副作用: [一時ディレクトリにファイルを書く],
//   エラー: [書けない時は runtime_error]
// }
std::string write_text(const std::string& name, const std::string& text) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path);
    require(static_cast<bool>(out), "cannot write checkpoint test file");
    out << text;
    return path.string();
}

// {
//   責務: [test_checkpoint_versioning: 学習済み重みの版・特徴量数・欠けた行を検証し、正しい版だけ読めることを確かめる],
//   処理: [1: 正しい版を読み重みと指紋を確かめる] [2: 版違い・特徴量数違い・欠けた重みを拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [一時ディレクトリにファイルを書く],
//   エラー: [失敗時は runtime_error]
// }
void test_checkpoint_versioning() {
    const std::string good = "version v1\nfeatures 6\nweight 0 1.5\nweight 1 0\nweight 2 0\nweight 3 0\nweight 4 "
                             "-2\nweight 5 0.25\nfingerprint abc\n";
    const auto checkpoint = kadoka::ego_guitar::shogi::load_linear_prior(write_text("ego_guitar_good.txt", good));
    require(checkpoint.version == "v1", "version must be read");
    require(checkpoint.weights[0] == 1.5 && checkpoint.weights[4] == -2.0 && checkpoint.weights[5] == 0.25,
            "weights must be read in order");
    require(checkpoint.fingerprint == "abc", "fingerprint must be read");
    const auto expect_reject = [](const std::string& path, const std::string& why) {
        bool rejected = false;
        try {
            (void)kadoka::ego_guitar::shogi::load_linear_prior(path);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        require(rejected, why);
    };
    expect_reject(
        write_text("ego_guitar_v2.txt",
                   "version v2\nfeatures 6\nweight 0 1\nweight 1 0\nweight 2 0\nweight 3 0\nweight 4 0\nweight 5 0\n"),
        "an unsupported version must be rejected");
    expect_reject(write_text("ego_guitar_f5.txt",
                             "version v1\nfeatures 5\nweight 0 1\nweight 1 0\nweight 2 0\nweight 3 0\nweight 4 0\n"),
                  "a feature count mismatch must be rejected");
    expect_reject(write_text("ego_guitar_missing.txt", "version v1\nfeatures 6\nweight 0 1\n"),
                  "a missing weight must be rejected");
    std::cout << "PASS checkpoint_versioning\n";
}

} // namespace

int main() {
    try {
        test_mate_in_one_is_found();
        test_start_has_no_mate();
        test_sampled_value_is_bounded_and_seeded();
        test_corpus_is_deterministic_and_legal();
        test_move_features_are_signed();
        test_batched_matches_sequential();
        test_batch_size_one_is_sequential();
        test_batch_rejects_wrong_length();
        test_checkpoint_versioning();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "all ego_guitar shogi tests passed\n";
    return 0;
}
