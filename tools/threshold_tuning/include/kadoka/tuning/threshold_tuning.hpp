#pragma once

#include "kadoka/training/bad_move_label.hpp"
#include "kadoka/tuning/auto_tuning.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tuning {

// 探索空間に含める閾値のパラメータ名（BadMoveThresholds のフィールド名と一致させる）
inline constexpr std::string_view kEvalDropThresholdName = "eval_drop_threshold_cp";
inline constexpr std::string_view kMaterialLossThresholdName = "material_loss_threshold";
inline constexpr std::string_view kKingSafetyDropThresholdName = "king_safety_drop_threshold_cp";

// {
//   責務: [LabeledPosition: 正解ラベル（悪手とされる局面）の識別子を表す],
//   フィールド: [game_id: 対局の識別子] [ply: 手数]
// }
struct LabeledPosition {
    std::string game_id;
    std::uint64_t ply = 0;
};

// {
//   責務: [operator<: LabeledPosition を集合に入れるための全順序を与える],
//   処理: [1: game_id を比べる 2: 同じなら ply を比べる],
//   引数: [lhs: 左辺] [rhs: 右辺],
//   戻り値: [bool: lhs が rhs より前ならtrue]
// }
inline bool operator<(const LabeledPosition& lhs, const LabeledPosition& rhs) {
    return lhs.game_id != rhs.game_id ? lhs.game_id < rhs.game_id : lhs.ply < rhs.ply;
}

// {
//   責務: [ThresholdSpaceOptions: 既定閾値の周りに探索範囲を作る方法を表す],
//   フィールド: [relative_width: 既定値からの相対幅（0以上1未満。範囲は既定値の (1 - 幅) 倍から (1 + 幅) 倍）]
//              [steps: 各閾値の分割数（1以上。奇数にすると既定値が格子点に入る）]
// }
struct ThresholdSpaceOptions {
    double relative_width = 0.5;
    std::size_t steps = 5;
};

// {
//   責務: [ThresholdTuningInput: 閾値調整1回分の入力を表す],
//   フィールド: [strategy_name: 記録に残す戦略名] [inputs: 悪手候補の入力一覧（全対局）] [truth: 正解ラベルの局面一覧]
//              [space: 探索空間（閾値の3パラメータ）] [candidate_count: 生成する候補の最大件数（1以上）]
//              [seed: 分割と候補生成の seed] [train_ratio: 学習用の対局の割合（0より大きく1未満）]
// }
struct ThresholdTuningInput {
    std::string strategy_name;
    std::vector<kadoka::shogi::training::BadMoveCandidateInput> inputs;
    std::vector<LabeledPosition> truth;
    ParameterSpace space;
    std::size_t candidate_count = 0;
    std::uint64_t seed = 0;
    double train_ratio = 0.7;
};

// {
//   責務: [GameSplit: 対局単位の学習用と検証用の分割を表す],
//   フィールド: [train_games: 学習用の対局識別子（昇順）] [validation_games: 検証用の対局識別子（昇順）]
// }
struct GameSplit {
    std::vector<std::string> train_games;
    std::vector<std::string> validation_games;
};

// {
//   責務: [ThresholdObjective: 閾値1組を受け取り、大きいほど良い目的関数の値を返す関数],
//   引数: [thresholds: 評価する閾値]、戻り値: [double: 目的関数の値（有限でなければ失格）]
// }
using ThresholdObjective = std::function<double(const kadoka::shogi::training::BadMoveThresholds& thresholds)>;

// {
//   責務: [CandidateSelection: 学習用での候補選択の結果を表す],
//   フィールド: [best_index: 最良候補の index（有限な候補がなければ空）] [best_score: 最良候補の目的関数の値]
//              [disqualified_count: 目的関数が有限でないため失格にした候補数] [results: 有限な候補の評価一覧]
// }
struct CandidateSelection {
    std::optional<std::size_t> best_index;
    double best_score = 0.0;
    std::size_t disqualified_count = 0;
    std::vector<ObjectiveResult> results;
};

// {
//   責務: [ThresholdTuningRecord: 閾値調整の結果と出所を JSON にできる形で表す],
//   フィールド: [strategy_name: 戦略名] [search_space: 探索空間] [seed: seed] [candidate_count: 生成した候補数]
//              [disqualified_count: 失格候補数] [train_ratio: 学習用の割合] [train_game_count: 学習用の対局数]
//              [validation_game_count: 検証用の対局数] [selected_index: 選んだ候補の index]
//              [selected_values: 選んだ閾値の値] [train_best_score: 学習用の最良スコア] [validation_score: 選んだ値の検証用スコア]
// }
struct ThresholdTuningRecord {
    std::string strategy_name;
    ParameterSpace search_space;
    std::uint64_t seed = 0;
    std::size_t candidate_count = 0;
    std::size_t disqualified_count = 0;
    double train_ratio = 0.0;
    std::size_t train_game_count = 0;
    std::size_t validation_game_count = 0;
    std::size_t selected_index = 0;
    std::vector<ParameterValue> selected_values;
    double train_best_score = 0.0;
    double validation_score = 0.0;
};

// {
//   責務: [make_bad_move_threshold_space: 既定閾値の周りに、閾値3つの探索空間を作る],
//   処理: [1: 既定値の (1 - 幅) 倍から (1 + 幅) 倍を下限・上限にする（下限は0で打ち切る）] [2: 3つの閾値に同じ分割数を与える],
//   引数: [center: 既定の閾値] [options: 相対幅と分割数],
//   戻り値: [ParameterSpace: 閾値3パラメータの探索空間（eval・material・king の順）],
//   エラー: [不正な相対幅・分割数・閾値はinvalid_argument]
// }
ParameterSpace make_bad_move_threshold_space(const kadoka::shogi::training::BadMoveThresholds& center,
                                             const ThresholdSpaceOptions& options);

// {
//   責務: [validate_threshold_space: 探索空間が閾値3つだけで、範囲が非負か検査する],
//   処理: [1: validate_space で名前・範囲・分割数を検査する] [2: パラメータが3つで既知の名前だけか検査する] [3: 下限が0以上か検査する],
//   引数: [space: 検査する探索空間],
//   戻り値: [],
//   エラー: [不正ならinvalid_argument]
// }
void validate_threshold_space(const ParameterSpace& space);

// {
//   責務: [thresholds_from_values: 候補の値から閾値の組を作る],
//   処理: [1: 名前ごとに値を当てはめる] [2: 未知・重複・不足の名前を拒否する] [3: validate_thresholds で検査する],
//   引数: [values: 候補のパラメータ値],
//   戻り値: [BadMoveThresholds: 閾値の組],
//   エラー: [不正な名前・不足・重複・負または非有限の値はinvalid_argument]
// }
kadoka::shogi::training::BadMoveThresholds thresholds_from_values(const std::vector<ParameterValue>& values);

// {
//   責務: [split_games: 対局を seed で決まる順に並べ、学習用と検証用に分ける],
//   処理: [1: 対局識別子を重複なく昇順に並べる] [2: mt19937_64(seed) による Fisher-Yates 法で並べ替える]
//        [3: 先頭 floor(件数 × train_ratio) 件を学習用にし、両方が1件以上になるよう丸める] [4: 各側を昇順に整える],
//   引数: [game_ids: 対局識別子の一覧（重複可）] [seed: 分割の seed] [train_ratio: 学習用の割合],
//   戻り値: [GameSplit: 学習用と検証用の対局],
//   エラー: [train_ratio が (0, 1) 外、または対局が2件未満はinvalid_argument]
// }
GameSplit split_games(const std::vector<std::string>& game_ids, std::uint64_t seed, double train_ratio);

// {
//   責務: [bad_move_f1: 閾値で出した悪手ラベルの F1（正解ラベルに対する）を求める],
//   処理: [1: 入力から閾値で悪手ラベルを作り、局面の集合にする] [2: 正解の局面の集合と比べ、一致数 tp を数える]
//        [3: F1 = 2tp / (予測数 + 正解数) を求める（分母が0なら0）],
//   引数: [inputs: 悪手候補の入力一覧] [truth: 正解ラベルの局面一覧] [thresholds: 評価する閾値],
//   戻り値: [double: 0以上1以下の F1]、エラー: [入力の不正は generate_bad_move_labels と同じ]
// }
double bad_move_f1(const std::vector<kadoka::shogi::training::BadMoveCandidateInput>& inputs,
                   const std::vector<LabeledPosition>& truth,
                   const kadoka::shogi::training::BadMoveThresholds& thresholds);

// {
//   責務: [select_candidate: 候補を目的関数で評価し、有限な値の中から最良を選ぶ],
//   処理: [1: 各候補の閾値で目的関数を求める] [2: 有限でない候補を失格にして数える] [3: select_best で最良を選ぶ（同点は index が小さい方）],
//   引数: [candidates: 候補一覧] [objective: 目的関数],
//   戻り値: [CandidateSelection: 選択結果（有限な候補がなければ best_index は空）],
//   エラー: [候補の値が閾値として不正ならinvalid_argument]
// }
CandidateSelection select_candidate(const std::vector<CandidateConfig>& candidates,
                                    const ThresholdObjective& objective);

// {
//   責務: [tune_bad_move_thresholds: 戦略で候補を生成し、学習用で最良を選び、その値の検証用スコアを記録する],
//   処理: [1: 探索空間と入力を検査する] [2: 対局を学習用と検証用に分ける] [3: 戦略で候補を生成する]
//        [4: 学習用の F1 で候補を選ぶ（検証用は使わない）] [5: 選んだ値で検証用の F1 を求め、記録にまとめる],
//   引数: [input: 調整の入力] [strategy: 候補を生成する戦略],
//   戻り値: [ThresholdTuningRecord: 空間・seed・候補数・学習と検証の最良スコア・選んだ値],
//   エラー: [入力・空間の不正、または有限な候補が1件もない場合はinvalid_argument または runtime_error]
// }
ThresholdTuningRecord tune_bad_move_thresholds(const ThresholdTuningInput& input, const TuningStrategy& strategy);

// {
//   責務: [to_json: 閾値調整の記録を JSON 文字列にする（出所を残す）],
//   処理: [1: 目的関数・分割単位・探索空間・seed・件数・選んだ値・スコアを順に書く] [2: 文字列は JSON の規則でエスケープする],
//   引数: [record: 調整の記録],
//   戻り値: [std::string: 1つの JSON オブジェクト],
//   エラー: [有限でない数値はstd::logic_error]
// }
std::string to_json(const ThresholdTuningRecord& record);

} // namespace kadoka::tuning
