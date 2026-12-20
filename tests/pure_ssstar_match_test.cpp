#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/pure_ssstar/pure_ssstar_engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::pure_ssstar::PureSsstarEngine;
using kadoka::shogi::Color;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::RepetitionStatus;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;
using kadoka::shogi::TerminalPositionStatus;

// 悪手の判定しきい値（評価値の単位。歩=100）。暫定値 #483
constexpr int kBlunderThreshold = 300;
// 悪手判定の参照探索の深さ（時間で止めない固定深さ）。暫定値 #483
constexpr unsigned kReferenceDepth = 2;
// 両個体に与える深さの上限。実際の停止は時間上限で行う（同一時間比較）
constexpr unsigned kDepthCap = 64;
// 両個体のノード展開の上限（既定値と同じ）
constexpr std::uint64_t kNodeCap = 1000000;

/*
{
  "責務": { "require": "条件が偽なら例外を投げ、テストを失敗させる" },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時の説明"
  },
  "戻り値": { "なし": "戻り値は無い" },
  "処理": ["条件が偽なら runtime_error を投げる"],
  "副作用": ["なし"],
  "エラー": ["条件が偽なら std::runtime_error"]
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "MatchConfig": "同一時間比較の対局条件（局数・手数上限・1手の時間予算・保存先）を保持する" },
  "フィールド": {
    "games": "対局数。先後を交互にする",
    "max_plies": "手数上限。この手数まで指して止める",
    "budget_ms": "1手の時間予算（ミリ秒）。両個体に同じ値を与える",
    "out_dir": "対局ログと要約を保存するディレクトリ"
  }
}
*/
struct MatchConfig {
    int games = 2;
    int max_plies = 24;
    std::int64_t budget_ms = 5;
    std::filesystem::path out_dir{"pure_ssstar_match_logs"};
};

/*
{
  "責務": { "PlyEntry": "対局の1手の記録（手番・指し手・所要時間・悪手判定・着手後の SFEN）を保持する" },
  "フィールド": {
    "ply": "手数（1始まり）",
    "mover": "着手した側",
    "usi": "指し手（USI）",
    "elapsed_us": "着手に要した時間（マイクロ秒）",
    "nodes": "着手の探索で展開したノード数（計算量）",
    "depth": "完了した最後の深さ（手法固有の収束の指標）",
    "blunder": "悪手と判定されたか",
    "sfen": "着手後の局面"
  }
}
*/
struct PlyEntry {
    int ply = 0;
    Color mover = Color::Black;
    std::string usi;
    std::int64_t elapsed_us = 0;
    std::uint64_t nodes = 0;
    unsigned depth = 0;
    bool blunder = false;
    std::string sfen;
};

/*
{
  "責務": { "GameRecord": "1局の結果（先後・終了理由・勝者・手の記録・不正手数）を保持する" },
  "フィールド": {
    "index": "対局番号（1始まり）",
    "ssstar_color": "pure_ssstar の手番",
    "stop": "終了理由（Checkmate・NoLegalMoves・Repetition・PerpetualCheck・Resign・NoMove・IllegalMove・MaxPlies）",
    "winner": "勝者。引き分け・手数上限は空",
    "plies": "手の記録",
    "illegal_moves": "不正手の数（0であることを確かめる）"
  }
}
*/
struct GameRecord {
    int index = 0;
    Color ssstar_color = Color::Black;
    std::string stop;
    std::optional<Color> winner{};
    std::vector<PlyEntry> plies{};
    int illegal_moves = 0;
};

/*
{
  "責務": { "EngineTotals": "個体ごとの集計（勝敗・悪手・着手時間）を保持する" },
  "フィールド": {
    "name": "個体名",
    "wins": "勝ち数",
    "losses": "負け数",
    "draws": "引き分け数（手数上限・千日手を含む）",
    "moves": "着手数",
    "blunders": "悪手数",
    "nodes": "着手の探索ノード数の合計",
    "depth_sum": "完了した深さの合計",
    "times_us": "着手時間の列（マイクロ秒）"
  }
}
*/
struct EngineTotals {
    std::string name;
    int wins = 0;
    int losses = 0;
    int draws = 0;
    int moves = 0;
    int blunders = 0;
    std::uint64_t nodes = 0;
    std::uint64_t depth_sum = 0;
    std::vector<std::int64_t> times_us{};
};

/*
{
  "責務": { "color_name": "手番の名前（black または white）を返す" },
  "引数": { "color": "手番" },
  "戻り値": { "名前": "black または white" },
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
std::string color_name(Color color) {
    return color == Color::Black ? "black" : "white";
}

/*
{
  "責務": { "opposite": "反対側の手番を返す" },
  "引数": { "color": "手番" },
  "戻り値": { "反対": "相手の手番" },
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
Color other_side(Color color) {
    return color == Color::Black ? Color::White : Color::Black;
}

/*
{
  "責務": { "p95_us": "着手時間の95パーセンタイル（最近順位法、マイクロ秒）を返す" },
  "引数": { "times_us": "着手時間の列" },
  "戻り値": { "p95": "列が空なら0。そうでなければ ceil(0.95 n) 番目の値" },
  "処理": ["昇順に並べる", "順位 ceil(0.95 n) の値を取る"],
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
std::int64_t p95_us(std::vector<std::int64_t> times_us) {
    if (times_us.empty()) {
        return 0;
    }
    std::sort(times_us.begin(), times_us.end());
    const auto rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(times_us.size())));
    return times_us[std::min(times_us.size(), std::max<std::size_t>(rank, 1)) - 1];
}

/*
{
  "責務": { "is_blunder": "着手が悪手かを固定の参照探索（時間制限なしの αβ 深さ2）で判定する" },
  "引数": {
    "reference": "参照探索（評価関数は MaterialEvaluator）",
    "position": "着手前の局面",
    "move": "指された手",
    "mover": "着手した側"
  },
  "戻り値": { "悪手": "参照の最善値と着手後の値の差がしきい値以上なら true" },
  "処理": [
    "着手前の局面の参照値（手番側視点）を求める",
    "着手後が終局なら勝ちの詰み点、そうでなければ相手側の参照値の符号を反転した値を求める",
    "差がしきい値以上なら悪手とする"
  ],
  "副作用": ["なし"],
  "エラー": ["参照探索の設定が不正なら std::invalid_argument"]
}
*/
bool is_blunder(const AlphaBetaSearch& reference, const Position& position, const Move& move, Color mover) {
    SearchOptions options;
    options.max_depth = static_cast<int>(kReferenceDepth);
    options.node_limit = static_cast<std::int64_t>(kNodeCap);
    const int best = reference.search(position, options).score;
    const Position after = position.after_move(move);
    const auto terminal = kadoka::shogi::adjudicate_terminal_position(after);
    int played = 0;
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        played = (terminal.winner.has_value() && *terminal.winner == mover) ? kMateScore : -kMateScore;
    } else {
        played = -reference.search(after, options).score;
    }
    return best - played >= kBlunderThreshold;
}

/*
{
  "責務": { "play_game": "1局を、同じ時間予算の pure_ssstar と αβ で手数上限まで指す" },
  "引数": {
    "config": "対局条件",
    "index": "対局番号（1始まり）",
    "ssstar_color": "pure_ssstar の手番"
  },
  "戻り値": { "record": "1局の記録" },
  "処理": [
    "終局・千日手を Core の判定で確かめ、終局なら止める",
    "手番の個体に同じ時間予算を与えて着手を求め、時間を測る",
    "指し手が合法かを Core の合法手で確かめる。不正なら IllegalMove で止める",
    "悪手を判定し、局面と履歴を進める",
    "手数上限に達したら MaxPlies で止める"
  ],
  "副作用": ["なし"],
  "エラー": ["個体の探索が例外を投げたときはそのまま伝える"]
}
*/
GameRecord play_game(const MatchConfig& config, int index, Color ssstar_color) {
    GameRecord record;
    record.index = index;
    record.ssstar_color = ssstar_color;
    const MaterialEvaluator evaluator{};
    PureSsstarEngine ssstar;
    AlphaBetaSearch alpha(evaluator);
    AlphaBetaSearch reference(evaluator);
    Position position = Position::startpos();
    std::vector<Position> history{position};
    const std::chrono::milliseconds budget{config.budget_ms};

    for (int ply = 1; ply <= config.max_plies; ++ply) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            record.stop = terminal.status == TerminalPositionStatus::Checkmate ? "Checkmate" : "NoLegalMoves";
            record.winner = terminal.winner;
            return record;
        }
        const auto repetition = kadoka::shogi::adjudicate_repetition(history);
        if (repetition.status == RepetitionStatus::Draw) {
            record.stop = "Repetition";
            return record;
        }
        if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
            record.stop = "PerpetualCheck";
            record.winner = Color::White;
            return record;
        }
        if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
            record.stop = "PerpetualCheck";
            record.winner = Color::Black;
            return record;
        }

        const Color mover = position.side_to_move();
        const auto started = std::chrono::steady_clock::now();
        std::optional<Move> move{};
        std::uint64_t nodes = 0;
        unsigned depth = 0;
        bool resign = false;
        if (mover == ssstar_color) {
            SearchLimits limits;
            limits.time_limit = budget;
            limits.depth_limit = kDepthCap;
            limits.node_limit = kNodeCap;
            const auto result = ssstar.search(SearchRequest{position, limits, SearchHistoryView{history}});
            resign = result.action != EngineAction::Move;
            move = result.best_move;
            nodes = result.nodes;
            depth = result.depth;
        } else {
            SearchOptions options;
            options.max_depth = static_cast<int>(kDepthCap);
            options.node_limit = static_cast<std::int64_t>(kNodeCap);
            options.time_limit_ms = config.budget_ms;
            const auto result = alpha.search(position, options);
            move = result.best_move;
            nodes = result.nodes;
            depth = static_cast<unsigned>(result.depth_reached);
        }
        const auto elapsed_us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();

        if (resign || !move.has_value()) {
            record.stop = resign ? "Resign" : "NoMove";
            record.winner = other_side(mover);
            return record;
        }
        if (!kadoka::shogi::move_from_usi(position, kadoka::shogi::move_to_usi(*move)).has_value()) {
            ++record.illegal_moves;
            record.stop = "IllegalMove";
            record.winner = other_side(mover);
            return record;
        }

        PlyEntry entry;
        entry.ply = ply;
        entry.mover = mover;
        entry.usi = kadoka::shogi::move_to_usi(*move);
        entry.elapsed_us = static_cast<std::int64_t>(elapsed_us);
        entry.nodes = nodes;
        entry.depth = depth;
        entry.blunder = is_blunder(reference, position, *move, mover);
        position = position.after_move(*move);
        entry.sfen = position.to_sfen();
        history.push_back(position);
        record.plies.push_back(entry);
    }
    record.stop = "MaxPlies";
    return record;
}

/*
{
  "責務": { "write_game_log": "1局の記録をテキストファイルへ保存する（先頭に条件と結果のヘッダ、以後は手ごとの行）" },
  "引数": {
    "path": "保存先のファイルパス",
    "record": "1局の記録",
    "config": "対局条件（予算・手数上限を記録する）",
    "black_name": "先手の個体名",
    "white_name": "後手の個体名"
  },
  "戻り値": { "なし": "戻り値は無い" },
  "処理": [
    "ヘッダ行（# key value）を書く",
    "手ごとに「手数 TAB 手番 TAB USI TAB 時間(us) TAB ノード数 TAB 深さ TAB 悪手 TAB SFEN」を書く"
  ],
  "副作用": ["path のファイルを上書きする。親ディレクトリが無ければ作る"],
  "エラー": ["開けない・書けないときは std::runtime_error"]
}
*/
void write_game_log(const std::filesystem::path& path, const GameRecord& record, const MatchConfig& config,
                    const std::string& black_name, const std::string& white_name) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(output), "game log file must open for writing");
    output << "# pure_ssstar match log\n";
    output << "# game " << record.index << '\n';
    output << "# black " << black_name << '\n';
    output << "# white " << white_name << '\n';
    output << "# stop " << record.stop << '\n';
    output << "# winner " << (record.winner.has_value() ? color_name(*record.winner) : std::string("none")) << '\n';
    output << "# budget_ms " << config.budget_ms << '\n';
    output << "# max_plies " << config.max_plies << '\n';
    output << "# plies " << record.plies.size() << '\n';
    output << "# illegal_moves " << record.illegal_moves << '\n';
    for (const PlyEntry& entry : record.plies) {
        output << entry.ply << '\t' << color_name(entry.mover) << '\t' << entry.usi << '\t' << entry.elapsed_us << '\t'
               << entry.nodes << '\t' << entry.depth << '\t' << (entry.blunder ? 1 : 0) << '\t' << entry.sfen << '\n';
    }
    require(static_cast<bool>(output), "game log file must be written");
}

/*
{
  "責務": { "read_game_log": "write_game_log の保存内容を読み直し、ヘッダと手の記録を返す" },
  "引数": { "path": "読む対象のファイルパス" },
  "戻り値": {
    "header": "ヘッダの key と value の対応",
    "plies": "手の記録の列"
  },
  "処理": [
    "先頭の # 行をヘッダとして読む",
    "それ以外の行を TAB で分け、手の記録にする"
  ],
  "副作用": ["なし"],
  "エラー": ["開けない・形式が違うときは std::runtime_error"]
}
*/
std::pair<std::map<std::string, std::string>, std::vector<PlyEntry>> read_game_log(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(static_cast<bool>(input), "game log file must open for reading");
    std::map<std::string, std::string> header;
    std::vector<PlyEntry> plies;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.front() == '#') {
            const std::size_t space = line.find(' ', 2);
            if (space != std::string::npos) {
                header[line.substr(2, space - 2)] = line.substr(space + 1);
            }
            continue;
        }
        std::vector<std::string> fields;
        std::stringstream row(line);
        std::string field;
        while (std::getline(row, field, '\t')) {
            fields.push_back(field);
        }
        require(fields.size() == 8, "game log row must have eight fields");
        PlyEntry entry;
        entry.ply = std::stoi(fields[0]);
        entry.mover = fields[1] == "black" ? Color::Black : Color::White;
        entry.usi = fields[2];
        entry.elapsed_us = std::stoll(fields[3]);
        entry.nodes = std::stoull(fields[4]);
        entry.depth = static_cast<unsigned>(std::stoul(fields[5]));
        entry.blunder = fields[6] == "1";
        entry.sfen = fields[7];
        plies.push_back(entry);
    }
    return {header, plies};
}

/*
{
  "責務": { "verify_game_log": "保存したログを読み直し、記録と一致することを確かめる" },
  "引数": {
    "path": "保存したログのパス",
    "record": "保存前の1局の記録",
    "config": "対局条件"
  },
  "戻り値": { "なし": "戻り値は無い" },
  "処理": [
    "ヘッダの終了理由・勝者・手数・予算を比べる",
    "手ごとの手数・手番・指し手・時間・悪手・SFEN を比べる"
  ],
  "副作用": ["なし"],
  "エラー": ["一致しないときは std::runtime_error"]
}
*/
void verify_game_log(const std::filesystem::path& path, const GameRecord& record, const MatchConfig& config) {
    const auto [header, plies] = read_game_log(path);
    require(header.at("stop") == record.stop, "saved stop reason must match");
    const std::string winner = record.winner.has_value() ? color_name(*record.winner) : std::string("none");
    require(header.at("winner") == winner, "saved winner must match");
    require(header.at("plies") == std::to_string(record.plies.size()), "saved ply count must match");
    require(header.at("budget_ms") == std::to_string(config.budget_ms), "saved budget must match");
    require(header.at("max_plies") == std::to_string(config.max_plies), "saved max plies must match");
    require(plies.size() == record.plies.size(), "saved ply rows must match");
    for (std::size_t index = 0; index < plies.size(); ++index) {
        const PlyEntry& saved = plies[index];
        const PlyEntry& original = record.plies[index];
        require(saved.ply == original.ply && saved.mover == original.mover && saved.usi == original.usi &&
                    saved.elapsed_us == original.elapsed_us && saved.nodes == original.nodes &&
                    saved.depth == original.depth && saved.blunder == original.blunder && saved.sfen == original.sfen,
                "saved ply row must match the record");
    }
}

/*
{
  "責務": { "run_match": "同じ時間予算の pure_ssstar と αβ を先後交互に対局させ、ログを保存・検証し、集計を返す" },
  "引数": { "config": "対局条件" },
  "戻り値": {
    "games": "各局の記録",
    "ssstar": "pure_ssstar の集計",
    "alpha": "αβ の集計"
  },
  "処理": [
    "先後を交互にして局数分の対局を行う",
    "各局のログを保存し、読み直して照合する",
    "勝敗・悪手・着手時間を個体ごとに集計する",
    "要約（勝率・悪手率・p95・平均）を保存先の summary.txt に書く"
  ],
  "副作用": ["out_dir にログと要約を書く"],
  "エラー": ["不正手が1手でもあれば std::runtime_error", "保存・照合の不備は std::runtime_error"]
}
*/
struct MatchSummary {
    std::vector<GameRecord> games{};
    EngineTotals ssstar{};
    EngineTotals alpha{};
};

MatchSummary run_match(const MatchConfig& config) {
    MatchSummary summary;
    summary.ssstar.name = "pure_ssstar";
    summary.alpha.name = "alpha_beta";
    for (int game = 0; game < config.games; ++game) {
        const Color ssstar_color = (game % 2 == 0) ? Color::Black : Color::White;
        const GameRecord record = play_game(config, game + 1, ssstar_color);
        const std::string black_name = ssstar_color == Color::Black ? summary.ssstar.name : summary.alpha.name;
        const std::string white_name = ssstar_color == Color::Black ? summary.alpha.name : summary.ssstar.name;
        const std::filesystem::path path = config.out_dir / ("game_" + std::to_string(record.index) + ".log");
        write_game_log(path, record, config, black_name, white_name);
        verify_game_log(path, record, config);
        require(record.illegal_moves == 0, "illegal moves must be zero");
        summary.games.push_back(record);
    }

    for (const GameRecord& record : summary.games) {
        for (const PlyEntry& entry : record.plies) {
            EngineTotals& totals = entry.mover == record.ssstar_color ? summary.ssstar : summary.alpha;
            ++totals.moves;
            totals.blunders += entry.blunder ? 1 : 0;
            totals.times_us.push_back(entry.elapsed_us);
            totals.nodes += entry.nodes;
            totals.depth_sum += entry.depth;
        }
        EngineTotals& ssstar_totals = summary.ssstar;
        EngineTotals& alpha_totals = summary.alpha;
        if (!record.winner.has_value()) {
            ++ssstar_totals.draws;
            ++alpha_totals.draws;
        } else if (*record.winner == record.ssstar_color) {
            ++ssstar_totals.wins;
            ++alpha_totals.losses;
        } else {
            ++ssstar_totals.losses;
            ++alpha_totals.wins;
        }
    }

    std::ofstream summary_file(config.out_dir / "summary.txt", std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(summary_file), "summary file must open for writing");
    const EngineTotals* totals_list[] = {&summary.ssstar, &summary.alpha};
    for (const EngineTotals* totals : totals_list) {
        const double games = static_cast<double>(config.games);
        const double win_rate = (static_cast<double>(totals->wins) + 0.5 * totals->draws) / games;
        const double blunder_rate =
            totals->moves == 0 ? 0.0 : static_cast<double>(totals->blunders) / static_cast<double>(totals->moves);
        std::int64_t sum = 0;
        for (std::int64_t time : totals->times_us) {
            sum += time;
        }
        const double moves = static_cast<double>(totals->moves);
        const double mean_nodes = totals->moves == 0 ? 0.0 : static_cast<double>(totals->nodes) / moves;
        const double mean_depth = totals->moves == 0 ? 0.0 : static_cast<double>(totals->depth_sum) / moves;
        const double mean_ms = totals->times_us.empty()
                                   ? 0.0
                                   : static_cast<double>(sum) / 1000.0 / static_cast<double>(totals->times_us.size());
        summary_file << totals->name << " 勝率=" << win_rate << " 勝=" << totals->wins << " 負=" << totals->losses
                     << " 分=" << totals->draws << " 着手=" << totals->moves << " 悪手率=" << blunder_rate
                     << " p95_ms=" << static_cast<double>(p95_us(totals->times_us)) / 1000.0 << " 平均_ms=" << mean_ms
                     << " 平均ノード=" << mean_nodes << " 平均深さ=" << mean_depth << " 予算_ms=" << config.budget_ms
                     << '\n';
    }
    return summary;
}

/*
{
  "責務": { "parse_config": "コマンドライン引数から対局条件を作る" },
  "引数": {
    "argc": "引数の個数",
    "argv": "引数の列"
  },
  "戻り値": { "config": "対局条件（既定値は ctest の短い試験と同じ）" },
  "処理": [
    "--games --max-plies --budget-ms --out-dir を読む",
    "値が無い・数値が不正なら std::invalid_argument"
  ],
  "副作用": ["なし"],
  "エラー": ["不明な引数や値の不備は std::invalid_argument"]
}
*/
MatchConfig parse_config(int argc, char** argv) {
    MatchConfig config;
    for (int index = 1; index < argc; index += 2) {
        const std::string key = argv[index];
        require(index + 1 < argc, "option must have a value: " + key);
        const std::string value = argv[index + 1];
        if (key == "--games") {
            config.games = std::stoi(value);
        } else if (key == "--max-plies") {
            config.max_plies = std::stoi(value);
        } else if (key == "--budget-ms") {
            config.budget_ms = std::stoll(value);
        } else if (key == "--out-dir") {
            config.out_dir = value;
        } else {
            throw std::invalid_argument("unknown option: " + key);
        }
    }
    require(config.games >= 1 && config.max_plies >= 1 && config.budget_ms >= 1, "options must be positive");
    return config;
}

} // namespace

/*
{
  "責務": { "main": "同一時間比較の対局を行い、要約を表示する。引数が無ければ ctest 用の短い試験を行う" },
  "引数": { "argc": "引数の個数", "argv": "オプション（--games --max-plies --budget-ms --out-dir）" },
  "戻り値": { "終了コード": "成功は0、失敗は1" },
  "処理": ["対局条件を読み、run_match を実行する", "要約を標準出力へ書く"],
  "副作用": ["out_dir にログと summary.txt を書く"],
  "エラー": ["例外は標準エラーへ出して 1 を返す"]
}
*/
int main(int argc, char** argv) {
    try {
        const MatchConfig config = parse_config(argc, argv);
        const MatchSummary summary = run_match(config);
        for (const GameRecord& record : summary.games) {
            std::cout << "game " << record.index << " stop=" << record.stop << " plies=" << record.plies.size()
                      << " winner=" << (record.winner.has_value() ? color_name(*record.winner) : std::string("none"))
                      << '\n';
        }
        std::cout << "out_dir=" << config.out_dir.string() << '\n';
        std::cout << "illegal_moves=0\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "pure_ssstar_match_test failed: " << error.what() << '\n';
        return 1;
    }
}
