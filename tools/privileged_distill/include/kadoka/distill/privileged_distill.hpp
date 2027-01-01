#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::distill {

/* {
  "責務": { "InformationScope": "項目が実戦で観測可能か、学習時だけ使える情報かを表す" },
  "処理": ["observable: 実戦で観測可能な情報を表す", "privileged: 学習時だけ使える情報（相手の手札・hidden state・深い探索・将来情報）を表す"]
} */
enum class InformationScope : std::uint8_t { observable = 0, privileged = 1 };

/* {
  "責務": { "FeatureField": "教師または生徒の入力に含まれる1項目と、その情報の範囲を表す" },
  "フィールド": {
    "name": "項目名（空不可、同じ入力内で重複不可）",
    "scope": "observable は生徒へ渡してよい。privileged は学習時専用で生徒へ渡してはならない"
  }
} */
struct FeatureField {
    std::string name;
    InformationScope scope = InformationScope::observable;
};

/* {
  "責務": { "TargetProvenance": "教師の目標がどの教師から来て、どの学習時専用項目に依存したかを記録する" },
  "フィールド": {
    "teacher_id": "教師の識別子（空不可）",
    "privileged_fields": "教師が目標を作るのに使った項目名の一覧。教師の入力に存在しなければならず、生徒の入力に入ってはならない"
  }
} */
struct TargetProvenance {
    std::string teacher_id;
    std::vector<std::string> privileged_fields;
};

/* {
  "責務": { "TeacherTarget": "教師が出す確率分布の目標と、その出所を保持する" },
  "フィールド": {
    "sample_id": "対応する sample の識別子（DistillSample の sample_id と一致しなければならない）",
    "probabilities": "教師の確率分布（候補の並びに対応。有限・非負・総和1）",
    "provenance": "目標の出所（教師の識別子と使った学習時専用項目）"
  }
} */
struct TeacherTarget {
    std::string sample_id;
    std::vector<double> probabilities;
    TargetProvenance provenance;
};

/* {
  "責務": { "DistillSample": "1局面の蒸留用 sample。教師へ渡す全項目、生徒へ渡す項目、教師の目標を組にする" },
  "フィールド": {
    "sample_id": "sample の識別子（空不可）",
    "teacher_fields": "教師へ渡す全項目（学習時専用を含む）",
    "student_fields": "生徒へ渡す項目。観測可能な項目だけで、学習時専用の項目を含んではならない",
    "target": "教師の目標と出所"
  }
} */
struct DistillSample {
    std::string sample_id;
    std::vector<FeatureField> teacher_fields;
    std::vector<FeatureField> student_fields;
    TeacherTarget target;
};

/* {
  "責務": { "validate_feature_fields": "項目の一覧に空の名前や重複がないか検査する" },
  "処理": ["1: 各項目の名前が空でないか検査する", "2: 名前の重複を検査する"],
  "引数": { "fields": "検査する項目の一覧" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "名前が空、または重複している" },
  "副作用": "なし",
  "補足": ["学習・推論の実装に依存しない純粋な検査である"]
} */
void validate_feature_fields(std::span<const FeatureField> fields);

/* {
  "責務": { "student_visible_fields": "教師の全項目から、生徒へ渡してよい観測可能な項目だけを順序を保って取り出す" },
  "処理": ["1: 入力の順序で各項目を見る", "2: scope が observable の項目だけを残す"],
  "引数": { "fields": "教師へ渡す全項目" },
  "戻り値": { "visible": "観測可能な項目の一覧（入力の順序を保つ）" },
  "副作用": "なし",
  "補足": ["provenance に列挙された項目を除くことはしない。観測可能だが教師が使った項目は、後の検査で混入として報告する"]
} */
std::vector<FeatureField> student_visible_fields(std::span<const FeatureField> fields);

/* {
  "責務": { "find_privileged_leaks": "生徒の入力に混入した学習時専用の項目名を列挙する" },
  "処理": ["1: scope が privileged の項目を集める", "2: provenance の privileged_fields に含まれる項目名を集める", "3: 重複を除き整列する"],
  "引数": { "student_fields": "生徒へ渡す項目", "provenance": "教師の目標の出所" },
  "戻り値": { "leaks": "混入した項目名の一覧（整列・重複なし。混入が無ければ空）" },
  "副作用": "なし",
  "補足": ["scope が observable でも、教師が目標の作成に使った項目は混入とみなす"]
} */
std::vector<std::string> find_privileged_leaks(std::span<const FeatureField> student_fields,
                                               const TargetProvenance& provenance);

/* {
  "責務": { "validate_teacher_target": "教師の目標の識別子・出所・確率分布が有効かを検査する" },
  "処理": ["1: sample_id と teacher_id が空でないか検査する", "2: provenance の項目名が空でないか検査する", "3: 確率分布が有限・非負・総和1かを検査する"],
  "引数": { "target": "検査する教師の目標" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "識別子が空、項目名が空、または確率分布が無効" },
  "副作用": "なし",
  "補足": ["総和の許容誤差は 1e-9 で、dataset_splitter の比率検査と揃えている"]
} */
void validate_teacher_target(const TeacherTarget& target);

/* {
  "責務": { "validate_distill_sample": "sample が蒸留の前提を満たし、生徒の入力に教師専用の情報が混ざっていないかを検査する" },
  "処理": [
    "1: sample_id と両方の項目一覧を検査する",
    "2: 目標の sample_id が一致するか検査し、目標を検査する",
    "3: provenance の項目が教師の入力に存在するか検査する",
    "4: 生徒の入力に学習時専用の項目が無いか検査する"
  ],
  "引数": { "sample": "検査する sample" },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "識別子・項目・目標が無効、または provenance の項目が教師の入力に無い",
    "std::runtime_error": "生徒の入力に学習時専用の項目が混入している"
  },
  "副作用": "なし",
  "補足": ["混入の報告は例外で行い、黙って項目を除かない。設定の誤りを見逃さないため"]
} */
void validate_distill_sample(const DistillSample& sample);

/* {
  "責務": { "make_distill_sample": "教師の全項目から生徒の入力を作り、検査済みの蒸留 sample を組み立てる" },
  "処理": ["1: 教師の全項目から観測可能な項目を生徒の入力として取り出す", "2: sample を組み立てる", "3: validate_distill_sample で検査する"],
  "引数": {
    "sample_id": "sample の識別子",
    "teacher_fields": "教師へ渡す全項目（学習時専用を含む）",
    "target": "教師の目標と出所"
  },
  "戻り値": { "sample": "検査済みの蒸留 sample" },
  "エラー": { "std::invalid_argument": "入力が無効", "std::runtime_error": "生徒の入力に学習時専用の項目が混入している" },
  "副作用": "なし",
  "補足": ["teacher_fields は呼び出し側から値で受け取り、sample へ移す"]
} */
DistillSample make_distill_sample(std::string sample_id, std::vector<FeatureField> teacher_fields,
                                  TeacherTarget target);

/* {
  "責務": { "distill_kl_loss": "生徒の確率分布と教師の確率分布の差（KL ダイバージェンス）を計算する" },
  "処理": [
    "1: 両者の次元が一致するか検査する",
    "2: 両者が有効な確率分布か検査する",
    "3: 教師の確率が正の候補で生徒の確率が0なら拒否する",
    "4: 教師の確率が正の候補について p・log(p/q) を合計する"
  ],
  "引数": {
    "teacher_probabilities": "教師の確率分布（目標）",
    "student_probabilities": "生徒の予測の確率分布"
  },
  "戻り値": { "loss": "KL(教師 || 生徒) の値。両者が一致すると 0 に近い値になる" },
  "エラー": { "std::invalid_argument": "次元が違う、確率分布が無効、または教師が正とした候補を生徒が0とした" },
  "副作用": "なし",
  "補足": ["教師の確率が0の候補は寄与0とする", "学習率や温度は含まない。学習への接続は未実装（依存: 学習基盤 / Core）"]
} */
double distill_kl_loss(std::span<const double> teacher_probabilities, std::span<const double> student_probabilities);

/* {
  "責務": { "distill_loss": "教師の目標に対する生徒の予測の損失を計算する" },
  "処理": ["1: 教師の目標を検査する", "2: distill_kl_loss で損失を計算する"],
  "引数": {
    "target": "教師の目標",
    "student_probabilities": "生徒の予測の確率分布"
  },
  "戻り値": { "loss": "教師の目標と生徒の予測の差" },
  "エラー": { "std::invalid_argument": "目標が無効、または生徒の予測が無効" },
  "副作用": "なし",
  "補足": ["生徒の入力の検査は行わない。生徒の入力は validate_distill_sample で検査する"]
} */
double distill_loss(const TeacherTarget& target, std::span<const double> student_probabilities);

} // namespace kadoka::distill
