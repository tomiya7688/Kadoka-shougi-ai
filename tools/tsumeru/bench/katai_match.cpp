/* {
  "責務": { "kadoka_tsumeru_katai_match（#195・#196）": "つめるやつとかたいやつを headless の通常対局で戦わせ、勝ち切り率と対局成績を Wilson 95% 区間つきで出す" },
  "依存": ["kadoka/katai/katai_engine.hpp（かたいやつ）", "kadoka/runtime/headless_match.hpp（対局）", "kadoka/tsumeru/tsumeru_engine.hpp（つめるやつ）", "kadoka/tsumeru/mate_proof.hpp（独立の詰み確認）", "kadoka/tsumeru/attack_metrics.hpp（集計）"],
  "使い方": [
    "katai_match finish <固定SFEN集合> <確認手数N> <最大手数> <ノード上限>: 独立に N 手詰みが証明できた局面から、つめるやつを先手に、かたいやつを後手にして対局する。勝ち切り率の分母は証明済みの局面だけ",
    "katai_match match <対局数> <最大手数> <ノード上限>: 平手から、つめるやつとかたいやつを先後交換して対局する"
  ],
  "出力": "対局ごとの行（局面名・結果・終局理由・手数・証明の状態）と、集計（勝ち・負け・引き分け・未確定、勝率と Wilson 95% 区間）",
  "補足": [
    "時間は環境に依存するため、ノード上限と最大手数で量を決める（1スレッド実行）",
    "未確定（最大手数到達・投了以外の終局を含む）は分母から除き、件数だけ別に出す"
  ]
} */

#include "kadoka/katai/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tsumeru/attack_metrics.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Position;
using AttackResult = kadoka::tsumeru::GameResult;
using GameResult = kadoka::shogi::runtime::GameResult;
using kadoka::shogi::runtime::MatchLimits;
using kadoka::shogi::runtime::MatchResult;
using kadoka::tsumeru::compute_attack_metrics;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

/* {
  "責務": { "make_katai": "既定の設定のかたいやつを作る" },
  "戻り値": { "engine": "かたいやつの Engine" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::unique_ptr<kadoka::shogi::Engine> make_katai() {
    return std::make_unique<kadoka::katai::KataiEngine>(
        kadoka::katai::KataiConfig{}, std::make_unique<kadoka::katai::ShallowBadMoveEvaluator>());
}

/* {
  "責務": { "make_tsumeru": "指定のノード上限のつめるやつを作る" },
  "引数": { "node_limit": "1手の根の候補数の上限" },
  "戻り値": { "engine": "つめるやつの Engine" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::unique_ptr<kadoka::shogi::Engine> make_tsumeru(const std::uint64_t node_limit) {
    kadoka::tsumeru::TsumeruEngineConfig config;
    config.node_limit = node_limit;
    return std::make_unique<kadoka::tsumeru::TsumeruEngine>(config);
}

/* {
  "責務": { "to_attacker_result": "対局結果を、つめるやつ（攻め側）の視点の結果に直す" },
  "引数": { "result": "対局の結果", "attacker": "攻め側の色" },
  "戻り値": { "result": "攻め側が勝てば AttackWin、負ければ AttackLoss、引き分けは Draw、それ以外は Unknown" },
  "副作用": "なし",
  "エラー": "なし"
} */
AttackResult to_attacker_result(const GameResult result, const Color attacker) {
    if (result == GameResult::Draw) {
        return AttackResult::Draw;
    }
    if (result == GameResult::BlackWin) {
        return attacker == Color::Black ? AttackResult::AttackWin : AttackResult::AttackLoss;
    }
    if (result == GameResult::WhiteWin) {
        return attacker == Color::White ? AttackResult::AttackWin : AttackResult::AttackLoss;
    }
    return AttackResult::Unknown;
}

/* {
  "責務": { "print_metrics": "集計結果を標準出力に書く" },
  "引数": { "label": "集計の名前", "results": "攻め側の視点の結果の列" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に書く",
  "エラー": "なし"
} */
int print_metrics(const std::string& label, const std::vector<AttackResult>& results) {
    const auto metrics = compute_attack_metrics(results);
    std::cout << "summary\t" << label << "\twins=" << metrics.wins << "\tlosses=" << metrics.losses
              << "\tdraws=" << metrics.draws << "\tunknowns=" << metrics.unknowns << "\twin_rate=" << metrics.win_rate
              << "\tci95=[" << metrics.ci_low << ", " << metrics.ci_high << "]\n";
    return 0;
}

/* {
  "責務": { "run_finish": "固定 SFEN 集合の局面のうち独立に詰みが証明できたものから、つめるやつ先手で対局し、勝ち切り率を出す（#195）" },
  "処理": [
    "各局面を prove_mate_in（N 手、予算）で調べ、証明済みなら対局する。それ以外は未確定として件数だけ数える",
    "対局は headless の run_headless_match で、つめるやつ（先手）とかたいやつ（後手）を戦わせる",
    "勝ち（先手の勝ち）を数え、証明済みの局面を分母にして集計する"
  ],
  "引数": { "path": "固定 SFEN 集合", "confirm_moves": "独立の確認に使う手数 N", "max_plies": "最大手数", "node_limit": "つめるやつのノード上限" },
  "戻り値": { "exit_code": "成功なら 0、入力が読めなければ 1" },
  "副作用": "ファイルを読み、標準出力に書く",
  "エラー": "ファイルが開けない場合は標準エラーに書いて 1 を返す"
} */
int run_finish(const std::string& path, const unsigned confirm_moves, const unsigned max_plies,
               const std::uint64_t node_limit) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "cannot open " << path << "\n";
        return 1;
    }
    std::vector<AttackResult> results;
    std::size_t confirmed_count = 0;
    std::size_t unknown_count = 0;
    std::size_t unresolved_count = 0;
    const ProofBudget budget{200000};
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string name;
        std::string board;
        std::string side;
        std::string hands;
        std::string ply;
        fields >> name >> board >> side >> hands >> ply;
        if (side != "b") {
            continue;
        }
        const Position root = Position::from_sfen(board + " " + side + " " + hands + " " + ply);
        const auto proof = kadoka::tsumeru::prove_mate_in(root, confirm_moves, budget);
        if (proof.status != ProofStatus::Proved) {
            ++unknown_count;
            std::cout << "skip\t" << name << "\tstatus=" << static_cast<int>(proof.status) << "\n";
            continue;
        }
        ++confirmed_count;
        auto black = make_tsumeru(node_limit);
        auto white = make_katai();
        MatchLimits limits;
        limits.max_plies = max_plies;
        const MatchResult match = kadoka::shogi::runtime::run_headless_match(*black, *white, root, limits);
        const AttackResult attacker_result = to_attacker_result(match.outcome.result, Color::Black);
        // 勝ち切り率の分母は独立に勝ちが確認された局面。確認された局面で勝ちにならなかった対局は負け側に数え、未確定は別に数える
        if (attacker_result == AttackResult::Unknown) {
            ++unresolved_count;
        }
        results.push_back(attacker_result == AttackResult::Unknown ? AttackResult::AttackLoss : attacker_result);
        std::cout << "game\t" << name << "\tresult=" << static_cast<int>(attacker_result) << "\treason="
                  << static_cast<int>(match.outcome.reason) << "\tplies=" << match.accepted_moves.size()
                  << "\tblack_illegal=" << match.black_illegal_outputs << "\twhite_illegal=" << match.white_illegal_outputs
                  << "\n";
    }
    std::cout << "confirmed=" << confirmed_count << "\tunconfirmed=" << unknown_count << "\tunresolved_games=" << unresolved_count
              << "\n";
    return print_metrics("finish_n" + std::to_string(confirm_moves), results);
}

/* {
  "責務": { "run_match": "平手から、つめるやつとかたいやつを先後交換して対局し、つめるやつの成績を出す（#196）" },
  "処理": [
    "対局ごとに、つめるやつを先手（偶数番）か後手（奇数番）にする",
    "run_headless_match で対局し、つめるやつの視点の結果を集める",
    "最後に先後の別の成績も含めて集計する"
  ],
  "引数": { "games": "対局数", "max_plies": "最大手数", "node_limit": "つめるやつのノード上限" },
  "戻り値": { "exit_code": "0" },
  "副作用": "標準出力に書く",
  "エラー": "なし"
} */
int run_match(const unsigned games, const unsigned max_plies, const std::uint64_t node_limit) {
    std::vector<AttackResult> results;
    const Position start = Position::startpos();
    for (unsigned index = 0; index < games; ++index) {
        const Color tsumeru_color = index % 2 == 0 ? Color::Black : Color::White;
        auto tsumeru = make_tsumeru(node_limit);
        auto katai = make_katai();
        MatchLimits limits;
        limits.max_plies = max_plies;
        const MatchResult match = tsumeru_color == Color::Black
                                      ? kadoka::shogi::runtime::run_headless_match(*tsumeru, *katai, start, limits)
                                      : kadoka::shogi::runtime::run_headless_match(*katai, *tsumeru, start, limits);
        const AttackResult result = to_attacker_result(match.outcome.result, tsumeru_color);
        results.push_back(result);
        std::cout << "game\t" << index << "\ttsumeru=" << (tsumeru_color == Color::Black ? "black" : "white")
                  << "\tresult=" << static_cast<int>(result) << "\treason=" << static_cast<int>(match.outcome.reason)
                  << "\tstopped=" << (match.stopped_side.has_value() ? (*match.stopped_side == Color::Black ? "black" : "white") : "none")
                  << "\tplies=" << match.accepted_moves.size() << "\n";
    }
    return print_metrics("match", results);
}

} // namespace

/* {
  "責務": { "main": "モード名と引数から、finish または match の対局を実行する" },
  "引数": { "argv": "モードと引数（使い方を参照）" },
  "戻り値": { "exit_code": "成功なら 0、引数が不正なら 2、入力が読めなければ 1" },
  "副作用": "標準出力に結果を書く",
  "エラー": "引数が不正なら標準エラーに使い方を書く"
} */
int main(int argc, char** argv) {
    const std::string usage =
        "usage: kadoka_tsumeru_katai_match finish <sfen_file> <confirm_moves> <max_plies> <node_limit> | "
        "match <games> <max_plies> <node_limit>\n";
    if (argc < 2) {
        std::cerr << usage;
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "finish" && argc == 6) {
        return run_finish(argv[2], static_cast<unsigned>(std::atoi(argv[3])), static_cast<unsigned>(std::atoi(argv[4])),
                          static_cast<std::uint64_t>(std::atoll(argv[5])));
    }
    if (mode == "match" && argc == 5) {
        return run_match(static_cast<unsigned>(std::atoi(argv[2])), static_cast<unsigned>(std::atoi(argv[3])),
                         static_cast<std::uint64_t>(std::atoll(argv[4])));
    }
    std::cerr << usage;
    return 2;
}
