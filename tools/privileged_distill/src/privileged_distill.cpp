#include "kadoka/distill/privileged_distill.hpp"

#include <cmath>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::distill {

namespace {

// 確率分布の総和の許容誤差。dataset_splitter の比率検査と同じ 1e-9 に揃える。
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": { "require_distribution": "確率分布として有効か（空でなく、有限・非負・総和1）を検査する" },
  "処理": ["1: 空でないか検査する", "2: 各値が有限かつ0以上か検査する", "3: 総和が1から許容誤差以内か検査する"],
  "引数": { "probabilities": "検査する確率分布", "name": "エラー文に出す分布の名前" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "空、値が無効、または総和が1でない" },
  "副作用": "なし"
} */
void require_distribution(std::span<const double> probabilities, const std::string& name) {
    if (probabilities.empty())
        throw std::invalid_argument(name + "は空にできません");
    double sum = 0.0;
    for (const double probability : probabilities) {
        // NaN も「有限ではない」で拒否する。
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument(name + "は有限かつ0以上の値でなければなりません");
        sum += probability;
    }
    if (std::fabs(sum - 1.0) > kSumTolerance)
        throw std::invalid_argument(name + "の合計が1ではありません");
}

/* {
  "責務": { "join_names": "項目名の一覧を読点で連結し、エラー文に使える文字列にする" },
  "処理": ["1: 先頭から順に名前を連結する"],
  "引数": { "names": "連結する名前の一覧" },
  "戻り値": { "text": "読点で連結した文字列" },
  "副作用": "なし"
} */
std::string join_names(const std::vector<std::string>& names) {
    std::string text;
    for (const auto& name : names) {
        if (!text.empty())
            text += "、";
        text += name;
    }
    return text;
}

} // namespace

// 項目の名前の検査は、空の名前と重複を拒否する。
void validate_feature_fields(std::span<const FeatureField> fields) {
    std::set<std::string> names;
    for (const auto& field : fields) {
        if (field.name.empty())
            throw std::invalid_argument("項目名は空にできません");
        if (!names.insert(field.name).second)
            throw std::invalid_argument("項目名が重複しています: " + field.name);
    }
}

// 観測可能な項目だけを順序を保って残す。
std::vector<FeatureField> student_visible_fields(std::span<const FeatureField> fields) {
    std::vector<FeatureField> visible;
    for (const auto& field : fields) {
        if (field.scope == InformationScope::observable)
            visible.push_back(field);
    }
    return visible;
}

// 混入は集合で集めて、報告を安定させるために整列する。
std::vector<std::string> find_privileged_leaks(std::span<const FeatureField> student_fields,
                                               const TargetProvenance& provenance) {
    // 教師が目標の作成に使った項目名。観測可能でも生徒へ渡すと混入になる。
    const std::set<std::string> used_by_teacher(provenance.privileged_fields.begin(),
                                                provenance.privileged_fields.end());
    std::set<std::string> leaks;
    for (const auto& field : student_fields) {
        if (field.scope == InformationScope::privileged || used_by_teacher.count(field.name) > 0)
            leaks.insert(field.name);
    }
    return {leaks.begin(), leaks.end()};
}

// 識別子と出所が空でなく、確率分布が有効かを順に検査する。
void validate_teacher_target(const TeacherTarget& target) {
    if (target.sample_id.empty())
        throw std::invalid_argument("sample_id は空にできません");
    if (target.provenance.teacher_id.empty())
        throw std::invalid_argument("教師の識別子が空です（provenance が必要です）");
    for (const auto& name : target.provenance.privileged_fields) {
        if (name.empty())
            throw std::invalid_argument("provenance の項目名は空にできません");
    }
    require_distribution(target.probabilities, "教師の確率分布");
}

// 生徒の入力に混入があれば、黙って除かずに runtime_error で報告する。
void validate_distill_sample(const DistillSample& sample) {
    if (sample.sample_id.empty())
        throw std::invalid_argument("sample_id は空にできません");
    validate_feature_fields(sample.teacher_fields);
    validate_feature_fields(sample.student_fields);
    if (sample.target.sample_id != sample.sample_id)
        throw std::invalid_argument("目標の sample_id が sample と一致しません");
    validate_teacher_target(sample.target);

    // provenance に書いた項目は、教師の入力に実際にあるものでなければならない。
    for (const auto& name : sample.target.provenance.privileged_fields) {
        bool found = false;
        for (const auto& field : sample.teacher_fields) {
            if (field.name == name)
                found = true;
        }
        if (!found)
            throw std::invalid_argument("provenance の項目が教師の入力にありません: " + name);
    }

    const auto leaks = find_privileged_leaks(sample.student_fields, sample.target.provenance);
    if (!leaks.empty())
        throw std::runtime_error("生徒の入力に学習時専用の項目が混入しています: " + join_names(leaks));
}

// 観測可能な項目だけを生徒へ渡し、検査してから sample を返す。
DistillSample make_distill_sample(std::string sample_id, std::vector<FeatureField> teacher_fields,
                                  TeacherTarget target) {
    DistillSample sample;
    // 生徒の入力は、教師の全項目を移す前に取り出す。
    sample.student_fields = student_visible_fields(teacher_fields);
    sample.sample_id = std::move(sample_id);
    sample.teacher_fields = std::move(teacher_fields);
    sample.target = std::move(target);
    validate_distill_sample(sample);
    return sample;
}

// KL(教師 || 生徒) を計算する。教師が0の候補は寄与0とする。
double distill_kl_loss(std::span<const double> teacher_probabilities, std::span<const double> student_probabilities) {
    if (teacher_probabilities.size() != student_probabilities.size())
        throw std::invalid_argument("教師と生徒の次元が一致しません");
    require_distribution(teacher_probabilities, "教師の確率分布");
    require_distribution(student_probabilities, "生徒の確率分布");

    double loss = 0.0;
    for (std::size_t index = 0; index < teacher_probabilities.size(); ++index) {
        const double teacher = teacher_probabilities[index];
        // 教師が0の候補は p・log(p/q) が0に収束するので寄与0とする。
        if (teacher <= 0.0)
            continue;
        const double student = student_probabilities[index];
        // 教師が正とした候補を生徒が0にすると対数が発散するので拒否する。
        if (student <= 0.0)
            throw std::invalid_argument("生徒が教師の正の確率の候補を0にしています");
        loss += teacher * std::log(teacher / student);
    }
    return loss;
}

// 目標を検査してから、生徒の予測との KL を返す。
double distill_loss(const TeacherTarget& target, std::span<const double> student_probabilities) {
    validate_teacher_target(target);
    return distill_kl_loss(target.probabilities, student_probabilities);
}

} // namespace kadoka::distill
