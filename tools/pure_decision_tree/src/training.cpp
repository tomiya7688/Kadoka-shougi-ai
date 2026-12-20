#include "kadoka/decision_tree/training.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/decision_tree/features.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::decision_tree {

namespace {

// 千日手の判定に必要な最小の履歴件数（同一局面 4 回出現には 13 局面が要る）
constexpr std::size_t kRepetitionMinHistory = 13;

// 対局ごとの乱数の混ぜ方に使う定数（黄金比の 64 bit 値）
constexpr std::uint64_t kGameSeedStep = 0x9E3779B97F4A7C15ULL;

// 探索の評価から目標値を作る時の探索の深さ（暫定値 #476。終局していない局面の目標値に使う）
constexpr int kTargetSearchDepth = 2; // 暫定値 #476

// 探索の評価から目標値を作る時のノード上限（暫定値 #476。学習データ作成の時間を有限にする）
constexpr std::int64_t kTargetSearchNodeLimit = 5000; // 暫定値 #476

// 評価値（cp）を目標値 tanh(cp / 尺度) に変える尺度（暫定値 #476。約 1000cp で約 0.76）
constexpr double kTargetScaleCp = 1000.0; // 暫定値 #476

/*
{
  "責務": { "GameRecord": "1 局から集めた、手番側の特徴と手番側の結果の組を保持する" },
  "フィールド": {
    "features": "局面ごとの特徴ベクトル（記録順）",
    "movers": "局面ごとの手番側",
    "winner": "終局の勝者（無ければ空）",
    "loser": "終局の敗者（無ければ空）"
  }
}
*/
struct GameRecord {
    std::vector<std::array<double, kFeatureCount>> features;
    std::vector<Color> movers;
    std::vector<double> search_values;
    std::optional<Color> winner;
    std::optional<Color> loser;
};

/*
{
  "責務": { "play_random_game": "開始局面から合法手をランダムに指し、局面と結果と探索の目標値を記録する" },
  "処理": [
    "終局していれば勝敗を記録して止める",
    "手数の上限に達したら引分として止める",
    "局面ごとに手番側と探索の目標値を記録し、合法手をランダムに 1 つ指す",
    "履歴が 13 局面以上なら千日手を判定する"
  ],
  "引数": {
    "seed": "この対局の乱数の種",
    "max_plies": "手数の上限"
  },
  "戻り値": { "record": "対局の記録" },
  "副作用": { "なし": "局面と乱数は関数の中だけで使う" }
}
*/
GameRecord play_random_game(std::uint64_t seed, std::uint32_t max_plies) {
    std::mt19937_64 rng(seed);
    GameRecord record;
    Position position = Position::startpos();
    std::vector<Position> history{position};
    for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            record.winner = terminal.winner;
            record.loser = terminal.loser;
            return record;
        }
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty()) {
            return record;
        }
        record.features.push_back(extract_features(position));
        record.movers.push_back(position.side_to_move());
        record.search_values.push_back(search_value_of(position));
        position = position.after_move(moves[rng() % moves.size()]);
        history.push_back(position);
        if (history.size() >= kRepetitionMinHistory) {
            const RepetitionResult repetition = adjudicate_repetition(history);
            if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
                record.loser = Color::Black;
                return record;
            }
            if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
                record.loser = Color::White;
                return record;
            }
            if (repetition.status == RepetitionStatus::Draw) {
                return record;
            }
        }
    }
    return record;
}

/*
{
  "責務": { "label_of": "記録した局面の手番側から見た目標値を返す" },
  "処理": [
    "手番側が勝者なら 1、敗者なら -1 を返す（終局の結果が決まっている時）",
    "決まっていなければ（引分・手数上限・千日手など）、記録した探索の目標値を返す"
  ],
  "引数": {
    "mover": "局面の手番側",
    "record": "対局の記録",
    "index": "対局の中の局面の番号"
  },
  "戻り値": { "target": "[-1, 1] の値" },
  "補足": ["終局の結果だけでは大半が 0 になるため、未決着の局面に探索の評価を使う（#476）"]
}
*/
double label_of(Color mover, const GameRecord& record, std::size_t index) {
    if (record.winner && *record.winner == mover) {
        return 1.0;
    }
    if (record.loser && *record.loser == mover) {
        return -1.0;
    }
    return record.search_values[index];
}

/*
{
  "責務": { "append_game": "1 局の記録を、学習または検証のデータへ行として追加する" },
  "処理": ["記録の各局面について、特徴・手番側の目標値・対局番号を 1 行ずつ追加する"],
  "引数": {
    "data": "追加先のデータ",
    "record": "対局の記録",
    "game": "対局番号"
  },
  "副作用": { "data": "行が増える" }
}
*/
void append_game(Dataset& data, const GameRecord& record, std::uint32_t game) {
    for (std::size_t i = 0; i < record.features.size(); ++i) {
        data.features.emplace_back(record.features[i].begin(), record.features[i].end());
        data.targets.push_back(label_of(record.movers[i], record, i));
        data.groups.push_back(game);
    }
}

} // namespace

/*
{
  "責務": { "search_value_of": "局面の手番側から見た探索の評価を [-1, 1] の目標値にする" },
  "処理": [
    "駒の価値の評価関数で、固定の深さ・ノード上限の αβ 探索を行う",
    "評価値 cp を tanh(cp / kTargetScaleCp) で [-1, 1] に変える"
  ],
  "引数": { "position": "記録する局面（合法手が 1 つ以上ある）" },
  "戻り値": { "target": "手番側の視点の目標値 [-1, 1]" },
  "副作用": { "なし": "探索は局面の複製で行う" },
  "補足": ["終局していない局面の目標値に使う。尺度とノード上限は暫定値（#476）"]
}
*/
double search_value_of(const Position& position) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = kTargetSearchDepth;
    options.node_limit = kTargetSearchNodeLimit;
    const auto result = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
    return std::clamp(std::tanh(static_cast<double>(result.score) / kTargetScaleCp), -1.0, 1.0);
}

/*
{
  "責務": { "generate_selfplay_dataset": "固定 seed のランダム対局から、手番視点の勝敗期待値を付けた行を作る" },
  "処理": [
    "オプションを検証する",
    "対局ごとに seed を作って記録し、対局番号で学習と検証に振り分ける"
  ],
  "引数": { "options": "自己生成の設定" },
  "戻り値": { "split": "対局単位で分けた学習・検証データ" },
  "エラー": { "std::invalid_argument": "設定が不正、または検証データが空" }
}
*/
SplitDataset generate_selfplay_dataset(const SelfPlayOptions& options) {
    if (options.games == 0 || options.max_plies == 0) {
        throw std::invalid_argument("self-play games and max_plies must be positive");
    }
    if (options.heldout_modulo < 2) {
        throw std::invalid_argument("self-play heldout_modulo must be at least 2");
    }
    SplitDataset split;
    for (std::uint32_t game = 0; game < options.games; ++game) {
        const std::uint64_t game_seed = options.seed + kGameSeedStep * (static_cast<std::uint64_t>(game) + 1);
        const GameRecord record = play_random_game(game_seed, options.max_plies);
        Dataset& target = game % options.heldout_modulo == 0 ? split.heldout : split.train;
        append_game(target, record, game);
    }
    if (split.heldout.targets.empty() || split.train.targets.empty()) {
        throw std::invalid_argument("self-play produced no training or heldout rows");
    }
    return split;
}

/*
{
  "責務": { "default_tree_grid": "検証データで深さと葉の最小件数を選ぶ候補の並びを返す" },
  "戻り値": { "grid": "候補の並び（先頭が既定値 8・32）" }
}
*/
std::vector<TreeParams> default_tree_grid() {
    return {
        TreeParams{8, 32}, TreeParams{6, 32}, TreeParams{4, 32}, TreeParams{8, 8}, TreeParams{8, 64},
    };
}

} // namespace kadoka::shogi::decision_tree
