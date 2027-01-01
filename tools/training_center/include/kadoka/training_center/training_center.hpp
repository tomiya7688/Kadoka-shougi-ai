#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::training_center {

// {
//   責務: [FailureKind: 失敗の種類（#310 の最低限 taxonomy の 12 種）を表す],
//   フィールド: [tactical_oversight: 戦術的な見落とし] [horizon_search: 読みの深さ不足]
//              [evaluation_error: 評価の誤り] [move_ordering_budget: 手順・探索予算の失敗]
//              [opening_weakness: 序盤の弱点] [endgame_weakness: 終盤の弱点]
//              [time_management: 時間配分の失敗] [uncertainty_calibration: 不確実性・較正の失敗]
//              [opponent_exploit: 特定相手への弱点] [distribution_shift: 未見の分布]
//              [representation: 表現の失敗] [catastrophic_regression: 破滅的な退行]
// }
enum class FailureKind : std::uint8_t {
    tactical_oversight,
    horizon_search,
    evaluation_error,
    move_ordering_budget,
    opening_weakness,
    endgame_weakness,
    time_management,
    uncertainty_calibration,
    opponent_exploit,
    distribution_shift,
    representation,
    catastrophic_regression
};

// {
//   責務: [FailureStatus: 失敗の克服状態（未解決・克服・再発）を表す],
//   フィールド: [unresolved: 未克服] [resolved: 克服済み] [reopened: 克服後に再発した]
// }
enum class FailureStatus : std::uint8_t { unresolved, resolved, reopened };

// {
//   責務: [SplitKind: 学習・検証・回帰の区分を表す。親単位で割り当てる],
//   フィールド: [training: 学習に使う] [heldout: 未見変種の評価に使い、学習に入れない]
//              [regression: 過去の失敗の回帰検査に使う]
// }
enum class SplitKind : std::uint8_t { training, heldout, regression };

// {
//   責務: [HardNegativeFlags: 通常データに埋もれやすい難例の性質を表す],
//   フィールド: [close_margin: 僅差だが重要] [look_alike: 見た目が似ているが正解が逆]
//              [shallow_wrong: 浅い探索では誤る] [experts_disagree: 複数 Expert が割れる]
// }
struct HardNegativeFlags {
    bool close_margin = false;
    bool look_alike = false;
    bool shallow_wrong = false;
    bool experts_disagree = false;
};

// {
//   責務: [FailureRecord: 1件の失敗（局面・実際の着手・原因候補・出所・区分・状態）を保存する],
//   フィールド: [failure_id: 失敗ID] [cluster_id: 原因クラスタID（assign_clusters が設定）]
//              [game: ゲーム名] [state: 局面（SFEN など）] [actual_move: 実際に指した手]
//              [stronger_moves: より強い候補手] [result: 結果] [severity: 深刻度（0以上1以下）]
//              [confidence_at_failure: 失敗時の自己信頼度（0以上1以下）] [kind: 失敗の種類]
//              [root_cause_tags: 原因タグ] [model_id: モデルID] [config_hash: 設定の版のハッシュ]
//              [checkpoint_id: チェックポイントID] [generator: 生成元（play・mutation など）]
//              [parent_id: 変異の親の失敗ID（空なら親なし）] [difficulty: 難易度（0以上）]
//              [split: 区分] [status: 克服状態] [flags: 難例の性質]
// }
struct FailureRecord {
    std::string failure_id;
    std::string cluster_id;
    std::string game;
    std::string state;
    std::string actual_move;
    std::vector<std::string> stronger_moves;
    std::string result;
    double severity = 0.0;
    double confidence_at_failure = 0.0;
    FailureKind kind = FailureKind::tactical_oversight;
    std::vector<std::string> root_cause_tags;
    std::string model_id;
    std::string config_hash;
    std::string checkpoint_id;
    std::string generator = "play";
    std::string parent_id;
    int difficulty = 0;
    SplitKind split = SplitKind::training;
    FailureStatus status = FailureStatus::unresolved;
    HardNegativeFlags flags;
};

// {
//   責務: [HardNegativePriority: 難例の学習優先度を表す],
//   フィールド: [highest: 高 confidence で間違えた（最優先）] [high: 難例の性質が1つ以上ある] [normal: 通常]
// }
enum class HardNegativePriority : std::uint8_t { highest, high, normal };

// {
//   責務: [MatchTally: リーグ対局の勝敗数を表す],
//   フィールド: [wins: 勝ち数] [games: 対局数]
// }
struct MatchTally {
    std::size_t wins = 0;
    std::size_t games = 0;
};

// {
//   責務: [CurriculumTuning: 特訓の比率・難易度の数値（手動で更新する。自動では動かさない）を保持する],
//   フィールド: [adversarial_base: 敵対的生成の基準比率] [adversarial_gain: 成功率に対する敵対的比率の増分]
//              [adversarial_min: 敵対的比率の下限] [adversarial_max: 敵対的比率の上限]
//              [general_floor: 通常対局リプレイの下限] [audit_floor: ランダム監査の下限]
//              [up_threshold: 難易度を上げる成功率] [down_threshold: 難易度を下げる成功率]
//              [max_difficulty: 難易度の上限]
// }
struct CurriculumTuning {
    double adversarial_base = 0.2; // #310 暫定: 実測後に手動で更新する
    double adversarial_gain = 0.2; // #310 暫定: 実測後に手動で更新する
    double adversarial_min = 0.05; // #310 暫定: 実測後に手動で更新する
    double adversarial_max = 0.5;  // #310 暫定: 実測後に手動で更新する
    double general_floor = 0.2;    // #310 暫定: 通常局面を忘れないための下限
    double audit_floor = 0.05;     // #310 暫定: ランダム監査の下限
    double up_threshold = 0.7;     // #310 暫定: 成功率がこれ以上なら難易度を上げる
    double down_threshold = 0.3;   // #310 暫定: 成功率がこれ未満なら難易度を下げる
    int max_difficulty = 5;        // #310 暫定: 難易度の上限
};

// {
//   責務: [CurriculumMix: 1回の学習バッチの供給元の比率を表す],
//   フィールド: [general_replay: 通常対局のリプレイ] [recent_failures: 最近の失敗]
//              [historical_hard: 過去の難例] [generated_adversarial: 生成された敵対的局面]
//              [random_audit: ランダム監査]
// }
struct CurriculumMix {
    double general_replay = 0.0;
    double recent_failures = 0.0;
    double historical_hard = 0.0;
    double generated_adversarial = 0.0;
    double random_audit = 0.0;
};

// {
//   責務: [GateInput: 昇格前の一般化検査5項目の対局結果を保持する],
//   フィールド: [adversarial_train: 学習用の敵対的局面] [heldout_mutation: 未見の変異局面]
//              [unseen_opponent: 未見の相手] [normal_league: 通常のリーグ（基準AIとの対局）]
//              [regression_suite: 過去の失敗の回帰検査]
// }
struct GateInput {
    MatchTally adversarial_train;
    MatchTally heldout_mutation;
    MatchTally unseen_opponent;
    MatchTally normal_league;
    MatchTally regression_suite;
};

// {
//   責務: [GateThresholds: 一般化検査の合格条件を表す],
//   フィールド: [min_games: 各項目に必要な最小対局数] [min_rate: 各項目の勝率の下限]
//              [normal_min_rate: 通常リーグの勝率の下限（0.5 未満は基準より弱い）]
//              [regression_min_rate: 回帰検査の勝率の下限]
// }
struct GateThresholds {
    std::size_t min_games = 100;      // #310 暫定: 実測後に手動で更新する
    double min_rate = 0.5;            // #310 暫定: 実測後に手動で更新する
    double normal_min_rate = 0.5;     // #310 暫定: 通常リーグで基準を下回らないこと
    double regression_min_rate = 0.9; // #310 暫定: 過去の失敗の再発を許さない下限
};

// {
//   責務: [GateDecision: 一般化検査の昇格判定と、不合格の項目を表す],
//   フィールド: [promote: 昇格してよいか] [failed: 不合格の項目名の一覧]
// }
struct GateDecision {
    bool promote = false;
    std::vector<std::string> failed;
};

// {
//   責務: [AbDecision: リーグ A/B の採否と理由を表す],
//   フィールド: [accept: 採用するか] [reason: 理由（採用・不採用の根拠）]
// }
struct AbDecision {
    bool accept = false;
    std::string reason;
};

// {
//   責務: [OfficialAiManifest: 公式 AI の登録情報を表す。ライムちゃんは学習する AI として登録する],
//   フィールド: [ai_id: 公式 AI の ID] [display_name: 表示名] [parent_issue: 親 Issue 番号]
//              [base_component: 基礎に使う共通部品] [learns: リーグ対局で学習・調整するか]
// }
struct OfficialAiManifest {
    std::string ai_id;
    std::string display_name;
    std::string parent_issue;
    std::string base_component;
    bool learns = true;
};

// {
//   責務: [ExploiterSpec: 特定の相手を倒すための一時的な敵の仕様を表す],
//   フィールド: [exploiter_id: ID] [target_ai_id: 狙う相手] [lifetime_rounds: 生存する世代数]
//              [promoted: 公式リーグへ入ることを承認されたか]
// }
struct ExploiterSpec {
    std::string exploiter_id;
    std::string target_ai_id;
    int lifetime_rounds = 1;
    bool promoted = false;
};

// {
//   責務: [ArtifactKind: トレーニングセンターが公開する生成物の種類を表す],
//   フィールド: [hard_position_pack: 難例局面パック] [failure_cluster: 失敗クラスタ] [regression_test: 回帰試験]
//              [adversarial_opponent: 敵対的な相手] [relabeled_candidates: 再ラベル候補]
// }
enum class ArtifactKind : std::uint8_t {
    hard_position_pack,
    failure_cluster,
    regression_test,
    adversarial_opponent,
    relabeled_candidates
};

// {
//   責務: [TrainingArtifact: 他の AI へ共有する生成物1件の情報を表す],
//   フィールド: [artifact_id: 生成物ID] [kind: 種類] [producer_ai_id: 生成元の AI] [version: 版]
//              [content_hash: 内容のハッシュ] [difficulty: 難易度] [root_cause_tags: 原因タグ]
// }
struct TrainingArtifact {
    std::string artifact_id;
    ArtifactKind kind = ArtifactKind::hard_position_pack;
    std::string producer_ai_id;
    std::string version;
    std::string content_hash;
    int difficulty = 0;
    std::vector<std::string> root_cause_tags;
};

// {
//   責務: [ConsumerPolicy: 受け取る側の AI が採る生成物の種類と重みを表す],
//   フィールド: [allowed: 採用する種類の集合] [weight: 採用する生成物の重み（0より大きく1以下）]
// }
struct ConsumerPolicy {
    std::vector<ArtifactKind> allowed;
    double weight = 0.1;
};

// {
//   責務: [AppliedArtifact: 受け取る側が適用する生成物と重みの組を表す],
//   フィールド: [artifact_id: 生成物ID] [weight: 適用する重み]
// }
struct AppliedArtifact {
    std::string artifact_id;
    double weight = 0.0;
};

// {
//   責務: [ExpertFeedback: 賢者メリースライム（Expert）へ返す失敗情報を表す],
//   フィールド: [similarity: 現在局面と既知の失敗の類似度（0以上1以下）] [known_signatures: 既知の弱点の署名]
//              [hard_confidence: 既知の難例の自己信頼度の最大] [regression_warnings: 再発の警告]
// }
struct ExpertFeedback {
    double similarity = 0.0;
    std::vector<std::string> known_signatures;
    double hard_confidence = 0.0;
    std::vector<std::string> regression_warnings;
};

// {
//   責務: [RegressionEntry: 克服済みの失敗を回帰検査に残す1件を表す（Hall of Fame として削除しない）],
//   フィールド: [failure_id: 失敗ID] [cluster_id: 原因クラスタID] [recorded_version: 克服を記録した版]
// }
struct RegressionEntry {
    std::string failure_id;
    std::string cluster_id;
    std::string recorded_version;
};

// {
//   責務: [RegressionReport: 回帰検査の結果（再発の一覧と忘却率）を表す],
//   フィールド: [reopened: 再発した失敗ID] [checked: 検査した件数] [forgetting_rate: 再発の割合（0以上1以下）]
//              [alarm: 忘却率が上限を超えたか]
// }
struct RegressionReport {
    std::vector<std::string> reopened;
    std::size_t checked = 0;
    double forgetting_rate = 0.0;
    bool alarm = false;
};

// {
//   責務: [FailureCluster: 同じ原因の失敗を束ねた1組を表す],
//   フィールド: [cluster_id: クラスタID] [kind: 失敗の種類] [member_ids: 所属する失敗ID（昇順）]
//              [max_severity: 所属する失敗の深刻度の最大]
// }
struct FailureCluster {
    std::string cluster_id;
    FailureKind kind = FailureKind::tactical_oversight;
    std::vector<std::string> member_ids;
    double max_severity = 0.0;
};

// {
//   責務: [failure_kind_name: 失敗の種類を schema 用の英字の名前にする],
//   処理: [1: 種類ごとの名前を返す],
//   引数: [kind: 失敗の種類],
//   戻り値: [name: 英字の名前]
// }
std::string_view failure_kind_name(FailureKind kind);

// {
//   責務: [validate_failure_record: 失敗1件が schema の要件を満たすかを検査する],
//   処理: [1: ID・局面・手・ゲーム名の空を検査する] [2: severity と confidence の範囲を検査する]
//        [3: 難易度の範囲と、変異の親と区分の整合を検査する],
//   引数: [record: 検査する失敗],
//   戻り値: [],
//   エラー: [要件を満たさない場合 invalid_argument]
// }
void validate_failure_record(const FailureRecord& record);

// {
//   責務: [assign_clusters: 失敗に原因クラスタIDを付け、クラスタの一覧を返す],
//   処理: [1: 全件を検査する] [2: ゲーム名・種類・原因タグ（整列済み）からクラスタIDを決める（FNV-1a の 16 進）]
//        [3: クラスタごとに所属IDと最大深刻度を集める] [4: クラスタIDの順に整列する],
//   引数: [records: 失敗の一覧（cluster_id を書き換える）],
//   戻り値: [clusters: クラスタの一覧],
//   エラー: [検査に失敗した場合 invalid_argument]
// }
std::vector<FailureCluster> assign_clusters(std::span<FailureRecord> records);

// {
//   責務: [classify_hard_negative: 失敗1件の難例の優先度を決める],
//   処理: [1: 失敗時の信頼度が高信頼の閾値以上なら highest を返す] [2: 難例の性質が1つ以上あれば high を返す]
//        [3: それ以外は normal を返す],
//   引数: [record: 失敗] [high_confidence: 高信頼の閾値（0以上1以下）],
//   戻り値: [priority: 優先度],
//   エラー: [閾値が範囲外なら invalid_argument]
// }
HardNegativePriority classify_hard_negative(const FailureRecord& record, double high_confidence);

// {
//   責務: [mine_hard_negatives: 失敗の一覧から難例を優先度の順に選ぶ],
//   処理: [1: 各失敗の優先度を決める] [2: 優先度、深刻度の大きい順、失敗IDの順に整列する] [3: 失敗IDの列を返す],
//   引数: [records: 失敗の一覧] [high_confidence: 高信頼の閾値],
//   戻り値: [ids: 優先順に並べた失敗ID],
//   エラー: [閾値が範囲外なら invalid_argument]
// }
std::vector<std::string> mine_hard_negatives(std::span<const FailureRecord> records, double high_confidence);

// {
//   責務: [split_of_parent: 親の失敗IDから区分を決める（同じ親の変種は同じ区分になる）],
//   処理: [1: 親IDの FNV-1a の値を 5 で割った余りを求める] [2: 0 なら heldout、それ以外は training を返す],
//   引数: [parent_id: 親の失敗ID],
//   戻り値: [split: 区分],
//   エラー: [なし]
// }
SplitKind split_of_parent(std::string_view parent_id);

// {
//   責務: [MutationCandidate: 合法手から作った変異局面の候補（Core 側が作って渡す）を表す],
//   フィールド: [state: 変異後の局面] [move: 変異で加えた手] [mutation_tag: 変異の種類（近傍・対称・構成変更など）]
// }
struct MutationCandidate {
    std::string state;
    std::string move;
    std::string mutation_tag;
};

// {
//   責務: [generate_adversarial_variants: 失敗局面から変異の子を作る（親単位で区分し、同じ局面は1回だけ残す）],
//   処理: [1: 親を検査する] [2: 候補を順に見て、親と同じ局面・既出の局面を除く] [3: 子の失敗IDを親ID＋連番で付ける]
//        [4: 区分を親から決め、生成元を mutation にする],
//   引数: [parent: 親の失敗] [candidates: 変異局面の候補],
//   戻り値: [children: 変異の子の失敗],
//   エラー: [親が不正なら invalid_argument]
// }
std::vector<FailureRecord> generate_adversarial_variants(const FailureRecord& parent,
                                                         std::span<const MutationCandidate> candidates);

// {
//   責務: [validate_exploiter: 一時的な敵の仕様が要件を満たすかを検査する],
//   処理: [1: ID と相手の空を検査する] [2: 生存世代数が 1 以上かを検査する],
//   引数: [spec: 検査する仕様],
//   戻り値: [],
//   エラー: [要件を満たさない場合 invalid_argument]
// }
void validate_exploiter(const ExploiterSpec& spec);

// {
//   責務: [may_join_league: 一時的な敵を公式リーグへ入れてよいかを決める（承認がない限り入れない）],
//   処理: [1: 仕様を検査する] [2: promoted が真の時だけ true を返す],
//   引数: [spec: 一時的な敵の仕様],
//   戻り値: [allowed: 公式リーグへ入れてよいか],
//   エラー: [仕様が不正なら invalid_argument]
// }
bool may_join_league(const ExploiterSpec& spec);

// {
//   責務: [validate_tuning: 数値の組が範囲と順序の要件を満たすかを検査する],
//   処理: [1: 各比率と閾値が有限かつ範囲内かを検査する] [2: 下限の和が1未満で、上限の順序が正しいかを検査する]
//        [3: 難易度の閾値の順序と上限を検査する],
//   引数: [tuning: 検査する数値],
//   戻り値: [],
//   エラー: [要件を満たさない場合 invalid_argument]
// }
void validate_tuning(const CurriculumTuning& tuning);

// {
//   責務: [compute_curriculum_mix: 成功率から1回の学習バッチの比率を決める（学習の結果で数値は変えない）],
//   処理: [1: 数値を検査する] [2: 敵対的比率を基準と成功率の一次式で求め、上下限で挟む]
//        [3: 残りを固定の配分で分け、通常リプレイと監査には下限を置く] [4: 合計が1になることを確かめる],
//   引数: [success_rate: 直近の成功率（0以上1以下）] [tuning: 数値],
//   戻り値: [mix: 供給元の比率],
//   エラー: [成功率や数値が不正なら invalid_argument]
// }
CurriculumMix compute_curriculum_mix(double success_rate, const CurriculumTuning& tuning);

// {
//   責務: [next_difficulty: 成功率から次の難易度を決める],
//   処理: [1: 成功率を検査する] [2: 成功率が上の閾値以上なら1つ上げる] [3: 下の閾値未満なら1つ下げる]
//        [4: 0 以上、上限以下に収める],
//   引数: [current: 現在の難易度] [success_rate: 成功率] [tuning: 数値],
//   戻り値: [difficulty: 次の難易度],
//   エラー: [成功率や数値が不正なら invalid_argument]
// }
int next_difficulty(int current, double success_rate, const CurriculumTuning& tuning);

// {
//   責務: [check_regression: 克服済みの失敗が再発していないかを検査する],
//   処理: [1: 各回帰項目の結果を探す（無ければ拒否）] [2: 再発（克服できなかった）の一覧を作る]
//        [3: 忘却率を再発数÷件数で求め、上限と比べて警告を決める],
//   引数: [entries: 回帰項目] [overcome: 失敗ID から、今回克服できたかへの対応] [max_forgetting_rate: 忘却率の上限],
//   戻り値: [report: 回帰検査の結果],
//   エラー: [結果が無い項目、または範囲外の上限は invalid_argument]
// }
RegressionReport check_regression(std::span<const RegressionEntry> entries, const std::map<std::string, bool>& overcome,
                                  double max_forgetting_rate);

// {
//   責務: [evaluate_generalization_gate: 5 項目すべてを通ったときだけ昇格を許す],
//   処理: [1: 各項目の対局数が最小数以上かを見る] [2: 項目ごとに勝率の下限と比べる]
//        [3: 不合格の項目名を集め、1つも無ければ昇格とする],
//   引数: [input: 対局結果] [thresholds: 合格条件],
//   戻り値: [decision: 昇格判定],
//   エラー: [勝率や閾値が範囲外なら invalid_argument]
// }
GateDecision evaluate_generalization_gate(const GateInput& input, const GateThresholds& thresholds);

// {
//   責務: [decide_ab: リーグ A/B の結果から候補を採用するかを決める（勝率が基準を下回る改善は採らない）],
//   処理: [1: 両方の対局数が最小数以上かを見る] [2: 候補の勝率が基準以上かを見る] [3: 一般化検査が昇格かを見る]
//        [4: すべて満たす時だけ採用する],
//   引数: [candidate: 候補の勝敗] [baseline: 基準の勝敗] [gate: 一般化検査の判定] [min_games: 最小対局数],
//   戻り値: [decision: 採否と理由],
//   エラー: [勝数が対局数を超える場合 invalid_argument]
// }
AbDecision decide_ab(MatchTally candidate, MatchTally baseline, const GateDecision& gate, std::size_t min_games);

// {
//   責務: [apply_manual_tuning: 学習する AI の数値を、人が承認した A/B の採用結果があるときだけ更新する],
//   処理: [1: 登録情報が学習する AI か検査する] [2: 数値を検査する] [3: 採用されていなければ現在の数値を返す]
//        [4: 採用されていれば提案の数値を返す（自動では呼ばれない）],
//   引数: [manifest: 公式 AI の登録情報] [current: 現在の数値] [proposed: 提案の数値] [decision: A/B の採否],
//   戻り値: [tuning: 更新後の数値],
//   エラー: [学習しない AI、数値が不正な場合 invalid_argument]
// }
CurriculumTuning apply_manual_tuning(const OfficialAiManifest& manifest, const CurriculumTuning& current,
                                     const CurriculumTuning& proposed, const AbDecision& decision);

// {
//   責務: [validate_manifest: 公式 AI の登録情報が必要な項目を持つかを検査する],
//   処理: [1: ID・表示名・親 Issue・基礎部品の空を検査する],
//   引数: [manifest: 検査する登録情報],
//   戻り値: [],
//   エラー: [空の項目がある場合 invalid_argument]
// }
void validate_manifest(const OfficialAiManifest& manifest);

// {
//   責務: [fnv1a_hex: 文字列の FNV-1a 64bit ハッシュを 16 進の文字列にする（版と内容の識別用）],
//   処理: [1: バイト列に FNV-1a を適用する] [2: 16 桁の 16 進で返す],
//   引数: [text: 対象の文字列],
//   戻り値: [hex: 16 桁の 16 進],
//   エラー: [なし]
// }
std::string fnv1a_hex(std::string_view text);

// {
//   責務: [tuning_hash: 数値の組から設定の版のハッシュを作る（同じ数値なら同じ値）],
//   処理: [1: 数値を固定の書式の文字列に並べる] [2: fnv1a_hex で変換する],
//   引数: [tuning: 数値],
//   戻り値: [hash: 設定の版のハッシュ],
//   エラー: [なし]
// }
std::string tuning_hash(const CurriculumTuning& tuning);

// {
//   責務: [build_expert_feedback: 現在局面について、賢者メリースライムへ返す失敗情報を作る],
//   処理: [1: 局面が完全に一致する失敗を集める] [2: 類似度は一致の有無（1 か 0）とする]
//        [3: 署名・最大の信頼度を集める] [4: 再発した失敗の警告を集める],
//   引数: [query_state: 現在局面] [records: 失敗の一覧],
//   戻り値: [feedback: Expert へ返す情報],
//   エラー: [なし]
// }
ExpertFeedback build_expert_feedback(std::string_view query_state, std::span<const FailureRecord> records);

// {
//   責務: [select_artifacts: 受け取る側の方針に合う生成物を選び、適用する重みを付ける],
//   処理: [1: 方針の重みを検査する] [2: 生成物の ID の重複を拒否する] [3: 方針の種類に合うものだけを残す]
//        [4: ID の順に整列して返す],
//   引数: [artifacts: 共有された生成物] [policy: 受け取る側の方針],
//   戻り値: [applied: 適用する生成物と重み],
//   エラー: [重みが範囲外、ID が重複する場合 invalid_argument]
// }
std::vector<AppliedArtifact> select_artifacts(std::span<const TrainingArtifact> artifacts,
                                              const ConsumerPolicy& policy);

} // namespace kadoka::training_center
