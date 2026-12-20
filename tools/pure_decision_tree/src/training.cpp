#include "kadoka/decision_tree/training.hpp"

#include "kadoka/decision_tree/features.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <array>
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
    std::optional<Color> winner;
    std::optional<Color> loser;
};

/*
{
  "責務": { "play_random_game": "開始局面から合法手をランダムに指し、局面と結果を記録する" },
  "処理": [
    "終局していれば勝敗を記録して止める",
    "手数の上限に達したら引分として止める",
    "合法手をランダムに 1 つ指し、履歴が 13 局面以上なら千日手を判定する"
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
  "責務": { "label_of": "記録した局面の手番側から見た勝敗期待値を返す" },
  "処理": ["手番側が勝者なら 1、敗者なら -1、それ以外（引分・未決着）は 0 を返す"],
  "引数": {
    "mover": "局面の手番側",
    "record": "対局の記録"
  },
  "戻り値": { "target": "[-1, 1] の値" }
}
*/
double label_of(Color mover, const GameRecord& record) {
    if (record.winner && *record.winner == mover) {
        return 1.0;
    }
    if (record.loser && *record.loser == mover) {
        return -1.0;
    }
    return 0.0;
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
        data.targets.push_back(label_of(record.movers[i], record));
        data.groups.push_back(game);
    }
}

} // namespace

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
