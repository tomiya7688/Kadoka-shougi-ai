#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace kadoka::yuna {

// {
//   責務: [Visibility: 特徴量と目標が学習・本番のどこで見えてよいかを表す。Studentへ渡せるのはDeployVisibleだけ],
//   値: [
//     DeployVisible: 本番で合法に観測できる,
//     TrainPrivileged: 学習時の教師だけが見られる,
//     PostGameOnly: 対局終了後の結果だけが見られる,
//     TeacherInternal: 教師の内部値,
//     TargetOnly: 蒸留目標・評価専用
//   ]
// }
enum class Visibility { DeployVisible, TrainPrivileged, PostGameOnly, TeacherInternal, TargetOnly };

// {
//   責務: [visibility_name: 可視性の識別名を返す],
//   処理: [1: 列挙値に対応する英字の名前を返す],
//   引数: [visibility: 対象の可視性],
//   戻り値: [英字の識別名]
// }
std::string visibility_name(Visibility visibility);

// {
//   責務: [FeatureVector: 可視性をコンパイル時の型へ刻んだ数値特徴量ベクトル],
//   フィールド: [
//     visibility: 型ごとの可視性（定数）,
//     values: 数値特徴量
//   ]
// }
template <Visibility V> struct FeatureVector {
    static constexpr Visibility visibility = V;
    std::vector<double> values;
};

// 本番で観測できる特徴量（Studentの入力に使える唯一の型）。
using DeployFeatures = FeatureVector<Visibility::DeployVisible>;
// 学習時だけ教師が見られる隠し情報。
using PrivilegedFeatures = FeatureVector<Visibility::TrainPrivileged>;
// 対局終了後の再解析値。
using PostGameFeatures = FeatureVector<Visibility::PostGameOnly>;

// {
//   責務: [StudentInput: Studentが受け取れる唯一の入力。DeployFeaturesだけで構成し、他の可視性の型からは変換できない],
//   フィールド: [
//     position: 局面の本番観測,
//     candidates: 合法手ごとの本番観測（手の順序は候補の順序に一致）
//   ]
// }
struct StudentInput {
    DeployFeatures position;
    std::vector<DeployFeatures> candidates;
};

// {
//   責務: [FeatureSpec: 特徴量の名前と可視性を結び付けて検査可能にする],
//   フィールド: [
//     name: 特徴量名,
//     visibility: 可視性
//   ]
// }
struct FeatureSpec {
    std::string name;
    Visibility visibility = Visibility::TargetOnly;
};

// {
//   責務: [ModelSignature: 学習済みStudentの入力仕様。本番入力の宣言だけを持つ],
//   フィールド: [
//     schema_version: 入力スキーマの版,
//     inputs: 入力特徴量の宣言
//   ]
// }
struct ModelSignature {
    std::string schema_version;
    std::vector<FeatureSpec> inputs;
};

// {
//   責務: [TeacherTarget: 教師が合議して作る蒸留目標。隠し情報そのものではなく判断の目標を持つ],
//   フィールド: [
//     soft_policy: 候補ごとの確率分布（合計1）,
//     value: 局面の評価（-1から1）,
//     weight: 学習時の信頼度重み（0より大きく1以下）,
//     disagreement: 教師間の不一致（0以上）,
//     provenance: 使った教師の識別子
//   ]
// }
struct TeacherTarget {
    std::vector<double> soft_policy;
    double value = 0.0;
    double weight = 1.0;
    double disagreement = 0.0;
    std::vector<std::string> provenance;
};

// {
//   責務: [TeacherSample: 1局面の学習用データを可視性ごとに分けて保持する],
//   フィールド: [
//     deploy_position: 本番観測の局面,
//     deploy_candidates: 本番観測の合法手,
//     privileged_position: 学習時だけの局面情報,
//     privileged_candidates: 学習時だけの合法手情報,
//     post_game_candidates: 対局後の再解析値（合法手ごと、values[0]が再解析評価）,
//     noise_seed: 教師内部の決定論的ノイズ種（TEACHER_INTERNAL）,
//     evaluation_truth: 評価専用の真の評価（TARGET_ONLY。学習入力には使わない）
//   ]
// }
struct TeacherSample {
    DeployFeatures deploy_position;
    std::vector<DeployFeatures> deploy_candidates;
    PrivilegedFeatures privileged_position;
    std::vector<PrivilegedFeatures> privileged_candidates;
    std::vector<PostGameFeatures> post_game_candidates;
    std::uint64_t noise_seed = 0;
    std::vector<double> evaluation_truth;
};

// {
//   責務: [DistillSample: Studentの学習1件。入力と目標だけを持ち、privileged列を含まない],
//   フィールド: [
//     input: 本番入力,
//     target: 教師の蒸留目標
//   ]
// }
struct DistillSample {
    StudentInput input;
    TeacherTarget target;
};

// {
//   責務: [TeacherConfig: 教師の合議と目標生成の数値。初期値は#316の仮設定で、リーグ結果から手動で更新する],
//   フィールド: [
//     temperature: 目標分布の温度（正の値）,
//     deep_noise: 深い探索の誤差幅（#316 初期値）,
//     expert_noise: 専門家の誤差幅（#316 初期値）,
//     shallow_noise: 本番のみの弱い評価の誤差幅（#316 初期値）,
//     disagreement_scale: 不一致から信頼度重みを下げる係数（#316 初期値）,
//     deep_strength: 深い探索の合議重み（#316 初期値）,
//     expert_strength: 専門家の合議重み（#316 初期値）,
//     reanalysis_strength: 対局後再解析の合議重み（#316 初期値）,
//     shallow_strength: 本番のみの弱い評価の合議重み（#316 初期値）
//   ]
// }
struct TeacherConfig {
    double temperature = 1.0;
    double deep_noise = 0.05;
    double expert_noise = 0.3;
    double shallow_noise = 0.8;
    double disagreement_scale = 2.0;
    double deep_strength = 1.0;
    double expert_strength = 0.8;
    double reanalysis_strength = 1.0;
    double shallow_strength = 0.3;
};

// {
//   責務: [StudentConfig: Studentの学習と不確かさ判定の数値。初期値は#316の仮設定で、リーグ結果から手動で更新する],
//   フィールド: [
//     learning_rate: SGDの学習率（正の値・#316 初期値）,
//     epochs: 学習の反復回数（0以上・#316 初期値）,
//     value_weight: 価値損失の重み（0以上・#316 初期値）,
//     uncertainty_threshold: 不確かさがこの値を超えたら上位Expertへ回す（0から1・#316 初期値）
//   ]
// }
struct StudentConfig {
    double learning_rate = 0.05;
    std::size_t epochs = 200;
    double value_weight = 0.5;
    double uncertainty_threshold = 0.5;
};

// {
//   責務: [StudentOutput: Studentの出力。賢者メリースライムのExpert I/Fとして、判断と根拠の自己申告を返す],
//   フィールド: [
//     policy: 候補ごとの確率分布,
//     value: 局面の評価（-1から1）,
//     confidence: 信頼度（0から1）,
//     uncertainty: 不確かさ（0から1、正規化エントロピー）,
//     needs_stronger_expert: 不確かさが閾値を超えたか,
//     provenance: 蒸留に使った教師の識別子,
//     teacher_gap_estimate: 学習時の教師とStudentの平均KL（教師との差の見積もり）
//   ]
// }
struct StudentOutput {
    std::vector<double> policy;
    double value = 0.0;
    double confidence = 0.0;
    double uncertainty = 0.0;
    bool needs_stronger_expert = false;
    std::vector<std::string> provenance;
    double teacher_gap_estimate = 0.0;
};

// {
//   責務: [StudentModel: 本番入力だけで方策と価値を返す学習済みモデル（線形の方策・価値ヘッド）],
//   フィールド: [
//     signature: 本番入力の仕様,
//     policy_weights: 方策の重み（本番特徴量の次元と一致）,
//     value_weights: 価値の重み（本番局面特徴量の次元と一致）,
//     provenance: 蒸留に使った教師の識別子,
//     teacher_gap_estimate: 学習時の平均KL,
//     uncertainty_threshold: 上位Expertへ回す不確かさの閾値
//   ]
// }
struct StudentModel {
    ModelSignature signature;
    std::vector<double> policy_weights;
    std::vector<double> value_weights;
    std::vector<std::string> provenance;
    double teacher_gap_estimate = 0.0;
    double uncertainty_threshold = 0.5;

    // {
    //   責務: [predict: 本番入力から方策・価値・不確かさを計算する],
    //   処理: [
    //     1: 入力の次元と有限性を検証する,
    //     2: 合法手ごとの線形スコアをsoftmaxで確率にする,
    //     3: 局面の線形値をtanhで-1から1にする,
    //     4: 正規化エントロピーから不確かさと信頼度を求める
    //   ],
    //   引数: [input: 本番入力だけを持つStudentInput],
    //   戻り値: [StudentOutput: 方策・価値・根拠],
    //   エラー: [次元不一致・空の合法手・非有限値はstd::invalid_argument]
    // }
    [[nodiscard]] StudentOutput predict(const StudentInput& input) const;
};

// {
//   責務: [visibility_violations: 本番特徴量の名前に、特権情報を示す禁止接頭辞があるかを返す],
//   処理: [1: DeployVisibleの名前だけを調べる 2: 禁止接頭辞で始まる名前を集める],
//   引数: [specs: 検査対象の特徴量仕様],
//   戻り値: [禁止接頭辞を持つ本番特徴量名（空なら問題なし）]
// }
std::vector<std::string> visibility_violations(const std::vector<FeatureSpec>& specs);

// {
//   責務: [make_deploy_signature: 本番特徴量だけで構成した入力仕様を作る],
//   処理: [1: 次元分の本番特徴量を宣言する 2: 禁止名の検査を通す],
//   引数: [deploy_dim: 本番特徴量の次元（局面と候補で同じ次元とする）],
//   戻り値: [入力仕様],
//   エラー: [禁止名が含まれる場合はstd::invalid_argument]
// }
ModelSignature make_deploy_signature(std::size_t deploy_dim);

// {
//   責務: [make_student_input: 教師用の局面からStudentが受け取れる入力だけを取り出す],
//   処理: [1: 本番観測の局面と合法手だけをコピーする 2: 隠し情報・対局後情報には触れない],
//   引数: [sample: 元の学習データ],
//   戻り値: [本番入力だけを持つStudentInput]
// }
StudentInput make_student_input(const TeacherSample& sample);

// {
//   責務: [SyntheticConfig: 検証用の合成局面の形を定める],
//   フィールド: [
//     deploy_dim: 本番特徴量の次元,
//     hidden_dim: 隠し特徴量の次元,
//     candidate_count: 合法手の数,
//     reanalysis_noise: 対局後再解析の誤差幅
//   ]
// }
struct SyntheticConfig {
    std::size_t deploy_dim = 4;
    std::size_t hidden_dim = 3;
    std::size_t candidate_count = 6;
    double reanalysis_noise = 0.1;
};

// {
//   責務: [generate_synthetic_samples: 本番で見える部分と隠し部分を持つ合成局面を決定論的に作る],
//   処理: [
//     1: 乱数種から候補ごとの本番特徴量と隠し特徴量を作る,
//     2: 真の評価（本番特徴量と隠し特徴量の線形和）を評価専用に保存する,
//     3: 対局後の再解析値を真の評価に誤差を足して作る
//   ],
//   引数: [config: 合成局面の形] [seed: 乱数種] [count: 局面数],
//   戻り値: [TeacherSampleの列],
//   エラー: [次元や候補数が0の場合はstd::invalid_argument]
// }
std::vector<TeacherSample> generate_synthetic_samples(const SyntheticConfig& config, std::uint64_t seed,
                                                      std::size_t count);

// {
//   責務: [member_scores: 指定した教師の合法手ごとの評価を返す],
//   処理: [
//     1: deep_search は隠し情報を使う真の評価に誤差を足す,
//     2: expert_committee は隠し情報を使う別の誤差付き評価を返す,
//     3: post_game_reanalysis は対局後の再解析値を返す,
//     4: shallow_deploy は本番入力だけを使う弱い評価を返す
//   ],
//   引数: [sample: 局面] [member: 教師の識別子] [config: 誤差の設定],
//   戻り値: [合法手ごとの評価],
//   エラー: [未知の教師名はstd::invalid_argument]
// }
std::vector<double> member_scores(const TeacherSample& sample, std::string_view member, const TeacherConfig& config);

// {
//   責務: [build_teacher_target: 指定された教師の合議から蒸留目標を作る],
//   処理: [
//     1: 各教師の評価を強さの重みで平均する,
//     2: 教師間の不一致を重み付き分散から求める,
//     3: 平均評価をsoftmaxで方策分布にし、期待値を価値にする,
//     4: 不一致が大きいほど信頼度重みを下げる
//   ],
//   引数: [sample: 局面] [members: 使う教師の識別子（空不可）] [config: 教師の設定],
//   戻り値: [蒸留目標],
//   エラー: [入力不正や未知の教師名はstd::invalid_argument]
// }
TeacherTarget build_teacher_target(const TeacherSample& sample, const std::vector<std::string>& members,
                                   const TeacherConfig& config);

// {
//   責務: [build_deploy_dataset: 教師付きの局面から本番入力だけのデータを書き出す唯一の経路],
//   処理: [1: 各局面をmake_student_inputで本番入力に変換する 2: 指定教師の目標を作る],
//   引数: [samples: 教師用データ] [members: 使う教師] [config: 教師の設定],
//   戻り値: [Studentの学習データ],
//   エラー: [入力不正はstd::invalid_argument]
// }
std::vector<DistillSample> build_deploy_dataset(const std::vector<TeacherSample>& samples,
                                                const std::vector<std::string>& members, const TeacherConfig& config);

// {
//   責務: [validate_student_config: Studentの数値設定が有効かを確認する],
//   処理: [1: 学習率・重み・閾値の範囲を検査する],
//   引数: [config: 検査対象],
//   戻り値: [],
//   エラー: [範囲外はstd::invalid_argument]
// }
void validate_student_config(const StudentConfig& config);

// {
//   責務: [train_student: 本番入力と教師目標からStudentを蒸留する],
//   処理: [
//     1: 学習データと設定を検査し、入力仕様を作る,
//     2: 合法手ごとにsoftmax方策のKL勾配で重みを更新する,
//     3: 局面の価値を教師の価値へ回帰する,
//     4: 学習後の平均KLを教師との差の見積もりとして保存する
//   ],
//   引数: [data: 本番入力と目標の列] [config: 学習設定] [provenance: 教師の識別子],
//   戻り値: [学習済みStudentModel],
//   エラー: [空のデータ・次元不一致・不正設定はstd::invalid_argument]
// }
StudentModel train_student(const std::vector<DistillSample>& data, const StudentConfig& config,
                           const std::vector<std::string>& provenance);

// {
//   責務: [LeakageReport: 漏洩検査の結果を保持する],
//   フィールド: [
//     checked: 検査した局面数,
//     failed: 不一致（漏洩の疑い）の数,
//     first_failed_index: 最初に不一致となった局面の番号
//   ]
// }
struct LeakageReport {
    std::size_t checked = 0;
    std::size_t failed = 0;
    std::optional<std::size_t> first_failed_index;

    // {
    //   責務: [passed: 不一致が無ければ合格とする],
    //   処理: [1: failedが0か判定する],
    //   引数: [],
    //   戻り値: [合格ならtrue]
    // }
    [[nodiscard]] bool passed() const {
        return failed == 0;
    }
};

// 局面1件から出力を得る関数（検査対象のパイプライン）。
using Predictor = std::function<StudentOutput(const TeacherSample&)>;

// {
//   責務: [audit_leakage: 隠し情報・対局後情報を乱数化しても出力が変わらないかを検査する],
//   処理: [
//     1: 元の局面で出力を得る,
//     2: 隠し・対局後・評価専用の値を乱数化した局面で出力を得て比べる,
//     3: 逆順に呼んでも同じ出力になるか（キャッシュ汚染）を比べる
//   ],
//   引数: [predictor: 検査対象] [samples: 局面の列] [seed: 乱数化の種],
//   戻り値: [LeakageReport],
//   エラー: [なし（不一致は報告に入る）]
// }
LeakageReport audit_leakage(const Predictor& predictor, const std::vector<TeacherSample>& samples, std::uint64_t seed);

// {
//   責務: [evaluate_truth_kl: 学習済みStudentの方策と評価専用の真の分布とのKLを返す],
//   処理: [1: 真の評価をsoftmaxにする 2: 各局面のKLの平均を取る],
//   引数: [model: 評価対象] [samples: 評価局面] [temperature: 分布の温度],
//   戻り値: [平均KL（0以上）],
//   エラー: [不正入力はstd::invalid_argument]
// }
double evaluate_truth_kl(const StudentModel& model, const std::vector<TeacherSample>& samples, double temperature);

// {
//   責務: [AblationRow: 1つの教師構成で学習した結果を保持する],
//   フィールド: [
//     name: 構成名,
//     members: 使った教師,
//     baseline: 本番のみの比較対象か,
//     heldout_kl: 未学習局面での真の分布とのKL,
//     heldout_top1: 最善手（真の評価の最大）と方策の最大が一致する割合
//   ]
// }
struct AblationRow {
    std::string name;
    std::vector<std::string> members;
    bool baseline = false;
    double heldout_kl = 0.0;
    double heldout_top1 = 0.0;
};

// {
//   責務: [AblationReport: 寄与の分離結果と同一本番計算量の強度判定を保持する],
//   フィールド: [
//     rows: 構成ごとの結果,
//     strength_gate_passed: 総合教師のKLが本番のみ比較対象より小さいか
//   ]
// }
struct AblationReport {
    std::vector<AblationRow> rows;
    bool strength_gate_passed = false;
};

// {
//   責務: [run_ablation: 教師構成ごとにStudentを同じ設定で学習し、未学習局面で比べる],
//   処理: [
//     1: deep_only、committee_only、post_game_only、combined、本番のみ比較対象の教師で学習する,
//     2: 未学習局面で真の分布とのKLと最善手一致率を測る,
//     3: combinedのKLが本番のみ比較対象より小さいかを判定する
//   ],
//   引数: [train: 学習局面] [test: 未学習局面] [teacher: 教師設定] [student: 学習設定],
//   戻り値: [AblationReport],
//   エラー: [入力不正はstd::invalid_argument]
// }
AblationReport run_ablation(const std::vector<TeacherSample>& train, const std::vector<TeacherSample>& test,
                            const TeacherConfig& teacher, const StudentConfig& student);

} // namespace kadoka::yuna
