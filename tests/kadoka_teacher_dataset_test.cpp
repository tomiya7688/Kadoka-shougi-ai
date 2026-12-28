#include "kadoka/distill/teacher_dataset.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::distill;

/* {
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "throws": "関数が指定の例外型を送出するか判定する" },
  "引数": { "action": "実行する関数" },
  "戻り値": { "thrown": "送出すれば true" }
} */
template <typename Exception> bool throws(const std::function<void()>& action) {
    try {
        action();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

/* {
  "責務": { "line": "合成した教師データの1行を作る" },
  "処理": ["1: 観測可能な x と学習時専用の hidden を置く", "2: 教師の確率は x と hidden の両方から作る"],
  "引数": { "index": "通し番号", "split": "train か eval", "hidden": "学習時専用の値", "game": "game_id" },
  "戻り値": { "json": "改行付きの1行" }
} */
std::string line(const int index, const std::string& split, const double hidden, const std::string& game) {
    const double x = (index % 7 - 3) / 3.0;
    const double p = 1.0 / (1.0 + std::exp(-(2.0 * x + 0.3 * hidden)));
    std::ostringstream out;
    out.precision(17);
    out << R"({"schema":"kadoka-privileged-teacher-v1","sample_id":"s)" << index << R"(","game_id":")" << game
        << R"(","split":")" << split << R"(","teacher_id":"synthetic-teacher","fields":[)"
        << R"({"name":"x","scope":"observable","value":)" << x << R"(},)"
        << R"({"name":"hidden","scope":"privileged","value":)" << hidden << R"(}],"privileged_fields":["hidden"],)"
        << R"("probabilities":[)" << p << ',' << 1.0 - p << "]}\n";
    return out.str();
}

/* {
  "責務": { "synthetic": "学習 40 件と評価 14 件の合成データを作る" },
  "引数": { "hidden_sign": "学習時専用の値の符号（生徒の入力に影響しないことの確認に使う）" },
  "戻り値": { "text": "JSON Lines" }
} */
std::string synthetic(const double hidden_sign) {
    std::string text;
    for (int index = 0; index < 54; ++index) {
        const std::string split = index < 40 ? "train" : "eval";
        text += line(index, split, hidden_sign * (index % 2 == 0 ? 1.0 : -1.0), split + std::to_string(index / 4));
    }
    return text;
}

/* {
  "責務": { "load": "文字列を教師データとして読む" },
  "引数": { "text": "JSON Lines" },
  "戻り値": { "dataset": "読み込み結果" }
} */
TeacherDataset load(const std::string& text) {
    std::istringstream input(text);
    return load_teacher_jsonl(input);
}

/* {
  "責務": { "test_student_never_sees_privileged": "学習時専用の値を変えても生徒の入力が変わらないことを確認する" }
} */
void test_student_never_sees_privileged() {
    const TeacherDataset first = load(synthetic(1.0));
    const TeacherDataset second = load(synthetic(-1.0));
    require(first.schema.feature_names == std::vector<std::string>{"x"}, "生徒の項目は x だけ");
    require(first.schema.forbidden_names == std::vector<std::string>{"hidden"}, "禁止項目は hidden");
    const auto left = student_examples(first, DataSplit::train);
    const auto right = student_examples(second, DataSplit::train);
    require(left.size() == 40 && right.size() == 40, "学習は40件");
    require(student_examples(first, DataSplit::eval).size() == 14, "評価は14件");
    for (std::size_t i = 0; i < left.size(); ++i)
        require(left[i].features.size() == 1 && left[i].features == right[i].features, "入力は hidden に依存しない");
}

/* {
  "責務": { "test_synthetic_distillation": "合成データで小さな生徒を学習し、評価分割の損失が下がることを確認する" },
  "処理": ["1: 2候補の線形ロジスティック生徒を勾配降下する", "2: eval の平均 KL を学習前後で比べる", "3: 配備の入力で推論する"]
} */
void test_synthetic_distillation() {
    const TeacherDataset dataset = load(synthetic(1.0));
    const auto train = student_examples(dataset, DataSplit::train);
    const auto eval = student_examples(dataset, DataSplit::eval);
    double weight = 0.0;
    double bias = 0.0;
    const StudentPredictor predict = [&](const std::vector<double>& features) {
        const double p = 1.0 / (1.0 + std::exp(-(weight * features.at(0) + bias)));
        return std::vector<double>{p, 1.0 - p};
    };
    const double before = mean_distill_loss(eval, predict);
    for (int epoch = 0; epoch < 200; ++epoch) {
        for (const auto& example : train) {
            const double error = predict(example.features)[0] - example.target[0];
            weight -= 0.1 * error * example.features[0];
            bias -= 0.1 * error;
        }
    }
    const double after = mean_distill_loss(eval, predict);
    require(after < before * 0.2, "評価の損失が下がるべき");
    const std::vector<NamedValue> observation{{"x", 1.0}};
    require(predict(make_deploy_features(dataset.schema, observation))[0] > 0.5, "配備の推論");
}

/* {
  "責務": { "test_deploy_rejects": "配備の入力の混入・未知・不足・重複・非有限を拒否することを確認する" }
} */
void test_deploy_rejects() {
    const StudentSchema schema = load(synthetic(1.0)).schema;
    const auto call = [&](const std::vector<NamedValue>& observation) {
        return [&schema, observation] { (void)make_deploy_features(schema, observation); };
    };
    require(throws<std::runtime_error>(call({{"x", 0.0}, {"hidden", 1.0}})), "混入を拒否");
    require(throws<std::invalid_argument>(call({{"x", 0.0}, {"y", 1.0}})), "未知を拒否");
    require(throws<std::invalid_argument>(call({})), "不足を拒否");
    require(throws<std::invalid_argument>(call({{"x", 0.0}, {"x", 0.0}})), "重複を拒否");
    require(throws<std::invalid_argument>(call({{"x", std::nan("")}})), "非有限を拒否");
    require(throws<std::invalid_argument>([] { (void)mean_distill_loss({}, nullptr); }), "空の評価を拒否");
}

/* {
  "責務": { "test_loader_rejects": "壊れた教師データと分割の漏れを拒否することを確認する" }
} */
void test_loader_rejects() {
    const std::string good = line(0, "train", 1.0, "g");
    const auto replaced = [&good](const std::string& from, const std::string& to) {
        std::string text = good;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    const auto invalid = [](const std::string& text) {
        return throws<std::invalid_argument>([&text] { (void)load(text); });
    };
    require(invalid(""), "空のファイル");
    require(invalid("{\n"), "壊れた JSON");
    require(invalid(replaced("\"split\":\"train\"", "\"split\":\"test\"")), "未知の split");
    require(invalid(replaced("{\"schema\"", "{\"future\":1,\"schema\"")), "未知のキー");
    require(invalid(replaced("teacher-v1", "teacher-v2")), "未対応の schema");
    require(invalid(good + good), "sample_id の重複");
    require(invalid(good + line(1, "eval", 1.0, "g")), "game_id が分割をまたぐ");
    std::string other = line(1, "train", 1.0, "g");
    other.replace(other.find("\"privileged\""), 12, "\"observable\"");
    other.replace(other.find("[\"hidden\"]"), 10, "[]");
    require(invalid(good + other), "行ごとに範囲が揺れる");
    const std::string leak = replaced("\"privileged_fields\":[\"hidden\"]", "\"privileged_fields\":[\"x\"]");
    require(throws<std::runtime_error>([&leak] { (void)load(leak); }), "教師が使った観測項目は混入");
}

} // namespace

int main() {
    try {
        test_student_never_sees_privileged();
        test_synthetic_distillation();
        test_deploy_rejects();
        test_loader_rejects();
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
