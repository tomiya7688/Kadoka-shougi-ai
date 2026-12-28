#pragma once

#include "kadoka/distill/privileged_distill.hpp"

#include <cstdint>
#include <functional>
#include <istream>
#include <span>
#include <string>
#include <vector>

namespace kadoka::distill {

/* {
  "責務": { "DataSplit": "記録を学習用と評価用のどちらに使うかを表す" },
  "処理": ["train: 生徒の学習に使う", "eval: 学習に使わず、生徒の評価にだけ使う"]
} */
enum class DataSplit : std::uint8_t { train = 0, eval = 1 };

/* {
  "責務": { "TeacherRecord": "教師データの1行を読み込んだ結果。学習時専用の値を含むため、配備物へ含めない" },
  "フィールド": {
    "sample": "検査済みの蒸留 sample",
    "game_id": "対局（ゲーム）の識別子。学習と評価の分離の単位",
    "split": "学習用か評価用か",
    "teacher_values": "sample.teacher_fields と同じ並びの値"
  }
} */
struct TeacherRecord {
    DistillSample sample;
    std::string game_id;
    DataSplit split = DataSplit::train;
    std::vector<double> teacher_values;
};

/* {
  "責務": { "StudentSchema": "配備する生徒の入出力の契約。学習時専用の値は持たない" },
  "フィールド": {
    "feature_names": "生徒の入力の項目名（観測可能だけ、この並びが入力の順序）",
    "forbidden_names": "学習時専用の項目名。配備時の観測に現れたら混入とする",
    "action_count": "出力の確率分布の候補数"
  }
} */
struct StudentSchema {
    std::vector<std::string> feature_names;
    std::vector<std::string> forbidden_names;
    std::size_t action_count = 0;
};

/* {
  "責務": { "TeacherDataset": "読み込んだ教師データ全体と、そこから決まる生徒の契約を保持する" },
  "フィールド": { "schema": "生徒の入出力の契約", "records": "入力順の記録" }
} */
struct TeacherDataset {
    StudentSchema schema;
    std::vector<TeacherRecord> records;
};

/* {
  "責務": { "StudentExample": "生徒の学習・評価に渡す1件。観測可能な値と教師の確率分布だけを持つ" },
  "フィールド": {
    "sample_id": "sample の識別子",
    "features": "schema.feature_names の並びの観測可能な値",
    "target": "教師の確率分布"
  }
} */
struct StudentExample {
    std::string sample_id;
    std::vector<double> features;
    std::vector<double> target;
};

/* {
  "責務": { "NamedValue": "配備時の観測の1項目" },
  "フィールド": { "name": "項目名", "value": "値（有限）" }
} */
struct NamedValue {
    std::string name;
    double value = 0.0;
};

// 生徒の推論。観測可能な特徴量だけを受け取り、確率分布を返す。
using StudentPredictor = std::function<std::vector<double>(const std::vector<double>&)>;

/* {
  "責務": { "load_teacher_jsonl": "JSON Lines の教師データを読み、検査して返す" },
  "処理": [
    "1: 空行を飛ばし、各行を解析してキーの過不足を検査する",
    "2: 蒸留 sample を組み立てて混入と目標を検査する",
    "3: 全行で項目の名前・範囲・並びと候補数が同じか検査する",
    "4: sample_id の重複と、game_id が学習と評価にまたがらないことを検査する"
  ],
  "引数": { "input": "UTF-8 の JSON Lines" },
  "戻り値": { "dataset": "検査済みの教師データと生徒の契約" },
  "エラー": {
    "std::invalid_argument": "形式・値・分割が不正、または記録が1件も無い（行番号を含む）",
    "std::runtime_error": "生徒の入力に学習時専用の情報が混入する、または読み込みに失敗した"
  },
  "副作用": "input を読み進める"
} */
TeacherDataset load_teacher_jsonl(std::istream& input);

/* {
  "責務": { "student_examples": "指定した分割の記録から、学習時専用の値を含まない生徒用の例を作る" },
  "処理": ["1: 分割が一致する記録を選ぶ", "2: 生徒の項目名の順に、観測可能な値だけを写す"],
  "引数": { "dataset": "読み込んだ教師データ", "split": "取り出す分割" },
  "戻り値": { "examples": "生徒用の例（入力順。該当が無ければ空）" },
  "副作用": "なし"
} */
std::vector<StudentExample> student_examples(const TeacherDataset& dataset, DataSplit split);

/* {
  "責務": { "make_deploy_features": "配備時の観測を検査し、生徒の入力の並びへ変換する" },
  "処理": [
    "1: 学習時専用の項目名が無いか検査する",
    "2: 未知・重複・不足の項目と有限でない値を拒否する",
    "3: schema の順に値を並べる"
  ],
  "引数": { "schema": "生徒の契約", "observation": "実戦で観測した項目（順不同）" },
  "戻り値": { "features": "生徒の入力" },
  "エラー": {
    "std::runtime_error": "学習時専用の項目が混入している",
    "std::invalid_argument": "未知・重複・不足の項目、または有限でない値"
  },
  "副作用": "なし"
} */
std::vector<double> make_deploy_features(const StudentSchema& schema, std::span<const NamedValue> observation);

/* {
  "責務": { "mean_distill_loss": "生徒だけを呼び出して、例の平均 KL を測る" },
  "処理": ["1: 各例の特徴量を生徒へ渡す", "2: 教師の分布との KL を平均する"],
  "引数": { "examples": "生徒用の例（通常は eval 分割）", "predict": "生徒の推論" },
  "戻り値": { "loss": "平均 KL(教師 || 生徒)。棋力の指標ではない" },
  "エラー": { "std::invalid_argument": "例が空、推論が未設定、または分布が不正" },
  "副作用": "predict を例の数だけ呼ぶ"
} */
double mean_distill_loss(std::span<const StudentExample> examples, const StudentPredictor& predict);

} // namespace kadoka::distill
