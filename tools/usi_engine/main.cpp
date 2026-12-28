#include "go_time.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

// 探索の既定の深さ。setoption name Depth で変更できる。
constexpr int kDefaultDepth = 3;

// go nodes の指定が無い時の探索ノード数の上限。
constexpr std::int64_t kDefaultNodeLimit = 1000000;

// M2CTS で nodes も時間も指定が無い時の評価回数（暫定、#435）。
constexpr std::int64_t kM2ctsDefaultPlayouts = 400;

// M2CTS で時間だけを指定した時の評価回数の上限（メモリを抑える暫定値、#435）。
constexpr std::int64_t kM2ctsTimedPlayouts = 20000;

/*
{
  "責務": { "EngineState": "対局中の局面と、探索の深さの設定を保持する" },
  "フィールド": {
    "position": "現在の局面。既定は平手の開始局面",
    "max_depth": "探索の最大の深さ（1以上）。既定は 3。setoption name Depth で変わる",
    "evaluator": "葉の評価に使う評価関数。既定は material=1,king_safety=1。setoption name EvalTerms で変わる",
    "history": "position で作った局面の履歴。末尾は position。M2CTS の千日手判定に使う",
    "use_m2cts": "setoption name Search value m2cts で true。既定は αβ探索"
  },
  "副作用": { "max_depth": "setoption name Depth を受けた時だけ変わる", "evaluator": "setoption name EvalTerms が有効な時だけ変わる", "use_m2cts": "setoption name Search で変わる" }
}
*/
struct EngineState {
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    int max_depth = kDefaultDepth;
    std::shared_ptr<const kadoka::alpha_beta::Evaluator> evaluator{
        kadoka::alpha_beta::make_evaluator_from_spec(kadoka::alpha_beta::kDefaultEvalSpec)};
    std::vector<kadoka::shogi::Position> history{kadoka::shogi::Position::startpos()};
    bool use_m2cts = false;
};

/*
{
  "責務": { "split_tokens": "1 行の USI コマンドを空白で区切った語の列にする" },
  "処理": ["文字列を空白で区切る", "空の語は含めない"],
  "引数": { "line": "標準入力から読んだ 1 行" },
  "戻り値": { "tokens": "区切った語の列。空行なら空の列" }
}
*/
std::vector<std::string> split_tokens(const std::string& line) {
    std::istringstream stream(line);
    return std::vector<std::string>(std::istream_iterator<std::string>(stream), std::istream_iterator<std::string>());
}

/*
{
  "責務": { "parse_positive_integer": "語を 1 以上の 10 進整数として読む" },
  "処理": ["語の全体が 10 進数の並びか確かめる", "int64 の範囲で値を読む", "1 未満の値は読めない扱いにする"],
  "引数": { "text": "読む語" },
  "戻り値": { "value": "読めた 1 以上の整数。読めない場合は nullopt" }
}
*/
std::optional<std::int64_t> parse_positive_integer(const std::string& text) {
    std::int64_t value = 0;
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), last, value);
    if (ec != std::errc{} || ptr != last || value < 1) {
        return std::nullopt;
    }
    return value;
}

/*
{
  "責務": { "apply_position": "position コマンドの局面と指し手列から、新しい局面を作る" },
  "処理": [
    "startpos か sfen の初期局面を作る",
    "moves の各手を move_from_usi で合法手に変換して適用する",
    "途中で不正な手があれば失敗を返し、呼び出し側の局面は変えない"
  ],
  "引数": {
    "state": "局面の作成結果を書き込む対象",
    "tokens": "position コマンドの語の列（先頭は position）"
  },
  "戻り値": { "ok": "局面を作れたら true。失敗時は false" },
  "副作用": { "state": "成功時だけ局面を置き換える" },
  "エラー": {
    "不正な形式": "startpos・sfen の指定が無い、または sfen が読めない",
    "不正な手": "moves の中に合法手でない手がある"
  }
}
*/
bool apply_position(EngineState& state, const std::vector<std::string>& tokens) {
    using kadoka::shogi::Position;

    if (tokens.size() < 2) {
        std::cerr << "position コマンドの形式が不正です\n";
        return false;
    }

    // 初期局面の指定を読み、moves の前までを sfen として集める。
    std::size_t index = 2;
    Position base = Position::startpos();
    if (tokens[1] == "startpos") {
        index = 2;
    } else if (tokens[1] == "sfen") {
        std::string sfen;
        while (index < tokens.size() && tokens[index] != "moves") {
            if (!sfen.empty()) {
                sfen += ' ';
            }
            sfen += tokens[index];
            ++index;
        }
        try {
            base = Position::from_sfen(sfen);
        } catch (const std::exception& error) {
            std::cerr << "sfen が不正です: " << error.what() << '\n';
            return false;
        }
    } else {
        std::cerr << "position は startpos か sfen を指定してください\n";
        return false;
    }

    // moves の列を順に適用する。途中で失敗したら局面は更新しない。
    Position current = base;
    std::vector<Position> history{base};
    if (index < tokens.size()) {
        if (tokens[index] != "moves") {
            std::cerr << "position の形式が不正です\n";
            return false;
        }
        for (std::size_t i = index + 1; i < tokens.size(); ++i) {
            const auto move = kadoka::shogi::move_from_usi(current, tokens[i]);
            if (!move) {
                std::cerr << "合法でない手です: " << tokens[i] << '\n';
                return false;
            }
            current = current.after_move(*move);
            history.push_back(current);
        }
    }

    state.position = current;
    state.history = std::move(history);
    return true;
}

/*
{
  "責務": { "apply_setoption": "setoption のうち Depth・EvalTerms・Search（alphabeta か m2cts）を読み、設定を変える" },
  "処理": [
    "name Depth value N / name EvalTerms value SPEC / name Search value NAME の形以外の setoption は無視する",
    "Search: alphabeta か m2cts なら探索方式を変える。他の値は info string でエラーを返し、直前の方式を保つ",
    "Depth: N が 1 以上の整数で int に収まれば深さを変える。不正なら変えず標準エラーに 1 行出す",
    "EvalTerms: SPEC を解析して評価関数を作る。不正なら変えず info string でエラーを返す"
  ],
  "引数": {
    "state": "設定を書き込む対象",
    "tokens": "setoption コマンドの語の列（先頭は setoption）"
  },
  "副作用": { "state": "成功時だけ max_depth または evaluator を置き換える", "標準出力": "EvalTerms が不正な時だけ info string を出す" },
  "エラー": { "不正な値": "Depth は標準エラー、EvalTerms は info string で報告し、直前の設定を保つ" }
}
*/
void apply_setoption(EngineState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() >= 4 && tokens[1] == "name" && tokens[2] == "EvalTerms" && tokens[3] == "value") {
        // spec は空白を含まない 1 語。語が無い・複数ある場合も不正として扱う。
        try {
            if (tokens.size() != 5) {
                throw std::invalid_argument("EvalTerms の値は空白を含まない 1 語で指定してください");
            }
            state.evaluator = kadoka::alpha_beta::make_evaluator_from_spec(tokens[4]);
        } catch (const std::invalid_argument& error) {
            std::cout << "info string EvalTerms error: " << error.what() << '\n' << std::flush;
        }
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "Search" && tokens[3] == "value") {
        if (tokens[4] == "alphabeta" || tokens[4] == "m2cts") {
            state.use_m2cts = tokens[4] == "m2cts";
        } else {
            std::cout << "info string Search error: unknown value\n" << std::flush;
        }
        return;
    }
    if (tokens.size() < 5 || tokens[1] != "name" || tokens[2] != "Depth" || tokens[3] != "value") {
        return;
    }
    const auto depth = parse_positive_integer(tokens[4]);
    if (!depth || *depth > std::numeric_limits<int>::max()) {
        std::cerr << "Depth の値が不正です: " << tokens[4] << '\n';
        return;
    }
    state.max_depth = static_cast<int>(*depth);
}

/*
{
  "責務": { "read_node_limit": "go の語から nodes の値を読み、無ければ既定のノード数を返す" },
  "処理": [
    "nodes の直後の語を 1 以上の整数として読む",
    "nodes が無い、または値が読めない時は既定のノード数を使う"
  ],
  "引数": { "tokens": "go コマンドの語の列（先頭は go）" },
  "戻り値": { "node_limit": "探索ノード数の上限（1以上）" }
}
*/
std::int64_t read_node_limit(const std::vector<std::string>& tokens) {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "nodes") {
            const auto limit = parse_positive_integer(tokens[i + 1]);
            return limit ? *limit : kDefaultNodeLimit;
        }
    }
    return kDefaultNodeLimit;
}

/*
{
  "責務": { "choose_bestmove": "αβ探索で現在の局面の最善手を求め、USI の文字列にする" },
  "処理": [
    "state の評価関数（既定は駒の価値と玉安全点）で AlphaBetaSearch を作る",
    "設定の深さと与えたノード数・時間の上限で探索する",
    "最善手が無ければ resign を返す",
    "最善手を USI の文字列にする"
  ],
  "引数": {
    "state": "局面と探索の深さ（変更しない）",
    "node_limit": "探索ノード数の上限（1以上）",
    "time_limit_ms": "1 手の思考時間（ミリ秒）。空なら時間制限なし"
  },
  "戻り値": { "text": "bestmove に続ける USI 文字列。手が無ければ resign" },
  "副作用": { "なし": "局面と設定は変えない" },
  "エラー": { "探索の設定が不正": "AlphaBetaSearch::search が invalid_argument を投げる（呼び出し側で報告する）" }
}
*/
std::string choose_bestmove(const EngineState& state, std::int64_t node_limit,
                            std::optional<std::int64_t> time_limit_ms) {
    const kadoka::alpha_beta::AlphaBetaSearch search(*state.evaluator);
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = state.max_depth;
    options.node_limit = node_limit;
    options.time_limit_ms = time_limit_ms;

    const kadoka::alpha_beta::SearchResult result = search.search(state.position, options);
    if (!result.best_move) {
        return "resign";
    }
    return kadoka::shogi::move_to_usi(*result.best_move);
}

/*
{
  "責務": { "choose_m2cts_bestmove": "M2CTS（龍門の三姉妹、固定位相 Router）で現在の局面の手を選び、USI の文字列にする（#435）" },
  "処理": [
    "nodes があればその値、無くて時間指定があれば kM2ctsTimedPlayouts、どちらも無ければ kM2ctsDefaultPlayouts を評価回数にする",
    "履歴つきで探索する",
    "合法手が無ければ resign。根が終端で探索しない場合は最初の合法手を返す"
  ],
  "引数": { "state": "局面と履歴", "nodes": "go nodes の値。無ければ空", "time_limit_ms": "1手の思考時間。無ければ空" },
  "戻り値": { "text": "bestmove に続ける USI 文字列" }
}
*/
std::string choose_m2cts_bestmove(const EngineState& state, std::optional<std::int64_t> nodes,
                                  std::optional<std::int64_t> time_limit_ms) {
    const std::vector<kadoka::shogi::Move> legal = kadoka::shogi::generate_legal_moves(state.position);
    if (legal.empty()) {
        return "resign";
    }
    kadoka::shogi::SearchLimits limits;
    limits.node_limit =
        static_cast<std::uint64_t>(nodes.value_or(time_limit_ms ? kM2ctsTimedPlayouts : kM2ctsDefaultPlayouts));
    if (time_limit_ms) {
        limits.time_limit = std::chrono::milliseconds(*time_limit_ms);
    }
    kadoka::shogi::m2cts::M2ctsEngine engine;
    const auto outcome = engine.search_with_outcome(
        kadoka::shogi::SearchRequest{state.position, limits, kadoka::shogi::SearchHistoryView{state.history}});
    return kadoka::shogi::move_to_usi(outcome.root_moves.empty() ? legal.front() : outcome.result.best_move);
}

/*
{
  "責務": { "read_requested_nodes": "go に読める nodes がある時だけ、その値を返す" },
  "引数": { "tokens": "go コマンドの語の列" },
  "戻り値": { "nodes": "1以上の整数。無ければ空" }
}
*/
std::optional<std::int64_t> read_requested_nodes(const std::vector<std::string>& tokens) {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "nodes") {
            return parse_positive_integer(tokens[i + 1]);
        }
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "main": "標準入力の USI コマンドを 1 行ずつ処理し、応答を標準出力へ返す" },
  "処理": [
    "1 行ずつコマンドを読み、対応する応答を出して flush する",
    "go は既定で αβ探索、Search=m2cts なら M2CTS で手を選ぶ",
    "quit で 0 を返して終了する"
  ],
  "引数": { "なし": "コマンドライン引数は読まず、無視する" },
  "戻り値": { "exit_code": "正常終了は 0" },
  "副作用": { "標準出力": "USI の応答を出す", "標準エラー": "不正な position・setoption を報告する" }
}
*/
int main() {
    EngineState state;

    std::string line;
    while (std::getline(std::cin, line)) {
        // Windows 形式の改行を取り除く。
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }

        const std::string& command = tokens[0];
        if (command == "usi") {
            std::cout << "id name Kadoka\n";
            std::cout << "id author Tomiya\n";
            std::cout << "usiok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "position") {
            // 不正な position は無視し、直前の局面を保つ。
            apply_position(state, tokens);
        } else if (command == "setoption") {
            // 不正な Depth は無視し、直前の設定を保つ。
            apply_setoption(state, tokens);
        } else if (command == "go") {
            // 内部の例外で終了せず、手を返せないときは resign を返す。
            std::string best = "resign";
            try {
                const auto time_limit =
                    kadoka::usi_engine::compute_time_limit_ms(tokens, state.position.side_to_move());
                best = state.use_m2cts ? choose_m2cts_bestmove(state, read_requested_nodes(tokens), time_limit)
                                       : choose_bestmove(state, read_node_limit(tokens), time_limit);
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            std::cout << "bestmove " << best << '\n' << std::flush;
        } else if (command == "quit") {
            return 0;
        }
        // usinewgame・stop と未知のコマンドは無視する。
    }
    return 0;
}
