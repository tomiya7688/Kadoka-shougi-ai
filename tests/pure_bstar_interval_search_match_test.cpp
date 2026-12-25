#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/population/pvs_search.hpp"
#include "kadoka/pure_best_first/core_engine.hpp"
#include "kadoka/pure_bstar/core_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <sys/resource.h>
#include <utility>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::pure_best_first::PureBestFirstSearchEngine;
using kadoka::pure_bstar::PureBStarIntervalEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;

// 1局の最大手数。固定の上限で、対局を有限時間に収める。暫定の preset（#553）
constexpr int kMaxPlies = 24; // #553 暫定の手数上限
// 固定ノード数の比較での、1手あたりのノード上限（B* とαβ基準の両方）。暫定の preset（#553）
constexpr std::uint64_t kNodeBudget = 200; // #553 暫定のノード上限
// 同一時間の比較での、1手あたりの時間上限（ミリ秒）。暫定の preset（#553）
constexpr std::int64_t kTimeBudgetMs = 10; // #553 暫定の時間上限
// 悪手とみなす評価値の損失（センチポーン相当）。暫定の preset（#553）
constexpr int kBlunderThreshold = 300; // #553 暫定の悪手閾値
// 終局が手数上限の時に、駒の価値の差がこの値以上なら優勢側の勝ちとみなす。暫定の preset（#553）
constexpr int kMaterialWinMargin = 100; // #553 暫定の勝敗閾値
// 未見相手（乱数の合法手を指す相手）の固定 seed。局ごとに seed を足す（#553）
constexpr std::uint32_t kUnseenSeed = 553; // #553 固定 seed
// PVS（#325 段5）の深さ上限。予算（ノード数または時間）で止まるように大きく取る。暫定の preset（#553）
constexpr int kPvsMaxDepth = 64; // #553 PVS の深さ上限（予算が深さを決める）

/*
{
  "責務": { "Opponent": "B*型区間探索の相手の種類を表す" },
  "値": {
    "AlphaBeta": "固定評価（MaterialEvaluator）の深さ2の αβ 探索（既知の基準）",
    "Unseen": "学習・調整の対象外の、固定 seed の乱数で合法手を選ぶ相手（未見相手）",
    "BestFirst": "同じ Core・同じ固定評価で Best-First 探索（#482）を指す相手。同一予算での既存手法との比較（#553）",
    "Pvs": "同じ固定評価で PVS 探索（tools/population の pvs_search、#325）を指す相手。履歴は渡さない（#553）"
  }
}
*/
enum class Opponent { AlphaBeta, Unseen, BestFirst, Pvs };

/*
{
  "責務": { "MatchSetting": "1つの比較条件（相手と予算の種類）を表す" },
  "フィールド": {
    "opponent": "相手の種類",
    "use_time": "時間上限で比較するか（false ならノード上限で比較する）"
  }
}
*/
struct MatchSetting {
    Opponent opponent;
    bool use_time;
};

/*
{
  "責務": { "MoveRecord": "1手の記録（全手ログの1行）を保持する" },
  "フィールド": {
    "ply": "手数（0始まり）",
    "role": "手の出所（opening・bstar・opponent）",
    "usi": "指した手（USI）",
    "nodes": "その手の探索ノード数（相手の手と初手は0）",
    "time_us": "その手の時間（マイクロ秒）",
    "blunder": "B*型区間探索の悪手か"
  }
}
*/
struct MoveRecord {
    int ply = 0;
    std::string role{};
    std::string usi{};
    std::uint64_t nodes = 0;
    std::int64_t time_us = 0;
    bool blunder = false;
};

/*
{
  "責務": { "GameRecord": "1局の結果と消費量を保持する" },
  "フィールド": {
    "setting": "比較条件の名前",
    "game_index": "局の番号",
    "opening": "先手の初手（USI）",
    "bstar_is_black": "B*型区間探索が先手か（先後交換の対）",
    "plies": "指された手数",
    "illegal_moves": "合法手でない手の数（0 であることが合格条件）",
    "blunders": "B*型区間探索の悪手の数",
    "bstar_nodes": "B*型区間探索の展開・ノードの合計",
    "bstar_time_us": "B*型区間探索の1手ごとの時間（マイクロ秒）",
    "ended_by": "終局の理由（ply_cap・no_legal_move）",
    "winner": "勝者（black・white・draw）",
    "usi_moves": "指された手（USI）の列",
    "moves": "全手の記録（全手ログ用）"
  }
}
*/
struct GameRecord {
    std::string setting{};
    int game_index = 0;
    std::string opening{};
    bool bstar_is_black = true;
    int plies = 0;
    int illegal_moves = 0;
    int blunders = 0;
    std::uint64_t bstar_nodes = 0;
    std::vector<std::int64_t> bstar_time_us{};
    std::string ended_by{};
    std::string winner{};
    std::vector<std::string> usi_moves{};
    std::vector<MoveRecord> moves{};
};

/*
{
  "責務": { "setting_name": "比較条件の名前を返す（出力と集計の見出し）" },
  "引数": { "setting": "比較条件" },
  "戻り値": { "name": "相手と予算の種類を連結した名前" },
  "副作用": "なし"
}
*/
std::string setting_name(const MatchSetting& setting) {
    std::string opponent = "unseen";
    if (setting.opponent == Opponent::AlphaBeta)
        opponent = "alpha_beta";
    else if (setting.opponent == Opponent::BestFirst)
        opponent = "best_first";
    else if (setting.opponent == Opponent::Pvs)
        opponent = "pvs";
    return opponent + (setting.use_time ? "_equal_time" : "_equal_nodes");
}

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
  "責務": { "choose_opponent_move": "相手の種類に応じて、αβ・未見相手の相手番の手を1つ選ぶ" },
  "処理": [
    "AlphaBeta なら深さ2の αβ で選ぶ（時間上限か、ノード上限で予算を決める）",
    "Unseen なら固定 seed の乱数で合法手から一様に選ぶ",
    "BestFirst と Pvs は呼び出し側（play_game）で探索器として扱うので、ここへは来ない"
  ],
  "引数": {
    "opponent": "相手の種類",
    "position": "相手番の局面",
    "legal": "合法手の一覧（空でないこと）",
    "rng": "未見相手の乱数（局ごとに作る）",
    "use_time": "時間上限で比較するか",
    "nodes": "相手の消費量（展開・ノード数）の出力先"
  },
  "戻り値": { "move": "選んだ手（合法手のいずれか）" },
  "副作用": "rng の状態を進める。nodes に消費量を書く"
}
*/
Move choose_opponent_move(Opponent opponent, const Position& position, const std::vector<Move>& legal,
                          std::mt19937& rng, bool use_time, std::uint64_t& nodes) {
    if (opponent == Opponent::BestFirst || opponent == Opponent::Pvs)
        throw std::logic_error("best first and pvs opponents must be searched with their engines");
    if (opponent == Opponent::Unseen) {
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        nodes = 0;
        return legal[pick(rng)];
    }
    const auto result = use_time ? baseline_search(position, 2, 100000000, kTimeBudgetMs)
                                 : baseline_search(position, 2, kNodeBudget, std::nullopt);
    nodes = result.nodes;
    if (!result.best_move.has_value())
        return legal.front();
    return *result.best_move;
}

/*
{
  "責務": { "pvs_budgeted": "同じ固定評価の PVS 探索で、ノード上限または時間上限の下の最善手を求める（#553）" },
  "処理": [
    "MaterialEvaluator を葉の評価に使い、深さ上限 kPvsMaxDepth の反復深化 PVS を予算内で行う",
    "予算に達した深さの結果は PVS 側で捨てられ、完了した深さの最善手が返る"
  ],
  "引数": {
    "position": "局面",
    "node_limit": "ノード上限（時間で比較する時は使わない）",
    "time_limit_ms": "時間上限（ミリ秒）。無ければ空"
  },
  "戻り値": { "result": "PVS の探索結果（最善手・ノード数を含む）" },
  "副作用": "なし"
}
*/
kadoka::alpha_beta::SearchResult pvs_budgeted(const Position& position, std::uint64_t node_limit,
                                              std::optional<std::int64_t> time_limit_ms) {
    const MaterialEvaluator evaluator;
    SearchOptions options;
    options.max_depth = kPvsMaxDepth;
    options.node_limit = static_cast<std::int64_t>(node_limit);
    options.time_limit_ms = time_limit_ms;
    return kadoka::population::pvs_search(evaluator, position, options);
}

/*
{
  "責務": { "play_game": "指定の初手から手数上限まで、B*型区間探索と相手を対局させ、全手を記録する" },
  "処理": [
    "先手が初手を指し、以後は手番側の探索器で手を選ぶ（B* は履歴つき探索で選ぶ）",
    "相手が Best-First なら、同じ制限と履歴で Best-First 探索の手を使う",
    "選ばれた手が合法手の中にあるかを確かめ、B* の手は悪手かを判定して記録する",
    "合法手が無ければ、その手番側の負けとして終え、最大手数に達しても終える"
  ],
  "引数": {
    "setting": "比較条件",
    "game_index": "局の番号（未見相手の seed に足す）",
    "opening": "先手の初手",
    "bstar_is_black": "B*型区間探索を先手にするか"
  },
  "戻り値": { "record": "1局の記録" },
  "副作用": "なし"
}
*/
GameRecord play_game(const MatchSetting& setting, const int game_index, const Move& opening,
                     const bool bstar_is_black) {
    GameRecord record;
    record.setting = setting_name(setting);
    record.game_index = game_index;
    record.opening = kadoka::shogi::move_to_usi(opening);
    record.bstar_is_black = bstar_is_black;
    PureBStarIntervalEngine engine;
    PureBestFirstSearchEngine best_first;
    std::mt19937 rng(kUnseenSeed + static_cast<std::uint32_t>(game_index));
    SearchLimits limits;
    if (setting.use_time)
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
        std::optional<Move> chosen;
        std::uint64_t nodes = 0;
        std::int64_t time_us = 0;
        const bool bstar_turn = (position.side_to_move() == Color::Black) == bstar_is_black;
        const auto start = std::chrono::steady_clock::now();
        if (ply == 0) {
            chosen = opening;
        } else if (bstar_turn) {
            const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history)}};
            const auto result = engine.search(request);
            chosen = result.best_move;
            nodes = result.nodes;
        } else if (setting.opponent == Opponent::BestFirst) {
            const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history)}};
            const auto result = best_first.search(request);
            chosen = result.best_move;
            nodes = result.nodes;
        } else if (setting.opponent == Opponent::Pvs) {
            const auto result = setting.use_time ? pvs_budgeted(position, 100000000, kTimeBudgetMs)
                                                 : pvs_budgeted(position, kNodeBudget, std::nullopt);
            chosen = result.best_move;
            nodes = result.nodes;
        } else {
            chosen = choose_opponent_move(setting.opponent, position, legal, rng, setting.use_time, nodes);
        }
        time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        const std::string usi = chosen.has_value() ? kadoka::shogi::move_to_usi(*chosen) : std::string{};
        const bool is_legal = chosen.has_value() && std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
                                  return kadoka::shogi::move_to_usi(move) == usi;
                              });
        if (!is_legal) {
            record.illegal_moves += 1;
            break;
        }
        bool blunder = false;
        if (bstar_turn && ply > 0) {
            record.bstar_nodes += nodes;
            record.bstar_time_us.push_back(time_us);
            if (ply > 0 && is_blunder(position, *chosen)) {
                record.blunders += 1;
                blunder = true;
            }
        }
        record.usi_moves.push_back(usi);
        MoveRecord move_record;
        move_record.ply = ply;
        move_record.role = ply == 0 ? "opening" : (bstar_turn ? "bstar" : "opponent");
        move_record.usi = usi;
        move_record.nodes = nodes;
        move_record.time_us = time_us;
        move_record.blunder = blunder;
        record.moves.push_back(move_record);
        position = position.after_move(*chosen);
        history.push_back(position);
        record.plies += 1;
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
  "引数": { "values": "時間の列（マイクロ秒）" },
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
  "責務": { "summarize": "比較条件の全局から、B*型区間探索の勝率・悪手率・計算量・p95時間・不正手を集計して標準出力へ書く" },
  "処理": [
    "各局の勝者から、B*型区間探索の勝ち数と引き分け数を数える（引き分けは0.5勝）",
    "全手の記録から、悪手数・消費量・時間を集計する",
    "不正手の合計を書く（合格条件は 0）"
  ],
  "引数": { "setting": "比較条件", "games": "その比較の全局" },
  "戻り値": { "illegal_total": "不正手の合計" },
  "副作用": "標準出力へ集計を書く"
}
*/
int summarize(const MatchSetting& setting, const std::vector<GameRecord>& games) {
    int wins = 0;
    int draws = 0;
    int moves = 0;
    int blunders = 0;
    int illegal_total = 0;
    std::uint64_t nodes = 0;
    std::vector<double> times_ms;
    for (const auto& game : games) {
        const std::string bstar_color = game.bstar_is_black ? "black" : "white";
        if (game.winner == "draw")
            draws += 1;
        else if (game.winner == bstar_color)
            wins += 1;
        illegal_total += game.illegal_moves;
        blunders += game.blunders;
        moves += static_cast<int>(game.bstar_time_us.size());
        nodes += game.bstar_nodes;
        for (const auto time_us : game.bstar_time_us)
            times_ms.push_back(static_cast<double>(time_us) / 1000.0);
    }
    const double games_count = static_cast<double>(games.size());
    const double rate = games.empty() ? 0.0 : (wins + 0.5 * draws) / games_count;
    const double blunder_rate = moves == 0 ? 0.0 : static_cast<double>(blunders) / moves;
    const double nodes_per_move = moves == 0 ? 0.0 : static_cast<double>(nodes) / moves;
    double max_ms = 0.0;
    for (const double time_ms : times_ms)
        max_ms = std::max(max_ms, time_ms);
    std::cout << "stats setting=" << setting_name(setting) << " games=" << games.size() << " wins=" << wins
              << " draws=" << draws << " win_rate=" << rate << " blunder_rate=" << blunder_rate
              << " consumption_per_move=" << nodes_per_move << " p95_ms=" << p95(times_ms) << " max_ms=" << max_ms
              << " illegal=" << illegal_total << '\n';
    return illegal_total;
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
    out << "record\tsetting\tgame\topening\tbstar_color\tply\trole\tusi\tnodes\ttime_"
           "us\tblunder\tplies\tillegal\tended_by\twinner\n";
    for (const auto& game : games) {
        const std::string color = game.bstar_is_black ? "black" : "white";
        for (const auto& move : game.moves) {
            out << "move\t" << game.setting << '\t' << game.game_index << '\t' << game.opening << '\t' << color << '\t'
                << move.ply << '\t' << move.role << '\t' << move.usi << '\t' << move.nodes << '\t' << move.time_us
                << '\t' << (move.blunder ? 1 : 0) << "\t-\t-\t-\t-\n";
        }
        out << "game\t" << game.setting << '\t' << game.game_index << '\t' << game.opening << '\t' << color
            << "\t-\t-\t-\t-\t-\t-\t" << game.plies << '\t' << game.illegal_moves << '\t' << game.ended_by << '\t'
            << game.winner << '\n';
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
    std::getline(in, line); // ヘッダ行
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
  "責務": { "test_match_settings": "先後交換・未見相手・同一予算の対局で、不正手が無く、固定ノード数の局が再現することを確かめて集計する" },
  "処理": [
    "初手を間引きして、各比較条件で先後を入れ替えた対局を行う",
    "全局で不正手が0、全局に手があること、固定ノード数の局は再実行で同じ手順になることを確かめる",
    "各比較条件の集計を標準出力へ書く"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "標準出力へ集計を書く",
  "エラー": { "std::runtime_error": "不正手、空の局、再現しない局がある時" }
}
*/
void test_match_settings() {
    // 初手の間引き間隔。既定 3（約20局/比較）。環境変数 KADOKA_PURE_BSTAR_OPENING_STRIDE=1 で全初手（60局/比較）にする（#553）
    const char* stride_text = std::getenv("KADOKA_PURE_BSTAR_OPENING_STRIDE"); // #553 環境変数
    const std::size_t stride = stride_text != nullptr ? std::max<std::size_t>(1, std::stoul(stride_text)) : 3;
    const auto all_openings = kadoka::shogi::generate_legal_moves(Position::startpos());
    std::vector<Move> openings;
    for (std::size_t i = 0; i < all_openings.size(); i += stride)
        openings.push_back(all_openings[i]);

    const std::vector<MatchSetting> settings{
        {Opponent::AlphaBeta, false}, {Opponent::Unseen, false},   {Opponent::AlphaBeta, true},
        {Opponent::BestFirst, false}, {Opponent::BestFirst, true}, {Opponent::Pvs, false},
        {Opponent::Pvs, true},
    };
    std::vector<GameRecord> all_games;
    for (const auto& setting : settings) {
        std::vector<GameRecord> games;
        int index = 0;
        for (const auto& opening : openings) {
            for (const bool bstar_is_black : {true, false}) {
                games.push_back(play_game(setting, index, opening, bstar_is_black));
                index += 1;
            }
        }
        for (const auto& game : games) {
            if (game.illegal_moves != 0)
                throw std::runtime_error("pure bstar interval produced an illegal move");
            if (game.usi_moves.empty())
                throw std::runtime_error("each match must play at least one move");
            if (game.ended_by.empty())
                throw std::runtime_error("each match must end with a reason");
        }
        if (!setting.use_time) {
            // 固定ノード数の局は再実行で全手が一致する（決定性）
            const GameRecord repeat = play_game(setting, games[0].game_index, openings[0], games[0].bstar_is_black);
            if (repeat.usi_moves != games[0].usi_moves)
                throw std::runtime_error("fixed node match must be repeatable");
        }
        if (summarize(setting, games) != 0)
            throw std::runtime_error("illegal moves must be zero");
        all_games.insert(all_games.end(), games.begin(), games.end());
    }
    // 全手ログ（TSV）。出力先は環境変数 KADOKA_PURE_BSTAR_LOG（無ければ作業ディレクトリの既定名）（#553）
    const char* configured = std::getenv("KADOKA_PURE_BSTAR_LOG"); // #553 環境変数
    const std::string path = configured != nullptr ? configured : "pure_bstar_interval_match_log.tsv";
    write_move_log(path, all_games);
    verify_move_log(path, all_games);
    std::cout << "match log saved path=" << path << " games=" << all_games.size() << '\n';
}

} // namespace

int main() {
    try {
        test_match_settings();
    } catch (const std::exception& error) {
        std::cerr << "pure bstar interval match test failed: " << error.what() << '\n';
        return 1;
    }
    // プロセス全体の最大常駐メモリ（KiB、Linux の ru_maxrss）。消費の測定の一部（#553）
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
        std::cout << "max_rss_kib=" << usage.ru_maxrss << '\n';
    std::cout << "pure bstar interval match tests passed\n";
    return 0;
}
