/* {
  "責務": {"search_family_baseline": "代表ゲーム（将棋）の固定局面で、4つの探索ファミリを同じノード予算で計測し、表を出力する（#210）"},
  "依存": ["kadoka_shogi_search_family", "kadoka_shogi_strategy_engine（ShogiAdapter・ShogiMoveKey）"],
  "補足": ["引数はノード予算（省略時 20000）。結果は設計書 SEARCH_FAMILY_V1 に記録する"]
}
*/

#include "kadoka/movegen.hpp"
#include "kadoka/search_family/search_algorithms.hpp"
#include "kadoka/strategy_engine/shogi_connection.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace family = kadoka::search_family;
namespace shogi = kadoka::shogi;
using kadoka::strategy_engine::ShogiAdapter;
using kadoka::strategy_engine::ShogiMoveKey;

/* {
  "責務": {"piece_value": "駒得の評価に使う駒の価値（cp 相当）を返す"},
  "処理": ["1: 駒の種類ごとの固定値を返す。玉と空は0"],
  "引数": {"type": "駒の種類"},
  "戻り値": {"value": "駒の価値"},
  "副作用": "なし",
  "エラー": {}
}
*/
double piece_value(const shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 100;
    case shogi::PieceType::Lance:
        return 300;
    case shogi::PieceType::Knight:
        return 350;
    case shogi::PieceType::Silver:
        return 500;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 550;
    case shogi::PieceType::Bishop:
        return 800;
    case shogi::PieceType::Rook:
        return 1000;
    case shogi::PieceType::Horse:
        return 1100;
    case shogi::PieceType::Dragon:
        return 1300;
    default:
        return 0;
    }
}

/* {
  "責務": {"MaterialShogi": "将棋を SearchGame にする。評価は駒得だけ（baseline を比べるための固定の物差し）"},
  "フィールド": {"adapter": "合法手を供給する ShogiAdapter", "alternates": "2人零和のため true"},
  "補足": ["千日手と持将棋は扱わない"]
}
*/
struct MaterialShogi {
    using State = shogi::Position;
    using Move = ShogiMoveKey;
    static constexpr bool alternates = true;
    ShogiAdapter adapter{};

    /* {
      "責務": {"legal_moves": "合法手を返す"},
      "処理": ["1: ShogiAdapter に任せる"],
      "引数": {"state": "局面"},
      "戻り値": {"moves": "合法手"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<ShogiMoveKey> legal_moves(const State& state) const {
        return adapter.legal_moves(state);
    }

    /* {
      "責務": {"apply": "手を指した局面を返す"},
      "処理": ["1: after_move を呼ぶ"],
      "引数": {"state": "局面", "move": "合法手"},
      "戻り値": {"next": "次の局面"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] State apply(const State& state, const Move& move) const {
        return state.after_move(move.move);
    }

    /* {
      "責務": {"evaluate": "手番側から見た駒得を返す"},
      "処理": ["1: 盤上の駒を手番側なら加え、相手側なら引く", "2: 持ち駒も同じように数える"],
      "引数": {"state": "局面"},
      "戻り値": {"value": "駒得（cp 相当）"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] double evaluate(const State& state) const {
        const shogi::Color mover = state.side_to_move();
        double value = 0;
        for (const shogi::Piece& piece : state.board())
            if (!piece.empty())
                value += piece.color == mover ? piece_value(piece.type) : -piece_value(piece.type);
        for (int kind = 1; kind <= 7; ++kind) {
            const auto type = static_cast<shogi::PieceType>(kind);
            value += piece_value(type) * (static_cast<int>(state.hand_count(mover, type)) -
                                          static_cast<int>(state.hand_count(shogi::opposite(mover), type)));
        }
        return value;
    }

    /* {
      "責務": {"terminal_value": "合法手が無い局面（手番側の負け）の評価を返す"},
      "処理": ["1: 固定の負けの値を返す"],
      "引数": {"state": "局面"},
      "戻り値": {"value": "-30000"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] double terminal_value(const State&) const {
        return -30000;
    }
};

/* {
  "責務": {"Case": "baseline の1局面"},
  "フィールド": {"name": "局面の名前", "sfen": "SFEN", "expected": "正解の手（USI）。正解を決めない局面は空"}
}
*/
struct Case {
    const char* name;
    const char* sfen;
    const char* expected;
};

/* {
  "責務": {"run": "全局面を4ファミリで決定し、Markdown の表の行を出力する"},
  "処理": [
    "1: ファミリごとに反復関数と FamilyStrategy を作る（予算は共通、αβ・Expectimax・Beam の深さ上限は8）",
    "2: 局面ごとに decide し、手・正誤・ノード数・深さ・信頼度・時間・停止理由を出力する"
  ],
  "引数": {"budget": "1手のノード予算"},
  "戻り値": {},
  "副作用": "標準出力へ書く",
  "エラー": {"invalid_argument": "予算が0、または局面が不正"}
}
*/
void run(const std::uint64_t budget) {
    const Case cases[] = {
        {"startpos", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1", ""},
        {"mate_in_1", "8k/9/8P/9/9/9/9/9/K8 b G 1", "G*1b"},
        {"free_rook", "4k4/9/9/4r4/4P4/9/9/9/4K4 b - 1", "5e5d"},
    };
    std::cout << "| 局面 | ファミリ | 手 | 正解 | ノード数 | 深さ | 信頼度 | 時間 ms | 停止理由 |\n";
    std::cout << "| --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
    for (const Case& item : cases) {
        const shogi::Position position = shogi::Position::from_sfen(item.sfen);
        const std::vector<ShogiMoveKey> moves = ShogiAdapter{}.legal_moves(position);
        for (const auto kind : {family::SearchFamily::AlphaBeta, family::SearchFamily::Mcts,
                                family::SearchFamily::Expectimax, family::SearchFamily::Beam}) {
            family::FamilyConfig config;
            config.family = kind;
            config.max_nodes = budget;
            family::IterationFunction<shogi::Position, ShogiMoveKey> iterate;
            if (kind == family::SearchFamily::AlphaBeta)
                iterate = family::make_alpha_beta_iteration(MaterialShogi{});
            else if (kind == family::SearchFamily::Mcts)
                iterate = family::make_mcts_iteration(MaterialShogi{});
            else if (kind == family::SearchFamily::Expectimax)
                iterate = family::make_expectimax_iteration(MaterialShogi{});
            else
                iterate = family::make_beam_iteration(MaterialShogi{});
            if (kind != family::SearchFamily::Mcts)
                config.max_depth = 8;
            family::FamilyStrategy<shogi::Position, ShogiMoveKey> strategy(kind, config, "1", iterate);
            const auto started = std::chrono::steady_clock::now();
            const auto decision = strategy.decide({position, moves, {}, 0});
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
            const std::string move = shogi::move_to_usi(decision.move.move);
            const std::string expected = item.expected;
            std::cout << "| " << item.name << " | " << family::family_name(kind) << " | " << move << " | "
                      << (expected.empty() ? "-" : (move == expected ? "o" : "x")) << " | " << decision.nodes << " | "
                      << decision.depth << " | " << decision.confidence.value_or(0.0) << " | " << elapsed.count()
                      << " | " << decision.info.substr(decision.info.find("stop=") + 5) << " |\n";
        }
    }
}

} // namespace

/* {
  "責務": {"main": "ノード予算を読み、baseline を実行する"},
  "処理": ["1: 引数があれば予算にする", "2: run を呼ぶ"],
  "引数": {"argc": "引数の数", "argv": "argv[1] はノード予算"},
  "戻り値": {"code": "成功は0、失敗は1"},
  "副作用": "標準出力へ書く",
  "エラー": {}
}
*/
int main(const int argc, char** argv) {
    try {
        run(argc > 1 ? std::stoull(argv[1]) : 20000);
    } catch (const std::exception& error) {
        std::cerr << "search_family_baseline failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
