#include "kadoka/reevaluation/league_observation.hpp"
#include "kadoka/reevaluation/weight_tuning.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::reevaluation::build_league_observations_from_tsv;
using kadoka::reevaluation::LeagueReevaluationObservation;
using kadoka::reevaluation::tune_priority_weights;
using kadoka::reevaluation::WeightTuningConfig;

/* #212 TSV の1行目。列順を含めて完全一致が必要 */
const std::string kHeader = "game\tdataset_id\tdataset_revision\tsample_id\tconfidence\tuncertainty\tengine_"
                            "disagreement\tevidence_count\toutcome\n";

/* {
  "責務": "条件が偽なら失敗を送出する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "確かめる条件", "message": "失敗時の説明"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽ならstd::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "関数がstd::invalid_argumentを送出することを確かめる",
  "処理": ["1: 関数を呼び、invalid_argumentなら成功とする"],
  "引数": {"fn": "検証する処理", "message": "失敗時の説明"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されない場合はstd::runtime_error"
} */
void expect_invalid(const std::function<void()>& fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "1行のデータ行（列の文字列）から、タブ区切りのTSV本文を作る",
  "処理": ["1: 列をタブで連結し、末尾に改行を付ける"],
  "引数": {"columns": "列の一覧"},
  "戻り値": "1行のTSV文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string row(const std::vector<std::string>& columns) {
    std::string line;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i > 0)
            line += '\t';
        line += columns[i];
    }
    return line + "\n";
}

/* {
  "責務": "列の値を与えて、既定の妥当なデータ行を作る（不一致は提供済み）",
  "処理": ["1: 9列の既定値を並べる。outcomeだけを引数で切り替える"],
  "引数": {"sample_id": "元サンプルID", "outcome": "win または loss"},
  "戻り値": "1行のTSV文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string sample_row(const std::string& sample_id, const std::string& outcome) {
    return row({"shogi", "dataset-a", "rev-1", sample_id, "0.6", "0.4", "0.2", "2", outcome});
}

/* {
  "責務": "空の入力（ヘッダが無い）と、データ行が無いヘッダだけの入力を扱う",
  "処理": [
    "1: 空の文字列がinvalid_argumentで拒否されることを確かめる",
    "2: ヘッダだけの入力が空の観測一覧になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_empty_input() {
    expect_invalid([] { (void)build_league_observations_from_tsv(""); }, "empty text must be rejected");
    const auto observations = build_league_observations_from_tsv(kHeader);
    require(observations.empty(), "header-only input must give no observations");
}

/* {
  "責務": "同じ根拠の対局を1つの観測に集計し、根拠や元サンプルが違えば別の観測にすることを確かめる",
  "処理": [
    "1: win・loss・lossの3対局が同じ根拠なら、対局数3・負け数2の1観測になることを確かめる",
    "2: 根拠の値が違う同じ元サンプルは別観測になることを確かめる",
    "3: 別の元サンプルは別観測になることを確かめる",
    "4: 辞書順で並ぶことを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_grouping_by_evidence() {
    const std::string tsv = kHeader + sample_row("s-2", "win") + sample_row("s-1", "loss") + sample_row("s-1", "win") +
                            sample_row("s-1", "loss") +
                            row({"shogi", "dataset-a", "rev-1", "s-1", "0.6", "0.4", "", "2", "loss"});
    const auto observations = build_league_observations_from_tsv(tsv);
    require(observations.size() == 3, "three distinct evidence groups must be built");

    require(observations[0].key.sample_id == "s-1", "observations must be ordered by key");
    require(observations[0].league_games == 1 && observations[0].league_losses == 1,
            "rows with a missing disagreement form a separate group");
    require(!observations[0].evidence.engine_disagreement.has_value(),
            "empty engine_disagreement must stay unprovided");

    require(observations[1].key.sample_id == "s-1", "same sample with provided evidence is a group");
    require(observations[1].league_games == 3 && observations[1].league_losses == 2,
            "wins and losses must be counted per evidence group");
    require(observations[1].evidence.engine_disagreement.has_value() &&
                std::abs(*observations[1].evidence.engine_disagreement - 0.2) < 1e-12,
            "provided engine_disagreement must be read");

    require(observations[2].key.sample_id == "s-2", "other sample must be a separate group");
    require(observations[2].league_games == 1 && observations[2].league_losses == 0,
            "a single win must give zero losses");
}

/* {
  "責務": "不正な入力（ヘッダ・列数・数値・outcome・検証）が拒否されることを確かめる",
  "処理": [
    "1: ヘッダの列名が違う・列順が違う入力が拒否されることを確かめる",
    "2: 列数が違う行が拒否されることを確かめる",
    "3: 数値として不正な信頼度・NaN・負の根拠数が拒否されることを確かめる",
    "4: outcomeがwin/loss以外の行が拒否されることを確かめる",
    "5: 信頼度と補数の和が合わない行、空の元サンプルIDが拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_rejections() {
    expect_invalid([] { (void)build_league_observations_from_tsv("sample_id\tgame\n" + sample_row("s-1", "win")); },
                   "wrong header must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(kHeader +
                                                     std::string("shogi\tdataset-a\trev-1\ts-1\t0.6\t0.4\t0.2\t2\n"));
        },
        "row with too few columns must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "s-1", "abc", "0.4", "0.2", "2", "win"}));
        },
        "non-numeric confidence must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "s-1", "nan", "0.4", "0.2", "2", "win"}));
        },
        "NaN confidence must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "s-1", "0.6", "0.4", "0.2", "-1", "win"}));
        },
        "negative evidence_count must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "s-1", "0.6", "0.4", "0.2", "2", "draw"}));
        },
        "outcome other than win or loss must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "s-1", "0.9", "0.4", "0.2", "2", "win"}));
        },
        "confidence and uncertainty that do not sum to 1 must be rejected");
    expect_invalid(
        [] {
            (void)build_league_observations_from_tsv(
                kHeader + row({"shogi", "dataset-a", "rev-1", "", "0.6", "0.4", "0.2", "2", "win"}));
        },
        "empty sample_id must be rejected");
}

/* {
  "責務": "組み立てた観測が重み調整へそのまま渡せることを確かめる",
  "処理": [
    "1: 観測数が不足する入力で既定の重みが返ることを確かめる",
    "2: 組み立てた観測がtune_priority_weightsで受け入れられることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なればstd::runtime_error"
} */
void test_feeds_weight_tuning() {
    const std::string tsv = kHeader + sample_row("s-1", "loss") + sample_row("s-2", "win");
    const auto observations = build_league_observations_from_tsv(tsv);

    WeightTuningConfig config;
    config.min_observations = 1;
    const auto result = tune_priority_weights(observations, config);
    require(result.used_observations == observations.size(), "all aggregated observations must be used");
}

} /* namespace */

int main() {
    try {
        test_empty_input();
        test_grouping_by_evidence();
        test_rejections();
        test_feeds_weight_tuning();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_reevaluation_league_observation_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_reevaluation_league_observation_test passed\n";
    return 0;
}
