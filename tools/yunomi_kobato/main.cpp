/*
{
  "責務": { "kadoka_yunomi_kobato": "湯のみコウモリの USI エンジン。経路つき学習モデル（SampleFile）があれば使い、無ければ αβ 探索で指す（#57）" },
  "依存": ["kadoka_shogi_yunomi_kobato", "../usi_engine/go_time.hpp（思考時間の計算）"]
}
*/

#include "../usi_engine/go_time.hpp"
#include "kadoka/yunomi_kobato/yunomi_kobato.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

// go nodes の指定が無い時の探索ノード数の上限
constexpr std::int64_t kDefaultNodeLimit = 1000000;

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
  "責務": { "apply_setoption": "setoption の SampleFile（経路つき sample のファイル）と Depth を読み、設定を変える" },
  "処理": [
    "name SampleFile value PATH: モデルを読み込む。失敗時は前のモデルを保ち info string でエラーを返す",
    "name Depth value N: N が 1 以上の整数なら深さを変える。不正なら変えず標準エラーに 1 行出す",
    "それ以外は無視する"
  ],
  "引数": {
    "state": "設定を書き込む対象",
    "tokens": "setoption コマンドの語の列（先頭は setoption）"
  },
  "副作用": { "state": "成功時だけモデルまたは深さを置き換える", "標準出力": "SampleFile の失敗を info string で出す" },
  "エラー": { "不正な値": "報告して直前の設定を保つ（例外は投げない）" }
}
*/
void apply_setoption(kadoka::yunomi_kobato::YunomiState& state, const std::vector<std::string>& tokens) {
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "SampleFile" && tokens[3] == "value") {
        try {
            kadoka::yunomi_kobato::load_model(state, tokens[4]);
        } catch (const std::exception& error) {
            std::cout << "info string SampleFile error: " << error.what() << '\n' << std::flush;
        }
        return;
    }
    if (tokens.size() == 5 && tokens[1] == "name" && tokens[2] == "MultiPV" && tokens[3] == "value") {
        const auto count = parse_positive_integer(tokens[4]);
        if (count && *count <= std::numeric_limits<int>::max()) {
            state.multipv = static_cast<int>(*count);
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
  "処理": ["nodes の直後の語を 1 以上の整数として読む", "無い・読めない時は既定のノード数を使う"],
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

} // namespace

/*
{
  "責務": { "main": "標準入力の USI コマンドを 1 行ずつ処理し、応答を標準出力へ返す" },
  "処理": [
    "1 行ずつコマンドを読み、対応する応答を出して flush する",
    "go は学習済みモデルか αβ 探索で手を選び、使った情報源を info string で出す",
    "quit で 0 を返して終了する"
  ],
  "引数": { "なし": "コマンドライン引数は読まず、無視する" },
  "戻り値": { "exit_code": "正常終了は 0" },
  "副作用": { "標準出力": "USI の応答を出す", "標準エラー": "不正な指定を報告する" }
}
*/
int main() {
    kadoka::yunomi_kobato::YunomiState state = kadoka::yunomi_kobato::make_initial_state();

    std::string line;
    while (std::getline(std::cin, line)) {
        // Windows 形式の改行を取り除く
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }

        const std::string& command = tokens[0];
        if (command == "usi") {
            std::cout << "id name Kadoka Yunomi Kobato\n";
            std::cout << "id author Tomiya\n";
            std::cout << "option name SampleFile type string default\n";
            std::cout << "usiok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "position") {
            // 不正な position は無視し、直前の局面と経路を保つ
            kadoka::yunomi_kobato::apply_position(state, tokens);
        } else if (command == "setoption") {
            apply_setoption(state, tokens);
        } else if (command == "go") {
            // 内部の例外で終了せず、手を返せないときは resign を返す
            kadoka::yunomi_kobato::BestMove best{"resign", "none"};
            try {
                best = kadoka::yunomi_kobato::choose_bestmove(
                    state, read_node_limit(tokens),
                    kadoka::usi_engine::compute_time_limit_ms(tokens, state.position.side_to_move()));
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            // MultiPV が 2 以上なら、合法手を info multipv で列挙する（開始局面の多様化用。手の良し悪しは見ない）
            if (state.multipv > 1) {
                const std::vector<std::string> legal = kadoka::yunomi_kobato::legal_usi_moves(state);
                const std::size_t count = std::min(legal.size(), static_cast<std::size_t>(state.multipv));
                for (std::size_t i = 0; i < count; ++i) {
                    std::cout << "info depth 1 multipv " << (i + 1) << " pv " << legal[i] << '\n';
                }
            }
            std::cout << "info string source " << best.source << '\n';
            std::cout << "bestmove " << best.usi << '\n' << std::flush;
        } else if (command == "quit") {
            return 0;
        }
        // usinewgame・stop と未知のコマンドは無視する
    }
    return 0;
}
