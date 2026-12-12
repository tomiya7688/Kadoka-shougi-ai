#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace {

// 乱数の既定の seed。コマンドライン引数で変更できる。
constexpr std::uint64_t kDefaultSeed = 1;

/*
{
  "責務": { "EngineState": "対局中の局面と、着手選択に使う乱数の状態を保持する" },
  "フィールド": {
    "position": "現在の局面。既定は平手の開始局面",
    "rng": "合法手の選択に使う乱数生成器。seed は起動時に固定する"
  },
  "副作用": { "rng": "go のたびに状態が進む" }
}
*/
struct EngineState {
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    std::mt19937_64 rng{kDefaultSeed};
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
        }
    }

    state.position = current;
    return true;
}

/*
{
  "責務": { "choose_bestmove": "現在の局面の合法手から乱数で1手選び、USI の文字列にする" },
  "処理": [
    "合法手を生成する",
    "合法手が無ければ resign を返す",
    "rng() を合法手の数で割った余りで手を選ぶ"
  ],
  "引数": { "state": "局面と乱数の状態" },
  "戻り値": { "text": "bestmove に続ける USI 文字列。手が無ければ resign" },
  "副作用": { "state": "乱数の状態が1つ進む（合法手が有る場合のみ）" }
}
*/
std::string choose_bestmove(EngineState& state) {
    const std::vector<kadoka::shogi::Move> legal = kadoka::shogi::generate_legal_moves(state.position);
    if (legal.empty()) {
        return "resign";
    }
    // std::uniform_int_distribution は処理系で結果が変わるため、乱数の剰余で選ぶ。
    const std::size_t index = static_cast<std::size_t>(state.rng() % legal.size());
    return kadoka::shogi::move_to_usi(legal[index]);
}

/*
{
  "責務": { "parse_seed": "コマンドライン引数の seed を読む" },
  "処理": ["引数が無ければ既定の seed を返す", "引数を符号なし整数として読む"],
  "引数": { "argc": "引数の数", "argv": "引数の配列" },
  "戻り値": { "seed": "乱数の seed。読めない場合は nullopt" }
}
*/
std::optional<std::uint64_t> parse_seed(int argc, char** argv) {
    if (argc < 2) {
        return kDefaultSeed;
    }
    try {
        std::size_t used = 0;
        const std::string text = argv[1];
        const auto value = std::stoull(text, &used);
        if (used != text.size()) {
            return std::nullopt;
        }
        return value;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

/*
{
  "責務": { "main": "標準入力の USI コマンドを 1 行ずつ処理し、応答を標準出力へ返す" },
  "処理": [
    "seed 引数を読む",
    "1 行ずつコマンドを読み、対応する応答を出して flush する",
    "quit で 0 を返して終了する"
  ],
  "引数": {
    "argc": "引数の数",
    "argv": "引数。省略可能な 1 つ目は乱数の seed"
  },
  "戻り値": { "exit_code": "正常終了は 0。seed が読めない場合は 2" },
  "副作用": { "標準出力": "USI の応答を出す", "標準エラー": "不正な position を報告する" }
}
*/
int main(int argc, char** argv) {
    const auto seed = parse_seed(argc, argv);
    if (!seed) {
        std::cerr << "seed は符号なし整数で指定してください\n";
        return 2;
    }

    EngineState state;
    state.rng.seed(*seed);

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
        } else if (command == "go") {
            // 内部の例外で終了せず、手を返せないときは resign を返す。
            std::string best = "resign";
            try {
                best = choose_bestmove(state);
            } catch (const std::exception& error) {
                std::cerr << "着手の生成に失敗しました: " << error.what() << '\n';
            }
            std::cout << "bestmove " << best << '\n' << std::flush;
        } else if (command == "quit") {
            return 0;
        }
        // setoption・usinewgame・stop と未知のコマンドは無視する。
    }
    return 0;
}
