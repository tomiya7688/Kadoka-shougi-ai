#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::yuna {

/* {"責務": "Visibility: 特徴量・targetが本番推論でどこまで観測可能かを示す可視性クラス", "フィールド": {"deploy_visible": "本番で観測可能", "train_privileged": "学習時だけ使える特権情報", "post_game_only": "対局終了後にだけ分かる情報", "teacher_internal": "Teacher内部の計算結果", "target_only": "学習targetとしてだけ使う値"}} */
enum class Visibility : std::uint8_t {
    deploy_visible = 0,
    train_privileged = 1,
    post_game_only = 2,
    teacher_internal = 3,
    target_only = 4
};

/* {"責務": "TaggedField: 名前・可視性・数値列を持つ1つの入力要素を表す", "フィールド": {"name": "要素名", "visibility": "可視性クラス", "values": "数値列"}} */
struct TaggedField {
    std::string name;
    Visibility visibility = Visibility::deploy_visible;
    std::vector<double> values;
};

/* {"責務": "FieldSpec: DeploySchema が要求する1要素の名前と長さを表す", "フィールド": {"name": "要素名", "size": "要素の数値の個数"}} */
struct FieldSpec {
    std::string name;
    std::size_t size = 0;
};

/* {"責務": "DeploySchema: 本番モデルが受け取る入力の形（要素の順序・名前・長さ）を表す。モデル署名に相当する", "フィールド": {"version": "スキーマの版", "fields": "順序付きの要素仕様"}} */
struct DeploySchema {
    int version = 1;
    std::vector<FieldSpec> fields;
};

/* {"責務": "DeployInput: 本番推論へ渡せる入力を表す。DEPLOY_VISIBLE 以外の要素を保持できない", "フィールド": {"fields_": "bind_deploy_input で検証済みの要素"}, "補足": "コンストラクタは非公開で、bind_deploy_input だけが生成できる。Student の入力境界はこの型で遮断する"} */
class DeployInput {
  public:
    /* {"責務": "fields: 検証済みの要素一覧を返す", "処理": ["1: 内部の要素への参照を返す"], "引数": {}, "戻り値": {"fields": "要素一覧（すべて deploy_visible）"}, "副作用": "なし"} */
    const std::vector<TaggedField>& fields() const noexcept;

    /* {"責務": "flatten: 全要素の数値を要素順に連結する", "処理": ["1: 要素の順に値を追加する"], "引数": {}, "戻り値": {"values": "連結した数値列"}, "副作用": "なし"} */
    std::vector<double> flatten() const;

  private:
    friend DeployInput bind_deploy_input(const DeploySchema& schema, const std::vector<TaggedField>& fields);

    /* {"責務": "DeployInput: 検証済みの要素から入力を作る（非公開）", "処理": ["1: 要素を保持する"], "引数": {"fields": "検証済みの要素一覧"}, "戻り値": {}, "副作用": "なし"} */
    explicit DeployInput(std::vector<TaggedField> fields);

    std::vector<TaggedField> fields_;
};

/* {"責務": "TeacherTarget: Teacher が出す判断 target（単一の best move ではなく分布・価値・信頼度）を表す", "フィールド": {"soft_policy": "候補手の確率分布（合計1）", "value": "手番視点の評価値（-1から1）", "wdl": "勝・分・負の確率（合計1）", "confidence": "Teacher の信頼度（0から1）", "disagreement": "Teacher 間の不一致の大きさ（0以上）"}} */
struct TeacherTarget {
    std::vector<double> soft_policy;
    double value = 0.0;
    std::array<double, 3> wdl{1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    double confidence = 1.0;
    double disagreement = 0.0;
};

/* {"責務": "SampleMetadata: 学習サンプルの来歴と版を表す（privileged の値は含めない）", "フィールド": {"privilege_schema_version": "可視性スキーマの版", "teacher_id": "主 Teacher の識別子", "teacher_compute": "Teacher の計算量（呼び出し側が決める単位）", "provenance": "生成元と relabel の履歴"}} */
struct SampleMetadata {
    int privilege_schema_version = 1;
    std::string teacher_id;
    double teacher_compute = 0.0;
    std::vector<std::string> provenance;
};

/* {"責務": "PrivilegedSample: 可視性タグ付きの入力、判断 target、来歴を1局面分まとめる", "フィールド": {"fields": "可視性タグ付きの入力要素", "target": "Teacher の判断 target", "metadata": "来歴"}} */
struct PrivilegedSample {
    std::vector<TaggedField> fields;
    TeacherTarget target;
    SampleMetadata metadata;
};

/* {"責務": "DeployRecord: 本番のみの入力と Student 向け target の組を表す。特権要素は含まない", "フィールド": {"input": "本番入力", "target": "Student が学習する target", "provenance": "来歴"}} */
struct DeployRecord {
    DeployInput input;
    TeacherTarget target;
    std::vector<std::string> provenance;
};

/* {"責務": "DeployDataset: 本番専用に書き出したデータセットを表す", "フィールド": {"schema": "入力の形", "records": "本番専用レコード", "dropped_fields": "除外した非本番要素の個数"}} */
struct DeployDataset {
    DeploySchema schema;
    std::vector<DeployRecord> records;
    std::size_t dropped_fields = 0;
};

/* {"責務": "StudentOutput: Student が返す結果（policy/value、信頼度、来歴、Teacher との差の見積もり）", "フィールド": {"policy": "候補手の確率分布", "value": "評価値", "confidence": "Student の信頼度（0から1）", "uncertainty": "正規化したエントロピー（0から1）", "teacher_provenance": "蒸留元の来歴", "teacher_student_gap": "Teacher と Student の差の見積もり（0以上）", "needs_stronger_expert": "上位 Expert への委譲を推奨するか"}} */
struct StudentOutput {
    std::vector<double> policy;
    double value = 0.0;
    double confidence = 0.0;
    double uncertainty = 0.0;
    std::string teacher_provenance;
    double teacher_student_gap = 0.0;
    bool needs_stronger_expert = false;
};

/* {"責務": "StudentModel: 本番専用の推論器の署名。入力は DeployInput だけを受け取る", "処理": ["1: schema で受け取れる入力の形を公開する", "2: DeployInput だけから推論する"], "引数": {}, "戻り値": {"schema": "入力の形", "output": "推論結果"}, "副作用": "なし"} */
class StudentModel {
  public:
    virtual ~StudentModel() = default;
    virtual DeploySchema schema() const = 0;
    virtual StudentOutput infer(const DeployInput& input) const = 0;
};

/* {"責務": "ExpertAdvice: 上位 Expert（賢者メリースライム等）の助言を表す", "フィールド": {"expert_id": "Expert の識別子", "policy": "候補手の確率分布", "value": "評価値", "confidence": "信頼度"}} */
struct ExpertAdvice {
    std::string expert_id;
    std::vector<double> policy;
    double value = 0.0;
    double confidence = 0.0;
};

/* {"責務": "ExpertPort: 上位 Expert を呼ぶ交換可能な I/F。入力は本番入力だけに限る", "処理": ["1: DeployInput から助言を返す"], "引数": {"input": "本番入力"}, "戻り値": {"advice": "Expert の助言"}, "副作用": "実装依存"} */
class ExpertPort {
  public:
    virtual ~ExpertPort() = default;
    virtual ExpertAdvice advise(const DeployInput& input) const = 0;
};

/* {"責務": "TeacherVote: 合議に参加する1 Teacher の出力と重みの材料を表す", "フィールド": {"teacher_id": "Teacher の識別子", "target": "判断 target", "calibration": "較正度（0から1）", "historical_strength": "過去の強さの重み（0以上）", "domain_specialization": "局面領域への適合（0以上）", "search_budget": "探索量（記録用。重みには使わない。#316 で実測後に決める）"}} */
struct TeacherVote {
    std::string teacher_id;
    TeacherTarget target;
    double calibration = 1.0;
    double historical_strength = 1.0;
    double domain_specialization = 1.0;
    double search_budget = 0.0;
};

/* {"責務": "HiddenStateSample: 観測と整合する hidden state の1標本と Teacher の判断を表す", "フィールド": {"target": "その標本での Teacher の判断", "weight": "標本の重み（0以上）", "consistent_with_observation": "公開情報と整合するか"}} */
struct HiddenStateSample {
    TeacherTarget target;
    double weight = 1.0;
    bool consistent_with_observation = true;
};

/* {"責務": "CurriculumStage: 教師と生徒の能力差に応じて段階的に与える target の上限を表す", "フィールド": {"stage": "段階番号", "max_difficulty": "この段階で許す難しさの上限"}} */
struct CurriculumStage {
    std::size_t stage = 0;
    double max_difficulty = 0.0;
};

/* {"責務": "AblationEntry: 特権の組み合わせ1つの Elo と教師の計算量を表す", "フィールド": {"name": "構成名", "elo": "同一条件での Elo", "teacher_compute_hours": "教師の計算時間（時間）"}} */
struct AblationEntry {
    std::string name;
    double elo = 0.0;
    double teacher_compute_hours = 0.0;
};

/* {"責務": "AblationRow: 特権の寄与1行（Elo の増分と teacher-hour あたりの増分）を表す", "フィールド": {"name": "構成名", "elo_gain": "基準からの Elo 増分", "gain_per_teacher_hour": "teacher-hour あたりの増分"}} */
struct AblationRow {
    std::string name;
    double elo_gain = 0.0;
    double gain_per_teacher_hour = 0.0;
};

/* {"責務": "GateInput: 同一の本番計算量での強さ判定に必要な実測値と閾値を表す", "フィールド": {"student_elo": "Student の Elo", "baseline_elo": "同じ本番計算量の基準 AI の Elo", "student_latency_ms": "Student の推論時間", "baseline_latency_ms": "基準 AI の推論時間", "deploy_latency_budget_ms": "本番の時間上限", "min_elo_gain": "合格に必要な Elo 増分の下限", "leakage_passed": "リーク検査の合否"}} */
struct GateInput {
    double student_elo = 0.0;
    double baseline_elo = 0.0;
    double student_latency_ms = 0.0;
    double baseline_latency_ms = 0.0;
    double deploy_latency_budget_ms = 0.0;
    double min_elo_gain = 0.0;
    bool leakage_passed = false;
};

/* {"責務": "GateResult: 強さ判定の合否と理由を表す", "フィールド": {"passed": "合格か", "reason": "不合格の理由（合格時は空）"}} */
struct GateResult {
    bool passed = false;
    std::string reason;
};

/* {"責務": "LeakageReport: リーク検査の結果を表す", "フィールド": {"passed": "漏洩が見つからなかったか", "leaking_visibilities": "出力が変化した可視性クラスの名前", "trials": "試行回数"}} */
struct LeakageReport {
    bool passed = true;
    std::vector<std::string> leaking_visibilities;
    std::size_t trials = 0;
};

/* {"責務": "RawPredictor: 全要素（非本番要素を含む）を受け取って出力を返す推論関数。リーク検査の対象", "処理": ["1: 与えられた全要素から出力を作る"], "引数": {"all_fields": "可視性タグ付きの全要素"}, "戻り値": {"output": "出力の数値列"}} */
using RawPredictor = std::function<std::vector<double>(const std::vector<TaggedField>& all_fields)>;

/* {"責務": "OfficialAiManifest: 公式 AI の manifest を表す。Technique ID と Official AI ID を分けて持つ", "フィールド": {"official_id": "公式 AI の ID", "display_name": "表示名", "technique_ids": "使う Technique ID の一覧", "issue": "対応 Issue 番号"}} */
struct OfficialAiManifest {
    std::string official_id;
    std::string display_name;
    std::vector<std::string> technique_ids;
    int issue = 0;
};

/* {"責務": "bind_deploy_input: 要素をスキーマへ照合し、本番入力を作る。非本番要素は拒否する", "処理": ["1: 要素数と順序と名前を照合する", "2: 各要素が deploy_visible かを検査する", "3: 長さと数値の有限性を検査する"], "引数": {"schema": "入力の形", "fields": "与える要素一覧"}, "戻り値": {"input": "検証済みの本番入力"}, "エラー": "非本番要素・名前や長さの不一致・非有限値は invalid_argument"} */
DeployInput bind_deploy_input(const DeploySchema& schema, const std::vector<TaggedField>& fields);

/* {"責務": "visibility_name: 可視性クラスを保存形式の文字列へ変換する", "処理": ["1: 列挙値に対応する名前を返す"], "引数": {"visibility": "可視性クラス"}, "戻り値": {"name": "大文字の名前（DEPLOY_VISIBLE など）"}, "副作用": "なし"} */
std::string visibility_name(Visibility visibility);

/* {"責務": "validate_target: target の確率分布・範囲・有限性を検査する", "処理": ["1: policy の合計と非負を検査する", "2: wdl の合計と非負を検査する", "3: value・confidence・disagreement の範囲を検査する"], "引数": {"target": "検査する target"}, "戻り値": {}, "エラー": "不正なら invalid_argument"} */
void validate_target(const TeacherTarget& target);

/* {"責務": "normalized_entropy: 確率分布のエントロピーを候補数で正規化する", "処理": ["1: 各確率の -p log p を合計する", "2: log(候補数) で割る"], "引数": {"distribution": "確率分布"}, "戻り値": {"entropy": "0から1の値（候補数が1以下なら0）"}, "エラー": "負・非有限・合計が1でない分布は invalid_argument"} */
double normalized_entropy(const std::vector<double>& distribution);

/* {"責務": "policy_kl: 教師分布から生徒分布への KL 発散を計算する", "処理": ["1: 両分布の形と値を検査する", "2: 生徒側を下限で丸めて sum p log(p/q) を計算する"], "引数": {"teacher": "教師の分布", "student": "生徒の分布"}, "戻り値": {"kl": "0以上の KL 発散"}, "エラー": "形の不一致や不正な分布は invalid_argument"} */
double policy_kl(const std::vector<double>& teacher, const std::vector<double>& student);

/* {"責務": "confidence_weight: Teacher の信頼度と不一致から蒸留の重みを決める", "処理": ["1: 信頼度を不一致で割り引く（confidence / (1 + disagreement)）"], "引数": {"target": "判断 target"}, "戻り値": {"weight": "0以上の重み"}, "副作用": "なし"} */
double confidence_weight(const TeacherTarget& target);

/* {"責務": "distillation_loss: 教師 target と生徒出力の損失を、policy KL と value 二乗誤差の重み付き和で計算する", "処理": ["1: target を検査する", "2: policy KL と value の二乗誤差を計算する", "3: confidence_weight を掛けて合計する"], "引数": {"target": "教師 target", "student": "生徒出力", "policy_weight": "KL の係数", "value_weight": "value 誤差の係数"}, "戻り値": {"loss": "0以上の損失"}, "エラー": "係数が負、または不正な target は invalid_argument"} */
double distillation_loss(const TeacherTarget& target, const StudentOutput& student, double policy_weight,
                         double value_weight);

/* {"責務": "outcome_loss: 対局結果（手番視点）と生徒の value の二乗誤差を、教師 target の蒸留損失とは別の損失として返す", "処理": ["1: 対局結果が -1 から 1 の有限値かを検査する", "2: 生徒の value との差の二乗を返す"], "引数": {"game_value": "対局結果（手番視点。勝ち1、負け-1、引き分け0）", "student": "生徒出力"}, "戻り値": {"loss": "0以上の損失"}, "副作用": "なし", "エラー": "対局結果が範囲外または非有限なら invalid_argument", "補足": "教師の soft policy/value による損失（distillation_loss）と、自己対局結果による損失を別々に記録するための関数。#316 #498 #500"} */
double outcome_loss(double game_value, const StudentOutput& student);

/* {"責務": "student_uncertainty: 生徒の不確かさを分布のエントロピーと教師不一致から見積もる", "処理": ["1: 正規化エントロピーを求める", "2: 不一致を 0 から 1 に丸めて平均する"], "引数": {"policy": "生徒の分布", "disagreement": "教師間の不一致（0以上）"}, "戻り値": {"uncertainty": "0から1の不確かさ"}, "エラー": "disagreement が負・非有限なら invalid_argument"} */
double student_uncertainty(const std::vector<double>& policy, double disagreement);

/* {"責務": "should_consult_expert: 不確かさが閾値を超えたとき上位 Expert への委譲を推奨する", "処理": ["1: uncertainty と閾値を比較する"], "引数": {"output": "生徒出力", "threshold": "委譲する不確かさの閾値（0から1）"}, "戻り値": {"consult": "委譲を推奨するか"}, "エラー": "閾値が範囲外なら invalid_argument"} */
bool should_consult_expert(const StudentOutput& output, double threshold);

/* {"責務": "committee_target: 複数 Teacher の判断を重みつきで統合し、不一致を数値として残す", "処理": ["1: 各投票の target を検査する", "2: 重み（較正度・強さ・領域適合・信頼度の積）を求める", "3: policy・value・wdl・confidence を重み付き平均する", "4: 不一致を policy の L1 距離と value の散らばりから求める"], "引数": {"votes": "Teacher の投票一覧"}, "戻り値": {"target": "統合した target（disagreement に不一致を入れる）"}, "エラー": "投票が空、policy の長さ不一致、重みの総和が0は invalid_argument"} */
TeacherTarget committee_target(const std::vector<TeacherVote>& votes);

/* {"責務": "reanalyze_sample: 対局終了後の結果を使って過去局面の target を作り直し、来歴を残す", "処理": ["1: final_result が POST_GAME_ONLY の要素として存在するか検査する", "2: 新 target を検査する", "3: 元の教師を来歴に残し、relabel の教師と版を追記する"], "引数": {"original": "元のサンプル", "new_target": "再解析で得た target", "relabel_teacher_id": "再解析した教師", "relabel_version": "版"}, "戻り値": {"sample": "再解析後のサンプル（入力は元のまま）"}, "エラー": "final_result がない、または target が不正なら invalid_argument"} */
PrivilegedSample reanalyze_sample(const PrivilegedSample& original, const TeacherTarget& new_target,
                                  const std::string& relabel_teacher_id, const std::string& relabel_version);

/* {"責務": "target_difficulty: target の難しさを、方策エントロピーと教師不一致の和として表す", "処理": ["1: 正規化エントロピーを求める", "2: 不一致を加える"], "引数": {"target": "判断 target"}, "戻り値": {"difficulty": "0以上の難しさ"}, "副作用": "なし"} */
double target_difficulty(const TeacherTarget& target);

/* {"責務": "select_curriculum_indices: 段階の上限以下の難しさの target の番号を選ぶ", "処理": ["1: 各 target の難しさを求める", "2: 上限以下の番号を昇順に集める"], "引数": {"targets": "候補 target", "stage": "段階（max_difficulty 以下を選ぶ）"}, "戻り値": {"indices": "選ばれた番号（昇順）"}, "エラー": "不正な target は invalid_argument"} */
std::vector<std::size_t> select_curriculum_indices(const std::vector<TeacherTarget>& targets,
                                                   const CurriculumStage& stage);

/* {"責務": "curriculum_limit: 段階に応じて難しさの上限を線形に広げる", "処理": ["1: 段階番号を総段階数で割った比率を求める", "2: start から end へ線形に補間する"], "引数": {"stage": "現在の段階", "total_stages": "総段階数（1以上）", "start": "最初の上限", "end": "最後の上限"}, "戻り値": {"limit": "段階の難しさの上限"}, "エラー": "total_stages が0、stage が範囲外、値が非有限なら invalid_argument"} */
double curriculum_limit(std::size_t stage, std::size_t total_stages, double start, double end);

/* {"責務": "belief_target: 公開情報と整合する hidden state 標本の判断を重み付き平均し、belief 型の target を作る", "処理": ["1: 標本が空でないか検査する", "2: 整合しない標本が含まれないか検査する", "3: 重みで各 target を平均する"], "引数": {"samples": "観測と整合する hidden state 標本"}, "戻り値": {"target": "信念に基づく平均 target"}, "エラー": "空、重みが負・総和0、整合しない標本を含む場合は invalid_argument"} */
TeacherTarget belief_target(const std::vector<HiddenStateSample>& samples);

/* {"責務": "privilege_ablation: 特権の組み合わせごとに基準からの Elo 増分と teacher-hour あたりの増分を求める", "処理": ["1: 各構成の teacher_compute_hours が正かを検査する", "2: Elo の増分を求める", "3: 増分を計算時間で割る"], "引数": {"baseline_elo": "特権なしの基準 Elo", "entries": "構成一覧"}, "戻り値": {"rows": "寄与の一覧（入力順）"}, "エラー": "計算時間が0以下、または空の構成名は invalid_argument"} */
std::vector<AblationRow> privilege_ablation(double baseline_elo, const std::vector<AblationEntry>& entries);

/* {"責務": "evaluate_strength_gate: 同一の本番計算量で、リーク検査・時間制限・Elo 増分の条件を満たすかを判定する", "処理": ["1: リーク検査の合否を見る", "2: 両者の推論時間が本番の上限以下かを見る", "3: Elo 増分が下限以上かを見る"], "引数": {"input": "判定の入力"}, "戻り値": {"result": "合否と理由"}, "エラー": "上限や下限が非有限なら invalid_argument"} */
GateResult evaluate_strength_gate(const GateInput& input);

/* {"責務": "check_privilege_leakage: 非本番要素を消去・乱数化したとき出力が変わらないかを検査する", "処理": ["1: 全要素で基準出力を求める", "2: 非本番の可視性クラスごとに、乱数化と消去の試行を行う", "3: 出力が変化したクラスを漏洩候補として記録する"], "引数": {"predictor": "検査する推論関数", "fields": "全要素", "seed": "乱数の初期値", "trials": "各クラスの試行回数"}, "戻り値": {"report": "検査結果"}, "エラー": "trials が0なら invalid_argument"} */
LeakageReport check_privilege_leakage(const RawPredictor& predictor, const std::vector<TaggedField>& fields,
                                      std::uint64_t seed, std::size_t trials);

/* {"責務": "export_deploy_only: 可視性タグ付きの局面から本番専用データセットを書き出す", "処理": ["1: 各要素の可視性を見て deploy_visible 以外を除外し件数を数える", "2: 残りをスキーマへ照合して本番入力にする", "3: target と来歴を移す"], "引数": {"samples": "元のサンプル一覧", "schema": "本番入力の形"}, "戻り値": {"dataset": "本番専用データセット"}, "エラー": "スキーマに合わない要素や不正な target は invalid_argument"} */
DeployDataset export_deploy_only(const std::vector<PrivilegedSample>& samples, const DeploySchema& schema);

/* {"責務": "yuna_manifest: 神意ゼミの劣等生 ユナの公式 AI manifest を返す", "処理": ["1: 公式 ID・表示名・使う Technique ID・Issue 番号を設定する"], "引数": {}, "戻り値": {"manifest": "公式 AI manifest"}, "副作用": "なし"} */
OfficialAiManifest yuna_manifest();

/* {"責務": "validate_manifest: 公式 AI の ID が Technique ID と混同されていないかを検査する", "処理": ["1: ID が空でないかを検査する", "2: 公式 ID が Technique ID の一覧に含まれないかを検査する"], "引数": {"manifest": "検査する manifest"}, "戻り値": {}, "エラー": "不正なら invalid_argument"} */
void validate_manifest(const OfficialAiManifest& manifest);

/* {"責務": "manifest_to_json: manifest を1行の JSON 文字列にする", "処理": ["1: 検査してから項目を書く", "2: 文字列を JSON として安全にエスケープする"], "引数": {"manifest": "公式 AI manifest"}, "戻り値": {"json": "改行を含まない JSON 文字列"}, "エラー": "validate_manifest の失敗を伝える"} */
std::string manifest_to_json(const OfficialAiManifest& manifest);

} /* namespace kadoka::yuna の終わり */
