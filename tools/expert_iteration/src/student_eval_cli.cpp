#include "kadoka/expert_iteration/student_net.hpp"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

/*
{
  "責務": "重みファイルと特徴量（標準入力の数値列）から、Student の方策 logits と価値を標準出力へ書く（学習器との突き合わせに使う）",
  "処理": ["1: 重みを読む", "2: 特徴量を in_dim 個読む", "3: forward の結果を1行ずつ書く"],
  "引数": {"argv[1]": "重みファイル"},
  "戻り値": "終了コード（0 は成功、2 は引数や入力の誤り）"
}
*/
int main(int argc, char** argv) {
    using kadoka::expert_iteration::PolicyValueNet;
    if (argc != 2) {
        std::cerr << "usage: kadoka_student_eval <weights>\n";
        return 2;
    }
    PolicyValueNet net;
    std::string error;
    if (!net.load(argv[1], &error)) {
        std::cerr << "load failed: " << error << '\n';
        return 2;
    }
    std::vector<float> features(net.in_dim());
    for (float& f : features) {
        if (!(std::cin >> f)) {
            std::cerr << "expected " << net.in_dim() << " features\n";
            return 2;
        }
    }
    std::vector<float> logits;
    float value = 0.0f;
    net.forward(features, logits, value);
    std::printf("value %.9g\n", static_cast<double>(value));
    for (std::size_t i = 0; i < logits.size(); ++i) std::printf("logit %zu %.9g\n", i, static_cast<double>(logits[i]));
    return 0;
}
