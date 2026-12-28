#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::relabel {

// {
//   責務: [RelabelSource: 元サンプル識別子、盤面、既存ラベル、出典revisionを保持する],
//   フィールド: [
//     dataset_id: 元データ集合ID,
//     dataset_revision: 上書きされない元revision,
//     sample_id: 元サンプルID,
//     position_sfen: 再評価対象の局面,
//     observed_move_usi: 元サンプルの着手ラベル,
//     observed_score_cp: 元サンプルの評価ラベル
//   ]
// }
struct RelabelSource {
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::string position_sfen;
    std::optional<std::string> observed_move_usi;
    std::optional<std::int32_t> observed_score_cp;
};

// {
//   責務: [RelabelEvaluationStatus: 個別評価の成功と失敗を識別する]
// }
enum class RelabelEvaluationStatus : std::uint8_t { completed, failed };

// {
//   責務: [RelabelPolicyEntry: 1手分の方策確率を保持する],
//   フィールド: [
//     move_usi: 方策の対象着手（USI形式）,
//     probability: 方策確率（0以上1以下の有限値）
//   ]
// }
struct RelabelPolicyEntry {
    std::string move_usi;
    double probability = 0.0;
};

// {
//   責務: [RelabelAuxiliaryOutput: 方策・価値・行動価値を任意の追加情報として保持する],
//   補足: [SearchResultは方策・価値・Qを持たないため、RelabelAuxiliaryProviderを渡した個体だけに記録する],
//   フィールド: [
//     policy: 合法手ごとの方策確率（部分的な一覧も可）,
//     value: 局面の価値（有限値）,
//     q: 行動価値（有限値）
//   ]
// }
struct RelabelAuxiliaryOutput {
    std::vector<RelabelPolicyEntry> policy;
    std::optional<double> value;
    std::optional<double> q;
};

// {
//   責務: [RelabelAuxiliaryProvider: backendから取得できる方策・価値・Qを受け取る接続口],
//   引数: [position: 評価した局面] [result: 合法性を確認済みの探索結果],
//   戻り値: [output: 追加情報、取得できない場合はnullopt],
//   エラー: [例外と契約違反はauxiliary_errorへ記録し、着手と評価値は保持する]
// }
using RelabelAuxiliaryProvider = std::function<std::optional<RelabelAuxiliaryOutput>(
    const shogi::Position& position, const shogi::SearchResult& result)>;

// {
//   責務: [RelabelEvaluator: 評価を依頼する個体と実行backend、再現情報を結び付ける],
//   フィールド: [
//     participant: evaluatorの安定個体ID,
//     model_version: 評価時のmodel version,
//     config_hash: 評価設定のhash,
//     backend: 評価要求を実行するruntime backend,
//     rating: 評価時点の任意のrating snapshot（未評価個体はnullopt）,
//     auxiliary_provider: 方策・価値・Qの任意の取得口
//   ]
// }
struct RelabelEvaluator {
    best::ParticipantId participant;
    std::string model_version;
    std::string config_hash;
    shogi::runtime::AIBackend* backend = nullptr;
    std::optional<league::RatingSnapshot> rating;
    RelabelAuxiliaryProvider auxiliary_provider;
};

// {
//   責務: [RelabelEvaluation: 1 evaluatorの検索出力と実行時provenanceを追記する],
//   フィールド: [
//     participant: 評価個体ID,
//     model_version: 使用model version,
//     config_hash: 使用設定hash,
//     status: 評価の完了状態,
//     turn_status: Runtimeが返した合法性・終局状態,
//     search_result: 着手、評価値、depth、nodesなど,
//     decision_time: backendの意思決定時間,
//     error: backend失敗または違法手の説明,
//     rating: 入力evaluatorが渡した評価時点のrating snapshot（任意）,
//     auxiliary: 方策・価値・Qの追加情報（未記録はnullopt）,
//     auxiliary_error: 追加情報の取得・検査の失敗理由（statusは変えない）
//   ]
// }
struct RelabelEvaluation {
    best::ParticipantId participant;
    std::string model_version;
    std::string config_hash;
    RelabelEvaluationStatus status = RelabelEvaluationStatus::failed;
    std::optional<shogi::runtime::TurnStatus> turn_status;
    std::optional<shogi::SearchResult> search_result;
    std::chrono::nanoseconds decision_time{0};
    std::optional<std::string> error;
    std::optional<league::RatingSnapshot> rating;
    std::optional<RelabelAuxiliaryOutput> auxiliary;
    std::optional<std::string> auxiliary_error;
};

// {
//   責務: [RelabelRecord: 元サンプルを保持したまま複数evaluatorの結果を追加する],
//   フィールド: [
//     source: 評価前の識別子・盤面・元ラベル・provenance,
//     evaluations: 個体ごとに追記する再評価結果,
//     limits: 全backendに指定した探索制限
//   ]
// }
struct RelabelRecord {
    RelabelSource source;
    std::vector<RelabelEvaluation> evaluations;
    shogi::SearchLimits limits{};
};

// {
//   責務: [evaluate_relabel_sample: 同一局面を2個以上のAIへ評価依頼して追記可能なrecordを返す],
//   処理: [
//     1: 元局面と評価個体一覧を検証する,
//     2: 各AIの結果を元ラベルを変更せず追加する,
//     3: 1個体の失敗を記録して残りの評価を続行する
//   ],
//   引数: [
//     source: 上書きしない元サンプル,
//     evaluators: 一意な2個以上の評価個体,
//     limits: 全backendへ渡す探索制限
//   ],
//   戻り値: [record: 元サンプルと全個体の成功・失敗結果],
//   エラー: [入力の不足・重複・不正局面はstd::invalid_argument等で失敗]
// }
//
[[nodiscard]] RelabelRecord evaluate_relabel_sample(const RelabelSource& source,
                                                    std::span<const RelabelEvaluator> evaluators,
                                                    const shogi::SearchLimits& limits = {});

// {
//   責務: [validate_auxiliary_output: 方策・価値・Qの数値を記録前に検査する],
//   処理: [
//     1: 価値とQが有限値であることを確認する,
//     2: 方策の着手名が空でなく重複しないことを確認する,
//     3: 方策確率が0以上1以下の有限値で、合計が1を超えないことを確認する
//   ],
//   引数: [output: 検査する追加情報],
//   戻り値: [],
//   エラー: [契約違反はstd::invalid_argumentで通知する],
//   補足: [方策の着手が局面で合法かは検査しない。接続時に別途検査する（#8）。合計の許容誤差 1e-6 は仮の値（#8）]
// }
void validate_auxiliary_output(const RelabelAuxiliaryOutput& output);

} // namespace kadoka::relabel
