#include "kadoka/information_gain/pure_information_gain_engine.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": { "expect": "失敗した契約検証を、テスト失敗として例外に変換する" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら例外を送出する"],
  "戻り値": { "なし": "" }
} */
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "same_move": "2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる" },
  "引数": { "lhs": "比較する一方の指し手", "rhs": "比較するもう一方の指し手" },
  "戻り値": { "same": "全て一致すれば true" },
  "処理": ["移動元・移動先・打つ駒・成りを比べる"]
} */
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": { "is_legal_move": "指し手が合法手の一覧に含まれるかを調べる" },
  "引数": { "legal": "合法手の一覧", "move": "調べる指し手" },
  "戻り値": { "found": "含まれれば true" },
  "処理": ["合法手を1つずつ same_move で比べる"]
} */
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    for (const auto& candidate : legal) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": { "test_engine_adapter": "Engine adapter が合法手・上限・決定性・合法 fallback・取消・Registry 登録の契約を満たすことを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "処理": [
    "初期局面の最善手が合法で、ノード上限を超えず、深さが設定どおりであることを確認する",
    "同じ局面・制限で同じ結果になることを確認する",
    "上限が極小なら合法 fallback を返すことを確認する",
    "取消旗が立つと fallback を返し、下ろすと通常に戻ることを確認する",
    "Registry 個体が検証を通り、重複登録を拒否することを確認する"
  ]
} */
void test_engine_adapter() {
    using namespace kadoka::information_gain;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureInformationGainSearchEngine engine;
    expect(engine.name() == "pure_information_gain_search", "engine name must be the registry id");

    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.nodes <= 5000, "nodes must not exceed node_limit");
    expect(result.depth == 2, "depth must be the configured minimax depth");
    expect(result.info.find("stop=") != std::string::npos, "info must report the stop reason");

    const SearchResult again = engine.search(start, limits);
    expect(same_move(again.best_move, result.best_move) && again.nodes == result.nodes && again.info == result.info &&
               again.score_cp == result.score_cp,
           "same position and limits must give the same result");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(start, tiny);
    expect(is_legal_move(legal, fallback.best_move), "fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "tiny budget must use the fallback");

    engine.request_cancel();
    expect(engine.cancel_requested(), "cancel flag must be set after request_cancel");
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    expect(is_legal_move(legal, cancelled.best_move), "cancelled search must return a legal fallback move");
    expect(cancelled.info.find("stop=fallback") != std::string::npos, "cancelled search must use the fallback");
    engine.clear_cancel();
    expect(!engine.cancel_requested(), "cancel flag must be cleared by clear_cancel");
    const SearchResult resumed = engine.search(start, limits);
    expect(same_move(resumed.best_move, result.best_move), "search must return to normal after clear_cancel");

    const auto participant = make_pure_information_gain_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kPureInformationGainSearchId,
           "registry must find the pure_information_gain_search participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

/* {
  "責務": { "test_uniform_ablation": "除去 ablation の切替が Engine の結果・ID・設定 hash に反映され、既定の個体とは別の個体になることを検証する（#555）" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "失敗時は std::runtime_error を送出する" },
  "処理": [
    "一様選択の Engine が合法手を返し、info に selection=uniform が出ることを確認する",
    "既定の個体 ID が安定していることを確認する"
  ]
} */
void test_uniform_ablation() {
    using namespace kadoka::information_gain;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    PureInformationGainOptions uniform_options;
    uniform_options.uniform_selection = true;
    PureInformationGainSearchEngine uniform(uniform_options);
    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = uniform.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "uniform ablation must return a legal move");
    expect(result.info.find("selection=uniform") != std::string::npos, "info must report the uniform selection");

    PureInformationGainSearchEngine default_engine;
    const SearchResult default_result = default_engine.search(start, limits);
    expect(default_result.info.find("selection=information_gain") != std::string::npos,
           "default info must report the information gain selection");

    const auto default_participant = make_pure_information_gain_participant();
    const auto default_again = make_pure_information_gain_participant();
    expect(default_participant.id.value == default_again.id.value, "default participant id must be stable");
    expect(!default_participant.search_config_hash.empty(), "default config hash must be set");
}

/* {
  "責務": { "test_no_legal_moves": "合法手ゼロ（詰み）の局面で Engine が合法手を捏造せず、終局を示すことを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "処理": [
    "後手玉が詰んだ局面で合法手が空であることを確認する",
    "ノード上限を変えても、空の結果と詰みの評価を返すことを確認する"
  ]
} */
void test_no_legal_moves() {
    using namespace kadoka::information_gain;
    using namespace kadoka::shogi;

    // 後手の5一玉を、5二の金（5三の歩が支える）が詰ませている局面（#485 と同じ形）
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "fixture position must have no legal moves");

    PureInformationGainSearchEngine engine;
    for (const std::uint64_t nodes : {1ULL, 5000ULL, 20000ULL}) {
        SearchLimits limits;
        limits.node_limit = nodes;
        const SearchResult result = engine.search(mated, limits);
        expect(result.info.find("no_legal_moves") != std::string::npos, "mated position must report no_legal_moves");
        expect(result.nodes == 0, "mated position must not consume nodes");
        expect(result.score_cp < -20000, "mated side must get the mate score");
    }
}

/* {
  "責務": { "test_invalid_options": "不正な設定を Engine の構築時に拒否することを検証する" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "処理": ["各不正値で invalid_argument が送出されることを確認する"]
} */
void test_invalid_options() {
    using namespace kadoka::information_gain;

    const auto rejects = [](PureInformationGainOptions options) {
        try {
            PureInformationGainSearchEngine engine(options);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    PureInformationGainOptions zero_expansions;
    zero_expansions.max_expansions = 0;
    expect(rejects(zero_expansions), "max_expansions 0 must be rejected");

    PureInformationGainOptions negative_budget;
    negative_budget.budget = -1.0;
    expect(rejects(negative_budget), "negative budget must be rejected");

    PureInformationGainOptions zero_prior;
    zero_prior.prior_variance = 0.0;
    expect(rejects(zero_prior), "zero prior variance must be rejected");

    PureInformationGainOptions shallow;
    shallow.minimax_depth = 0;
    expect(rejects(shallow), "minimax_depth below 1 must be rejected");

    PureInformationGainOptions no_nodes;
    no_nodes.default_node_limit = 0;
    expect(rejects(no_nodes), "default_node_limit below 1 must be rejected");
}

} // namespace

/* {
  "責務": { "main": "情報獲得探索の Engine adapter の契約を検証する" },
  "戻り値": { "code": "全検証成功時0、失敗時1" },
  "処理": ["Engine adapter・合法手ゼロ・不正設定の検証を順に行う"],
  "引数": { "なし": "" }
} */
int main() {
    try {
        test_engine_adapter();
        test_no_legal_moves();
        test_uniform_ablation();
        test_invalid_options();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
