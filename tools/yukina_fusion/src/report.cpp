#include "kadoka/yukina_fusion/report.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <sstream>
#include <stdexcept>

namespace kadoka::yukina_fusion {

namespace {

/* { "責務": "不一致データの保存形式の版" } */
constexpr std::string_view kDisagreementHeader = "kadoka.yukina_disagreement.v1";

/*
{
  "責務": "同じ局面の2つのPolicyの全変動距離を返す",
  "引数": { "a": "USI順のPolicy", "b": "同じ合法手のPolicy" },
  "戻り値": { "distance": "0から1" }
}
*/
double policy_distance(const Evaluation& a, const Evaluation& b) {
    double sum = 0.0;
    for (std::size_t i = 0; i < a.policy.size(); ++i)
        sum += std::abs(a.policy[i].probability - b.policy[i].probability);
    return sum / 2.0;
}

/*
{
  "責務": "確率が最大の手を返す（同点はUSI順の先頭）",
  "引数": { "evaluation": "推論結果" },
  "戻り値": { "usi": "最善手。合法手が無ければ空" }
}
*/
std::string best_move(const Evaluation& evaluation) {
    const auto it =
        std::max_element(evaluation.policy.begin(), evaluation.policy.end(),
                         [](const MoveScore& a, const MoveScore& b) { return a.probability < b.probability; });
    return it == evaluation.policy.end() ? std::string{} : it->usi;
}

/*
{
  "責務": "数値の並びをJSON配列として書く",
  "引数": { "out": "出力先", "values": "値" }
}
*/
void write_array(std::ostringstream& out, std::span<const double> values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i)
        out << (i == 0 ? "" : ",") << values[i];
    out << ']';
}

} // namespace

/*
{
  "責務": "参加者識別子に対応する推論の切り替えを返す",
  "処理": ["定義済みか確かめる", "単独枝は方式を切り替え、guided searchは探索幅を設定する"],
  "引数": { "participant_id": "参加者識別子" },
  "戻り値": { "request": "使う枝と探索幅。未定義ならnullopt" }
}
*/
std::optional<DecisionRequest> participant_request(const std::string_view participant_id) {
    if (!is_known_yukina_participant(participant_id))
        return std::nullopt;
    DecisionRequest request;
    if (participant_id == kYukinaCnnOnlyV1)
        request.options.mode = FusionMode::CnnOnly;
    else if (participant_id == kYukinaGnnOnlyV1)
        request.options.mode = FusionMode::GnnOnly;
    else if (participant_id == kPureCnnGnnGuidedSearchV1)
        request.search_width = 8; // 実測前の提案値（#404）
    else if (participant_id == kPureDualBranchPolicyValueV1)
        request.options.mode = FusionMode::Late;
    return request;
}

/*
{
  "責務": "全参加者を層ごとにRegistryへ登録する",
  "処理": ["識別子と層の全組を作り、個体IDを計算して登録する"],
  "引数": { "registry": "登録先", "settings": "版と設定hash" },
  "エラー": { "std::invalid_argument": "設定が不正、または重複登録" }
}
*/
void register_yukina_participants(kadoka::best::ParticipantRegistry& registry, const ParticipantSettings& settings) {
    using kadoka::best::LayerType;
    for (const std::string_view id : {kPureCnnGnnFusionV1, kPureSquareGatedFusionV1, kPureDualBranchPolicyValueV1,
                                      kPureCnnGnnGuidedSearchV1, kYukinaCnnOnlyV1, kYukinaGnnOnlyV1, kYukinaFusionV1}) {
        for (const LayerType layer : {LayerType::raw, LayerType::integrated, LayerType::full}) {
            kadoka::best::Participant participant;
            participant.kind = kadoka::best::ParticipantKind::experimental;
            participant.family = id.starts_with("pure_") ? "yukina_pure" : "yukina";
            participant.layer = layer;
            participant.model_id = std::string(id);
            participant.model_version = settings.model_version;
            participant.search_config_hash = settings.search_config_hash;
            participant.orchestrator_config_hash = settings.orchestrator_config_hash;
            participant.time_control_config_hash = settings.time_control_config_hash;
            participant.id = kadoka::best::participant_id(participant);
            registry.register_participant(std::move(participant));
        }
    }
}

/*
{
  "責務": "単独枝の最善手が異なる局面を追加する",
  "処理": ["CNN単独とGNN単独を推論する", "最善手が異なれば追加する"],
  "引数": { "network": "推論器", "position": "局面", "dataset": "追加先" },
  "戻り値": { "added": "追加したらtrue" }
}
*/
bool collect_disagreement(const YukinaNetwork& network, const kadoka::shogi::Position& position,
                          DisagreementDataset& dataset) {
    EvaluationOptions options;
    options.mode = FusionMode::CnnOnly;
    const std::string cnn = best_move(network.evaluate(position, options));
    options.mode = FusionMode::GnnOnly;
    const std::string gnn = best_move(network.evaluate(position, options));
    auto record = make_disagreement_record(position.to_sfen(), cnn, gnn);
    return record && dataset.add(std::move(*record));
}

/*
{
  "責務": "不一致データ集合をTSVへ変換する",
  "引数": { "dataset": "保存する集合" },
  "戻り値": { "text": "版の行と記録の行" },
  "エラー": { "std::invalid_argument": "欄にタブか改行がある" }
}
*/
std::string serialize_disagreements(const DisagreementDataset& dataset) {
    std::string text(kDisagreementHeader);
    text += '\n';
    for (const DisagreementRecord& record : dataset.records()) {
        for (const std::string* field : {&record.position_key, &record.cnn_move, &record.gnn_move})
            if (field->find_first_of("\t\r\n") != std::string::npos)
                throw std::invalid_argument("serialize_disagreements: field contains a separator");
        text += record.position_key + '\t' + record.cnn_move + '\t' + record.gnn_move + '\n';
    }
    return text;
}

/*
{
  "責務": "TSVから不一致データ集合を復元する",
  "処理": ["版の行を確かめる", "行ごとに3欄へ分けて追加する（重複キーは拒否）"],
  "引数": { "text": "本文" },
  "戻り値": { "dataset": "復元した集合" },
  "エラー": { "std::invalid_argument": "版の不一致、欄の数の不正、記録の不正、重複キー、末尾の改行なし" }
}
*/
DisagreementDataset parse_disagreements(const std::string_view text) {
    if (text.empty() || text.back() != '\n')
        throw std::invalid_argument("parse_disagreements: text must end with a newline");
    std::istringstream input{std::string(text)};
    std::string line;
    if (!std::getline(input, line) || line != kDisagreementHeader)
        throw std::invalid_argument("parse_disagreements: unknown header");
    DisagreementDataset dataset;
    while (std::getline(input, line)) {
        const std::size_t first = line.find('\t');
        const std::size_t second = first == std::string::npos ? first : line.find('\t', first + 1);
        if (second == std::string::npos || line.find('\t', second + 1) != std::string::npos)
            throw std::invalid_argument("parse_disagreements: each row needs three fields");
        if (!dataset.add({line.substr(0, first), line.substr(first + 1, second - first - 1), line.substr(second + 1)}))
            throw std::invalid_argument("parse_disagreements: duplicated position");
    }
    return dataset;
}

/*
{
  "責務": "Fusion Dashboard用の診断JSONを作る",
  "処理": ["3方式と関係ごとの除去を推論する", "値をJSONへ書く（SFENと着手はJSONの特殊文字を含まない）"],
  "引数": { "network": "推論器", "position": "局面", "layer": "表示区分", "ratings": "任意のレーティング" },
  "戻り値": { "json": "kadoka.yukina_dashboard.v1 のJSON" },
  "エラー": { "std::invalid_argument": "レーティングが有限でない" }
}
*/
std::string yukina_dashboard_json(const YukinaNetwork& network, const kadoka::shogi::Position& position,
                                  const kadoka::best::LayerType layer, const std::optional<RatingSet>& ratings) {
    EvaluationOptions options;
    const Evaluation fusion = network.evaluate(position, options);
    options.mode = FusionMode::CnnOnly;
    const Evaluation cnn = network.evaluate(position, options);
    options.mode = FusionMode::GnnOnly;
    const Evaluation gnn = network.evaluate(position, options);

    std::ostringstream out;
    out.precision(10);
    out << "{\"schema\":\"kadoka.yukina_dashboard.v1\",\"sfen\":\"" << position.to_sfen() << "\",\"layer\":\""
        << kadoka::best::layer_type_name(layer) << "\",\"branches\":{";
    const auto branch = [&](const char* name, const Evaluation& e, const char* tail) {
        out << '"' << name << "\":{\"best\":\"" << best_move(e) << "\",\"wdl\":";
        write_array(out, e.wdl);
        out << ",\"delta_from_fusion\":" << policy_distance(fusion, e) << '}' << tail;
    };
    branch("fusion", fusion, ",");
    branch("cnn_only", cnn, ",");
    branch("gnn_only", gnn, "},");
    out << "\"disagreement\":" << (best_move(cnn) != best_move(gnn) ? "true" : "false") << ",\"gate_heatmap\":";
    write_array(out, fusion.gate_mean);
    out << ",\"disagreement_map\":";
    write_array(out, fusion.branch_distance);
    out << ",\"relation_contribution\":{";
    options = {};
    for (std::uint32_t kind = 0; kind < 5; ++kind) {
        options.relation_mask = kAllRelations & ~(1U << kind);
        out << (kind == 0 ? "" : ",") << '"' << relation_kind_name(static_cast<RelationKind>(kind))
            << "\":" << policy_distance(fusion, network.evaluate(position, options));
    }
    out << "},\"latency_ms\":{\"cnn\":" << fusion.latency.cnn_ms << ",\"gnn\":" << fusion.latency.gnn_ms
        << ",\"fusion\":" << fusion.latency.fusion_ms << ",\"head\":" << fusion.latency.head_ms << "},\"fusion_gain\":";
    if (ratings)
        out << fusion_gain(*ratings);
    else
        out << "null";
    out << '}';
    return out.str();
}

} // namespace kadoka::yukina_fusion
