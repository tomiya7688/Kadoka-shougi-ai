#include "kadoka/tears_golem/counterfactual_target.hpp"
#include "kadoka/tears_golem/kuhn_cfr.hpp"
#include "kadoka/tears_golem/regret_core.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tears_golem::ArtifactMeta;
using kadoka::tears_golem::CandidateEvaluation;
using kadoka::tears_golem::CandidateEvaluator;
using kadoka::tears_golem::CandidateSource;
using kadoka::tears_golem::CfrConfig;
using kadoka::tears_golem::CounterfactualSample;
using kadoka::tears_golem::KuhnCfrSolver;
using kadoka::tears_golem::ReanalysisCandidate;
using kadoka::tears_golem::RegretTable;
using kadoka::tears_golem::RegretVariant;

// {
//   責務: [require: 条件が偽なら失敗理由を付けて例外を送出する（Release でも検査する）],
//   処理: [1: 条件が偽なら runtime_error を送出する],
//   引数: [condition: 期待する条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら std::runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [near: 2つの実数が許容差以内かを判定する],
//   処理: [1: 差の絶対値を許容差と比べる],
//   引数: [lhs: 比較する値] [rhs: 比較する値] [tolerance: 許容差],
//   戻り値: [near: 許容差以内なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(double lhs, double rhs, double tolerance) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [expect_throw: 処理が std::invalid_argument を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: invalid_argument なら成功、それ以外は失敗にする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [送出されなければ std::runtime_error]
// }
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_regret_matching: 正の後悔に比例した確率と全て非正の時の一様分布を検証する],
//   処理: [1: [2,1,0,-1] は [2/3,1/3,0,0] になる] [2: 全て非正なら一様になる] [3: 空入力は空],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_regret_matching() {
    const std::vector<double> regrets = {2.0, 1.0, 0.0, -1.0};
    const auto probabilities = kadoka::tears_golem::regret_matching(regrets);
    require(near(probabilities[0], 2.0 / 3.0, 1e-12) && near(probabilities[1], 1.0 / 3.0, 1e-12),
            "正の後悔に比例した確率になりません");
    require(probabilities[2] == 0.0 && probabilities[3] == 0.0, "非正の後悔の確率は0である必要があります");
    const std::vector<double> none = {-1.0, 0.0};
    const auto uniform = kadoka::tears_golem::regret_matching(none);
    require(near(uniform[0], 0.5, 1e-12) && near(uniform[1], 0.5, 1e-12), "全て非正の時は一様である必要があります");
    require(kadoka::tears_golem::regret_matching(std::span<const double>{}).empty(), "空入力は空である必要があります");
}

// {
//   責務: [test_config_and_factors: 更新則の名前・設定の検査・DCFR の割引係数の値を検証する],
//   処理: [1: 名前の往復と未知名の拒否] [2: 負の割引指数と NaN の拒否] [3: t=1 の割引係数（alpha=1.5 は 0.5、gamma=2 は 0.25）],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_config_and_factors() {
    for (const RegretVariant variant : {RegretVariant::kVanilla, RegretVariant::kCfrPlus, RegretVariant::kDiscounted}) {
        require(kadoka::tears_golem::parse_variant(kadoka::tears_golem::variant_name(variant)) == variant,
                "更新則の名前が往復しません");
    }
    expect_throw([] { (void)kadoka::tears_golem::parse_variant("unknown"); }, "未知の更新則を拒否できません");
    expect_throw(
        [] { kadoka::tears_golem::validate_cfr_config(CfrConfig{RegretVariant::kDiscounted, -1.0, 0.0, 2.0}); },
        "負の割引指数を拒否できません");
    expect_throw([] { kadoka::tears_golem::validate_cfr_config(CfrConfig{RegretVariant::kDiscounted, 1.5, NAN, 2.0}); },
                 "NaN の割引指数を拒否できません");
    require(near(kadoka::tears_golem::dcfr_positive_factor(1, 1.5), 0.5, 1e-12), "正の後悔の割引係数が不正です");
    require(near(kadoka::tears_golem::dcfr_negative_factor(1, 0.0), 0.5, 1e-12), "負の後悔の割引係数が不正です");
    require(near(kadoka::tears_golem::dcfr_strategy_factor(1, 2.0), 0.25, 1e-12), "平均戦略の割引係数が不正です");
}

// {
//   責務: [test_kuhn_payoff: 終端履歴の利得と不正な履歴の拒否を検証する],
//   処理: [1: bp は第1手番の +1、pbp は -1] [2: 手札3のショーダウンは pp で ±1、bb で ±2] [3: 非終端は拒否],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_kuhn_payoff() {
    require(kadoka::tears_golem::kuhn_payoff_p1({0, 1}, "bp") == 1.0, "bp の利得が不正です");
    require(kadoka::tears_golem::kuhn_payoff_p1({0, 1}, "pbp") == -1.0, "pbp の利得が不正です");
    require(kadoka::tears_golem::kuhn_payoff_p1({2, 1}, "pp") == 1.0, "pp のショーダウンが不正です");
    require(kadoka::tears_golem::kuhn_payoff_p1({0, 1}, "bb") == -2.0, "bb のショーダウンが不正です");
    expect_throw([] { (void)kadoka::tears_golem::kuhn_payoff_p1({0, 1}, "p"); }, "非終端の利得を拒否できません");
}

// {
//   責務: [test_kuhn_convergence: CFR・CFR+・DCFR が Kuhn ポーカーの既知のゲーム値 -1/18 と小さい exploitability に収束することを検証する],
//   処理: [1: 各更新則で 5000 反復する] [2: ゲーム値が -1/18 に近いことを確かめる] [3: exploitability が 0.01 未満か確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [標準出力に結果を書く],
//   エラー: [収束しなければ std::runtime_error]
// }
void test_kuhn_convergence() {
    const double known_value = -1.0 / 18.0;
    for (const RegretVariant variant : {RegretVariant::kVanilla, RegretVariant::kCfrPlus, RegretVariant::kDiscounted}) {
        KuhnCfrSolver solver(CfrConfig{variant, 1.5, 0.0, 2.0});
        for (int i = 0; i < 5000; ++i) {
            solver.iterate();
        }
        const double value = solver.game_value();
        const double exploit = solver.exploitability();
        std::cout << "kuhn " << kadoka::tears_golem::variant_name(variant) << " iterations=" << solver.iterations()
                  << " game_value=" << value << " exploitability=" << exploit << '\n';
        require(near(value, known_value, 0.01), "ゲーム値が既知値 -1/18 に近づいていません");
        require(exploit < 0.01, "exploitability が十分に小さくなっていません");
    }
}

// {
//   責務: [test_regret_artifacts_are_separate: regret model と average strategy model が別の文字列で、読み込み時に互いの値を持たないことを検証する],
//   処理: [1: 反復後に2つの artifact を作る] [2: regret 側を読むと平均戦略は0、average 側を読むと累積後悔は0] [3: 版名と反復数が保存される],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_regret_artifacts_are_separate() {
    KuhnCfrSolver solver(CfrConfig{RegretVariant::kCfrPlus, 1.5, 0.0, 2.0});
    for (int i = 0; i < 50; ++i) {
        solver.iterate();
    }
    const ArtifactMeta meta{"kuhn-v1", RegretVariant::kCfrPlus, solver.iterations()};
    const std::string regret_text = kadoka::tears_golem::serialize_regret_artifact(solver.table(), meta);
    const std::string average_text = kadoka::tears_golem::serialize_average_artifact(solver.table(), meta);
    require(regret_text != average_text, "2つの artifact が同じ内容です");

    ArtifactMeta loaded_meta;
    const RegretTable regret = kadoka::tears_golem::load_regret_artifact(regret_text, loaded_meta);
    require(loaded_meta.game_adapter == "kuhn-v1" && loaded_meta.iteration == 50 &&
                loaded_meta.variant == RegretVariant::kCfrPlus,
            "regret artifact の meta が保存されていません");
    for (const auto& [key, entry] : regret.entries()) {
        for (const double sum : entry.strategy_sum) {
            require(sum == 0.0, "regret artifact に平均戦略が混ざっています");
        }
    }
    const RegretTable average = kadoka::tears_golem::load_average_artifact(average_text, loaded_meta);
    for (const auto& [key, entry] : average.entries()) {
        for (const double regret_value : entry.regret_sum) {
            require(regret_value == 0.0, "average artifact に累積後悔が混ざっています");
        }
    }
}

// {
//   責務: [test_resume_matches_straight_run: 途中で保存して再開した結果が、続けて実行した結果と同じ artifact になることを検証する],
//   処理: [1: 300反復を続けて実行する] [2: 150反復後に artifact を作り、新しいソルバへ復元して150反復する] [3: 2つの最終 artifact が完全に一致するか確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [一致しなければ std::runtime_error]
// }
void test_resume_matches_straight_run() {
    const CfrConfig config{RegretVariant::kDiscounted, 1.5, 0.0, 2.0};
    KuhnCfrSolver straight(config);
    for (int i = 0; i < 300; ++i) {
        straight.iterate();
    }

    KuhnCfrSolver first(config);
    for (int i = 0; i < 150; ++i) {
        first.iterate();
    }
    const ArtifactMeta meta{"kuhn-v1", RegretVariant::kDiscounted, first.iterations()};
    const std::string regret_text = kadoka::tears_golem::serialize_regret_artifact(first.table(), meta);
    const std::string average_text = kadoka::tears_golem::serialize_average_artifact(first.table(), meta);

    ArtifactMeta regret_meta;
    ArtifactMeta average_meta;
    const RegretTable regret = kadoka::tears_golem::load_regret_artifact(regret_text, regret_meta);
    const RegretTable average = kadoka::tears_golem::load_average_artifact(average_text, average_meta);
    KuhnCfrSolver resumed(config);
    resumed.restore(regret, average, regret_meta.iteration, config);
    for (int i = 0; i < 150; ++i) {
        resumed.iterate();
    }
    require(resumed.iterations() == straight.iterations(), "再開後の反復数が一致しません");
    const ArtifactMeta final_meta{"kuhn-v1", RegretVariant::kDiscounted, straight.iterations()};
    require(kadoka::tears_golem::serialize_regret_artifact(resumed.table(), final_meta) ==
                kadoka::tears_golem::serialize_regret_artifact(straight.table(), final_meta),
            "再開後の regret model が続けて実行した結果と一致しません");
    require(kadoka::tears_golem::serialize_average_artifact(resumed.table(), final_meta) ==
                kadoka::tears_golem::serialize_average_artifact(straight.table(), final_meta),
            "再開後の average strategy model が続けて実行した結果と一致しません");
}

// {
//   責務: [test_artifact_rejections: 壊れた・不一致な artifact を拒否することを検証する],
//   処理: [1: 末尾の改行の無い（切り詰めた）本文を拒否する] [2: 版ヘッダの違いを拒否する] [3: 同じ識別子の重複と負の平均戦略を拒否する] [4: 未知の更新則と NaN を拒否する] [5: 復元時に識別子が一致しなければ拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_artifact_rejections() {
    ArtifactMeta meta;
    const std::string valid =
        "KTG-REGRET-ARTIFACT\t1\ngame_adapter\tkuhn-v1\nvariant\tvanilla\niteration\t1\nentry\t0p\t1 2\n";
    require(kadoka::tears_golem::load_regret_artifact(valid, meta).find("0p") != nullptr,
            "正しい artifact が読めません");

    expect_throw([&] { (void)kadoka::tears_golem::load_regret_artifact(valid.substr(0, valid.size() - 1), meta); },
                 "切り詰めた artifact を拒否できません");
    expect_throw([&] { (void)kadoka::tears_golem::load_average_artifact(valid, meta); },
                 "別の版ヘッダの artifact を拒否できません");
    expect_throw([&] { (void)kadoka::tears_golem::load_regret_artifact(valid + "entry\t0p\t1 2\n", meta); },
                 "識別子の重複を拒否できません");
    expect_throw(
        [&] {
            (void)kadoka::tears_golem::load_average_artifact(
                "KTG-AVERAGE-ARTIFACT\t1\ngame_adapter\tkuhn-v1\nvariant\tvanilla\niteration\t1\nentry\t0p\t-1 2\n",
                meta);
        },
        "負の平均戦略を拒否できません");
    expect_throw(
        [&] {
            (void)kadoka::tears_golem::load_regret_artifact(
                "KTG-REGRET-ARTIFACT\t1\ngame_adapter\tkuhn-v1\nvariant\tnone\niteration\t1\n", meta);
        },
        "未知の更新則を拒否できません");
    expect_throw(
        [&] {
            (void)kadoka::tears_golem::load_regret_artifact(
                "KTG-REGRET-ARTIFACT\t1\ngame_adapter\tkuhn-v1\nvariant\tvanilla\niteration\t1\nentry\t0p\tnan 2\n",
                meta);
        },
        "NaN を拒否できません");

    KuhnCfrSolver solver;
    RegretTable regret;
    regret.ensure("0", 2);
    RegretTable average;
    average.ensure("1", 2);
    expect_throw([&] { solver.restore(regret, average, 0, CfrConfig{}); }, "識別子の不一致を拒否できません");
}

// {
//   責務: [test_tuning_sheet: 手動の調整シートの読み取りと検査を検証する],
//   処理: [1: 空の本文は既定値になる] [2: 有効な値を読む] [3: 未知のキー・重複・負の割引指数を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_tuning_sheet() {
    const auto defaults = kadoka::tears_golem::parse_tuning_sheet("");
    require(defaults.cfr.variant == RegretVariant::kVanilla && defaults.reanalysis_capacity == 16,
            "既定値が読めません");
    const auto sheet = kadoka::tears_golem::parse_tuning_sheet(
        "# 手動で編集する\nvariant=discounted\ndcfr_alpha=1.0\nreanalysis_capacity=4\nevidence=league-example\n");
    require(sheet.cfr.variant == RegretVariant::kDiscounted && near(sheet.cfr.dcfr_alpha, 1.0, 1e-12) &&
                sheet.reanalysis_capacity == 4 && sheet.evidence == "league-example",
            "調整シートの値が読めません");
    expect_throw([] { (void)kadoka::tears_golem::parse_tuning_sheet("unknown=1\n"); }, "未知のキーを拒否できません");
    expect_throw([] { (void)kadoka::tears_golem::parse_tuning_sheet("dcfr_alpha=1\ndcfr_alpha=2\n"); },
                 "重複を拒否できません");
    expect_throw([] { (void)kadoka::tears_golem::parse_tuning_sheet("dcfr_beta=-0.5\n"); },
                 "負の割引指数を拒否できません");
}

// {
//   責務: [test_regret_targets: 未選択候補から後悔の目標が作られ、実際の手と評価の無い候補は目標にならないことを検証する],
//   処理: [1: 実際の手 A=0.2、候補 B=0.5、C は評価無し、D=0.1 の局面を作る] [2: B の後悔は 0.3、D は 0 になり、A と C は含まれない] [3: 信頼度は両者の小さい方],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_regret_targets() {
    CounterfactualSample sample;
    sample.game = "shogi";
    sample.state_ref = "state-1";
    sample.model_version = "model-1";
    sample.legal_candidates = {"7g7f", "2g2f", "3g3f", "8h2b"};
    sample.actual_action = "7g7f";
    sample.evaluations = {
        CandidateEvaluation{"7g7f", 0.2, CandidateSource::kDeepSearch, 0.9, 100000, 12, 1.5, "a"},
        CandidateEvaluation{"2g2f", 0.5, CandidateSource::kMcts, 0.4, std::nullopt, std::nullopt, std::nullopt, "b"},
        CandidateEvaluation{"3g3f", std::nullopt, CandidateSource::kShallowGuess, 0.1, std::nullopt, std::nullopt,
                            std::nullopt, ""},
        CandidateEvaluation{"8h2b", 0.1, CandidateSource::kDeepSearch, 0.8, std::nullopt, std::nullopt, std::nullopt,
                            "d"},
    };
    const auto targets = kadoka::tears_golem::make_regret_targets(sample);
    require(targets.size() == 2, "後悔の目標の件数が不正です");
    require(targets[0].action == "2g2f" && near(targets[0].instantaneous_regret, 0.3, 1e-12) &&
                near(targets[0].confidence, 0.4, 1e-12),
            "未選択候補の後悔と信頼度が不正です");
    require(targets[1].action == "8h2b" && targets[1].instantaneous_regret == 0.0,
            "実際の手より低い候補の後悔は0である必要があります");

    sample.evaluations[0].value = std::nullopt;
    require(kadoka::tears_golem::make_regret_targets(sample).empty(),
            "実際の手の値が無い時は代用値を作ってはいけません");
}

// {
//   責務: [test_sample_validation: 学習データの schema の契約違反を拒否し、完全情報で情報集合と到達確率を空にできることを検証する],
//   処理: [1: 完全情報の空項目は有効] [2: 実際の手の欠落・合法手の重複・信頼度の範囲外・到達確率の範囲外・NaN を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_sample_validation() {
    CounterfactualSample sample;
    sample.game = "shogi";
    sample.state_ref = "state-1";
    sample.model_version = "model-1";
    sample.legal_candidates = {"7g7f", "2g2f"};
    sample.actual_action = "7g7f";
    sample.evaluations = {
        CandidateEvaluation{"7g7f", 0.2, CandidateSource::kMcts, 0.5, std::nullopt, std::nullopt, std::nullopt, ""}};
    kadoka::tears_golem::validate_counterfactual_sample(sample);
    require(!sample.information_set_ref.has_value() && !sample.reach_probability.has_value(),
            "完全情報の項目は空である必要があります");

    auto broken = sample;
    broken.actual_action = "1a1b";
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); },
                 "実際の手の欠落を拒否できません");
    broken = sample;
    broken.legal_candidates.push_back("7g7f");
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); }, "合法手の重複を拒否できません");
    broken = sample;
    broken.evaluations[0].confidence = 1.5;
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); },
                 "信頼度の範囲外を拒否できません");
    broken = sample;
    broken.evaluations[0].value = NAN;
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); }, "NaN の評価値を拒否できません");
    broken = sample;
    broken.reach_probability = 2.0;
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); },
                 "到達確率の範囲外を拒否できません");
    broken = sample;
    broken.information_set_ref = "";
    expect_throw([&] { kadoka::tears_golem::validate_counterfactual_sample(broken); },
                 "空の情報集合参照を拒否できません");
}

// {
//   責務: [test_reanalysis_queue: 再解析の優先度順の選択、件数の上限、同点の決定的な順序を検証する],
//   処理: [1: 優先度 0.8*0.5=0.4、0.3*0.2=0.06、0.4*0.5=0.2 の3件を作る] [2: 上限2件で上位2件を選ぶ] [3: 上限0は空、同点は state_ref 昇順],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_reanalysis_queue() {
    const std::vector<ReanalysisCandidate> candidates = {
        {"b", 0.8, 0.5},
        {"c", 0.3, 0.8},
        {"a", 0.4, 0.5},
    };
    const auto queue = kadoka::tears_golem::select_reanalysis_queue(candidates, 2);
    require(queue.size() == 2 && queue[0].state_ref == "b" && queue[1].state_ref == "a", "優先度順の選択が不正です");
    require(kadoka::tears_golem::select_reanalysis_queue(candidates, 0).empty(), "上限0で空になりません");
    const std::vector<ReanalysisCandidate> tied = {{"z", 0.5, 0.0}, {"y", 0.5, 0.0}};
    const auto ordered = kadoka::tears_golem::select_reanalysis_queue(tied, 2);
    require(ordered[0].state_ref == "y" && ordered[1].state_ref == "z", "同点の順序が決定的ではありません");
}

// {
//   責務: [test_reanalysis_relabel: 再解析の評価の置き換え規則、元の学習データを変えないこと、不正な再解析結果の拒否を検証する],
//   処理: [1: 値の無い候補に再解析の値を入れる] [2: 信頼度が下がる再解析では既存の評価を残す] [3: 元の学習データが変わらないことを確かめる] [4: 合法手外・出どころ違い・手の不一致を拒否する] [5: 更新後の後悔の目標を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_reanalysis_relabel() {
    CounterfactualSample sample;
    sample.game = "shogi";
    sample.state_ref = "state-1";
    sample.model_version = "model-1";
    sample.legal_candidates = {"7g7f", "2g2f", "6i7h"};
    sample.actual_action = "7g7f";
    sample.evaluations = {
        CandidateEvaluation{"7g7f", 0.1, CandidateSource::kShallowGuess, 0.3, std::nullopt, std::nullopt, std::nullopt,
                            "shallow"},
        CandidateEvaluation{"2g2f", std::nullopt, CandidateSource::kShallowGuess, 0.0, std::nullopt, std::nullopt,
                            std::nullopt, ""},
    };
    const CandidateEvaluator evaluator = [](const std::string& action) {
        if (action == "2g2f") {
            return CandidateEvaluation{"2g2f",       0.5,   CandidateSource::kReanalysis, 0.9, std::nullopt, 16,
                                       std::nullopt, "deep"};
        }
        return CandidateEvaluation{"7g7f",       0.2,  CandidateSource::kReanalysis, 0.2, std::nullopt, std::nullopt,
                                   std::nullopt, "low"};
    };
    const auto updated = kadoka::tears_golem::relabel_sample(sample, {"2g2f", "7g7f"}, evaluator);
    require(sample.evaluations.size() == 2 && !sample.evaluations[1].value, "元の学習データが変わりました");
    require(updated.evaluations.size() == 2 && updated.evaluations[1].value && *updated.evaluations[1].value == 0.5 &&
                updated.evaluations[1].source == CandidateSource::kReanalysis,
            "値の無い候補に再解析の値が入っていません");
    require(updated.evaluations[0].value && *updated.evaluations[0].value == 0.1 &&
                updated.evaluations[0].provenance == "shallow",
            "信頼度が下がる再解析で既存の評価が置き換わりました");
    const auto targets = kadoka::tears_golem::make_regret_targets(updated);
    require(targets.size() == 1 && targets[0].action == "2g2f" && near(targets[0].instantaneous_regret, 0.4, 1e-12) &&
                near(targets[0].confidence, 0.3, 1e-12),
            "再解析後の後悔の目標が不正です");

    bool rejected = false;
    try {
        (void)kadoka::tears_golem::relabel_sample(sample, {"9i9h"}, evaluator);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "合法手外の手を拒否できません");
    const CandidateEvaluator shallow = [](const std::string& action) {
        return CandidateEvaluation{action,       0.3, CandidateSource::kShallowGuess, 0.5, std::nullopt, std::nullopt,
                                   std::nullopt, ""};
    };
    rejected = false;
    try {
        (void)kadoka::tears_golem::relabel_sample(sample, {"2g2f"}, shallow);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "出どころが kReanalysis でない結果を拒否できません");
}

} // namespace

int main() {
    int failures = 0;
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"regret_matching", test_regret_matching},
        {"config_and_factors", test_config_and_factors},
        {"kuhn_payoff", test_kuhn_payoff},
        {"kuhn_convergence", test_kuhn_convergence},
        {"regret_artifacts_are_separate", test_regret_artifacts_are_separate},
        {"resume_matches_straight_run", test_resume_matches_straight_run},
        {"artifact_rejections", test_artifact_rejections},
        {"tuning_sheet", test_tuning_sheet},
        {"regret_targets", test_regret_targets},
        {"sample_validation", test_sample_validation},
        {"reanalysis_queue", test_reanalysis_queue},
        {"reanalysis_relabel", test_reanalysis_relabel},
    };
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
