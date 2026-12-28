#include "kadoka/attack_metrics/attack_runner.hpp"

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

namespace attack = kadoka::attack_metrics;
namespace ab = kadoka::alpha_beta;

/* {
  "責務": "条件が偽なら失敗理由つきの例外を送出する",
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "呼び出しが invalid_argument を送出するかを調べる",
  "引数": {"call": "調べる呼び出し"},
  "戻り値": "送出されたら true"
} */
template <typename Call> bool rejects(const Call& call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "固定集合の構成、先後反転、基準探索の記録、不正入力の拒否を確かめる",
  "引数": {"path": "固定集合のファイル"},
  "戻り値": "なし",
  "エラー": "不一致なら例外"
} */
void run(const std::string& path) {
    std::ifstream file(path);
    require(static_cast<bool>(file), "固定集合を開けません");
    const auto positions = attack::load_positions(file);
    int mate1 = 0, mate3 = 0, none = 0;
    for (const auto& position : positions) {
        (position.mate_plies == 1 ? mate1 : position.mate_plies == 3 ? mate3 : none) += 1;
        const std::string normal = kadoka::shogi::Position::from_sfen(position.sfen).to_sfen();
        require(attack::mirror_sfen(attack::mirror_sfen(position.sfen)) == normal, "2回の反転で元に戻る");
    }
    require(mate1 == 6 && mate3 == 6 && none == 6, "固定集合は1手詰・3手詰・詰みなしが各6局面");
    require(attack::mirror_sfen("4k4/9/4+P4/9/9/9/9/9/4K4 b G2p 1") == "4k4/9/9/9/9/9/4+p4/9/4K4 w g2P 1",
            "反転は成り駒と持ち駒の先後も入れ替える");

    // 詰み手数の宣言は play_position が独立検査と照合するので、全件の実行が検査を兼ねる
    const ab::MaterialEvaluator material;
    ab::SearchOptions attacker_options;
    ab::SearchOptions defender_options;
    defender_options.max_depth = 2;
    const auto attacker = attack::make_search_policy(material, attacker_options);
    const auto defender = attack::make_search_policy(material, defender_options);
    const auto records = attack::run_positions(positions, attacker, defender, 32);
    const auto metrics = attack::compute_attack_metrics(records);
    require(metrics.n_records == 36 && metrics.known_win_count == 24, "記録36件、勝ち確認24件");
    require(metrics.mate_detection_rate == 1.0, "深さ3の基準探索は3手以内の詰みをすべて見つける");
    require(metrics.false_proof_rate == 0.0 && metrics.mate_accuracy == 1.0, "誤証明は無い");
    // 基準値の回帰検査。残る5件は王手でない手詰まり（未解決、#195 の仕様書を参照）で unknown になる
    require(metrics.known_win_win_count == 19 && metrics.known_win_unknown_count == 5,
            "基準探索の勝ち切りは19件、unknown は5件");
    const auto again = attack::run_positions(positions, attacker, defender, 32);
    for (std::size_t i = 0; i < records.size(); ++i)
        require(records[i].outcome == again[i].outcome && records[i].plies == again[i].plies &&
                    records[i].nodes == again[i].nodes,
                "同じ条件なら時間以外は同じ記録になる");

    const attack::Policy resign = [](const kadoka::shogi::Position&) { return attack::Decision{}; };
    const auto stopped = attack::play_position(positions.front(), resign, resign, 32);
    require(stopped.outcome == attack::Outcome::Unknown && !stopped.mate_claimed, "着手なしは unknown");

    const attack::Policy boast = [](const kadoka::shogi::Position&) { return attack::Decision{std::nullopt, 5, 0}; };
    for (const auto& position : positions) {
        if (position.mate_plies == 0) {
            require(!attack::play_position(position, boast, resign, 32).mate_truth.has_value(),
                    "検査上限より長い詰みの主張は真偽不明");
            break;
        }
    }

    const attack::Policy illegal = [](const kadoka::shogi::Position&) {
        return attack::Decision{kadoka::shogi::Move{kadoka::shogi::Square{5, 5}, kadoka::shogi::Square{5, 4}},
                                std::nullopt, 0};
    };
    require(rejects([&] { (void)attack::play_position(positions.front(), illegal, resign, 32); }), "合法でない手");
    require(rejects([&] { (void)attack::play_position(positions.front(), resign, resign, 0); }), "max_plies 0");
    auto wrong = positions.front();
    wrong.mate_plies = wrong.mate_plies == 0 ? 1 : 0;
    require(rejects([&] { (void)attack::play_position(wrong, resign, resign, 32); }), "詰み手数の宣言違い");
    for (const char* text : {"a\t2\t4k4/9/9/9/9/9/9/9/4K4 b - 1", "a\t0", "a\t0\tbad",
                             "a\t0\t4k4/9/9/9/9/9/9/9/4K4 b - 1\na\t0\t4k4/9/9/9/9/9/9/9/4K4 b - 1"}) {
        require(rejects([&] {
                    std::istringstream input(text);
                    (void)attack::load_positions(input);
                }),
                "不正な固定集合の行");
    }
}

} // namespace

/* {
  "責務": "試験を実行し、失敗を終了コードで返す",
  "引数": {"argv": "固定集合のファイル"},
  "戻り値": "成功は 0、失敗は 1"
} */
int main(const int argc, char** argv) {
    try {
        require(argc == 2, "固定集合のファイルを指定してください");
        run(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << "attack_runner_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "attack_runner_test passed\n";
    return 0;
}
