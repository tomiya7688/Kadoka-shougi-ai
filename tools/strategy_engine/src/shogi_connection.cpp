/* {
  "責務": {"shogi_connection.cpp": "shogi_connection.hpp の宣言のうち、将棋の合法手・ユキムラ・メリースライムへ接続する関数の実装を提供する（Issue #210）"},
  "依存": ["kadoka/strategy_engine/shogi_connection.hpp", "kadoka/movegen.hpp・kadoka/usi.hpp（kadoka_shogi_core）", "kadoka/yukimura/expert.hpp（kadoka_shogi_yukimura）"]
}
*/

#include "kadoka/strategy_engine/shogi_connection.hpp"

#include "kadoka/merry_slime/budget_plan.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::strategy_engine {

/* {
  "責務": {"legal_moves": "局面の合法手を ShogiMoveKey の列で返す"},
  "処理": ["1: generate_legal_moves で合法手を生成する", "2: 各手を ShogiMoveKey に包んで順に詰める"],
  "引数": {"state": "局面（変更しない）"},
  "戻り値": {"moves": "合法手の列"},
  "副作用": "なし",
  "エラー": {}
}
*/
std::vector<ShogiMoveKey> ShogiAdapter::legal_moves(const shogi::Position& state) const {
    const std::vector<shogi::Move> raw = shogi::generate_legal_moves(state);
    std::vector<ShogiMoveKey> moves;
    moves.reserve(raw.size());
    for (const shogi::Move& move : raw)
        moves.push_back(ShogiMoveKey{move});
    return moves;
}

/* {
  "責務": {"YukiStrategy": "YukiExpert を参照して Strategy を作る"},
  "処理": ["1: Expert を保持する"],
  "引数": {"expert": "ユキムラの Expert"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {}
}
*/
YukiStrategy::YukiStrategy(const yukimura::YukiExpert& expert) : expert_(expert) {}

/* {
  "責務": {"name": "Strategy の識別子を返す"},
  "処理": ["1: Expert の manifest を from_expert_manifest で識別子にして返す"],
  "引数": {},
  "戻り値": {"name": "例: expert.yukimura@1"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "識別子が形式を満たさない"}
}
*/
std::string YukiStrategy::name() const {
    return from_expert_manifest(expert_.manifest(), ShogiAdapter::game_name).technique_id;
}

/* {
  "責務": {"decide": "time_limit の予算で YukiExpert::choose を呼び、1手を決める"},
  "処理": [
    "1: time_limit が無ければ invalid_argument にする（既定の予算は未決定）",
    "2: node_limit・depth_limit があれば invalid_argument にする（未対応）",
    "3: 予算をミリ秒にして profile_for_time で帯を選ぶ",
    "4: choose の最善手を ShogiMoveKey にし、評価・ノード・深さを Decision に入れる"
  ],
  "引数": {"request": "1手の決定の入力"},
  "戻り値": {"decision": "選んだ手と結果。確信度は empty"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "時間制限が無い、または未対応の制限がある、予算が1ms未満", "std::logic_error": "合法手があるのに最善手が無い"}
}
*/
ai_technique::Decision<ShogiMoveKey> YukiStrategy::decide(const Request& request) const {
    if (!request.limits.time_limit.has_value())
        throw std::invalid_argument("YukiStrategy requires time_limit (#210: no default budget is decided yet)");
    if (request.limits.node_limit.has_value())
        throw std::invalid_argument("YukiStrategy does not support node_limit (#210)");
    if (request.limits.depth_limit.has_value())
        throw std::invalid_argument("YukiStrategy does not support depth_limit (#210)");

    const std::int64_t budget_ms = request.limits.time_limit->count();
    const yukimura::TimeProfile time = yukimura::profile_for_time(budget_ms);
    const yukimura::ChoiceResult choice = expert_.choose(request.state, time, budget_ms);
    if (!choice.best_move.has_value())
        throw std::logic_error("YukiStrategy found no move among legal moves (#210)");

    ai_technique::Decision<ShogiMoveKey> decision;
    decision.move = ShogiMoveKey{*choice.best_move};
    decision.score = static_cast<double>(choice.score);
    decision.confidence = std::nullopt;
    decision.nodes = choice.nodes;
    decision.depth = static_cast<unsigned>(choice.depth_reached);
    decision.info = "yukimura: profile=" + std::string(choice.profile);
    return decision;
}

/* {
  "責務": {"from_expert_manifest": "ExpertManifest（#305）を StrategyManifest に変換する"},
  "処理": [
    "1: technique_id を expert.<id>@<network_version> で作る",
    "2: display_name・learns を複写し、source を expert とする",
    "3: validate_manifest で検査する"
  ],
  "引数": {"expert": "専門AIの識別情報", "game": "対応ゲームの名前"},
  "戻り値": {"manifest": "変換した StrategyManifest"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "識別子の形式違い、または game が空"}
}
*/
StrategyManifest from_expert_manifest(const yukimura::ExpertManifest& expert, std::string_view game) {
    StrategyManifest manifest;
    manifest.technique_id = "expert." + std::string(expert.id) + "@" + std::to_string(expert.network_version);
    manifest.game = std::string(game);
    manifest.display_name = std::string(expert.display_name);
    manifest.source = "expert";
    manifest.learns = expert.learns;
    validate_manifest(manifest);
    return manifest;
}

/* {
  "責務": {"to_expert_spec": "StrategyManifest を専門AIの宣言（ExpertSpec #443）に変換する"},
  "処理": [
    "1: technique_id を検査し、'.' より前を family、'@' より後を version とする",
    "2: id に technique_id を入れ、supports_proof を false、cancellable を false、cost_ms を入れる"
  ],
  "引数": {"manifest": "手法の識別情報", "cost_ms": "1局面あたりの想定費用（ミリ秒）"},
  "戻り値": {"spec": "専門AIの宣言"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "technique_id が識別子の形式を満たさない"}
}
*/
merry_slime::ExpertSpec to_expert_spec(const StrategyManifest& manifest, double cost_ms) {
    if (!ai_technique::is_valid_technique_id(manifest.technique_id))
        throw std::invalid_argument("technique_id must be family.technique@version: " + manifest.technique_id);
    const std::string& id = manifest.technique_id;
    const std::size_t dot = id.find('.');
    const std::size_t at = id.find('@');
    merry_slime::ExpertSpec spec;
    spec.id = id;
    spec.family = id.substr(0, dot);
    spec.version = id.substr(at + 1);
    spec.supports_proof = false;
    spec.cancellable = false; // ユキムラに取消の契約は無いため。Issue #498 で実装するまで登録は拒否される
    spec.cost_ms = cost_ms;
    return spec;
}

/* {
  "責務": {"make_root_evidence": "1手の決定を、専門AIの根の評価（RootEvidence #443）に変換する"},
  "処理": [
    "1: move_usi を move_to_usi で作る",
    "2: score と depth を複写し、尺度は CentiPawn、視点は手番側、種類は点推定、状態は完了とする"
  ],
  "引数": {"expert_id": "専門AIの識別子", "decision": "手法の決定結果"},
  "戻り値": {"evidence": "根の評価"},
  "副作用": "なし",
  "エラー": {}
}
*/
merry_slime::RootEvidence make_root_evidence(const std::string& expert_id,
                                             const ai_technique::Decision<ShogiMoveKey>& decision) {
    merry_slime::RootEvidence evidence;
    evidence.expert_id = expert_id;
    evidence.move_usi = shogi::move_to_usi(decision.move.move);
    evidence.scale = merry_slime::ScoreScale::CentiPawn; // 仮定: ユキムラの評価値は cp 相当。尺度の確認は未完了（#210）
    evidence.kind = merry_slime::ScoreKind::Estimate;
    evidence.perspective = merry_slime::Perspective::SideToMove;
    evidence.score = decision.score;
    evidence.completed_depth = static_cast<int>(decision.depth);
    evidence.status = merry_slime::EvidenceStatus::Completed;
    return evidence;
}

/* {
  "責務": {"make_expert_call": "StrategyEngine の手法を、専門AI実行器の実行関数に変換する"},
  "処理": [
    "1: 割り当ての時間を time_limit（ミリ秒）にして engine.decide を呼ぶ（ノード数は指定せず、超過は ExpertRunner が事後に判定する）",
    "2: steady_clock で決定の時間を測る",
    "3: 決定のノード数と根の評価を ExpertCallResult に入れて返す"
  ],
  "引数": {"engine": "手法を登録した Engine", "technique_id": "手法の識別子", "state": "局面", "seed": "乱数の種"},
  "戻り値": {"call": "専門AI実行器に登録する実行関数"},
  "副作用": "実行関数を呼ぶと engine.decide が呼ばれる",
  "エラー": {"std::invalid_argument": "割り当て時間が1ms未満（実行時に投げ、専門AIは Failed として記録される）"}
}
*/
merry_slime::ExpertCall make_expert_call(const StrategyEngine<ShogiAdapter>& engine, std::string technique_id,
                                         const shogi::Position& state, std::uint64_t seed) {
    return [&engine, technique_id = std::move(technique_id), &state, seed](const merry_slime::ExpertShare& share) {
        ai_technique::DecisionLimits limits;
        limits.time_limit = std::chrono::milliseconds(static_cast<std::int64_t>(share.time_ms));
        const auto started = std::chrono::steady_clock::now();
        const ai_technique::Decision<ShogiMoveKey> decision = engine.decide(technique_id, state, limits, seed);
        const auto finished = std::chrono::steady_clock::now();

        merry_slime::ExpertCallResult result;
        result.elapsed_ms = std::chrono::duration<double, std::milli>(finished - started).count();
        result.nodes_used = decision.nodes;
        result.evidences.push_back(make_root_evidence(technique_id, decision));
        return result;
    };
}

} // namespace kadoka::strategy_engine
