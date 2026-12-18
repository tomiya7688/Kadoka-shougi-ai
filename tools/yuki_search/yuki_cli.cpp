// {
//   責務: [ユキムラ（Issue #305）の外部コマンド。特徴・評価・探索・Expert 出力・固定局面ベンチ・同一 compute 対局（構成 A/B）を行う],
//   依存: [kadoka_yuki] [kadoka_shogi_core]
// }
#include "go_time.hpp"
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/yuki/yuki_expert.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

using namespace kadoka;
using namespace kadoka::yuki;
using shogi::Position;

namespace {

using Args = std::map<std::string, std::string>;

/*
{
  "責務": {
    "parse_args": "--key value 形式の引数を読む"
  },
  "処理": [
    "--key value 形式の引数を読む"
  ],
  "引数": {
    "argc": "個数",
    "argv": "引数",
    "first": "最初の位置"
  },
  "戻り値": {
    "値": "キーと値の表"
  }
}
*/
Args parse_args(int argc, char** argv, int first) {
    Args args;
    for (int i = first; i < argc; ++i) {
        const std::string key = argv[i];
        if (key.rfind("--", 0) != 0 || i + 1 >= argc)
            throw std::runtime_error("引数が不正です: " + key);
        args[key.substr(2)] = argv[++i];
    }
    return args;
}

/*
{
  "責務": {
    "get": "引数の値を返す（無ければ既定値）"
  },
  "処理": [
    "引数の値を返す（無ければ既定値）"
  ],
  "引数": {
    "args": "表",
    "key": "キー",
    "fallback": "既定値"
  },
  "戻り値": {
    "値": "値"
  }
}
*/
std::string get(const Args& args, const std::string& key, const std::string& fallback = "") {
    const auto it = args.find(key);
    return it == args.end() ? fallback : it->second;
}

/*
{
  "責務": {
    "apply_option_text": "構成の文字列（lmr=0,null_move=1 など）を YukiOptions へ反映する"
  },
  "処理": [
    "構成の文字列（lmr=0,null_move=1 など）を YukiOptions へ反映する"
  ],
  "引数": {
    "text": "カンマ区切りの key=value",
    "options": "更新する構成"
  },
  "戻り値": [],
  "エラー": {
    "apply_option_text": "未知のキーは runtime_error"
  }
}
*/
void apply_option_text(const std::string& text, YukiOptions& o) {
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (item.empty())
            continue;
        const auto eq = item.find('=');
        if (eq == std::string::npos)
            throw std::runtime_error("構成は key=value です: " + item);
        const std::string key = item.substr(0, eq);
        const int v = std::stoi(item.substr(eq + 1));
        if (key == "tt_mb")
            o.tt_mb = v;
        else if (key == "use_tt")
            o.use_tt = v != 0;
        else if (key == "pvs")
            o.pvs = v != 0;
        else if (key == "aspiration")
            o.aspiration = v != 0;
        else if (key == "aspiration_window_cp")
            o.aspiration_window_cp = v;
        else if (key == "quiescence")
            o.quiescence = v != 0;
        else if (key == "qsearch_max_ply")
            o.qsearch_max_ply = v;
        else if (key == "lmr")
            o.lmr = v != 0;
        else if (key == "null_move")
            o.null_move = v != 0;
        else if (key == "futility")
            o.futility = v != 0;
        else if (key == "check_extension")
            o.check_extension = v != 0;
        else if (key == "history_heuristic")
            o.history_heuristic = v != 0;
        else
            throw std::runtime_error("未知の構成キー: " + key);
    }
}

/*
{
  "責務": {
    "build_history": "SFEN と USI の手の列から履歴付き局面を作る"
  },
  "処理": [
    "SFEN と USI の手の列から履歴付き局面を作る"
  ],
  "引数": {
    "sfen": "開始局面(startpos か SFEN)",
    "moves": "空白区切りの USI の手"
  },
  "戻り値": {
    "値": "局面列"
  }
}
*/
std::vector<Position> build_history(const std::string& sfen, const std::string& moves) {
    shogi::GameJudge game(sfen == "startpos" || sfen.empty() ? Position::startpos() : Position::from_sfen(sfen));
    std::stringstream ss(moves);
    std::string tok;
    while (ss >> tok) {
        const auto m = shogi::move_from_usi(game.current(), tok);
        if (!m)
            throw std::runtime_error("合法でない手です: " + tok);
        game.apply(*m);
    }
    return game.history();
}

/*
{
  "責務": {
    "limits_from": "探索の上限を引数から作る"
  },
  "処理": [
    "探索の上限を引数から作る"
  ],
  "引数": {
    "args": "引数表"
  },
  "戻り値": {
    "値": "SearchLimits"
  }
}
*/
SearchLimits limits_from(const Args& args) {
    SearchLimits l;
    if (args.count("depth"))
        l.max_depth = std::stoi(args.at("depth"));
    if (args.count("nodes"))
        l.node_limit = std::stoull(args.at("nodes"));
    if (args.count("soft-ms"))
        l.soft_ms = std::stoll(args.at("soft-ms"));
    if (args.count("hard-ms"))
        l.hard_ms = std::stoll(args.at("hard-ms"));
    return l;
}

/*
{
  "責務": {
    "read_positions": "SFEN の行（空行・# 行を除く。JSONL なら sfen 値）を読む"
  },
  "処理": [
    "SFEN の行（空行・# 行を除く。JSONL なら sfen 値）を読む"
  ],
  "引数": {
    "path": "ファイル"
  },
  "戻り値": {
    "値": "SFEN の列"
  }
}
*/
std::vector<std::string> read_positions(const std::string& path) {
    std::ifstream in(path);
    if (!in)
        throw std::runtime_error("局面ファイルを開けません: " + path);
    std::vector<std::string> out;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        if (line[0] == '{') {
            const auto k = line.find("\"sfen\"");
            if (k == std::string::npos)
                throw std::runtime_error("sfen がありません: " + line);
            const auto q1 = line.find('"', line.find(':', k) + 1);
            const auto q2 = line.find('"', q1 + 1);
            out.push_back(line.substr(q1 + 1, q2 - q1 - 1));
        } else {
            out.push_back(line);
        }
    }
    return out;
}

/*
{
  "責務": {
    "rnd": "擬似乱数（splitmix64）を進める"
  },
  "処理": [
    "擬似乱数（splitmix64）を進める"
  ],
  "引数": {
    "s": "状態"
  },
  "戻り値": {
    "値": "乱数"
  }
}
*/
std::uint64_t rnd(std::uint64_t& s) {
    s += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = s;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": {
    "percentile": "ミリ秒の昇順の値から百分位を返す"
  },
  "処理": [
    "ミリ秒の昇順の値から百分位を返す"
  ],
  "引数": {
    "v": "昇順の値",
    "p": "0〜100"
  },
  "戻り値": {
    "値": "値"
  }
}
*/
std::int64_t percentile(std::vector<std::int64_t> v, int p) {
    if (v.empty())
        return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, v.size() * static_cast<std::size_t>(p) / 100)];
}

/*
{
  "責務": {
    "cmd_features": "features: SFEN の有効な特徴番号を JSON で出す"
  },
  "処理": [
    "features: SFEN の有効な特徴番号を JSON で出す"
  ],
  "引数": {},
  "戻り値": []
}
*/
int cmd_features(const Args& a) {
    const Position pos = Position::from_sfen(get(a, "sfen"));
    std::cout << "{\"features\":[";
    const auto f = collect_features(pos);
    for (std::size_t i = 0; i < f.size(); ++i)
        std::cout << (i ? "," : "") << f[i];
    std::cout << "]}\n";
    return 0;
}

/*
{
  "責務": {
    "cmd_eval": "eval: 差分更新ではなく全再計算の評価値を JSON で出す"
  },
  "処理": [
    "eval: 差分更新ではなく全再計算の評価値を JSON で出す"
  ],
  "引数": {},
  "戻り値": []
}
*/
int cmd_eval(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    const Position pos = Position::from_sfen(get(a, "sfen"));
    AccumulatorState st;
    ev.refresh(pos, st);
    std::cout << "{\"raw_black\":" << ev.raw_score(st) << ",\"cp\":" << ev.evaluate_cp(st, pos.side_to_move()) << "}\n";
    return 0;
}

/*
{
  "責務": {
    "cmd_search": "search: 1局面を探索して root evidence を JSON で出す"
  },
  "処理": [
    "search: 1局面を探索して root evidence を JSON で出す"
  ],
  "引数": {},
  "戻り値": []
}
*/
int cmd_search(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    ExpertRequest req;
    req.history = build_history(get(a, "sfen", "startpos"), get(a, "moves"));
    req.limits = limits_from(a);
    YukiOptions o =
        options_for_tier(tier_for_budget_ms(req.limits.hard_ms.value_or(req.limits.soft_ms.value_or(10000))));
    apply_option_text(get(a, "options"), o);
    // --options を指定したときは、時間の帯の既定ではなく指定した構成をそのまま使う。
    YukiExpert expert(ev, get(a, "model-version", "unversioned"), o, get(a, "options").empty());
    const RootEvidence e = expert.run(req);
    std::cout << to_json(e) << "\n";
    return 0;
}

/*
{
  "責務": {
    "cmd_bench": "bench: 固定局面を探索して NPS・完了深さ・遅延の分布を出す"
  },
  "処理": [
    "bench: 固定局面を探索して NPS・完了深さ・遅延の分布を出す"
  ],
  "引数": {},
  "戻り値": []
}
*/
int cmd_bench(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    YukiOptions o;
    apply_option_text(get(a, "options"), o);
    const auto positions = read_positions(get(a, "positions"));
    const SearchLimits limits = limits_from(a);
    std::uint64_t nodes = 0;
    std::int64_t ms = 0;
    std::vector<std::int64_t> latency;
    std::vector<int> depths;
    for (const auto& sfen : positions) {
        YukiSearch search(ev, o);
        const SearchResult r = search.search({Position::from_sfen(sfen)}, limits);
        nodes += r.nodes;
        ms += r.elapsed_ms;
        latency.push_back(r.elapsed_ms);
        depths.push_back(r.depth_reached);
        std::cout << "{\"sfen\":\"" << sfen << "\",\"move\":\"" << (r.best_move ? shogi::move_to_usi(*r.best_move) : "")
                  << "\",\"score_cp\":" << r.score_cp << ",\"depth\":" << r.depth_reached << ",\"nodes\":" << r.nodes
                  << ",\"ms\":" << r.elapsed_ms << ",\"stop\":\"" << stop_reason_name(r.stop) << "\"}\n";
    }
    double mean_depth = 0;
    for (const int d : depths)
        mean_depth += d;
    mean_depth /= std::max<std::size_t>(1, depths.size());
    std::cout << "{\"summary\":true,\"positions\":" << positions.size() << ",\"nodes\":" << nodes << ",\"ms\":" << ms
              << ",\"nps\":" << (ms > 0 ? nodes * 1000 / static_cast<std::uint64_t>(ms) : 0)
              << ",\"mean_completed_depth\":" << mean_depth << ",\"latency_p50_ms\":" << percentile(latency, 50)
              << ",\"latency_p95_ms\":" << percentile(latency, 95)
              << ",\"memory_bytes\":" << ev.network().feature_weights.size() * 2 << "}\n";
    return 0;
}

/*
{
  "責務": {
    "cmd_evalbench": "evalbench: 評価の速さ（差分更新1回・全再計算1回・評価1回の平均ナノ秒）を測る"
  },
  "処理": [
    "乱数着手の局面列を作る",
    "差分更新と評価と全再計算を繰り返して時間を測る"
  ],
  "引数": {
    "a": "引数表（--weights、--count）"
  },
  "戻り値": {
    "値": "0"
  }
}
*/
int cmd_evalbench(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    set_simd_enabled(get(a, "simd", "1") != "0");
    const int count = std::stoi(get(a, "count", "200000"));
    std::uint64_t seed = 99;
    shogi::GameJudge game;
    std::vector<Position> before;
    std::vector<shogi::Move> moves;
    std::vector<Position> after;
    while (static_cast<int>(before.size()) < 2000) {
        const auto legal = game.legal_moves();
        if (legal.empty() || game.judge().status != shogi::JudgeStatus::Ongoing) {
            game = shogi::GameJudge();
            continue;
        }
        const auto m = legal[rnd(seed) % legal.size()];
        before.push_back(game.current());
        moves.push_back(m);
        game.apply(m);
        after.push_back(game.current());
    }
    AccumulatorState base, work;
    using Clock = std::chrono::steady_clock;
    std::int64_t sink = 0;
    const auto t0 = Clock::now();
    for (int i = 0; i < count; ++i) {
        const std::size_t k = static_cast<std::size_t>(i) % before.size();
        ev.refresh(before[k], base);
        sink += base.values[0];
    }
    const auto t1 = Clock::now();
    ev.refresh(before[0], base);
    for (int i = 0; i < count; ++i) {
        const std::size_t k = static_cast<std::size_t>(i) % before.size();
        work = base;
        ev.apply_move(before[k], moves[k], after[k], work);
        sink += work.values[0];
    }
    const auto t2 = Clock::now();
    for (int i = 0; i < count; ++i) {
        sink += ev.evaluate_cp(base, shogi::Color::Black);
    }
    const auto t3 = Clock::now();
    const auto ns = [&](Clock::time_point x, Clock::time_point y) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(y - x).count() / count;
    };
    std::cout << "{\"count\":" << count << ",\"refresh_ns\":" << ns(t0, t1) << ",\"apply_move_ns\":" << ns(t1, t2)
              << ",\"evaluate_ns\":" << ns(t2, t3) << ",\"simd\":" << (simd_enabled() ? "true" : "false")
              << ",\"hidden_size\":" << ev.network().hidden_size << ",\"checksum\":" << sink << "}\n";
    return 0;
}

/*
{
  "責務": {
    "material_balance": "駒の価値（先手から見た駒得）を数える"
  },
  "処理": [
    "駒の価値（先手から見た駒得）を数える"
  ],
  "引数": {
    "pos": "局面"
  },
  "戻り値": {
    "値": "先手の駒の価値の合計 - 後手の合計"
  }
}
*/
int material_balance(const Position& pos) {
    static const int value[15] = {0, 100, 300, 400, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200};
    int total = 0;
    for (int r = 1; r <= 9; ++r)
        for (int f = 1; f <= 9; ++f) {
            const auto& p = pos.at(shogi::Square{static_cast<std::uint8_t>(f), static_cast<std::uint8_t>(r)});
            if (!p.empty())
                total += (p.color == shogi::Color::Black ? 1 : -1) * value[static_cast<int>(p.type)];
        }
    for (int t = 1; t <= 7; ++t)
        total += value[t] * (pos.hand_count(shogi::Color::Black, static_cast<shogi::PieceType>(t)) -
                             pos.hand_count(shogi::Color::White, static_cast<shogi::PieceType>(t)));
    return total;
}

/*
{
  "責務": {
    "args_has_out": "--out-dir が指定されているか返す"
  },
  "処理": [
    "--out-dir が指定されているか返す"
  ],
  "引数": {
    "a": "引数表"
  },
  "戻り値": {
    "値": "あれば true"
  }
}
*/
bool args_has_out(const Args& a) {
    return a.count("out-dir") != 0;
}

/*
{
  "責務": {
    "cmd_match": "match: 同一ノード数で2つの構成（重み・探索構成）を先後入れ替えで対局させる"
  },
  "処理": [
    "match: 同一ノード数で2つの構成（重み・探索構成）を先後入れ替えで対局させる"
  ],
  "引数": {},
  "戻り値": []
}
*/
int cmd_match(const Args& a) {
    const NnueEvaluator eva(load_network(get(a, "weights-a")));
    const NnueEvaluator evb(load_network(get(a, "weights-b", get(a, "weights-a"))));
    YukiOptions oa, ob;
    apply_option_text(get(a, "options-a"), oa);
    apply_option_text(get(a, "options-b"), ob);
    const int games = std::stoi(get(a, "games", "2"));
    const int max_plies = std::stoi(get(a, "max-plies", "200"));
    const int open_plies = std::stoi(get(a, "open-plies", "6"));
    std::uint64_t seed = std::stoull(get(a, "seed", "1"));
    SearchLimits limits;
    limits.node_limit = std::stoull(get(a, "nodes", "2000"));
    limits.max_depth = std::stoi(get(a, "depth", "64"));
    // --movetime-ms を指定すると、ノード数ではなく 1 手の時間（hard 期限）で対局する（同一時間の比較。同一 compute の判定には使わない）。
    const bool timed = a.count("movetime-ms") != 0;
    if (timed)
        limits.hard_ms = std::stoll(a.at("movetime-ms"));
    int a_win = 0, b_win = 0, draw = 0;
    std::ostringstream game_rows;
    for (int g = 0; g < games; ++g) {
        // 先後を入れ替えた同じ開局の2局を1組にする。
        if (g % 2 == 0) {
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        }
        std::uint64_t os = seed;
        shogi::GameJudge game;
        for (int i = 0; i < open_plies; ++i) {
            const auto moves = game.legal_moves();
            if (moves.empty())
                break;
            game.apply(moves[rnd(os) % moves.size()]);
        }
        const bool a_is_black = (g % 2 == 0);
        YukiSearch sa(eva, oa), sb(evb, ob);
        int ply = 0;
        shogi::JudgeResult res = game.judge();
        while (res.status == shogi::JudgeStatus::Ongoing && ply < max_plies) {
            const bool black_to_move = game.current().side_to_move() == shogi::Color::Black;
            const bool a_turn = black_to_move == a_is_black;
            const SearchResult r = (a_turn ? sa : sb).search(game.history(), limits);
            if (!r.best_move)
                break;
            game.apply(*r.best_move);
            res = game.judge();
            ++ply;
        }
        const char* result_name = "draw";
        // 手数上限に達した対局は、駒得が閾値以上の側の勝ちとして裁定する（閾値は --adjudicate-cp、既定 600）。
        if (!res.winner && res.status == shogi::JudgeStatus::Ongoing) {
            const int balance = material_balance(game.current());
            const int threshold = std::stoi(get(a, "adjudicate-cp", "600"));
            if (std::abs(balance) >= threshold)
                res.winner = balance > 0 ? shogi::Color::Black : shogi::Color::White;
        }
        if (res.winner) {
            const bool black_won = *res.winner == shogi::Color::Black;
            (black_won == a_is_black ? a_win : b_win)++;
            result_name = black_won == a_is_black ? "a_win" : "b_win";
        } else {
            ++draw;
        }
        game_rows << "{\"game\":" << g << ",\"result\":\"" << result_name << "\",\"reason\":\""
                  << (res.status == shogi::JudgeStatus::Ongoing ? "max_plies" : "terminal") << "\",\"plies\":" << ply
                  << "}\n";
    }
    if (args_has_out(a) && !timed) {
        // 同一 compute の判定（yuki_same_compute.py）へ渡せる形で書く。A が候補、B が基準。
        const std::string dir = get(a, "out-dir");
        std::ofstream(dir + "/games.jsonl") << game_rows.str();
        std::ofstream(dir + "/summary.json") << "{\"games\":" << games << ",\"a_win\":" << a_win
                                             << ",\"b_win\":" << b_win << ",\"draw\":" << draw << "}\n";
        std::ofstream(dir + "/compute.json")
            << "{\"format\":\"kadoka.yuki_compute.v1\",\"node_limit\":" << limits.node_limit
            << ",\"hash_mb\":" << std::max(oa.tt_mb, ob.tt_mb) << ",\"threads\":1}\n";
    }
    std::cout << "{\"games\":" << games << ",\"a_wins\":" << a_win << ",\"b_wins\":" << b_win << ",\"draws\":" << draw
              << ",\"nodes_per_move\":" << limits.node_limit << ",\"max_plies\":" << max_plies << "}\n";
    return 0;
}

/*
{
  "責務": {
    "cmd_selfplay": "selfplay: ユキムラ自身の自己対局の棋譜を、深い探索で再評価し、対局結果・旧版の評価とともに教師データ（JSONL）として出す（#305 の教師: 自己棋譜の探索再評価・対局結果・old checkpoint）"
  },
  "処理": [
    "乱数の序盤の後、重みで探索して指す（序盤は一定の割合で乱数着手を混ぜて多様にする）",
    "対局が終わったら結果を決める（終局または手数上限での駒得の裁定）",
    "一定の手数ごとに局面を抜き出し、より大きいノード数の探索で再評価する",
    "search_result（探索の評価値）・game_result（結果を ±800 cp）・old_checkpoint（旧版の静的評価、指定時）を手番側の cp で出す"
  ],
  "引数": {
    "a": "引数表（--weights、--games、--seed、--nodes、--label-nodes、--sample-every、--max-plies、--old-weights ほか）"
  },
  "戻り値": {
    "値": "0"
  }
}
*/
int cmd_selfplay(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    std::unique_ptr<NnueEvaluator> old;
    if (a.count("old-weights"))
        old = std::make_unique<NnueEvaluator>(load_network(get(a, "old-weights")));
    const int games = std::stoi(get(a, "games", "10"));
    const int max_plies = std::stoi(get(a, "max-plies", "200"));
    const int sample_every = std::stoi(get(a, "sample-every", "3"));
    const int eps_plies = std::stoi(get(a, "eps-plies", "30"));
    const int eps_percent = std::stoi(get(a, "eps-percent", "10"));
    const int adjudicate = std::stoi(get(a, "adjudicate-cp", "600"));
    std::uint64_t seed = std::stoull(get(a, "seed", "1"));
    SearchLimits play_limits;
    play_limits.node_limit = std::stoull(get(a, "nodes", "2000"));
    SearchLimits label_limits;
    label_limits.node_limit = std::stoull(get(a, "label-nodes", "20000"));
    YukiOptions options;
    for (int g = 0; g < games; ++g) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        std::uint64_t rs = seed;
        shogi::GameJudge game;
        const int open_plies = 4 + static_cast<int>(rnd(rs) % 7);
        for (int i = 0; i < open_plies; ++i) {
            const auto moves = game.legal_moves();
            if (moves.empty())
                break;
            game.apply(moves[rnd(rs) % moves.size()]);
        }
        YukiSearch player(ev, options);
        std::vector<std::string> sampled;
        std::vector<shogi::Color> sampled_side;
        int ply = 0;
        shogi::JudgeResult res = game.judge();
        while (res.status == shogi::JudgeStatus::Ongoing && ply < max_plies) {
            std::optional<shogi::Move> chosen;
            if (ply < eps_plies && static_cast<int>(rnd(rs) % 100) < eps_percent) {
                const auto moves = game.legal_moves();
                if (!moves.empty())
                    chosen = moves[rnd(rs) % moves.size()];
            } else {
                chosen = player.search(game.history(), play_limits).best_move;
            }
            if (!chosen)
                break;
            if (ply % sample_every == 0) {
                sampled.push_back(game.current().to_sfen());
                sampled_side.push_back(game.current().side_to_move());
            }
            game.apply(*chosen);
            res = game.judge();
            ++ply;
        }
        if (!res.winner && res.status == shogi::JudgeStatus::Ongoing) {
            const int balance = material_balance(game.current());
            if (std::abs(balance) >= adjudicate)
                res.winner = balance > 0 ? shogi::Color::Black : shogi::Color::White;
        }
        YukiSearch labeler(ev, options);
        for (std::size_t k = 0; k < sampled.size(); ++k) {
            const Position pos = Position::from_sfen(sampled[k]);
            const SearchResult r = labeler.search({pos}, label_limits);
            if (!r.best_move || r.fallback || std::abs(r.score_cp) >= kMateScore - 1000)
                continue;
            const int result_cp = res.winner ? (*res.winner == sampled_side[k] ? 800 : -800) : 0;
            std::cout << "{\"sfen\":\"" << sampled[k] << "\",\"targets\":{\"search_result\":" << r.score_cp
                      << ",\"game_result\":" << result_cp;
            if (old) {
                AccumulatorState st;
                old->refresh(pos, st);
                std::cout << ",\"old_checkpoint\":" << old->evaluate_cp(st, pos.side_to_move());
            }
            std::cout << "}}\n";
        }
        std::cout << std::flush;
    }
    return 0;
}

/*
{
  "責務": {
    "cmd_usi": "usi: 標準入力の USI コマンドで対局できるエンジンとして動く（League の USI 対局から呼べる）"
  },
  "処理": [
    "go は別スレッドで探索し、stop や quit で取り消す",
    "時間指定（movetime・btime・wtime・byoyomi）から soft/hard の予算と時間の帯を決める",
    "nodes・depth の指定も受ける"
  ],
  "引数": {
    "a": "引数表（--weights が必須。--options で探索構成の初期値）"
  },
  "戻り値": {
    "値": "0"
  }
}
*/
int cmd_usi(const Args& a) {
    const NnueEvaluator ev(load_network(get(a, "weights")));
    YukiOptions fixed;
    apply_option_text(get(a, "options"), fixed);
    std::vector<Position> history{Position::startpos()};
    std::unique_ptr<YukiSearch> engine;
    TimeTier engine_tier = TimeTier::Normal;
    std::atomic<bool> cancel{false};
    std::thread worker;
    const auto finish = [&]() {
        if (worker.joinable())
            worker.join();
    };
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::vector<std::string> tok;
        std::istringstream ss(line);
        for (std::string t; ss >> t;)
            tok.push_back(t);
        if (tok.empty())
            continue;
        if (tok[0] == "usi") {
            std::cout << "id name 雪の村の死神ユキムラ\nid author Tomiya\nusiok\n" << std::flush;
        } else if (tok[0] == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (tok[0] == "usinewgame") {
            finish();
            engine.reset();
        } else if (tok[0] == "position") {
            finish();
            std::string sfen = "startpos", moves;
            std::size_t i = 1;
            if (i < tok.size() && tok[i] == "sfen") {
                sfen.clear();
                for (++i; i < tok.size() && tok[i] != "moves"; ++i)
                    sfen += (sfen.empty() ? "" : " ") + tok[i];
            } else if (i < tok.size()) {
                ++i;
            }
            if (i < tok.size() && tok[i] == "moves")
                for (++i; i < tok.size(); ++i)
                    moves += tok[i] + " ";
            try {
                history = build_history(sfen, moves);
            } catch (const std::exception& e) {
                std::cout << "info string position error: " << e.what() << "\n" << std::flush;
            }
        } else if (tok[0] == "go") {
            finish();
            cancel = false;
            SearchLimits limits;
            const auto budget = usi_engine::compute_time_limit_ms(tok, history.back().side_to_move());
            if (budget) {
                limits.hard_ms = std::max<std::int64_t>(1, *budget - std::min<std::int64_t>(*budget / 10, 30));
                limits.soft_ms = std::max<std::int64_t>(1, *budget / 2);
            }
            if (const auto n = usi_engine::read_go_value(tok, "nodes"))
                limits.node_limit = static_cast<std::uint64_t>(std::max<std::int64_t>(1, *n));
            if (const auto d = usi_engine::read_go_value(tok, "depth"))
                limits.max_depth = static_cast<int>(std::max<std::int64_t>(1, *d));
            limits.cancel = &cancel;
            const TimeTier tier = tier_for_budget_ms(budget.value_or(10000));
            if (!engine || tier != engine_tier) {
                YukiOptions o = options_for_tier(tier);
                o.null_move = fixed.null_move;
                o.futility = fixed.futility;
                o.check_extension = fixed.check_extension || o.check_extension;
                o.lmr = fixed.lmr;
                engine = std::make_unique<YukiSearch>(ev, o);
                engine_tier = tier;
            }
            const std::vector<Position> snapshot = history;
            YukiSearch* raw = engine.get();
            worker = std::thread([raw, snapshot, limits]() {
                const SearchResult r = raw->search(snapshot, limits, [](const IterationInfo& info) {
                    std::cout << "info depth " << info.depth << " score cp " << info.score_cp << " nodes " << info.nodes
                              << " time " << info.elapsed_ms;
                    if (!info.pv.empty()) {
                        std::cout << " pv";
                        for (const auto& m : info.pv)
                            std::cout << " " << shogi::move_to_usi(m);
                    }
                    std::cout << "\n" << std::flush;
                });
                std::cout << "bestmove " << (r.best_move ? shogi::move_to_usi(*r.best_move) : "resign") << "\n"
                          << std::flush;
            });
        } else if (tok[0] == "stop") {
            cancel = true;
            finish();
        } else if (tok[0] == "quit") {
            cancel = true;
            finish();
            return 0;
        }
    }
    cancel = true;
    finish();
    return 0;
}

} // namespace

/*
{
  "責務": {
    "main": "コマンド名で処理を振り分ける"
  },
  "処理": [
    "コマンド名で処理を振り分ける"
  ],
  "引数": {},
  "戻り値": {
    "値": "成功は 0、失敗は 1"
  }
}
*/
int main(int argc, char** argv) {
    try {
        if (argc < 2)
            throw std::runtime_error(
                "使い方: kadoka_yuki_cli <features|eval|search|bench|match|usi|selfplay|evalbench|manifest> [--key "
                "value ...]");
        const std::string cmd = argv[1];
        const Args args = parse_args(argc, argv, 2);
        if (args.count("simd"))
            set_simd_enabled(args.at("simd") != "0");
        if (cmd == "features")
            return cmd_features(args);
        if (cmd == "eval")
            return cmd_eval(args);
        if (cmd == "search")
            return cmd_search(args);
        if (cmd == "bench")
            return cmd_bench(args);
        if (cmd == "match")
            return cmd_match(args);
        if (cmd == "usi")
            return cmd_usi(args);
        if (cmd == "selfplay")
            return cmd_selfplay(args);
        if (cmd == "evalbench")
            return cmd_evalbench(args);
        if (cmd == "manifest") {
            const NnueEvaluator ev(load_network(get(args, "weights")));
            std::cout << to_json(YukiExpert(ev, get(args, "model-version", "unversioned"), YukiOptions{}).manifest())
                      << "\n";
            return 0;
        }
        throw std::runtime_error("未知のコマンドです: " + cmd);
    } catch (const std::exception& e) {
        std::cerr << "エラー: " << e.what() << "\n";
        return 1;
    }
}
