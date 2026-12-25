#pragma once

// {
//   責務: [未選択候補の反実仮想評価からなる学習データの schema・後悔目標の生成・Active Regret Reanalysis の優先度付き選択を提供する（#309）],
//   依存: [標準ライブラリのみ（行動は USI 文字列として扱い、将棋の型に依存しない）]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tears_golem {

// {
//   責務: [CandidateSource: 候補の評価値の出どころ。浅い推測と高品質な再解析を区別するために使う],
//   処理: [1: kDeepSearch・kMcts・kCommittee・kRollout・kWorldModel は探索や推定で得た値] [2: kReanalysis は高コスト再解析で得た値] [3: kReencounter は実際の再遭遇で得た値] [4: kShallowGuess は浅い推測]
// }
enum class CandidateSource {
    kDeepSearch,
    kMcts,
    kCommittee,
    kRollout,
    kWorldModel,
    kReanalysis,
    kReencounter,
    kShallowGuess,
};

// {
//   責務: [candidate_source_name: 候補の出どころの保存名を返す],
//   処理: [1: 列挙値ごとの保存名を返す],
//   引数: [source: 出どころ],
//   戻り値: [name: 保存名],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view candidate_source_name(CandidateSource source) noexcept;

// {
//   責務: [CandidateEvaluation: 1つの合法手の評価。完全情報ゲームでも不完全情報ゲームでも使う共通項目],
//   フィールド: [action: 合法手（USI）] [value: 評価値（未探索なら nullopt。捏造しない）] [source: 評価の出どころ] [confidence: 評価の信頼度 [0,1]]
//              [search_nodes: 探索ノード数（無ければ nullopt）] [search_depth: 探索の深さ（無ければ nullopt）] [search_seconds: 探索時間（無ければ nullopt）]
//              [provenance: 再解析・統合の来歴（任意の文字列）]
// }
struct CandidateEvaluation {
    std::string action{};
    std::optional<double> value{};
    CandidateSource source = CandidateSource::kShallowGuess;
    double confidence = 0.0;
    std::optional<std::uint64_t> search_nodes{};
    std::optional<int> search_depth{};
    std::optional<double> search_seconds{};
    std::string provenance{};
};

// {
//   責務: [CounterfactualSample: 1局面ぶんの反実仮想学習データ。情報集合・到達確率は不完全情報ゲームだけ値を入れる（#309）],
//   フィールド: [game: ゲーム名] [state_ref: 局面の参照] [information_set_ref: 情報集合の参照（完全情報では nullopt）] [reach_probability: 到達確率（完全情報では nullopt）]
//              [legal_candidates: 合法手の列（重複なし）] [actual_action: 実際に選んだ手] [model_version: 評価に使ったモデルの版] [evaluations: 候補ごとの評価]
// }
struct CounterfactualSample {
    std::string game{};
    std::string state_ref{};
    std::optional<std::string> information_set_ref{};
    std::optional<double> reach_probability{};
    std::vector<std::string> legal_candidates{};
    std::string actual_action{};
    std::string model_version{};
    std::vector<CandidateEvaluation> evaluations{};
};

// {
//   責務: [CounterfactualTarget: 未選択候補1手ぶんの学習目標（後悔と信頼度）],
//   フィールド: [action: 候補の手] [counterfactual_value: 候補の評価値] [instantaneous_regret: max(0, 候補の値 - 実際に選んだ手の値)] [confidence: 両評価の信頼度の小さい方]
//              [candidate_provenance: 候補の来歴] [actual_provenance: 実際の手の来歴]
// }
struct CounterfactualTarget {
    std::string action{};
    double counterfactual_value = 0.0;
    double instantaneous_regret = 0.0;
    double confidence = 0.0;
    std::string candidate_provenance{};
    std::string actual_provenance{};
};

// {
//   責務: [validate_counterfactual_sample: 学習データが schema の契約を満たすか検査する],
//   処理: [1: 識別子・合法手（重複なし、実際の手を含む）を検査する] [2: 到達確率と情報集合は、ある場合だけ範囲と空でなさを検査する] [3: 各評価の手が合法手にあり重複しないか確かめる] [4: 値は有限、信頼度と到達確率は [0,1] か確かめる],
//   引数: [sample: 検査する学習データ],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反は std::invalid_argument]
// }
void validate_counterfactual_sample(const CounterfactualSample& sample);

// {
//   責務: [make_regret_targets: 実際の手より高い評価の未選択候補について後悔の目標を作る。評価の無い候補は作らない],
//   処理: [1: 学習データを検査する] [2: 実際の手の評価値が無ければ空を返す（代用値を作らない）] [3: 値が有る他の候補ごとに max(0, 候補値 - 実際の値) と信頼度の小さい方を求める] [4: 候補の順序どおりに並べる],
//   引数: [sample: 反実仮想学習データ（#309）],
//   戻り値: [targets: 未選択候補の後悔の目標の列],
//   副作用: [なし],
//   エラー: [契約違反は std::invalid_argument]
// }
[[nodiscard]] std::vector<CounterfactualTarget> make_regret_targets(const CounterfactualSample& sample);

// {
//   責務: [ReanalysisCandidate: 再解析の候補となる局面。後悔が大きく、評価の信頼度が低いものを優先する],
//   フィールド: [state_ref: 局面の参照] [max_regret: 局面内の最大の後悔（0以上の有限値）] [confidence: 局面の評価の信頼度 [0,1]]
// }
struct ReanalysisCandidate {
    std::string state_ref{};
    double max_regret = 0.0;
    double confidence = 0.0;
};

// {
//   責務: [reanalysis_priority: 再解析の優先度 max_regret * (1 - confidence) を返す（式は v1 の仮の定義。#309）],
//   処理: [1: 候補の値を検査する] [2: 後悔と (1 - 信頼度) の積を返す],
//   引数: [candidate: 再解析の候補],
//   戻り値: [priority: 優先度],
//   副作用: [なし],
//   エラー: [値が範囲外なら std::invalid_argument]
// }
[[nodiscard]] double reanalysis_priority(const ReanalysisCandidate& candidate);

// {
//   責務: [select_reanalysis_queue: 優先度の高い順に capacity 件の再解析対象を選ぶ],
//   処理: [1: 各候補の優先度を求める] [2: 優先度の降順、同点は state_ref の昇順で並べる] [3: 先頭 capacity 件を返す],
//   引数: [candidates: 候補の列] [capacity: 選ぶ最大件数（0 なら空）],
//   戻り値: [queue: 選ばれた候補の列],
//   副作用: [なし。再解析の実行はしない],
//   エラー: [候補の値が範囲外なら std::invalid_argument]
// }
[[nodiscard]] std::vector<ReanalysisCandidate> select_reanalysis_queue(std::vector<ReanalysisCandidate> candidates,
                                                                       std::size_t capacity);

// {
//   責務: [CandidateEvaluator: 1手ぶんの再解析を行う関数の型。探索エンジンや評価器は呼び出し側が与える（本ヘッダは依存しない）],
//   処理: [1: 手（USI）を受け取り、再解析で得た評価を返す]
// }
using CandidateEvaluator = std::function<CandidateEvaluation(const std::string& action)>;

// {
//   責務: [relabel_sample: 指定した合法手だけを再解析し、学習データの評価を更新する。元の学習データは変えない],
//   処理: [1: 学習データを検査する] [2: 再解析する手が合法手にあり重複しないか確かめる] [3: 手ごとに evaluator を1回呼ぶ]
//        [4: 結果の手が一致し、出どころが kReanalysis、値が有限、信頼度が [0,1] かを確かめる]
//        [5: 評価が無い候補は追加する] [6: 既存の評価が無い、または値が無い場合に値を得たときと、信頼度が高くなったときだけ置き換える]
//        [7: 更新後の学習データを検査して返す],
//   引数: [sample: 元の反実仮想学習データ（#309）] [actions: 再解析する合法手の列] [evaluator: 1手の再解析関数],
//   戻り値: [updated: 更新後の学習データ],
//   副作用: [evaluator を手ごとに1回呼ぶ（呼び出し側の計算が走る）],
//   エラー: [契約違反・結果の不整合は std::invalid_argument]
// }
[[nodiscard]] CounterfactualSample relabel_sample(const CounterfactualSample& sample,
                                                  const std::vector<std::string>& actions,
                                                  const CandidateEvaluator& evaluator);

} // namespace kadoka::tears_golem
