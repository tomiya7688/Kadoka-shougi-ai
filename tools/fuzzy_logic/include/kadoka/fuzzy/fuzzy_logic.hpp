#pragma once

// {
//   責務: [ファジィ集合（三角・台形membership）、min/max/NOT演算、Mamdani型とSugeno型の推論を局面非依存の純粋関数として提供する。欠損入力と所属度0を区別し、規則ごとの発火traceを返す],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "Membership": "1つの概念の所属度を、区分線形の三角または台形の関数として表す" },
  "フィールド": {
    "a": "所属度が0から立ち上がり始める点",
    "b": "所属度が1に達する左端の点",
    "c": "所属度が1を保つ右端の点（三角ではb と同じ）",
    "d": "所属度が0に戻る点"
  },
  "不変条件": ["a <= b <= c <= d かつ a < d。factory以外から作らない"],
  "補足": ["所属度は確率や勝率ではない。同じ入力に複数の概念が重なって所属してよい"]
}
*/
struct Membership {
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    double d = 0.0;

    // {
    //   責務: [triangle: 三角membershipを作る。頂点はbで、所属度1になる点はbだけ],
    //   引数: [a: 立ち上がり始める点] [b: 頂点] [c: 戻り切る点],
    //   戻り値: [作成できた場合はMembership、a <= b <= c かつ a < c でなければstd::nullopt],
    //   処理: [1: 有限性と順序を検査する] [2: 台形(a,b,b,c)として返す],
    //   副作用: [なし],
    //   エラー: [不正なパラメータはstd::nulloptで返し、例外は送出しない]
    // }
    static std::optional<Membership> triangle(double a, double b, double c);

    // {
    //   責務: [trapezoid: 台形membershipを作る。bからcまでの区間で所属度1を保つ],
    //   引数: [a: 立ち上がり始める点] [b: 所属度1になる左端] [c: 所属度1を保つ右端] [d: 所属度0に戻る点],
    //   戻り値: [作成できた場合はMembership、a <= b <= c <= d かつ a < d でなければstd::nullopt],
    //   処理: [1: 全ての値が有限で順序が正しいかを検査する] [2: 各フィールドを設定する],
    //   副作用: [なし],
    //   エラー: [不正なパラメータはstd::nulloptで返し、例外は送出しない]
    // }
    static std::optional<Membership> trapezoid(double a, double b, double c, double d);

    // {
    //   責務: [degree: 入力値の所属度を0以上1以下で返す],
    //   引数: [x: 所属度を求める値],
    //   戻り値: [所属度。xが有限でなければstd::nullopt（欠損扱い）],
    //   処理: [1: xが有限かを調べる] [2: x<=a または x>=d は0] [3: b<=x<=c は1] [4: 残りは直線補間する],
    //   副作用: [なし],
    //   補足: ["端点 a と d は0、頂点区間は1になる。欠損（nullopt）と所属度0は区別される"]
    // }
    std::optional<double> degree(double x) const;
};

/*
{
  "責務": { "LabeledSet": "変数の1つの値の名前（例: 危険・安全）と、そのmembershipを対にする" },
  "フィールド": {
    "label": "人が読む概念名。重複は検証で拒否される",
    "membership": "この概念の所属度関数"
  }
}
*/
struct LabeledSet {
    std::string label;
    Membership membership;
};

/*
{
  "責務": { "Variable": "1つの観測量（入力）または出力の定義域上の概念集合を表す" },
  "フィールド": {
    "name": "変数名。trace や説明の表示に使う",
    "sets": "この変数の概念集合。並び順が RuleAntecedent の set_index になる"
  }
}
*/
struct Variable {
    std::string name;
    std::vector<LabeledSet> sets;
};

/*
{
  "責務": { "RuleAntecedent": "規則の前件の1項。入力変数の1つの概念への所属を表す" },
  "フィールド": {
    "input_index": "入力変数の並びでの番号",
    "set_index": "その入力変数の sets での番号"
  }
}
*/
struct RuleAntecedent {
    std::size_t input_index = 0;
    std::size_t set_index = 0;
};

/*
{
  "責務": { "Rule": "前件（AND）と後件を持つファジィ規則を表す" },
  "フィールド": {
    "id": "規則ID。空でなく、規則集合の中で一意であること",
    "antecedents": "前件の一覧。1件以上で、全ての前件の所属度の min を発火度とする（AND=min）",
    "output_set": "Mamdani型の後件。出力変数の sets での番号",
    "constant_output": "Sugeno型の後件の定数値",
    "weight": "規則の重み。0以上1以下で、発火度に掛ける。既定値は1（仮の値（#440））"
  },
  "補足": ["Mamdani型は output_set を使い、Sugeno型は constant_output を使う"]
}
*/
struct Rule {
    std::string id;
    std::vector<RuleAntecedent> antecedents;
    std::size_t output_set = 0;
    double constant_output = 0.0;
    double weight = 1.0; // 仮の値（#440）
};

/*
{
  "責務": { "RuleStatus": "1規則が推論でどう扱われたかを表す" },
  "値": {
    "Fired": "発火度が0より大きく、推論に寄与した",
    "NotFired": "発火度が0（重み0を含む）で、寄与しなかった",
    "MissingInput": "前件の入力が欠損（nullopt または非有限）のため評価できなかった。0の所属とは区別する"
  }
}
*/
enum class RuleStatus : std::uint8_t {
    Fired,
    NotFired,
    MissingInput,
};

/*
{
  "責務": { "RuleTrace": "1規則の発火結果を、推論の説明とテストのために記録する" },
  "フィールド": {
    "id": "規則ID",
    "status": "RuleStatus の値",
    "degree": "重みを掛けた後の発火度。Fired 以外では0"
  }
}
*/
struct RuleTrace {
    std::string id;
    RuleStatus status = RuleStatus::NotFired;
    double degree = 0.0;
};

/*
{
  "責務": { "FallbackReason": "推論結果が明示的な基準値へ fallback した理由を表す。fallback 時は必ず理由を残す" },
  "値": {
    "None": "fallback しなかった",
    "NoRuleFired": "どの規則も発火しなかったため、基準値を返した",
    "ZeroArea": "重心の分母（集約の面積）が0だったため、基準値を返した",
    "InvalidRule": "規則集合が不正（番号の範囲外、重み範囲外、ID重複など）だったため、基準値を返した",
    "InvalidInput": "入力の個数が入力変数と一致しない、または推論設定が不正だったため、基準値を返した"
  }
}
*/
enum class FallbackReason : std::uint8_t {
    None,
    NoRuleFired,
    ZeroArea,
    InvalidRule,
    InvalidInput,
};

/*
{
  "責務": { "InferenceResult": "推論の結果値、fallback理由、規則ごとのtraceを1つにまとめる" },
  "フィールド": {
    "value": "推論値。fallback時は基準値",
    "reason": "FallbackReason の値。fallback しなければ None",
    "trace": "規則ごとの RuleTrace。入力の並び順と同じ"
  }
}
*/
struct InferenceResult {
    double value = 0.0;
    FallbackReason reason = FallbackReason::None;
    std::vector<RuleTrace> trace;
};

/*
{
  "責務": { "MamdaniConfig": "Mamdani型推論の重心計算の設定を保持する" },
  "フィールド": {
    "universe_min": "出力変数の定義域の下端",
    "universe_max": "出力変数の定義域の上端。universe_min より大きいこと",
    "samples": "重心計算で定義域を等間隔に区切る標本点の数。2以上",
    "fallback_value": "発火なし・分母0・設定不正の時に返す基準値"
  },
  "補足": ["標本点による離散化の誤差は推論の参照値として記録する。既定値は仮の値（#440）で、Issueの確定値ではない"]
}
*/
struct MamdaniConfig {
    double universe_min = 0.0; // 仮の値（#440）
    double universe_max = 1.0; // 仮の値（#440）
    std::size_t samples = 101; // 仮の値（#440）
    double fallback_value = 0.0; // 仮の値（#440）
};

// {
//   責務: [fuzzy_and: 2つの所属度の論理積をminで返す],
//   引数: [lhs: 一方の所属度] [rhs: もう一方の所属度],
//   戻り値: [小さい方の値],
//   処理: [1: 両方を比べて小さい方を返す],
//   副作用: [なし],
//   補足: ["ファジィ集合のANDは min で定義する"]
// }
double fuzzy_and(double lhs, double rhs);

// {
//   責務: [fuzzy_or: 2つの所属度の論理和をmaxで返す],
//   引数: [lhs: 一方の所属度] [rhs: もう一方の所属度],
//   戻り値: [大きい方の値],
//   処理: [1: 両方を比べて大きい方を返す],
//   副作用: [なし],
//   補足: ["ファジィ集合のORは max で定義する"]
// }
double fuzzy_or(double lhs, double rhs);

// {
//   責務: [fuzzy_not: 所属度の否定を1 - x で返す],
//   引数: [x: 0以上1以下の所属度],
//   戻り値: [1 - x],
//   処理: [1: 1 から x を引く],
//   副作用: [なし],
//   補足: ["入力が0から1の範囲外でも計算は行うが、呼び出し側は所属度の範囲を保証すること"]
// }
double fuzzy_not(double x);

// {
//   責務: [validate_rules: 規則集合が推論に使える形かを検査する],
//   引数: [rules: 検査する規則集合] [inputs: 入力変数の一覧] [output_set_count: Mamdani型の後件の概念数。Sugeno型では無視される] [mamdani: Mamdani型として検査するか],
//   戻り値: [問題が無ければtrue、不正な規則があればfalse],
//   処理: [1: IDが空でなく一意かを調べる] [2: 前件が1件以上で番号が範囲内かを調べる] [3: 重みが0以上1以下かを調べる] [4: Mamdani型なら後件の番号を調べる],
//   副作用: [なし],
//   補足: ["不正な規則を黙って無視しない。呼び出し側は false の時 FallbackReason::InvalidRule を返す"]
// }
bool validate_rules(const std::vector<Rule>& rules, const std::vector<Variable>& inputs, std::size_t output_set_count,
                    bool mamdani);

// {
//   責務: [evaluate_rules: 入力に対して全規則の前件を評価し、規則ごとの発火結果を返す],
//   引数: [rules: 評価する規則集合（validate_rules 済み）] [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt],
//   戻り値: [規則と同じ順の RuleTrace の一覧],
//   処理: [1: 前件の所属度の min を取る] [2: 欠損が1つでもあれば MissingInput とする] [3: 重みを掛けて発火度とし、0より大きければ Fired とする],
//   副作用: [なし],
//   補足: ["値の個数が入力変数と合わない場合は、呼び出し側が事前に InvalidInput を判定すること"]
// }
std::vector<RuleTrace> evaluate_rules(const std::vector<Rule>& rules, const std::vector<Variable>& inputs,
                                      const std::vector<std::optional<double>>& values);

// {
//   責務: [infer_mamdani: Mamdani型推論（AND=min、含意=min、集約=max、重心法）で出力の値を求める],
//   引数: [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt] [output: 出力変数の概念集合] [rules: 規則集合] [config: 重心計算の設定],
//   戻り値: [推論結果。発火なし・分母0・不正入力/規則は config.fallback_value を返し、理由を reason に残す],
//   処理: [1: 設定と入力と規則を検査する] [2: 規則を評価してtraceを作る] [3: 標本点ごとに min 含意と max 集約を計算する] [4: 面積が正なら重心を返す],
//   副作用: [なし],
//   エラー: [不正な設定・入力・規則は例外にせず fallback と reason で返す],
//   補足: ["重心は離散化した標本点による近似。固定局面の参照値として使う"]
// }
InferenceResult infer_mamdani(const std::vector<Variable>& inputs, const std::vector<std::optional<double>>& values,
                              const Variable& output, const std::vector<Rule>& rules, const MamdaniConfig& config);

// {
//   責務: [infer_sugeno: Sugeno型推論（発火度による重み付き平均）で出力の値を求める高速版],
//   引数: [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt] [rules: 規則集合（constant_output を使う）] [fallback_value: 発火なし・分母0・不正時の基準値],
//   戻り値: [推論結果。値は発火度の総和で割った constant_output の加重平均],
//   処理: [1: 入力と規則を検査する] [2: 規則を評価してtraceを作る] [3: 発火度と定数値の積を集計する] [4: 総和が正なら平均を返す],
//   副作用: [なし],
//   エラー: [不正な入力・規則は例外にせず fallback と reason で返す],
//   補足: ["Mamdani型との差は参照値として比較する。Sugeno型を正本にはしない"]
// }
InferenceResult infer_sugeno(const std::vector<Variable>& inputs, const std::vector<std::optional<double>>& values,
                             const std::vector<Rule>& rules, double fallback_value);

/*
{
  "責務": { "FeaturePerspective": "特徴量の視点を表す。手番側の視点と先後の固定視点を区別する" },
  "値": {
    "SideToMove": "手番側の視点",
    "Black": "先手の視点",
    "White": "後手の視点"
  },
  "補足": ["先後反転の処理は特徴抽出（#217 依存、未実装）で行う。本型は視点を記録するだけで値を変えない"]
}
*/
enum class FeaturePerspective : std::uint8_t {
    SideToMove,
    Black,
    White,
};

/*
{
  "責務": { "FeatureNormalization": "特徴量を推論へ渡す前の正規化方法を表す" },
  "値": {
    "None": "正規化しない。観測値をそのまま使う",
    "Linear01": "定義域 [min_value, max_value] を [0, 1] へ線形に写す"
  }
}
*/
enum class FeatureNormalization : std::uint8_t {
    None,
    Linear01,
};

/*
{
  "責務": { "FeatureSpec": "1つの観測量の単位・範囲・正規化・視点・版を保持する" },
  "フィールド": {
    "name": "特徴量名。空でないこと",
    "unit": "単位の表記（例: 升、枚）。表示と検査に使い、値の計算には使わない",
    "min_value": "定義域の下端。有限で max_value より小さいこと",
    "max_value": "定義域の上端。有限で min_value より大きく、差も有限であること",
    "normalization": "FeatureNormalization の値",
    "perspective": "FeaturePerspective の値",
    "version": "特徴量定義の版。1以上"
  },
  "補足": ["欠損（nullopt）と0を区別する。既定の範囲と既定の版は仮の値（#440）で、Issueの確定値ではない"]
}
*/
struct FeatureSpec {
    std::string name;
    std::string unit;
    double min_value = 0.0; // 仮の値（#440）
    double max_value = 1.0; // 仮の値（#440）
    FeatureNormalization normalization = FeatureNormalization::None;
    FeaturePerspective perspective = FeaturePerspective::SideToMove;
    std::uint32_t version = 1; // 仮の値（#440）
};

// {
//   責務: [validate_feature_spec: 特徴量定義が推論に使える形かを検査する],
//   引数: [spec: 検査する特徴量定義],
//   戻り値: [名前が空でなく、範囲と範囲の差が有限で下端が上端より小さく、版が1以上ならtrue],
//   処理: [1: 名前が空でないかを調べる] [2: 範囲の有限性と順序を調べる] [3: 版が1以上かを調べる],
//   副作用: [なし],
//   エラー: [不正な定義は例外にせず false を返す]
// }
bool validate_feature_spec(const FeatureSpec& spec);

// {
//   責務: [normalize_feature: 観測値を特徴量定義に従って正規化する。欠損と0を区別したまま返す],
//   引数: [spec: 特徴量定義] [raw: 観測値。欠損はnullopt],
//   戻り値: [正規化後の値。raw が欠損・非有限、または定義が不正なら nullopt],
//   処理: [1: 定義を検査し不正なら nullopt を返す] [2: raw が欠損・非有限なら nullopt を返す] [3: None なら raw をそのまま返す] [4: Linear01 は範囲に切り詰めてから (x - min) / (max - min) を返す],
//   副作用: [なし],
//   エラー: [例外は送出しない。不正な定義と欠損はどちらも nullopt になるため、原因は validate_feature_spec で区別する],
//   補足: ["範囲外の観測値は定義域の端に切り詰める。観測値0.0は0.0として返り、欠損（nullopt）とは区別される"]
// }
std::optional<double> normalize_feature(const FeatureSpec& spec, std::optional<double> raw);

} // namespace kadoka::fuzzy
