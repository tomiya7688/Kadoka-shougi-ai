#pragma once

/* {
  "責務": ["線形評価 E(s)=w・phi(s) の疎特徴の内積、差分更新、探索連動学習の pairwise softplus 損失と勾配、L2 正則化項を提供する"],
  "依存": ["標準ライブラリのみ"],
  "補足": ["局面・探索・教師データ・学習器には依存しない。特徴は index と value の組で、同じ呼び出し内での index の重複は不正とする。Issue #439 の探索連動学習の数式部品"]
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["SparseFeatureEntry: 疎特徴の1要素（重みの添字と特徴値）を保持する"],
  "フィールド": ["index: 重みの添字（0以上、重みの個数未満）", "value: 特徴値（有限値）"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["値は0でもよい。添字の範囲と重複の検査は各関数が行う"]
} */
struct SparseFeatureEntry {
    std::uint32_t index = 0;
    double value = 0.0;
};

/* {
  "責務": ["SparseFeatures: 1局面の疎特徴の一覧を表す"],
  "補足": ["同じ index を1つの一覧に重複して入れてはならない"]
} */
using SparseFeatures = std::vector<SparseFeatureEntry>;

/* {
  "責務": ["LinearEvaluator: 重み w と疎特徴 phi(s) の内積で評価値 E(s)=w・phi(s) を返す"],
  "フィールド": ["weights_: 重みの一覧（有限値）"],
  "副作用": ["重みの更新は add_to_weights のみが行う"],
  "エラー": ["重みが有限値でない場合は invalid_argument"]
} */
class LinearEvaluator {
  public:
    /* {
      "責務": ["コンストラクタ: 指定個数の重みを0で初期化する"],
      "処理": ["1: 重みの個数分の0を確保する"],
      "引数": ["feature_count: 重みの個数"],
      "戻り値": ["なし"],
      "副作用": ["なし"],
      "エラー": ["なし"],
      "補足": ["0個の重みも許す"]
    } */
    explicit LinearEvaluator(std::size_t feature_count);

    /* {
      "責務": ["コンストラクタ: 与えた重みをそのまま持つ"],
      "処理": ["1: 重みが全て有限値か検査する 2: 重みを保持する"],
      "引数": ["weights: 初期の重み"],
      "戻り値": ["なし"],
      "副作用": ["なし"],
      "エラー": ["重みに NaN または無限大があれば invalid_argument"]
    } */
    explicit LinearEvaluator(std::vector<double> weights);

    /* {
      "責務": ["feature_count: 重みの個数を返す"],
      "引数": ["なし"],
      "戻り値": ["重みの個数"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] std::size_t feature_count() const noexcept;

    /* {
      "責務": ["weights: 重みの一覧を参照で返す"],
      "引数": ["なし"],
      "戻り値": ["重みの一覧（変更不可の参照）"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] const std::vector<double>& weights() const noexcept;

    /* {
      "責務": ["evaluate: 疎特徴との内積を評価値として返す"],
      "処理": ["1: 添字の範囲・重複・有限性を検査する 2: 各要素の重み×値を足し合わせる"],
      "引数": ["features: 1局面の疎特徴"],
      "戻り値": ["E(s)=w・phi(s)"],
      "副作用": ["なし"],
      "エラー": ["添字が範囲外なら out_of_range、重複または値が非有限なら invalid_argument"]
    } */
    [[nodiscard]] double evaluate(const SparseFeatures& features) const;

    /* {
      "責務": ["add_to_weights: 重みに増分を加える（学習器の更新用）"],
      "処理": ["1: 増分の個数と有限性を検査する 2: 各重みに増分を加える"],
      "引数": ["delta: 重みと同じ個数の増分"],
      "戻り値": ["なし"],
      "副作用": ["重みを変更する"],
      "エラー": ["個数が違う、または増分が非有限なら invalid_argument"]
    } */
    void add_to_weights(const std::vector<double>& delta);

  private:
    std::vector<double> weights_;
};

/* {
  "責務": ["IncrementalLinearScore: 疎特徴の追加と削除を差分で反映し、評価値を O(特徴数) で更新する"],
  "フィールド": ["evaluator_: 重みを参照する評価器（呼び出し側が生存を保証する）", "state_: 特徴番号ごとの現在の特徴値の和", "score_: 差分で保持する評価値"],
  "副作用": ["add と remove は内部状態を変更する"],
  "エラー": ["add と remove の検査はそれぞれの関数の定義に従う"],
  "補足": ["重みを変えた後は recompute で再計算する。full_recompute は差分の誤差検査に使う"]
} */
class IncrementalLinearScore {
  public:
    /* {
      "責務": ["コンストラクタ: 空の状態（評価値0）を作る"],
      "処理": ["1: 評価器の重みの個数分の状態を0で確保する"],
      "引数": ["evaluator: 重みを参照する評価器（生存期間は呼び出し側が保証する）"],
      "戻り値": ["なし"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    explicit IncrementalLinearScore(const LinearEvaluator& evaluator);

    /* {
      "責務": ["add: 疎特徴を現在の状態に加える"],
      "処理": ["1: 添字・重複・有限性を検査する 2: 特徴値の和を更新し、評価値へ重み×値を加える"],
      "引数": ["features: 加える疎特徴"],
      "戻り値": ["なし"],
      "副作用": ["状態と評価値を変更する"],
      "エラー": ["添字が範囲外なら out_of_range、重複または値が非有限なら invalid_argument"]
    } */
    void add(const SparseFeatures& features);

    /* {
      "責務": ["remove: 以前に add した疎特徴を現在の状態から引く"],
      "処理": ["1: 添字・重複・有限性を検査する 2: 特徴値の和を減らし、評価値から重み×値を引く"],
      "引数": ["features: 引く疎特徴（以前の add と同じ値）"],
      "戻り値": ["なし"],
      "副作用": ["状態と評価値を変更する"],
      "エラー": ["添字が範囲外なら out_of_range、重複または値が非有限なら invalid_argument"]
    } */
    void remove(const SparseFeatures& features);

    /* {
      "責務": ["score: 差分で保持している評価値を返す"],
      "引数": ["なし"],
      "戻り値": ["現在の評価値"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] double score() const noexcept;

    /* {
      "責務": ["full_recompute: 現在の状態から評価値を先頭から全件で計算する（差分の誤差検査用）"],
      "処理": ["1: 特徴番号ごとの和と重みの内積を計算する"],
      "引数": ["なし"],
      "戻り値": ["全件で計算した評価値"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] double full_recompute() const;

    /* {
      "責務": ["recompute: 評価値を全件計算で置き換える（重み変更後や誤差の蓄積後に使う）"],
      "処理": ["1: full_recompute の結果を score_ に保存する"],
      "引数": ["なし"],
      "戻り値": ["なし"],
      "副作用": ["score_ を変更する"],
      "エラー": ["なし"]
    } */
    void recompute();

  private:
    const LinearEvaluator* evaluator_;
    std::vector<double> state_;
    double score_;
};

/* {
  "責務": ["pairwise_softplus_loss: 教師手と代替手の評価値差に対する softplus 損失 L=softplus((V(a)-V(a*))/tau) を返す"],
  "処理": ["1: tau と評価値の有限性を検査する 2: d=(V(a)-V(a*))/tau を求める 3: 数値的に安定な softplus(d) を返す"],
  "引数": ["teacher_value: 教師手 a* の評価値 V(a*)", "alternative_value: 代替手 a の評価値 V(a)", "tau: 正の温度（正の有限値）"],
  "戻り値": ["損失（0以上）"],
  "副作用": ["なし"],
  "エラー": ["tau が正の有限値でない、または評価値が非有限なら invalid_argument"],
  "補足": ["教師手の評価値が代替手より十分高いほど損失は0へ近づく"]
} */
double pairwise_softplus_loss(double teacher_value, double alternative_value, double tau);

/* {
  "責務": ["accumulate_pairwise_gradient: 1組の教師手と代替手について損失を求め、重み勾配へ特徴差の寄与を加える"],
  "処理": ["1: 両手の評価値を評価器で求める 2: 損失を求める 3: sigmoid(d)/tau × (phi(a)-phi(a*)) を gradient へ加える"],
  "引数": ["evaluator: 現在の重み", "teacher_features: 教師手の疎特徴", "alternative_features: 代替手の疎特徴", "tau: 正の温度", "gradient: 重み個数と同じ大きさの勾配（加算先）"],
  "戻り値": ["この組の損失"],
  "副作用": ["gradient へ加算する"],
  "エラー": ["gradient の大きさが違う、または検査エラーは各関数の定義に従う"],
  "補足": ["PV 固定区間の末端特徴差による近似として使う。PV の再探索は呼び出し側の責務"]
} */
double accumulate_pairwise_gradient(const LinearEvaluator& evaluator, const SparseFeatures& teacher_features,
                                    const SparseFeatures& alternative_features, double tau,
                                    std::vector<double>& gradient);

/* {
  "責務": ["add_l2_regularization: L2 正則化項 R(w)=0.5*||w||^2 の値を返し、その勾配 lambda*w を gradient へ加える"],
  "処理": ["1: lambda の有効性を検査する 2: 勾配 lambda*w を加える 3: lambda*R(w) を返す"],
  "引数": ["evaluator: 現在の重み", "lambda: 0以上の有限な係数", "gradient: 重み個数と同じ大きさの勾配（加算先）"],
  "戻り値": ["lambda*R(w)"],
  "副作用": ["gradient へ加算する"],
  "エラー": ["lambda が負または非有限、または gradient の大きさが違えば invalid_argument"]
} */
double add_l2_regularization(const LinearEvaluator& evaluator, double lambda, std::vector<double>& gradient);

/* {
  "責務": ["PairwiseTrainingPair: 1組の教師手と代替手の PV 末端の疎特徴を保持する（PV は固定で、再探索は行わない）"],
  "フィールド": ["teacher: 教師手の末端の疎特徴", "alternative: 代替手の末端の疎特徴"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["局面・探索・棋譜には依存しない。Issue #439 の TrainingSample は承認待ちのため含めない"]
} */
struct PairwiseTrainingPair {
    SparseFeatures teacher;
    SparseFeatures alternative;
};

/* {
  "責務": ["FixedPairTrainingConfig: 固定 PV 上の学習で使う温度・学習率・L2 係数・エポック数を保持する"],
  "フィールド": ["tau: 正の温度（既定値 1.0）", "learning_rate: 正の有限の学習率（既定値 0.1）", "lambda: 0以上の有限な L2 係数（既定値 0.0）", "epochs: 全件勾配降下を行う回数（既定値 10）"],
  "副作用": ["なし"],
  "エラー": ["不正な値は train_fixed_pairs が invalid_argument で拒否する"],
  "補足": ["既定値は暫定の初期値。調整の根拠は Issue #439 の pilot 実験で定める（仮の値）"]
} */
struct FixedPairTrainingConfig {
    double tau = 1.0;
    double learning_rate = 0.1;
    double lambda = 0.0;
    std::size_t epochs = 10;
};

/* {
  "責務": ["train_fixed_pairs: 固定した PV 末端の特徴差に対し、全件勾配降下で重みを更新し、各エポック前の目的値を返す"],
  "処理": ["1: 設定と組の有効性を検査する 2: 各エポックで全組の勾配と L2 項を平均して求める 3: 目的値（平均損失+lambda*R(w)）を記録する 4: 重み -= learning_rate * 勾配 で更新する"],
  "引数": ["evaluator: 更新する重み（変更される）", "pairs: 固定 PV 末端の組（空不可）", "config: 学習設定"],
  "戻り値": ["各エポック開始時点の目的値の一覧（長さは epochs）"],
  "副作用": ["evaluator の重みを変更する"],
  "エラー": ["pairs が空、設定値が不正、または特徴が検査に反する場合は invalid_argument、添字範囲外は out_of_range"],
  "補足": ["決定的な順序で処理するため同じ入力から同じ結果になる。PV の再探索と trust region 制限は呼び出し側または未決定の仕様のため含めない"]
} */
std::vector<double> train_fixed_pairs(LinearEvaluator& evaluator, const std::vector<PairwiseTrainingPair>& pairs,
                                      const FixedPairTrainingConfig& config);

/* {
  "責務": ["BoundKind: 探索結果の値が真の値に対してどの種別かを表す（正確値、下界、上界）"],
  "フィールド": ["Exact: 真の値と一致する", "Lower: 真の値以上（fail-high 相当）", "Upper: 真の値以下（fail-low 相当）"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["根側視点に統一済みの値を前提とする。詰み値の扱いは含めない"]
} */
enum class BoundKind { Exact, Lower, Upper };

/* {
  "責務": ["SearchValue: 根側視点に統一した探索値と、その境界種別を保持する"],
  "フィールド": ["value: 探索値（有限値）", "bound: 境界種別"],
  "副作用": ["なし"],
  "エラー": ["なし（検査は judge_search_order が行う）"],
  "補足": ["教師手と代替手の PV 末端の探索値の比較に使う"]
} */
struct SearchValue {
    double value = 0.0;
    BoundKind bound = BoundKind::Exact;
};

/* {
  "責務": ["SearchOrderJudgement: 2つの探索値の大小判定結果を表す"],
  "フィールド": ["TeacherHigher: 教師手が代替手より真に高いと確定する", "AlternativeHigher: 代替手が教師手より真に高いと確定する", "Undecided: 境界や同点のため大小を確定できない（学習では保留または重みを下げる）"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["区間判定の結果であり、確定しない比較を学習の正例・負例に使わないための区別"]
} */
enum class SearchOrderJudgement { TeacherHigher, AlternativeHigher, Undecided };

/* {
  "責務": ["judge_search_order: 教師手と代替手の探索値の境界種別から、真の値の大小が確定するかを判定する"],
  "処理": ["1: 両値が有限値か検査する 2: 各値を区間へ変換する（Exact は [v,v]、Lower は [v,+inf)、Upper は (-inf,v]） 3: 教師の区間下端が代替の区間上端より大きければ TeacherHigher 4: 逆なら AlternativeHigher 5: それ以外は Undecided"],
  "引数": ["teacher: 教師手の探索値", "alternative: 代替手の探索値"],
  "戻り値": ["大小判定の結果"],
  "副作用": ["なし"],
  "エラー": ["探索値が非有限なら invalid_argument"],
  "補足": ["同点の正確値同士は Undecided になる。判定は厳密な不等号のみを用いる"]
} */
SearchOrderJudgement judge_search_order(const SearchValue& teacher, const SearchValue& alternative);

/* {
  "責務": ["LeafEvidence: 1手の探索で得た PV 末端の疎特徴と、その末端に対する探索値を保持する"],
  "フィールド": ["features: PV 末端の疎特徴", "search_value: 根側視点に統一した探索値と境界種別"],
  "副作用": ["なし"],
  "エラー": ["なし（検査は collect_teacher_pairs が行う）"],
  "補足": ["同一世代の評価器と同一探索条件で得た値であることは呼び出し側の責務。Issue #439"]
} */
struct LeafEvidence {
    SparseFeatures features;
    SearchValue search_value;
};

/* {
  "責務": ["LeafCandidate: 教師手または代替手1手の合法性と、PV 末端の証拠（得られなければ空）を保持する"],
  "フィールド": ["legal: 合法手なら true", "leaf: PV 末端の証拠。探索が末端まで得られなかった場合は空"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["合法性の判定は共通の合法手生成に委譲し、この型は結果だけを受け取る。Issue #439、#217"]
} */
struct LeafCandidate {
    bool legal = false;
    std::optional<LeafEvidence> leaf;
};

/* {
  "責務": ["CollectionOutcome: 教師手または代替手の1件を学習に使ったか、使わなかったならその理由を表す"],
  "フィールド": ["Used: 学習の組に採用した", "TeacherIllegal: 教師手が不合法のため局面全体を除外した", "TeacherLeafMissing: 教師手の PV 末端が無いため局面全体を除外した", "AlternativeIllegal: 代替手が不合法のため除外した", "AlternativeLeafMissing: 代替手の PV 末端が無いため除外した", "AlternativeHigher: 代替手が教師手より真に高いと確定したため除外した（教師手が悪い可能性として記録する）", "Undecided: 境界や同点で大小が確定しないため保留した"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["除外理由を記録し、教師品質の監視に使えるようにする。Issue #439"]
} */
enum class CollectionOutcome {
    Used,
    TeacherIllegal,
    TeacherLeafMissing,
    AlternativeIllegal,
    AlternativeLeafMissing,
    AlternativeHigher,
    Undecided
};

/* {
  "責務": ["CollectionRecord: 代替手1件について、採用または除外の理由を、代替手の添字と共に保持する"],
  "フィールド": ["alternative_index: 入力の代替手一覧における添字", "outcome: 採用または除外の理由"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["局面全体が教師手の欠陥で除外された場合は、代替手ごとの記録を作らない"]
} */
struct CollectionRecord {
    std::size_t alternative_index = 0;
    CollectionOutcome outcome = CollectionOutcome::Used;
};

/* {
  "責務": ["CollectionResult: 1局面の教師手について、学習の組と採否の記録を保持する"],
  "フィールド": ["teacher_outcome: 教師手が使えたか（使えた場合は Used）", "pairs: 採用した教師手と代替手の PV 末端の組", "records: 代替手ごとの採否（教師手が使えない場合は空）"],
  "副作用": ["なし"],
  "エラー": ["なし"],
  "補足": ["records の件数は比較した代替手の件数で、合法手の一部だけを比較した場合の採取条件の記録に使う。Issue #439"]
} */
struct CollectionResult {
    CollectionOutcome teacher_outcome = CollectionOutcome::Used;
    std::vector<PairwiseTrainingPair> pairs;
    std::vector<CollectionRecord> records;
};

/* {
  "責務": ["collect_teacher_pairs: 1局面の教師手と代替手の PV 末端から、教師手が真に高いと確定した組だけを学習対象として集める"],
  "処理": ["1: 教師手が合法で PV 末端を持つか検査し、満たさなければ理由を返す 2: 代替手ごとに合法性と PV 末端の有無を検査する 3: judge_search_order で大小を判定する 4: TeacherHigher の組だけを pairs へ入れ、それ以外は理由を records へ記録する"],
  "引数": ["teacher: 教師手の合法性と PV 末端", "alternatives: 教師手以外の比較対象の代替手一覧（教師手を含めない。呼び出し側の規約）"],
  "戻り値": ["採否の結果（学習の組と記録）"],
  "副作用": ["なし"],
  "エラー": ["判定に使う探索値が非有限なら invalid_argument（教師手が使えない場合と、代替手が不合法または末端が無い場合は判定しない）"],
  "補足": ["代替手が教師手より真に高い場合は学習に使わず記録する（教師手が実際に悪い可能性のため）。同点や境界の重なりは保留する。既定の採用規則は Issue #439 の仕様未確定部分のため、pilot で再検討する"]
} */
CollectionResult collect_teacher_pairs(const LeafCandidate& teacher, const std::vector<LeafCandidate>& alternatives);

} /* namespace kadoka::linear_eval */
