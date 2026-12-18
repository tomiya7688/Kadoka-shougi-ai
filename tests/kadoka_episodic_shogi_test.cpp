#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/episodic/episodic_memory.hpp"
#include "kadoka/episodic/shogi_ab.hpp"
#include "kadoka/episodic/shogi_memory.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace ep = kadoka::episodic;
namespace sh = kadoka::episodic::shogi;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   責務: [check: 条件が偽ならテストを失敗させる],
//   処理: [1: 偽なら例外で失敗理由を通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throw: 指定の例外型が投げられることを検証する],
//   処理: [1: 関数を実行する] [2: 指定型の例外なら成功、それ以外は失敗にする],
//   引数: [body: 検証対象] [message: 失敗理由],
//   戻り値: []
// }
template <typename Exception> void expect_throw(const std::function<void()>& body, const char* message) {
    try {
        body();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_encoding_and_action_ids: 埋め込みの次元・局面の区別・着手番号の一意性を検証する],
//   処理: [1: 平手の埋め込みの次元を確認する] [2: 合法手の着手番号が全て異なることを確認する] [3: 局面ハッシュが手の前後で変わることを確認する],
//   引数: []
//   戻り値: []
// }
void test_encoding_and_action_ids() {
    const Position start = Position::startpos();
    const auto embedding = sh::encode_position(start);
    check(embedding.size() == sh::kShogiEmbeddingDim, "埋め込みの次元が違います");

    const auto moves = kadoka::shogi::generate_legal_moves(start);
    std::set<std::uint32_t> ids;
    for (const Move& move : moves) {
        ids.insert(sh::action_id(move));
    }
    check(ids.size() == moves.size(), "合法手の着手番号が重複しています");
    check(sh::legal_action_ids(start).size() == moves.size(), "合法手番号の件数が合いません");

    const Position after = start.after_move(moves.front());
    check(sh::position_key(after) != sh::position_key(start), "手の前後で局面ハッシュが同じです");
    check(sh::encode_position(after)[204] == 0.0f, "後手番の手番ビットは0のはず");
}

// {
//   責務: [test_memory_entry_legality: 合法でない着手の経験は作らないことを検証する],
//   処理: [1: 平手に存在しない着手（歩の二段跳び相当）を渡して拒否を確認する],
//   引数: []
//   戻り値: []
// }
void test_memory_entry_legality() {
    const Position start = Position::startpos();
    Move illegal;
    illegal.from = Square{1, 7};
    illegal.to = Square{1, 5};
    expect_throw<std::invalid_argument>([&] { (void)sh::make_memory_entry(start, illegal, 0.0, 1, 1); },
                                        "合法でない着手の経験は拒否すべき");

    const Move legal = kadoka::shogi::generate_legal_moves(start).front();
    const auto entry = sh::make_memory_entry(start, legal, 1.0, 7, 3);
    check(entry.game == "shogi" && entry.parent_game_id == 7 && entry.model_version == 3,
          "経験の文脈が設定されていません");
}

// {
//   責務: [test_advisor_fallback_and_extension: 記憶なしの基本、記憶ありの延長、隠し情報の除外、索引・予算による縮退を検証する],
//   処理: [
//     1: 空の記憶では使わないと判定する,
//     2: 同じ局面の経験を入れると、その着手に延長を与える,
//     3: 隠し情報の経験しか無い時は使わない,
//     4: 索引を使えない予算では理由つきで省略する
//   ],
//   引数: []
//   戻り値: []
// }
void test_advisor_fallback_and_extension() {
    const Position start = Position::startpos();
    const Move played = kadoka::shogi::generate_legal_moves(start).front();

    ep::EpisodicMemoryStore empty(sh::kShogiEmbeddingDim);
    sh::AdvisorConfig config;
    const sh::MemoryRootAdvisor none(empty, config);
    const auto no_memory = none.advise(start);
    check(!no_memory.used_memory && !no_memory.root_extension, "空の記憶では基本探索へ戻すべき");

    ep::EpisodicMemoryStore store(sh::kShogiEmbeddingDim);
    store.add(sh::make_memory_entry(start, played, 1.0, 1, 1));
    const sh::MemoryRootAdvisor with_memory(store, config);
    const auto advice = with_memory.advise(start);
    check(advice.used_memory && advice.root_extension, "同じ局面の経験があれば使うべき");
    check(advice.root_extension(played) == 1, "経験の着手に根の延長を与えるべき");
    check(advice.accepted == 1, "同一局面の経験は1件採用されるはず");

    ep::EpisodicMemoryStore hidden(sh::kShogiEmbeddingDim);
    ep::MemoryEntry secret = sh::make_memory_entry(start, played, 1.0, 1, 1);
    secret.visibility = ep::Visibility::PrivateOnly;
    hidden.add(secret);
    const sh::MemoryRootAdvisor deploy(hidden, config);
    check(!deploy.advise(start).used_memory, "対局時は隠し情報の経験を使ってはならない");

    sh::AdvisorConfig no_index = config;
    no_index.budget.index_available = false;
    const sh::MemoryRootAdvisor unavailable(store, no_index);
    check(unavailable.advise(start).reason == "no_index", "索引が無い時は省略の理由を返すべき");
}

// {
//   責務: [test_play_and_write: 対局の決定性、手数上限、Memory Writer の保存基準を検証する],
//   処理: [1: 同じ条件の2局が同じ手順になることを確認する] [2: 保存基準 0 では全手を保存し、0.9 では保存しないことを確認する],
//   引数: []
//   戻り値: []
// }
void test_play_and_write() {
    const Position start = Position::startpos();
    const sh::SelfPlayer player{nullptr, 200, 2};
    const auto first = sh::play_game(start, player, player, 10);
    const auto second = sh::play_game(start, player, player, 10);
    check(first.plies.size() == second.plies.size() && first.plies.size() <= 10,
          "同じ条件の対局は同じ手数で、上限以下のはず");
    for (std::size_t i = 0; i < first.plies.size(); ++i) {
        check(sh::action_id(first.plies[i].move) == sh::action_id(second.plies[i].move),
              "同じ条件の対局は同じ手順のはず");
    }

    ep::EpisodicMemoryStore store(sh::kShogiEmbeddingDim);
    const auto saved_all = sh::write_memory(store, first, 1, 1, 0.0);
    check(saved_all == first.plies.size(), "保存基準0では全手を保存するはず");

    ep::EpisodicMemoryStore strict(sh::kShogiEmbeddingDim);
    check(sh::write_memory(strict, first, 1, 1, 0.9) == 0, "保存基準0.9では保存しないはず");
    expect_throw<std::invalid_argument>([&] { (void)sh::write_memory(strict, first, 1, 1, 1.5); },
                                        "保存基準の範囲外は拒否すべき");
}

// {
//   責務: [test_preset_contract: この AI の Preset manifest が #302 の検査規則を満たすことを検証する],
//   処理: [1: manifest を作る] [2: validate_preset_manifest の問題一覧が空であることを確認する],
//   引数: []
//   戻り値: []
// }
void test_preset_contract() {
    const auto manifest = sh::make_shogi_preset_manifest();
    const auto issues = kadoka::shogi::ai_package::validate_preset_manifest(manifest);
    check(issues.empty(), "Preset manifest に検査違反があります");
}

// {
//   責務: [test_ab_invariants: 同一計算量の A/B 検査の集計が矛盾しないことを検証する],
//   処理: [1: 小さい条件で A/B を実行する] [2: 勝敗の合計・得点率・ノード数・記憶の使用の関係を確認する],
//   引数: []
//   戻り値: []
// }
void test_ab_invariants() {
    sh::AbConfig config;
    config.train_games = 2;
    config.test_games = 2;
    config.max_plies = 16;
    config.node_limit = 100;
    config.max_depth = 2;
    config.ann_lists = 4;
    const auto report = sh::run_shogi_ab(config);
    check(report.games == 2, "評価局数が設定と違います");
    check(report.memory_wins + report.base_wins + report.draws == report.games,
          "勝敗と引き分けの合計が局数と合いません");
    check(report.memory_nodes > 0 && report.base_nodes > 0, "両者の探索ノードが記録されるはず");
    check(report.memory_score >= 0.0 && report.memory_score <= 1.0, "得点率は [0, 1]");
    check(report.score_low <= report.memory_score && report.memory_score <= report.score_high,
          "Wilson 区間は得点率を含むはず");
    check(report.games_with_memory >= report.losses_with_memory, "記憶を使った局の負けは局数以下");
    check(report.accepted_decisions <= report.hit_decisions, "採用の手数は候補ありの手数以下");
    check(report.memory_decisions <= report.accepted_decisions, "記憶を使った手は採用の手数以下");
    check(report.harmful_rate >= 0.0 && report.harmful_rate <= 1.0, "有害率は [0, 1]");
    check(report.flagged_entries <= report.memory_entries, "検出数は記憶件数以下");
    expect_throw<std::invalid_argument>(
        [&] {
            sh::AbConfig bad = config;
            bad.node_limit = 0;
            (void)sh::run_shogi_ab(bad);
        },
        "ノード上限0は拒否すべき");
}

// {
//   責務: [main: 局面符号化・助言・対局と書き込み・Preset契約・A/B の不変条件を順に検査する],
//   処理: [1: 各検査を実行する] [2: 失敗があれば終了コード1を返す],
//   引数: []
//   戻り値: [成功なら0、失敗なら1]
// }
int main() {
    try {
        test_encoding_and_action_ids();
        test_memory_entry_legality();
        test_advisor_fallback_and_extension();
        test_play_and_write();
        test_preset_contract();
        test_ab_invariants();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_episodic_shogi_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_episodic_shogi_test passed\n";
    return 0;
}
