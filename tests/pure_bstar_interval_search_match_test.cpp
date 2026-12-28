#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/population/pvs_search.hpp"
#include "kadoka/pure_best_first/core_engine.hpp"
#include "kadoka/pure_bstar/core_engine.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/*
{
  "責務": { "g_live_bytes": "このテストプロセスで確保中のヒープのバイト数（探索のメモリ測定用、#553）" }
}
*/
std::atomic<std::size_t> g_live_bytes{0};

/*
{
  "責務": { "g_peak_bytes": "直近の測定開始からの確保中バイト数の最大値（#553）" }
}
*/
std::atomic<std::size_t> g_peak_bytes{0};

/*
{
  "責務": { "kAllocationHeader": "確保した大きさを記録する先頭領域の大きさ。返すポインタの整列を保つ" }
}
*/
constexpr std::size_t kAllocationHeader = alignof(std::max_align_t);

} // namespace

/*
{
  "責務": { "operator new": "確保量を数える置換版の確保関数。探索ごとのヒープの最大増分を測る（#553）" },
  "処理": ["大きさの記録領域を足して確保し、確保中の量と最大値を更新する"],
  "引数": { "size": "要求バイト数" },
  "戻り値": { "pointer": "記録領域の直後の領域" },
  "副作用": "g_live_bytes と g_peak_bytes を更新する",
  "エラー": { "std::bad_alloc": "確保に失敗した時" },
  "補足": ["配列版と nothrow 版は標準の定義がこの関数を呼ぶ。過大整列の確保は数えない"]
}
*/
void* operator new(std::size_t size) {
    void* raw = std::malloc(size + kAllocationHeader);
    if (raw == nullptr)
        throw std::bad_alloc();
    *static_cast<std::size_t*>(raw) = size;
    const std::size_t live = g_live_bytes.fetch_add(size) + size;
    std::size_t peak = g_peak_bytes.load();
    while (live > peak && !g_peak_bytes.compare_exchange_weak(peak, live)) {
    }
    return static_cast<char*>(raw) + kAllocationHeader;
}

/*
{
  "責務": { "operator delete": "置換版の確保関数で得た領域を解放し、確保中の量を減らす" },
  "処理": ["記録領域から大きさを読み、確保中の量を減らして解放する"],
  "引数": { "pointer": "解放する領域（空なら何もしない）" },
  "戻り値": {},
  "副作用": "g_live_bytes を更新する"
}
*/
void operator delete(void* pointer) noexcept {
    if (pointer == nullptr)
        return;
    void* raw = static_cast<char*>(pointer) - kAllocationHeader;
    g_live_bytes.fetch_sub(*static_cast<std::size_t*>(raw));
    std::free(raw);
}

/*
{
  "責務": { "operator delete（大きさ指定）": "大きさ指定の解放も同じ記録領域を使う解放へ委譲する" },
  "引数": { "pointer": "解放する領域", "size": "使わない" },
  "戻り値": {},
  "副作用": "g_live_bytes を更新する"
}
*/
void operator delete(void* pointer, std::size_t) noexcept {
    operator delete(pointer);
}

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::pure_best_first::PureBestFirstSearchEngine;
using kadoka::pure_bstar::PureBStarConfig;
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

/*
{
  "責務": { "Opponent": "B*型区間探索の相手の種類を表す" },
  "値": {
    "AlphaBeta": "固定評価（MaterialEvaluator）の深さ2の αβ 探索（既知の基準）",
    "Pvs": "同じ固定評価の深さ2の主変化探索（PVS、#325 の実装）",
    "BestFirst": "#482 の Best-First 探索の名前なしAI（同じ固定評価）",
    "Unseen": "学習・調整の対象外の、固定 seed の乱数で合法手を選ぶ相手（未見相手）"
  }
}
*/
enum class Opponent { AlphaBeta, Unseen, Pvs, BestFirst }; // PN-MCTS は main に無いため未接続（#436）

/*
{
  "責務": { "MatchSetting": "1つの比較条件（相手と予算の種類）を表す" },
  "フィールド": {
    "opponent": "相手の種類",
    "use_time": "時間上限で比較するか（false ならノード上限で比較する）",
    "half_width": "B*型区間探索の経験的区間の片側の幅。既定の 300 以外は区間の ablation"
  }
}
*/
struct MatchSetting {
    Opponent opponent;
    bool use_time;
    double half_width = PureBStarConfig{}.empirical_half_width;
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
    "bstar_peak_bytes": "B*型区間探索の1手のヒープ最大増分の、局内の最大値",
    "opponent_time_us": "相手の1手ごとの時間（マイクロ秒）",
    "opponent_peak_bytes": "相手の1手のヒープ最大増分の、局内の最大値",
    "ended_by": "終局の理由（ply_cap・no_legal_move）",
    "winner": "勝者（black・white・draw）"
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
    std::size_t bstar_peak_bytes = 0;
    std::vector<std::int64_t> opponent_time_us{};
    std::size_t opponent_peak_bytes = 0;
    std::string ended_by{};
    std::string winner{};
    std::vector<std::string> usi_moves{};
};

/*
{
  "責務": { "setting_name": "比較条件の名前を返す（出力と集計の見出し）" },
  "引数": { "setting": "比較条件" },
  "戻り値": { "name": "相手と予算の種類を連結した名前。区間の幅が既定でない時は幅を足す" },
  "副作用": "なし"
}
*/
std::string setting_name(const MatchSetting& setting) {
    std::string name;
    switch (setting.opponent) {
    case Opponent::AlphaBeta:
        name = "alpha_beta";
        break;
    case Opponent::Unseen:
        name = "unseen";
        break;
    case Opponent::Pvs:
        name = "pvs";
        break;
    case Opponent::BestFirst:
        name = "best_first";
        break;
    }
    name += setting.use_time ? "_equal_time" : "_equal_nodes";
    if (setting.half_width != PureBStarConfig{}.empirical_half_width)
        name += "_hw" + std::to_string(static_cast<int>(setting.half_width));
    return name;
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
  "責務": { "choose_opponent_move": "相手の種類に応じて、相手番の手を1つ選ぶ" },
  "処理": [
    "AlphaBeta なら深さ2の αβ、Pvs なら深さ2の PVS で選ぶ（時間上限か、ノード上限で予算を決める）",
    "BestFirst なら Best-First の Engine を履歴つきで呼ぶ（時間上限か、展開回数の上限）",
    "Unseen なら固定 seed の乱数で合法手から一様に選ぶ"
  ],
  "引数": {
    "opponent": "相手の種類",
    "position": "相手番の局面",
    "legal": "合法手の一覧（空でないこと）",
    "rng": "未見相手の乱数（局ごとに作る）",
    "use_time": "時間上限で比較するか",
    "best_first": "Best-First の Engine（局ごとに作る）",
    "history": "初期局面から現局面までの局面列",
    "limits": "B*型区間探索と同じ探索の制限"
  },
  "戻り値": { "move": "選んだ手（合法手のいずれか）" },
  "副作用": "rng の状態を進める"
}
*/
Move choose_opponent_move(Opponent opponent, const Position& position, const std::vector<Move>& legal,
                          std::mt19937& rng, bool use_time, PureBestFirstSearchEngine& best_first,
                          const std::vector<Position>& history, const SearchLimits& limits) {
    if (opponent == Opponent::Unseen) {
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        return legal[pick(rng)];
    }
    if (opponent == Opponent::BestFirst) {
        const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history)}};
        return best_first.search(request).best_move;
    }
    SearchOptions options;
    options.max_depth = 2;
    options.node_limit = static_cast<std::int64_t>(use_time ? 100000000 : kNodeBudget);
    if (use_time)
        options.time_limit_ms = kTimeBudgetMs;
    const MaterialEvaluator evaluator;
    const auto result = opponent == Opponent::Pvs ? kadoka::population::pvs_search(evaluator, position, options)
                                                  : AlphaBetaSearch(evaluator).search(position, options);
    if (!result.best_move.has_value())
        return legal.front();
    return *result.best_move;
}

/*
{
  "責務": { "play_game": "指定の初手から手数上限まで、B*型区間探索と相手を対局させ、全手を記録する" },
  "処理": [
    "先手が初手を指し、以後は手番側の探索器で手を選ぶ（B* は履歴つき探索で選ぶ）",
    "選ばれた手が合法手の中にあるかを確かめ、B* の手は悪手かを判定して記録する",
    "両者の1手の時間とヒープ最大増分を記録する",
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
    PureBStarConfig config;
    config.empirical_half_width = setting.half_width;
    PureBStarIntervalEngine engine(config);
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
        const std::size_t base_bytes = g_live_bytes.load();
        g_peak_bytes.store(base_bytes);
        const bool bstar_turn = (position.side_to_move() == Color::Black) == bstar_is_black;
        const auto start = std::chrono::steady_clock::now();
        if (ply == 0) {
            chosen = opening;
        } else if (bstar_turn) {
            const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history)}};
            const auto result = engine.search(request);
            chosen = result.best_move;
            nodes = result.nodes;
        } else {
            chosen = choose_opponent_move(setting.opponent, position, legal, rng, setting.use_time, best_first, history,
                                          limits);
        }
        time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        const std::size_t peak_bytes = g_peak_bytes.load() - base_bytes;
        const std::string usi = chosen.has_value() ? kadoka::shogi::move_to_usi(*chosen) : std::string{};
        const bool is_legal = chosen.has_value() && std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
                                  return kadoka::shogi::move_to_usi(move) == usi;
                              });
        if (!is_legal) {
            record.illegal_moves += 1;
            break;
        }
        if (bstar_turn && ply > 0) {
            record.bstar_nodes += nodes;
            record.bstar_time_us.push_back(time_us);
            record.bstar_peak_bytes = std::max(record.bstar_peak_bytes, peak_bytes);
            if (ply > 0 && is_blunder(position, *chosen))
                record.blunders += 1;
        } else if (ply > 0) {
            record.opponent_time_us.push_back(time_us);
            record.opponent_peak_bytes = std::max(record.opponent_peak_bytes, peak_bytes);
        }
        record.usi_moves.push_back(usi);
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
  "責務": { "p100": "時間の列の最大値を求める" },
  "引数": { "values": "時間の列（ミリ秒）" },
  "戻り値": { "maximum": "最大値。空なら0" },
  "副作用": "なし"
}
*/
double p100(const std::vector<double>& values) {
    return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
}

/*
{
  "責務": { "summarize": "比較条件の全局から、B*型区間探索の勝率・悪手率・計算量・時間・メモリ・停止遵守・不正手を集計して標準出力へ書く" },
  "処理": [
    "各局の勝者から、B*型区間探索の勝ち数と引き分け数を数える（引き分けは0.5勝）",
    "全手の記録から、悪手数・消費量・時間を集計する",
    "両者の p95・最大時間、ヒープ最大増分、時間上限を超えた手の数（時間の比較の時）を集計する",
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
    std::vector<double> opponent_ms;
    std::size_t peak_bytes = 0;
    std::size_t opponent_peak_bytes = 0;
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
        for (const auto time_us : game.opponent_time_us)
            opponent_ms.push_back(static_cast<double>(time_us) / 1000.0);
        peak_bytes = std::max(peak_bytes, game.bstar_peak_bytes);
        opponent_peak_bytes = std::max(opponent_peak_bytes, game.opponent_peak_bytes);
    }
    const double games_count = static_cast<double>(games.size());
    const double rate = games.empty() ? 0.0 : (wins + 0.5 * draws) / games_count;
    const double blunder_rate = moves == 0 ? 0.0 : static_cast<double>(blunders) / moves;
    const double nodes_per_move = moves == 0 ? 0.0 : static_cast<double>(nodes) / moves;
    std::cout << "stats setting=" << setting_name(setting) << " games=" << games.size() << " wins=" << wins
              << " draws=" << draws << " win_rate=" << rate << " blunder_rate=" << blunder_rate
              << " consumption_per_move=" << nodes_per_move << " p95_ms=" << p95(times_ms)
              << " illegal=" << illegal_total << " max_ms=" << p100(times_ms) << " peak_kib=" << peak_bytes / 1024
              << " opponent_p95_ms=" << p95(opponent_ms) << " opponent_max_ms=" << p100(opponent_ms)
              << " opponent_peak_kib=" << opponent_peak_bytes / 1024;
    if (setting.use_time) {
        const auto over = [](double time_ms) { return time_ms > static_cast<double>(kTimeBudgetMs); };
        std::cout << " over_limit=" << std::count_if(times_ms.begin(), times_ms.end(), over) << '/' << times_ms.size()
                  << " opponent_over_limit=" << std::count_if(opponent_ms.begin(), opponent_ms.end(), over) << '/'
                  << opponent_ms.size();
    }
    std::cout << '\n';
    return illegal_total;
}

/*
{
  "責務": { "test_match_settings": "先後交換・未見相手・既存手法・区間の幅の ablation の対局で、不正手が無く、固定ノード数の局が再現することを確かめて集計する" },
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
    // 初手の間引き間隔。既定 10（6局/比較）で CI の時間を抑え、測定は 3（20局/比較）で行う。環境変数 KADOKA_PURE_BSTAR_OPENING_STRIDE=1 で全初手（60局/比較）にする（#553）
    const char* stride_text = std::getenv("KADOKA_PURE_BSTAR_OPENING_STRIDE"); // #553 環境変数
    const std::size_t stride = stride_text != nullptr ? std::max<std::size_t>(1, std::stoul(stride_text)) : 10;
    const auto all_openings = kadoka::shogi::generate_legal_moves(Position::startpos());
    std::vector<Move> openings;
    for (std::size_t i = 0; i < all_openings.size(); i += stride)
        openings.push_back(all_openings[i]);

    const std::vector<MatchSetting> settings{
        {Opponent::AlphaBeta, false},
        {Opponent::Unseen, false},
        {Opponent::AlphaBeta, true},
        {Opponent::BestFirst, false},
        {Opponent::BestFirst, true},
        {Opponent::Pvs, false},
        {Opponent::Pvs, true},
        {Opponent::AlphaBeta, false, 0.0},   // 区間なしの ablation（#553）
        {Opponent::AlphaBeta, false, 100.0}, // 狭い区間の ablation（#553）
    };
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
    }
}

} // namespace

int main() {
    try {
        test_match_settings();
    } catch (const std::exception& error) {
        std::cerr << "pure bstar interval match test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure bstar interval match tests passed\n";
    return 0;
}
