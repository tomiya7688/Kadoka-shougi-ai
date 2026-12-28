#include "kadoka/yukina_fusion/report.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::yukina_fusion;
using kadoka::shogi::Position;

/*
{
  "責務": "条件が偽なら失敗理由を例外で報告する",
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "試験用の小さいネットワーク設定を返す",
  "戻り値": { "config": "小さい次元の設定" }
}
*/
NetworkConfig small() {
    return NetworkConfig{.cnn_channels = 4, .cnn_blocks = 1, .gnn_dim = 4, .gnn_layers = 2, .fused_dim = 6};
}

/*
{
  "責務": "Policyの手の集合・確率の和とWDLの和を確かめる",
  "引数": { "e": "推論結果", "moves": "期待する合法手の数" }
}
*/
void check_output(const Evaluation& e, const std::size_t moves) {
    double sum = 0.0;
    for (const auto& m : e.policy)
        sum += m.probability;
    require(e.policy.size() == moves && std::abs(sum - 1.0) < 1e-9, "policy distribution");
    require(std::abs(e.wdl[0] + e.wdl[1] + e.wdl[2] - 1.0) < 1e-9, "wdl distribution");
}

/*
{
  "責務": "方式ごとの出力・fallback・決定性・relation ablationを検証する"
}
*/
void test_modes() {
    const YukinaNetwork network(small());
    const Position start = Position::startpos();
    for (const FusionMode mode : {FusionMode::Fusion, FusionMode::Late, FusionMode::CnnOnly, FusionMode::GnnOnly}) {
        EvaluationOptions options;
        options.mode = mode;
        const Evaluation e = network.evaluate(start, options);
        check_output(e, 30);
        require(e.mode_used == mode && !e.fallback, "mode");
        require(e.gate_mean.size() == (mode == FusionMode::Fusion ? 81U : 0U), "gate size");
        const Evaluation again = YukinaNetwork(small()).evaluate(start, options);
        require(again.wdl == e.wdl, "deterministic");
    }
    EvaluationOptions lost;
    lost.cnn_available = false;
    const Evaluation fallback = network.evaluate(start, lost);
    require(fallback.fallback && fallback.mode_used == FusionMode::GnnOnly, "fallback");
    lost.gnn_available = false;
    bool thrown = false;
    try {
        static_cast<void>(network.evaluate(start, lost));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "both branches lost");

    EvaluationOptions options;
    options.mode = FusionMode::GnnOnly;
    const auto full = network.evaluate(start, options).wdl;
    options.relation_mask = 0;
    require(network.evaluate(start, options).wdl != full, "relation ablation changes output");
    options = {};
    const auto base = network.evaluate(start, options).wdl;
    options.pooling = NonSquarePooling::AttentionGlobal;
    require(network.evaluate(start, options).wdl != base, "attention pooling changes output");
}

/*
{
  "責務": "盤を180度回して手番を入れ替えた局面で、確率とWDLが一致することを検証する（先後反転）"
}
*/
void test_color_flip() {
    const YukinaNetwork network(small());
    const Position black = Position::from_sfen("4k4/9/9/9/9/9/2P6/9/4K4 b G 1");
    const Position white = Position::from_sfen("4k4/9/6p2/9/9/9/9/9/4K4 w g 1");
    for (const FusionMode mode : {FusionMode::Fusion, FusionMode::Late}) {
        EvaluationOptions options;
        options.mode = mode;
        const Evaluation a = network.evaluate(black, options);
        const Evaluation b = network.evaluate(white, options);
        require(a.policy.size() == b.policy.size(), "flip move count");
        for (std::size_t i = 0; i < 3; ++i)
            require(std::abs(a.wdl[i] - b.wdl[i]) < 1e-9, "flip wdl");
        for (const auto& move : a.policy) {
            std::string mirrored = move.usi;
            for (std::size_t i = 0; i + 1 < mirrored.size(); ++i) {
                if (mirrored[i] >= '1' && mirrored[i] <= '9' && mirrored[i + 1] >= 'a' && mirrored[i + 1] <= 'i') {
                    mirrored[i] = static_cast<char>('1' + '9' - mirrored[i]);
                    mirrored[i + 1] = static_cast<char>('a' + 'i' - mirrored[i + 1]);
                }
            }
            bool found = false;
            for (const auto& other : b.policy)
                found = found || (other.usi == mirrored && std::abs(other.probability - move.probability) < 1e-9);
            require(found, "flip policy " + move.usi);
        }
    }
}

/*
{
  "責務": "着手決定の停止理由（終局・取消・上限・完了）と詰みの選択を検証する"
}
*/
void test_decide() {
    const YukinaNetwork network(small());
    const Position start = Position::startpos();
    DecisionRequest request;
    const Decision raw = network.decide(start, request);
    require(raw.move && raw.evaluations == 1 && raw.stop_reason == StopReason::Completed, "raw decision");

    request.search_width = 5;
    request.max_evaluations = 3;
    const Decision budget = network.decide(start, request);
    require(budget.move && budget.evaluations == 3 && budget.stop_reason == StopReason::BudgetExhausted, "budget");

    std::stop_source source;
    source.request_stop();
    request.stop = source.get_token();
    const Decision cancelled = network.decide(start, request);
    require(!cancelled.move && cancelled.stop_reason == StopReason::Cancelled, "cancel");

    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const Decision none = network.decide(mated);
    require(!none.move && none.stop_reason == StopReason::NoLegalMoves, "no legal moves");

    DecisionRequest search;
    search.search_width = 1000;
    search.max_evaluations = 1000;
    const Position mate_in_one = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    const Decision mate = network.decide(mate_in_one, search);
    require(mate.move == "G*5b", "mate in one");
}

/*
{
  "責務": "参加者登録・不一致データの保存復元・Dashboard JSONを検証する"
}
*/
void test_report() {
    const YukinaNetwork network(small());
    require(participant_request(kYukinaCnnOnlyV1)->options.mode == FusionMode::CnnOnly, "cnn participant");
    require(participant_request(kPureCnnGnnGuidedSearchV1)->search_width > 0, "guided participant");
    require(!participant_request("unknown"), "unknown participant");

    kadoka::best::ParticipantRegistry registry;
    const std::string hash = "sha256:" + std::string(64, '0');
    register_yukina_participants(registry, {"v1", hash, hash, hash});
    require(registry.participants().size() == 21, "participants");

    DisagreementDataset dataset;
    const Position start = Position::startpos();
    const bool added = collect_disagreement(network, start, dataset);
    require(dataset.size() == (added ? 1U : 0U), "collect");
    static_cast<void>(dataset.add({"key", "7g7f", "2g2f"}));
    const std::string text = serialize_disagreements(dataset);
    require(serialize_disagreements(parse_disagreements(text)) == text, "round trip");
    bool thrown = false;
    try {
        static_cast<void>(parse_disagreements("bad\n"));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "bad header");

    const std::string json =
        yukina_dashboard_json(network, start, kadoka::best::LayerType::raw, RatingSet{1600.0, 1500.0, 1550.0});
    for (const char* key : {"\"gate_heatmap\":[", "\"disagreement_map\":[", "\"relation_contribution\":{",
                            "\"latency_ms\":{", "\"fusion_gain\":50", "\"layer\":\"raw\""})
        require(json.find(key) != std::string::npos, std::string("dashboard ") + key);
}

} // namespace

/*
{
  "責務": "試験を順に実行する",
  "戻り値": { "status": "全て成功なら0、失敗は1" }
}
*/
int main() {
    try {
        test_modes();
        test_color_flip();
        test_decide();
        test_report();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "yukina network tests passed\n";
    return 0;
}
