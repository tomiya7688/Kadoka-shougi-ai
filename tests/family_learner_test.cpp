#include "kadoka/training/family_learner.hpp"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

namespace training = ::kadoka::shogi::training;
using training::LearningFamily;

int failures = 0;

/*
{
  "責務": { "check": "条件を確かめ、失敗を数える" },
  "引数": { "ok": "条件", "name": "検査名" },
  "戻り値": { "void": "なし" }
}
*/
void check(bool ok, const std::string& name) {
    if (!ok) {
        std::cerr << "FAIL: " << name << '\n';
        ++failures;
    }
}

/*
{
  "責務": { "near": "浮動小数の一致を判定する" },
  "引数": { "a": "値", "b": "期待値" },
  "戻り値": { "ok": "差が 1e-12 以下なら true" }
}
*/
bool near(double a, double b) {
    return std::abs(a - b) <= 1e-12;
}

/*
{
  "責務": { "rejects": "処理が例外を投げることを判定する" },
  "引数": { "action": "処理" },
  "戻り値": { "ok": "例外なら true" }
}
*/
template <class F> bool rejects(F action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "train_one": "学習率 0.5・割引 0.5・1周で、指定の行を学習する" },
  "引数": { "family": "系統", "records": "行" },
  "戻り値": { "model": "学習後のモデル" }
}
*/
training::LearnerModel train_one(LearningFamily family, const std::vector<training::LearnerRecord>& records) {
    std::map<std::string, double> params{{"learning_rate", 0.5}, {"epochs", 1}}; // 手計算用の値（#211 仮）
    if (family == LearningFamily::td || family == LearningFamily::n_step_td || family == LearningFamily::td_lambda ||
        family == LearningFamily::q)
        params["discount"] = 0.5;
    if (family == LearningFamily::n_step_td)
        params["n_step"] = 2;
    if (family == LearningFamily::td_lambda)
        params["trace_decay"] = 1.0;
    auto model = training::make_learner_model(family, params, 1);
    training::train_learner(model, records, "test-v1");
    return model;
}

} // namespace

/*
{
  "責務": { "main": "登録、手計算との一致、重み、全系統の学習と保存再読込、再開、拒否を検査する" },
  "戻り値": { "code": "失敗が無ければ 0" }
}
*/
int main() {
    training::TrainingTemplateRegistry registry;
    training::register_learner_training_templates(registry);
    check(registry.size() == 12, "12系統を登録する");
    check(rejects([&] { training::register_learner_training_templates(registry); }), "二重登録を拒否する");

    // 重み = source_strength × confidence = 0.5 × 0.5
    const training::LearnerRecord row{"e", "s0", "a", 0.0, 1.0, 0.5, 0.5, {"a", "b"}, {1.0, -1.0}};
    check(near(train_one(LearningFamily::value, {row}).values.at("s0"), 0.125), "value の重み付き更新");

    auto first = row;
    first.source_strength = first.confidence = 1.0;
    auto second = first;
    second.state = "s1";
    second.reward = 1.0;
    // TD(0): s0 の教師は 0 + 0.5×V(s1)=0、s1 の教師は 1
    const auto td = train_one(LearningFamily::td, {first, second});
    check(near(td.values.at("s0"), 0.0) && near(td.values.at("s1"), 0.5), "TD(0)");
    // 2-step: s0 の教師は 0 + 0.5×1 = 0.5
    check(near(train_one(LearningFamily::n_step_td, {first, second}).values.at("s0"), 0.25), "n-step");
    check(near(train_one(LearningFamily::td_lambda, {first, second}).values.at("s0"), 0.25), "TD(lambda=1)");
    const auto self_play = train_one(LearningFamily::self_play, {first, second});
    check(near(self_play.values.at("s0"), 0.5) && near(self_play.values.at("s1"), -0.5), "自己対局の手番視点");
    check(near(train_one(LearningFamily::q, {second}).q_values.at("s1").at("a"), 0.5), "Q 学習");
    // 方策: 確率 0.5、有利さ 1、学習率 0.5
    check(near(train_one(LearningFamily::policy, {first}).logits.at("s0").at("a"), 0.25), "方策勾配");
    // advantage = 1、beta = 1 なので重みは e
    check(near(train_one(LearningFamily::offline_rl, {first}).logits.at("s0").at("a"), 0.25 * std::exp(1.0)),
          "advantage 重み");
    // 蒸留: g = 0.5 - softmax(1,-1)[0]
    const double teacher = 1.0 / (1.0 + std::exp(-2.0));
    check(near(train_one(LearningFamily::distillation, {first}).logits.at("s0").at("a"), -0.5 * (0.5 - teacher)),
          "蒸留の勾配降下");

    auto zero = first;
    zero.confidence = 0.0;
    check(near(train_one(LearningFamily::value, {zero}).values.at("s0"), 0.0), "重み 0 は変えない");

    const auto data = training::synthetic_learner_records();
    for (const LearningFamily family : ::kadoka::ai_technique::kLearningFamilies) {
        const std::string name(::kadoka::ai_technique::learning_family_name(family));
        auto model = training::make_learner_model(family, {{"learning_rate", 0.1}, {"epochs", 5}}, 7);
        const auto report = training::train_learner(model, data, "synthetic-v1");
        check(report.records == 12 && report.updates == 60 && !report.metrics.empty(), name + ": 学習の実行");
        std::stringstream saved;
        training::save_learner_model(model, saved);
        const std::string text = saved.str();
        const auto loaded = training::load_learner_model(saved);
        std::stringstream again;
        training::save_learner_model(loaded, again);
        check(again.str() == text, name + ": 保存と再読込");

        // 2周 + 3周 の再開は、5周の連続学習と一致する
        auto resumed = training::make_learner_model(family, {{"learning_rate", 0.1}, {"epochs", 2}}, 7);
        training::train_learner(resumed, data, "synthetic-v1");
        resumed.parameters["epochs"] = 3;
        training::train_learner(resumed, data, "synthetic-v1");
        resumed.parameters["epochs"] = 5;
        std::stringstream continued;
        training::save_learner_model(resumed, continued);
        check(continued.str() == text, name + ": 再開の一致");
        check(rejects([&] {
                  std::istringstream cut(text.substr(0, text.size() - 4));
                  (void)training::load_learner_model(cut);
              }),
              name + ": 途中で切れたモデルの拒否");
    }

    check(rejects([] { (void)training::make_learner_model(LearningFamily::value, {{"discount", 0.5}}, 0); }),
          "未知のパラメータ");
    check(rejects([] { (void)training::make_learner_model(LearningFamily::value, {{"learning_rate", 2.0}}, 0); }),
          "範囲外");
    check(rejects([] {
              std::istringstream in("e\ts\ta\t0\t1\t2\t1\t-\t-\n");
              (void)training::read_learner_records(in);
          }),
          "重みの範囲外");
    check(rejects([&] {
              auto no_actions = first;
              no_actions.actions.clear();
              (void)train_one(LearningFamily::policy, {no_actions});
          }),
          "方策に合法手が無い");
    std::istringstream good("# comment\ne\tlnsgkgsnl b - 1\ta\t0\t1\t1\t1\ta,b\t-\n");
    check(training::read_learner_records(good).front().state == "lnsgkgsnl b - 1", "空白を含むキー");
    return failures == 0 ? 0 : 1;
}
