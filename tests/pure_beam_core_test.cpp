#include "kadoka/beam/pure_beam_engine.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 比較する一方の指し手] [rhs: 比較するもう一方の指し手],
//   戻り値: [全て一致すればtrue],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる]
// }
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal_move: 指し手が合法手の一覧に含まれるかを調べる],
//   引数: [legal: 合法手の一覧] [move: 調べる指し手],
//   戻り値: [含まれればtrue],
//   処理: [1: 一覧を先頭から same_move で比べる]
// }
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    return std::any_of(legal.begin(), legal.end(),
                       [&move](const kadoka::shogi::Move& candidate) { return same_move(candidate, move); });
}

// {
//   責務: [test_engine_adapter: CoreのEngineとしての合法性・上限・決定性・fallback・中断・履歴の検査・登録を検証する],
//   処理: [1: 初期局面の最善手が合法で、上限を超えないことを確かめる] [2: 同じ入力は同じ結果になることを確かめる]
//   [3: 上限が極小でも合法fallbackを返すことを確かめる] [4: 中断要求で fallback になることを確かめる]
//   [5: 履歴の末尾が局面と違う時は例外になることを確かめる] [6: Registry個体が検証を通り、重複を拒否することを確かめる]
// }
void test_engine_adapter() {
    using namespace kadoka::beam;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureBeamSearchEngine engine;
    expect(engine.name() == "pure_beam_search", "engine name must be the registry id");
    expect(engine.history_aware(), "engine must be history aware");

    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.nodes <= 5000, "nodes must not exceed node_limit");
    expect(result.depth == 4, "depth must be the configured max depth");
    expect(result.info.find("stop=node_limit") != std::string::npos, "the node limit must stop the search");

    const SearchResult again = engine.search(start, limits);
    expect(same_move(again.best_move, result.best_move) && again.nodes == result.nodes && again.info == result.info &&
               again.score_cp == result.score_cp,
           "same position and limits must give the same result");

    SearchLimits shallow = limits;
    shallow.depth_limit = 2;
    expect(engine.search(start, shallow).depth == 2, "depth_limit must replace the configured depth");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(start, tiny);
    expect(is_legal_move(legal, fallback.best_move), "fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "tiny budget must use the fallback");

    engine.request_cancel();
    const SearchResult cancelled = engine.search(start, limits);
    expect(is_legal_move(legal, cancelled.best_move), "cancelled move must be legal");
    expect(cancelled.info.find("stop=fallback") != std::string::npos, "cancel must use the fallback");
    expect(engine.cancel_requested(), "cancel flag must stay set until cleared");
    engine.clear_cancel();
    expect(!engine.cancel_requested(), "clear_cancel must lower the flag");

    const std::vector<Position> history{start};
    const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult via_request = engine.search(request);
    expect(same_move(via_request.best_move, result.best_move), "history of one position must match the plain search");

    const std::vector<Position> wrong{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
    bool rejected = false;
    try {
        const SearchRequest bad{start, limits, SearchHistoryView{std::span<const Position>(wrong)}};
        (void)engine.search(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "history not ending at the position must be rejected");

    const auto participant = make_pure_beam_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kPureBeamSearchId,
           "registry must find the pure_beam_search participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

// {
//   責務: [test_no_legal_moves: 合法手ゼロ（詰み）の局面でEngineが合法手を捏造せず、終局を示すことを検証する],
//   処理: [1: 後手玉が詰んだ局面で合法手が空なのを確かめる] [2: ノード上限を変えても空の結果と詰みの負値を返すのを確かめる]
// }
void test_no_legal_moves() {
    using namespace kadoka::beam;
    using namespace kadoka::shogi;

    // 後手の5一玉を、5二の金（5三の歩が支える）が詰ませている局面
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "fixture position must have no legal moves");

    PureBeamSearchEngine engine;
    for (const std::uint64_t nodes : {1ULL, 5000ULL, 20000ULL}) {
        SearchLimits limits;
        limits.node_limit = nodes;
        const SearchResult result = engine.search(mated, limits);
        expect(result.info.find("no_legal_moves") != std::string::npos, "mated position must report no_legal_moves");
        expect(result.nodes == 0, "mated position must not consume nodes");
        expect(result.score_cp < -20000, "mated side must get the mate score");
    }
}

} // namespace

// {
//   責務: [main: Beam Search の Core adapter と Registry の契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: Engine adapter を検証する] [2: 合法手ゼロの局面を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_engine_adapter();
        test_no_legal_moves();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    std::cout << "pure_beam_core_test: 2 passed\n";
    return 0;
}
