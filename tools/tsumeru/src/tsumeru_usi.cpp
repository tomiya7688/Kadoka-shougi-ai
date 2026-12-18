#include "kadoka/tsumeru/tsumeru_usi.hpp"

#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstdint>
#include <istream>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace kadoka::tsumeru {

namespace {

/* {
  "責務": { "UsiState": "USI の対局中の局面と探索の設定を保持する" },
  "フィールド": {
    "position": "現在の局面（position コマンドで更新する）",
    "config": "エンジンの設定"
  }
} */
struct UsiState {
    shogi::Position position{};
    TsumeruEngineConfig config{};
};

// 平手の局面（USI の startpos と、position コマンド前の既定の局面）
const char* const kStartposSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/* {
  "責務": { "split_words": "空白で区切った語の列を作る" },
  "引数": { "line": "1行" },
  "戻り値": { "words": "語の列" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<std::string> split_words(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> words;
    std::string word;
    while (stream >> word) {
        words.push_back(word);
    }
    return words;
}

/* {
  "責務": { "apply_position": "position コマンドの局面と指し手の列を状態へ反映する" },
  "処理": [
    "startpos か sfen の局面を作る。moves の後に続く指し手を1つずつ合法手として適用する",
    "途中で不正な指し手や局面があれば、状態を変えずに false を返す"
  ],
  "引数": { "state": "USI の状態", "words": "position コマンドの語" },
  "戻り値": { "applied": "反映できたら true" },
  "副作用": "成功したときだけ state.position を書き換える",
  "エラー": "なし（不正は false）"
} */
bool apply_position(UsiState& state, const std::vector<std::string>& words) {
    if (words.size() < 2) {
        return false;
    }
    std::size_t index = 0;
    shogi::Position position;
    try {
        if (words[1] == "startpos") {
            position = shogi::Position::from_sfen(kStartposSfen);
            index = 2;
        } else if (words[1] == "sfen" && words.size() >= 6) {
            position = shogi::Position::from_sfen(words[2] + " " + words[3] + " " + words[4] + " " + words[5]);
            index = 6;
        } else {
            return false;
        }
    } catch (const std::exception&) {
        return false;
    }
    if (index < words.size()) {
        if (words[index] != "moves") {
            return false;
        }
        for (std::size_t move_index = index + 1; move_index < words.size(); ++move_index) {
            const std::optional<shogi::Move> move = shogi::move_from_usi(position, words[move_index]);
            if (!move.has_value()) {
                return false;
            }
            position = position.after_move(*move);
        }
    }
    state.position = position;
    return true;
}

/* {
  "責務": { "make_limits": "go コマンドの nodes と movetime から探索の制限を作る" },
  "処理": [
    "nodes があれば node_limit にし、無ければ設定の node_limit にする",
    "movetime があれば time_limit にする（ミリ秒）"
  ],
  "引数": { "words": "go コマンドの語", "config": "設定" },
  "戻り値": { "limits": "探索の制限" },
  "副作用": "なし",
  "エラー": "なし（数として読めない値は無視する）"
} */
shogi::SearchLimits make_limits(const std::vector<std::string>& words, const TsumeruEngineConfig& config) {
    shogi::SearchLimits limits;
    limits.node_limit = config.node_limit;
    for (std::size_t index = 1; index + 1 < words.size(); ++index) {
        try {
            if (words[index] == "nodes") {
                limits.node_limit = std::stoull(words[index + 1]);
            } else if (words[index] == "movetime") {
                limits.time_limit = std::chrono::milliseconds(std::stoll(words[index + 1]));
            }
        } catch (const std::exception&) {
            // 数として読めない値は無視し、既定の制限を使う
        }
    }
    return limits;
}

} // namespace

/* {
  "責務": { "run_tsumeru_usi": "USI のコマンドを入力の行ごとに処理し、quit で終わる" },
  "処理": [
    "行を空白で区切り、先頭のコマンドで処理を分ける",
    "go では探索を1回行い、info 行と bestmove 行を出力する",
    "quit が来るか入力が終わったら戻る"
  ],
  "引数": {
    "in": "USI の入力",
    "out": "USI の出力",
    "config": "エンジンの設定（seed・version・ノード上限など）"
  },
  "戻り値": { "exit_code": "正常終了なら 0" },
  "副作用": "in から読み、out へ書く",
  "エラー": "なし（不正なコマンドや局面は無視する）"
} */
int run_tsumeru_usi(std::istream& in, std::ostream& out, const TsumeruEngineConfig& config) {
    UsiState state;
    state.config = config;
    state.position = shogi::Position::from_sfen(kStartposSfen);
    TsumeruEngine engine(config);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::vector<std::string> words = split_words(line);
        if (words.empty()) {
            continue;
        }
        const std::string& command = words[0];
        if (command == "usi") {
            out << "id name Kadoka-tsumeru\n";
            out << "id author Tomiya\n";
            out << "usiok\n" << std::flush;
        } else if (command == "isready") {
            out << "readyok\n" << std::flush;
        } else if (command == "position") {
            apply_position(state, words);
        } else if (command == "go") {
            const shogi::SearchResult result = engine.search(state.position, make_limits(words, config));
            out << "info nodes " << result.nodes << " string " << result.info << "\n";
            if (result.action == shogi::EngineAction::Move) {
                out << "bestmove " << shogi::move_to_usi(result.best_move) << "\n" << std::flush;
            } else {
                out << "bestmove resign\n" << std::flush;
            }
        } else if (command == "quit") {
            break;
        }
        // usinewgame・setoption・stop は同期探索のため何もしない
    }
    return 0;
}

} // namespace kadoka::tsumeru
