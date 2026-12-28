#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_best_first/core_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::pure_best_first::PureBestFirstConfig;
using kadoka::pure_best_first::PureBestFirstSearchEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;

// 1局の最大手数。固定の上限で、対局を有限時間に収める。
constexpr int kMaxPlies = 24;
// 同一予算の比較での、1手あたりの展開回数（Best-First）とノード上限（αβ 基準）。暫定の preset（#482）
constexpr std::uint64_t kNodeBudget = 120;
// 同一時間の比較での、1手あたりの時間上限（ミリ秒）。暫定の preset（#482）
constexpr std::int64_t kTimeBudgetMs = 10;
// 悪手とみなす評価値の損失（センチポーン相当）。暫定の preset（#482）
constexpr int kBlunderThreshold = 300;
// 終局が手数上限の時に、駒の価値の差がこの値以上なら優勢側の勝ちとみなす。暫定の preset（#482）
constexpr int kMaterialWinMargin = 100;

/*
{
  "責務": { "BudgetMode": "同一予算の比較の種類（同一ノード数、同一時間）を表す" },
  "フィールド": { "name": "ログに書く名前", "use_time": "時間上限で比較するか（false なら展開・ノード数の上限）" }
}
*/
struct BudgetMode {
    std::string name;
    bool use_time;
};

/*
{
  "責務": { "MoveRecord": "1手分の記録（全手ログの1行）を保持する" },
  "フィールド": {
    "ply": "手数（0 始まり）",
    "role": "指した側（opening・pure・baseline）",
    "usi": "指し手（USI）",
    "nodes": "消費量（Best-First は展開回数、αβ はノード数。opening は 0）",
    "depth": "実到達深度（Best-First は完全探索深度、αβ は完了した深さ。opening は 0）",
    "time_us": "探索時間（マイクロ秒）",
    "blunder": "悪手か（opening は false）"
  }
}
*/
struct MoveRecord {
    int ply = 0;
    std::string role{};
    std::string usi{};
    std::uint64_t nodes = 0;
    int depth = 0;
    std::int64_t time_us = 0;
    bool blunder = false;
};

/*
{
  "責務": { "GameRecord": "1局の全手と消費量・時間・結果を保持する" },
  "フィールド": {
    "mode": "比較の種類の名前",
    "game_index": "局の番号",
    "opening": "先手の初手（USI）",
    "pure_is_black": "Best-First が先手か",
    "moves": "全手の記録（順番どおり）",
    "illegal_moves": "合法手でない手の数（0 であることが合格条件）",
    "ended_by": "終局の理由（ply_cap・no_legal_move）",
    "winner": "勝者（black・white・draw）"
  }
}
*/
struct GameRecord {
    std::string mode{};
    int game_index = 0;
    std::string opening{};
    bool pure_is_black = true;
    std::vector<MoveRecord> moves{};
    int illegal_moves = 0;
    std::string ended_by{};
    std::string winner{};
};

/*
{
  "責務": { "baseline_search": "固定評価のαβ探索で基準の手・評価値・消費量を求める" },
  "処理": ["駒価値の評価関数で、指定の深さ・ノード上限・時間上限の αβ 探索を行う"],
  "引数": {
    "position": "局面",
    "depth": "深さ上限",
    "node_limit": "ノード上限",
    "time_limit_ms": "時間上限（ミリ秒）。無ければ空"
  },
  "戻り値": { "result": "αβ の探索結果" },
  "副作用": "なし"
}
*/
kadoka::alpha_beta::SearchResult baseline_search(const Position& position, int depth, std::uint64_t node_limit,
                                                 std::optional<std::int64_t> time_limit_ms) {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    SearchOptions options;
    options.max_depth = depth;
    options.node_limit = static_cast<std::int64_t>(node_limit);
    options.time_limit_ms = time_limit_ms;
    return search.search(position, options);
}

/*
{
  "責務": { "is_blunder": "選んだ手が、基準探索の最善より閾値以上悪いかを判定する" },
  "処理": [
    "親局面を深さ2の αβ で探索し、最善の評価値（手番側の視点）を得る",
    "選んだ手の後の局面を深さ1の αβ で探索し、相手視点の評価値の符号を反転する",
    "差が閾値以上なら悪手とする。指した後に合法手が無い（詰み）なら悪手でない"
  ],
  "引数": { "position": "手を指す前の局面", "move": "選んだ手" },
  "戻り値": { "blunder": "悪手なら true" },
  "副作用": "なし"
}
*/
bool is_blunder(const Position& position, const Move& move) {
    const Position child = position.after_move(move);
    if (kadoka::shogi::generate_legal_moves(child).empty())
        return false;
    const int best = baseline_search(position, 2, 10000000, std::nullopt).score;
    const int chosen = -baseline_search(child, 1, 10000000, std::nullopt).score;
    return best - chosen >= kBlunderThreshold;
}

/*
{
  "責務": { "decide_winner": "終局の理由から勝者を決める" },
  "処理": [
    "合法手が無ければ、手番側の負けとする",
    "手数上限なら、先手視点の駒の価値の差が閾値以上の側の勝ち、未満なら引き分けとする"
  ],
  "引数": { "position": "終局時の局面", "no_legal_move": "合法手が無いか" },
  "戻り値": { "winner": "black・white・draw" },
  "副作用": "なし"
}
*/
std::string decide_winner(const Position& position, bool no_legal_move) {
    if (no_legal_move)
        return position.side_to_move() == Color::Black ? "white" : "black";
    const MaterialEvaluator evaluator;
    int black_view = evaluator.evaluate(position);
    if (position.side_to_move() == Color::White)
        black_view = -black_view;
    if (black_view >= kMaterialWinMargin)
        return "black";
    if (black_view <= -kMaterialWinMargin)
        return "white";
    return "draw";
}

/*
{
  "責務": { "play_game": "指定の初手から固定の手数上限まで、一方を Best-First、他方を αβ 基準として対局し、全手を記録する" },
  "処理": [
    "先手が初手を指し、以後は手番側の探索器で手を選ぶ",
    "選ばれた手が合法手の中にあるかを確かめ、悪手かを判定して全手を記録する",
    "合法手が無ければ、その手番側の負けとして終え、最大手数に達しても終える"
  ],
  "引数": {
    "mode": "同一予算の比較の種類",
    "game_index": "局の番号",
    "opening": "先手の初手",
    "pure_is_black": "Best-First を先手にするか"
  },
  "戻り値": { "record": "1局の記録" },
  "副作用": "なし"
}
*/
GameRecord play_game(const BudgetMode& mode, const int game_index, const Move& opening, const bool pure_is_black) {
    GameRecord record;
    record.mode = mode.name;
    record.game_index = game_index;
    record.opening = kadoka::shogi::move_to_usi(opening);
    record.pure_is_black = pure_is_black;
    PureBestFirstConfig config;
    PureBestFirstSearchEngine engine(config);
    SearchLimits limits;
    if (mode.use_time)
        limits.time_limit = std::chrono::milliseconds(kTimeBudgetMs);
    else
        limits.node_limit = kNodeBudget;

    Position position = Position::startpos();
    std::vector<Position> history{position};
    for (int ply = 0; ply < kMaxPlies; ++ply) {
        const auto legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty()) {
            record.ended_by = "no_legal_move";
            record.winner = decide_winner(position, true);
            return record;
        }
        MoveRecord entry;
        entry.ply = ply;
        std::optional<Move> chosen;
        if (ply == 0) {
            entry.role = "opening";
            chosen = opening;
        } else if ((position.side_to_move() == Color::Black) == pure_is_black) {
            entry.role = "pure";
            const auto start = std::chrono::steady_clock::now();
            const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history)}};
            const auto result = engine.search(request);
            entry.time_us =
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
            entry.nodes = result.nodes;
            entry.depth = static_cast<int>(result.depth);
            chosen = result.best_move;
        } else {
            entry.role = "baseline";
            const auto start = std::chrono::steady_clock::now();
            const auto result = mode.use_time ? baseline_search(position, 2, 100000000, kTimeBudgetMs)
                                              : baseline_search(position, 2, kNodeBudget, std::nullopt);
            entry.time_us =
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
            entry.nodes = result.nodes;
            entry.depth = result.depth_reached;
            chosen = result.best_move;
        }
        if (!chosen.has_value()) {
            record.illegal_moves += 1;
            break;
        }
        entry.usi = kadoka::shogi::move_to_usi(*chosen);
        const bool is_legal = std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
            return kadoka::shogi::move_to_usi(move) == entry.usi;
        });
        if (!is_legal) {
            record.illegal_moves += 1;
            break;
        }
        if (entry.role != "opening")
            entry.blunder = is_blunder(position, *chosen);
        record.moves.push_back(entry);
        position = position.after_move(*chosen);
        history.push_back(position);
    }
    if (record.ended_by.empty()) {
        record.ended_by = "ply_cap";
        record.winner = decide_winner(position, false);
    }
    return record;
}

/*
{
  "責務": { "p95": "時間の列の95パーセンタイルを求める" },
  "処理": ["昇順に並べ、順位の位置（切り上げ）の値を返す"],
  "引数": { "values": "時間の列（ミリ秒）" },
  "戻り値": { "p95": "95パーセンタイル。空なら0" },
  "副作用": "なし"
}
*/
double p95(std::vector<double> values) {
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const auto rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size())));
    return values[std::min(values.size(), std::max<std::size_t>(rank, 1)) - 1];
}

/*
{
  "責務": { "SideStats": "1つの側（Best-First または基準）の集計を保持する" },
  "フィールド": {
    "wins": "勝ち数", "draws": "引き分け数", "games": "局数", "moves": "探索した手の数",
    "blunders": "悪手の数", "nodes": "消費量の合計", "depth": "実到達深度の合計", "times_ms": "1手ごとの時間（ミリ秒）"
  }
}
*/
struct SideStats {
    int wins = 0;
    int draws = 0;
    int games = 0;
    int moves = 0;
    int blunders = 0;
    std::uint64_t nodes = 0;
    std::uint64_t depth = 0;
    std::vector<double> times_ms{};
};

/*
{
  "責務": { "summarize": "ある比較の全局から、Best-First と基準の勝率・悪手率・計算量・p95時間を集計して標準出力へ書く" },
  "処理": [
    "各局の勝者から、Best-First 側・基準側の勝ち数と引き分け数を数える",
    "全手の記録から、探索した手の悪手数・消費量・時間を集計する",
    "勝率（引き分けは0.5勝）、悪手率、1手あたりの消費量と実到達深度、p95時間を書く"
  ],
  "引数": { "mode": "比較の名前", "games": "その比較の全局" },
  "戻り値": { "pure_win_rate": "Best-First の勝率" },
  "副作用": "標準出力へ集計を書く"
}
*/
double summarize(const std::string& mode, const std::vector<GameRecord>& games) {
    SideStats pure;
    SideStats base;
    for (const auto& game : games) {
        pure.games += 1;
        base.games += 1;
        const std::string pure_color = game.pure_is_black ? "black" : "white";
        if (game.winner == "draw") {
            pure.draws += 1;
            base.draws += 1;
        } else if (game.winner == pure_color) {
            pure.wins += 1;
        } else {
            base.wins += 1;
        }
        for (const auto& move : game.moves) {
            SideStats* side = move.role == "pure" ? &pure : (move.role == "baseline" ? &base : nullptr);
            if (side == nullptr)
                continue;
            side->moves += 1;
            side->blunders += move.blunder ? 1 : 0;
            side->nodes += move.nodes;
            side->depth += static_cast<std::uint64_t>(move.depth);
            side->times_ms.push_back(static_cast<double>(move.time_us) / 1000.0);
        }
    }
    const auto rate = [](const SideStats& side) {
        return side.games == 0 ? 0.0 : (side.wins + 0.5 * side.draws) / side.games;
    };
    const auto blunder_rate = [](const SideStats& side) {
        return side.moves == 0 ? 0.0 : static_cast<double>(side.blunders) / side.moves;
    };
    const auto mean_nodes = [](const SideStats& side) {
        return side.moves == 0 ? 0.0 : static_cast<double>(side.nodes) / side.moves;
    };
    const auto mean_depth = [](const SideStats& side) {
        return side.moves == 0 ? 0.0 : static_cast<double>(side.depth) / side.moves;
    };
    for (const auto& [label, side] : {std::pair<std::string, const SideStats*>{"pure", &pure}, {"baseline", &base}}) {
        std::cout << "stats mode=" << mode << " side=" << label << " games=" << side->games << " wins=" << side->wins
                  << " draws=" << side->draws << " win_rate=" << rate(*side) << " blunder_rate=" << blunder_rate(*side)
                  << " nodes_per_move=" << mean_nodes(*side) << " depth_per_move=" << mean_depth(*side)
                  << " p95_ms=" << p95(side->times_ms) << '\n';
    }
    return rate(pure);
}

/*
{
  "責務": { "write_move_log": "全局の全手をタブ区切りのファイルへ書く（要約ではなく全手）" },
  "処理": ["ヘッダ行を書く", "各局の各手を1行（move）、各局の結果を1行（game）で書く"],
  "引数": { "path": "出力先のファイル", "games": "全局" },
  "戻り値": {},
  "副作用": "ファイルを作成または上書きする",
  "エラー": { "std::runtime_error": "ファイルを開けない時" }
}
*/
void write_move_log(const std::string& path, const std::vector<GameRecord>& games) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        throw std::runtime_error("cannot open match log: " + path);
    out << "record\tmode\tgame\topening\tpure_color\tply\trole\tusi\tnodes\ttime_us\tblunder\tended_by\twinner\n";
    for (const auto& game : games) {
        const std::string color = game.pure_is_black ? "black" : "white";
        for (const auto& move : game.moves) {
            out << "move\t" << game.mode << '\t' << game.game_index << '\t' << game.opening << '\t' << color << '\t'
                << move.ply << '\t' << move.role << '\t' << move.usi << '\t' << move.nodes << '\t' << move.time_us
                << '\t' << (move.blunder ? 1 : 0) << "\t-\t-\n";
        }
        out << "game\t" << game.mode << '\t' << game.game_index << '\t' << game.opening << '\t' << color
            << "\t-\t-\t-\t"
            << "0\t0\t0\t" << game.ended_by << '\t' << game.winner << '\n';
    }
}

/*
{
  "責務": { "verify_move_log": "保存した全手ログを読み戻し、全局の全手が欠けずに保存されていることを確かめる" },
  "処理": ["ファイルを読み、move 行の数が全局の手数の合計と一致し、game 行の数が局数と一致することを確かめる"],
  "引数": { "path": "ログのファイル", "games": "全局" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "行数が一致しない時" }
}
*/
void verify_move_log(const std::string& path, const std::vector<GameRecord>& games) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot read match log: " + path);
    std::size_t move_lines = 0;
    std::size_t game_lines = 0;
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
        if (line.rfind("move\t", 0) == 0)
            move_lines += 1;
        else if (line.rfind("game\t", 0) == 0)
            game_lines += 1;
    }
    std::size_t expected_moves = 0;
    for (const auto& game : games)
        expected_moves += game.moves.size();
    if (move_lines != expected_moves || game_lines != games.size())
        throw std::runtime_error("match log must contain every move of every game");
}

/*
{
  "責務": { "test_matches_statistics_and_log": "同一予算・同一時間の2つの比較で、全初手×先後の対局を行い、合法性・再現性・統計・全手ログを確かめる" },
  "処理": [
    "先手の初手（既定は3手おき）と先後の入れ替えで対局する（同一ノード数、同一時間の2種類）",
    "不正な手が無いこと、同一ノード数の局の再実行で全手が一致することを確かめる",
    "勝率・悪手率・計算量・p95時間を標準出力に書き、全手ログを保存して読み戻す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "標準出力とログファイルへ書く。初手の間引きは環境変数 KADOKA_PURE_BEST_FIRST_OPENING_STRIDE。ログの出力先は環境変数 KADOKA_PURE_BEST_FIRST_LOG（無ければ作業ディレクトリの pure_best_first_match_log.tsv）"
}
*/
void test_matches_statistics_and_log() {
    // 初手の間引き間隔。既定 3（約20局/比較）。環境変数 KADOKA_PURE_BEST_FIRST_OPENING_STRIDE=1 で全初手（60局/比較）にする
    const char* stride_text = std::getenv("KADOKA_PURE_BEST_FIRST_OPENING_STRIDE");
    const std::size_t stride = stride_text != nullptr ? std::max<std::size_t>(1, std::stoul(stride_text)) : 3;
    const auto all_openings = kadoka::shogi::generate_legal_moves(Position::startpos());
    std::vector<Move> openings;
    for (std::size_t i = 0; i < all_openings.size(); i += stride)
        openings.push_back(all_openings[i]);
    const std::vector<BudgetMode> modes{{"equal_nodes", false}, {"equal_time", true}};
    std::vector<GameRecord> all_games;
    for (const auto& mode : modes) {
        std::vector<GameRecord> games;
        int index = 0;
        for (const auto& opening : openings) {
            for (const bool pure_is_black : {true, false}) {
                games.push_back(play_game(mode, index, opening, pure_is_black));
                index += 1;
            }
        }
        for (const auto& game : games) {
            if (game.illegal_moves != 0)
                throw std::runtime_error("pure best first produced an illegal move");
            if (game.moves.empty())
                throw std::runtime_error("each match must play at least one move");
        }
        if (!mode.use_time) {
            // 固定ノード数の局は再実行で全手が一致する
            const GameRecord repeat = play_game(mode, games[0].game_index, openings[0], games[0].pure_is_black);
            if (repeat.moves.size() != games[0].moves.size())
                throw std::runtime_error("fixed match must be repeatable");
            for (std::size_t i = 0; i < repeat.moves.size(); ++i) {
                if (repeat.moves[i].usi != games[0].moves[i].usi)
                    throw std::runtime_error("fixed match must be repeatable");
            }
        }
        summarize(mode.name, games);
        all_games.insert(all_games.end(), games.begin(), games.end());
    }
    const char* configured = std::getenv("KADOKA_PURE_BEST_FIRST_LOG");
    const std::string path = configured != nullptr ? configured : "pure_best_first_match_log.tsv";
    write_move_log(path, all_games);
    verify_move_log(path, all_games);
    std::cout << "match log saved path=" << path << " games=" << all_games.size() << '\n';
}

} // namespace

int main() {
    try {
        test_matches_statistics_and_log();
    } catch (const std::exception& error) {
        std::cerr << "pure best first match test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure best first match tests passed\n";
    return 0;
}
