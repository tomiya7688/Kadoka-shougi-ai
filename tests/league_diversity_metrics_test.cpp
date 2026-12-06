#include "kadoka/dataset/league_diversity_metrics.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace dataset = kadoka::dataset;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽のとき"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/*
{
  "責務": {
    "near": "2つの倍精度値が許容誤差内で等しいか判定する"
  },
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内ならtrue"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_invalid": "関数がinvalid_argumentを投げることを1件の検証として確認する"
  },
  "引数": {
    "fn": "実行する関数",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "例外が投げられなかった、または別の例外型だった場合"
  }
}
*/
template <class Function> void expect_invalid(Function&& fn, const char* label) {
    ++g_checks;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string("expected invalid_argument: ") + label);
}

/*
{
  "責務": {
    "make_record": "テスト用の寄与記録を1件作る"
  },
  "処理": [
    "参加者ID・系統・サンプル数・結果件数を設定する"
  ],
  "引数": {
    "id": "参加者ID",
    "family": "系統名（省略可）",
    "samples": "サンプル数",
    "outcomes": "結果件数（省略可）"
  },
  "戻り値": {
    "record": "作成した寄与記録"
  }
}
*/
dataset::LeagueContributionRecord make_record(std::string id, std::optional<std::string> family, std::uint64_t samples,
                                              std::optional<dataset::LeagueOutcomeCounts> outcomes = std::nullopt) {
    dataset::LeagueContributionRecord record;
    record.participant.value = std::move(id);
    record.family = std::move(family);
    record.sample_count = samples;
    record.outcomes = outcomes;
    return record;
}

/*
{
  "責務": {
    "replace_once": "JSON文字列中の1箇所を置き換え、対象が無ければ検証失敗にする"
  },
  "引数": {
    "text": "元の文字列",
    "from": "探す部分文字列",
    "to": "置き換える文字列"
  },
  "戻り値": {
    "replaced": "置換後の文字列"
  },
  "エラー": {
    "runtime_error": "探す部分文字列が見つからない"
  }
}
*/
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t position = text.find(from);
    if (position == std::string::npos)
        throw std::runtime_error("test fixture text not found: " + from);
    text.replace(position, from.size(), to);
    return text;
}

/*
{
  "責務": {
    "check_metrics_math": "有効数・エントロピー・最大寄与・警告・同率の規則を検証する"
  },
  "処理": [
    "参加者1名、同数2名、同数3名、偏り2名の値を検証する",
    "閾値の境界と同率の選択規則を検証する",
    "サンプル0の参加者とオーバーフローを検証する"
  ]
}
*/
void check_metrics_math() {
    using dataset::compute_league_diversity_metrics;
    using dataset::LeagueContributionRecord;

    // 参加者1名は有効数1、エントロピー0、最大寄与1として警告対象になる
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", "alpha", 10)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.effective_participants, 1.0), "single participant has effective number 1");
        check(near(metrics.entropy_nats, 0.0) && near(metrics.normalized_entropy, 0.0),
              "single participant has zero entropy");
        check(near(metrics.max_share, 1.0) && metrics.max_share_warning,
              "single participant triggers max-share warning");
    }

    // 同数2名は有効数2、正規化エントロピー1、最大寄与0.5（閾値と同値なので警告しない）
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 5),
                                                            make_record("p-b", std::nullopt, 5)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.effective_participants, 2.0), "two equal participants have effective number 2");
        check(near(metrics.entropy_nats, std::log(2.0)), "two equal participants have entropy ln2");
        check(near(metrics.normalized_entropy, 1.0), "two equal participants are fully normalized");
        check(!metrics.max_share_warning, "max share equal to the threshold does not warn");
    }

    // 同数3名は有効数3、正規化エントロピー1
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 1),
                                                            make_record("p-b", std::nullopt, 1),
                                                            make_record("p-c", std::nullopt, 1)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.effective_participants, 3.0), "three equal participants have effective number 3");
        check(near(metrics.normalized_entropy, 1.0), "three equal participants are fully normalized");
    }

    // 3:1の偏りは有効数1.6、既知のエントロピー値、最大寄与者p-aを示す
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-b", std::nullopt, 1),
                                                            make_record("p-a", std::nullopt, 3)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.effective_participants, 1.6), "3:1 split has inverse Simpson index 1.6");
        check(near(metrics.entropy_nats, 0.5623351446188083), "3:1 split has the documented Shannon entropy");
        check(near(metrics.normalized_entropy, 0.5623351446188083 / std::log(2.0)),
              "normalized entropy divides by ln(participant count)");
        check(metrics.max_share_participant_id == "p-a" && near(metrics.max_share, 0.75),
              "max share names the largest contributor");
        check(metrics.max_share_warning, "0.75 exceeds the default 0.5 threshold");
    }

    // 閾値を0.8にすると0.75は警告にならない
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 3),
                                                            make_record("p-b", std::nullopt, 1)};
        dataset::LeagueDiversityOptions options;
        options.max_share_threshold = 0.8;
        const auto metrics = compute_league_diversity_metrics(records, options);
        check(!metrics.max_share_warning && near(metrics.max_share_threshold, 0.8),
              "custom threshold 0.8 suppresses the 0.75 warning");
    }

    // 同率なら参加者ID順で先のp-aを選び、入力順には依存しない
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-b", std::nullopt, 4),
                                                            make_record("p-a", std::nullopt, 4)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(metrics.max_share_participant_id == "p-a", "tied max share chooses the smallest participant id");
    }

    // 出力の参加者順はID順になり、入力順を変えても直列化結果は同じになる
    {
        const std::vector<LeagueContributionRecord> ordered{make_record("p-a", std::nullopt, 1),
                                                            make_record("p-b", std::nullopt, 2),
                                                            make_record("p-c", std::nullopt, 3)};
        const std::vector<LeagueContributionRecord> shuffled{make_record("p-c", std::nullopt, 3),
                                                             make_record("p-a", std::nullopt, 1),
                                                             make_record("p-b", std::nullopt, 2)};
        const auto first = compute_league_diversity_metrics(ordered);
        check(first.participants.size() == 3 && first.participants[0].participant_id == "p-a" &&
                  first.participants[2].participant_id == "p-c",
              "participants are ordered by participant id");
        check(dataset::serialize_league_diversity_metrics(first) ==
                  dataset::serialize_league_diversity_metrics(compute_league_diversity_metrics(shuffled)),
              "input order does not change the serialized metrics");
    }

    // サンプル0の参加者は参加者数に含むが寄与率0になる
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 10),
                                                            make_record("p-b", std::nullopt, 0)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(metrics.participant_count == 2 && near(metrics.effective_participants, 1.0) &&
                  near(metrics.participants[1].share, 0.0),
              "zero-sample participant counts toward participants but has zero share");
        check(near(metrics.normalized_entropy, 0.0), "zero-sample participant lowers normalized entropy to 0");
    }

    // 3名中1名がサンプル0なら、正規化はln3で割る
    {
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 1),
                                                            make_record("p-b", std::nullopt, 1),
                                                            make_record("p-c", std::nullopt, 0)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.normalized_entropy, std::log(2.0) / std::log(3.0)),
              "normalized entropy uses all three participants as the maximum");
    }

    // 有効数は常に1以上、参加者数以下に収まる
    {
        const std::vector<LeagueContributionRecord> records{
            make_record("p-1", std::nullopt, 1), make_record("p-2", std::nullopt, 2),
            make_record("p-3", std::nullopt, 3), make_record("p-4", std::nullopt, 4),
            make_record("p-5", std::nullopt, 100)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(metrics.effective_participants >= 1.0 && metrics.effective_participants <= 5.0,
              "effective participants stay within [1, participant count]");
    }

    // 一様分布: 有効数は参加者数、エントロピーはln n、正規化エントロピーは1になる
    {
        const std::vector<LeagueContributionRecord> records{
            make_record("p-1", std::nullopt, 5), make_record("p-2", std::nullopt, 5),
            make_record("p-3", std::nullopt, 5), make_record("p-4", std::nullopt, 5)};
        const auto metrics = compute_league_diversity_metrics(records);
        check(near(metrics.effective_participants, 4.0, 1e-9), "uniform four participants have effective number 4");
        check(near(metrics.entropy_nats, std::log(4.0), 1e-9), "uniform four participants have entropy ln4");
        check(near(metrics.normalized_entropy, 1.0, 1e-9), "uniform four participants are fully normalized");
    }

    // 偏りのある分布: 期待値は (総和)^2 / 二乗和 と -sum(p ln p) から独立に計算し、許容誤差1e-9で比べる
    {
        const std::vector<std::uint64_t> counts{1, 2, 3, 4, 100};
        std::vector<LeagueContributionRecord> records;
        for (std::size_t i = 0; i < counts.size(); ++i)
            records.push_back(make_record("p-" + std::to_string(i + 1), std::nullopt, counts[i]));
        const auto metrics = compute_league_diversity_metrics(records);

        double total = 0.0;
        double squares = 0.0;
        for (const std::uint64_t count : counts) {
            total += static_cast<double>(count);
            squares += static_cast<double>(count) * static_cast<double>(count);
        }
        double expected_entropy = 0.0;
        for (const std::uint64_t count : counts) {
            const double p = static_cast<double>(count) / total;
            expected_entropy -= p * std::log(p);
        }
        const double expected_effective = total * total / squares;
        check(near(metrics.effective_participants, expected_effective, 1e-9),
              "skewed distribution has inverse Simpson index (sum)^2 / sum of squares");
        check(near(metrics.entropy_nats, expected_entropy, 1e-9),
              "skewed distribution has Shannon entropy -sum(p ln p)");
        check(near(metrics.normalized_entropy, expected_entropy / std::log(5.0), 1e-9),
              "skewed distribution normalizes entropy by ln(participant count)");
        check(metrics.effective_participants > 1.0 && metrics.effective_participants < 2.0,
              "a dominant participant keeps the effective number well below the participant count");
    }

    // 桁あふれする合計と、0になる合計は拒否する
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{
                make_record("p-a", std::nullopt, std::numeric_limits<std::uint64_t>::max()),
                make_record("p-b", std::nullopt, 1)};
            (void)compute_league_diversity_metrics(records);
        },
        "sample counts that overflow uint64 are rejected");
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 0)};
            (void)compute_league_diversity_metrics(records);
        },
        "a zero total sample count is rejected");
}

/*
{
  "責務": {
    "check_validation": "入力と閾値の拒否条件、境界値の受理を検証する"
  },
  "処理": [
    "空入力、空ID、重複ID、系統の混在・空を拒否する",
    "閾値の範囲外とNaNを拒否する",
    "閾値1.0の境界は受理する"
  ]
}
*/
void check_validation() {
    using dataset::compute_league_diversity_metrics;
    using dataset::LeagueContributionRecord;

    expect_invalid([] { (void)compute_league_diversity_metrics(std::vector<LeagueContributionRecord>{}); },
                   "empty record list is rejected");
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{make_record("", std::nullopt, 1)};
            (void)compute_league_diversity_metrics(records);
        },
        "empty participant id is rejected");
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 1),
                                                                make_record("p-a", std::nullopt, 2)};
            (void)compute_league_diversity_metrics(records);
        },
        "duplicate participant id is rejected");
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{make_record("p-a", "alpha", 1),
                                                                make_record("p-b", std::nullopt, 2)};
            (void)compute_league_diversity_metrics(records);
        },
        "family given for only some records is rejected");
    expect_invalid(
        [] {
            const std::vector<LeagueContributionRecord> records{make_record("p-a", std::string(), 1)};
            (void)compute_league_diversity_metrics(records);
        },
        "empty family string is rejected");

    for (const double threshold : {0.0, -0.1, 1.5, std::numeric_limits<double>::quiet_NaN()}) {
        expect_invalid(
            [threshold] {
                dataset::LeagueDiversityOptions options;
                options.max_share_threshold = threshold;
                const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 1)};
                (void)compute_league_diversity_metrics(records, options);
            },
            "threshold outside (0, 1] is rejected");
    }

    // 閾値1.0は許容され、単独参加者の寄与1は警告しない（厳密な大小比較）
    {
        dataset::LeagueDiversityOptions options;
        options.max_share_threshold = 1.0;
        const std::vector<LeagueContributionRecord> records{make_record("p-a", std::nullopt, 1)};
        const auto metrics = compute_league_diversity_metrics(records, options);
        check(!metrics.max_share_warning, "threshold 1.0 accepts a single participant without warning");
    }
}

/*
{
  "責務": {
    "check_family_breakdown": "系統別内訳の集計と系統未指定時の省略を検証する"
  },
  "処理": [
    "系統をID順ではなく系統名順に並べる",
    "系統別の参加者数・寄与率・有効系統数を検証する",
    "系統が無い入力では内訳を作らない"
  ]
}
*/
void check_family_breakdown() {
    using dataset::compute_league_diversity_metrics;
    using dataset::LeagueContributionRecord;

    const std::vector<LeagueContributionRecord> records{make_record("p-c", "beta", 4), make_record("p-b", "alpha", 1),
                                                        make_record("p-a", "alpha", 3)};
    const auto metrics = compute_league_diversity_metrics(records);
    check(metrics.families.size() == 2 && metrics.families[0].family == "alpha" && metrics.families[1].family == "beta",
          "families are ordered by name");
    check(metrics.families[0].participant_count == 2 && metrics.families[0].sample_count == 4 &&
              near(metrics.families[0].share, 0.5),
          "alpha family aggregates two participants and 4 samples");
    check(near(metrics.families[1].share, 0.5), "beta family share is computed from the total");
    check(metrics.effective_families.has_value() && near(*metrics.effective_families, 2.0),
          "two equal families have effective family count 2");

    const std::vector<LeagueContributionRecord> unlabeled{make_record("p-a", std::nullopt, 1)};
    const auto without_family = compute_league_diversity_metrics(unlabeled);
    check(without_family.families.empty() && !without_family.effective_families.has_value(),
          "no family information produces no family breakdown");
}

/*
{
  "責務": {
    "check_outcome_summary": "対局結果件数の集計と欠損時の扱いを検証する"
  },
  "処理": [
    "報告された件数を合算しW/D/Lのエントロピーを検証する",
    "一部だけ報告された場合を検証する",
    "件数の合計が0の場合を検証する"
  ]
}
*/
void check_outcome_summary() {
    using dataset::compute_league_diversity_metrics;
    using dataset::LeagueContributionRecord;
    using dataset::LeagueOutcomeCounts;

    const std::vector<LeagueContributionRecord> records{
        make_record("p-a", std::nullopt, 1, LeagueOutcomeCounts{2, 1, 0}),
        make_record("p-b", std::nullopt, 1, LeagueOutcomeCounts{0, 1, 2})};
    const auto metrics = compute_league_diversity_metrics(records);
    check(metrics.outcomes.has_value() && metrics.outcomes->wins == 2 && metrics.outcomes->draws == 2 &&
              metrics.outcomes->losses == 2,
          "outcome counts are pooled across participants");
    check(near(metrics.outcomes->entropy_nats, std::log(3.0)), "balanced W/D/L pool has entropy ln3");
    check(metrics.outcomes->reported_participants == 2, "both participants are counted as reporting");

    const std::vector<LeagueContributionRecord> partial{
        make_record("p-a", std::nullopt, 1, LeagueOutcomeCounts{3, 0, 0}), make_record("p-b", std::nullopt, 1)};
    const auto partial_metrics = compute_league_diversity_metrics(partial);
    check(partial_metrics.outcomes.has_value() && partial_metrics.outcomes->reported_participants == 1 &&
              partial_metrics.outcomes->wins == 3 && near(partial_metrics.outcomes->entropy_nats, 0.0),
          "only reporting participants contribute to the outcome summary");

    const std::vector<LeagueContributionRecord> silent{make_record("p-a", std::nullopt, 1)};
    check(!compute_league_diversity_metrics(silent).outcomes.has_value(),
          "no outcome counts produces no outcome summary");

    const std::vector<LeagueContributionRecord> zero{make_record("p-a", std::nullopt, 1, LeagueOutcomeCounts{0, 0, 0})};
    const auto zero_metrics = compute_league_diversity_metrics(zero);
    check(zero_metrics.outcomes.has_value() && near(zero_metrics.outcomes->entropy_nats, 0.0),
          "all-zero outcome counts give entropy 0 without dividing by zero");
}

/*
{
  "責務": {
    "check_serialization": "直列化の固定形式、丸め、null表記、エスケープを検証する"
  },
  "処理": [
    "schemaとversionの先頭形式を確認する",
    "6桁の四捨五入と省略時のnullを確認する",
    "制御文字と引用符を含む系統名のエスケープを確認する"
  ]
}
*/
void check_serialization() {
    using dataset::compute_league_diversity_metrics;
    using dataset::LeagueContributionRecord;
    using dataset::serialize_league_diversity_metrics;

    const std::vector<LeagueContributionRecord> thirds{make_record("p-a", "alpha", 1), make_record("p-b", "alpha", 1),
                                                       make_record("p-c", "alpha", 1)};
    const std::string text = serialize_league_diversity_metrics(compute_league_diversity_metrics(thirds));
    check(text.rfind("{\"schema\":\"kadoka.league_diversity_metrics\",\"version\":1,", 0) == 0,
          "document begins with the schema name and version 1");
    check(text.find("\"effective_participants\":3.000000") != std::string::npos,
          "effective participants is printed with six fixed decimals");
    check(text.find("\"share\":0.333333") != std::string::npos, "one third is rounded to 0.333333");
    check(text.find("\"max_share_warning\":false") != std::string::npos,
          "warning flag is serialized as a JSON boolean");

    const std::vector<LeagueContributionRecord> twothirds{make_record("p-a", "alpha", 2),
                                                          make_record("p-b", "alpha", 1)};
    const std::string rounded = serialize_league_diversity_metrics(compute_league_diversity_metrics(twothirds));
    check(rounded.find("\"share\":0.666667") != std::string::npos, "two thirds is rounded to 0.666667");

    // 系統情報が無い場合は効果的系統数と内訳がnullや空配列になる
    const std::vector<LeagueContributionRecord> plain{make_record("p-a", std::nullopt, 1)};
    const std::string plain_text = serialize_league_diversity_metrics(compute_league_diversity_metrics(plain));
    check(plain_text.find("\"effective_families\":null") != std::string::npos &&
              plain_text.find("\"families\":[]") != std::string::npos &&
              plain_text.find("\"outcomes\":null") != std::string::npos,
          "missing family and outcome data serialize as null or empty");

    // 引用符・改行を含む系統名は仕様どおりエスケープされる
    const std::vector<LeagueContributionRecord> escaped{make_record("p-a", std::string("a\"b\nc"), 1)};
    const std::string escaped_text = serialize_league_diversity_metrics(compute_league_diversity_metrics(escaped));
    check(escaped_text.find("a\\\"b\\u000ac") != std::string::npos, "quote and newline are escaped");

    check(serialize_league_diversity_metrics(compute_league_diversity_metrics(thirds)) == text,
          "serialization is deterministic for the same metrics");
}

/*
{
  "責務": {
    "check_deserialization": "往復一致と、schema・versionの拒否条件を検証する"
  },
  "処理": [
    "直列化した文書を復元し、再直列化して一致を確認する",
    "系統と結果件数が復元されることを確認する",
    "未知のversion、型違い、欠落、schema不一致、構文エラーを拒否する"
  ]
}
*/
/*
{
  "責務": {
    "replace_json_value": "文書中で最初に現れる \"key\": の値を別の値へ置き換える"
  },
  "処理": [
    "\"key\": を探し、その後ろから , または } までを値とみなして置き換える",
    "見つからない場合は検証の前提が崩れているため例外を投げる"
  ],
  "引数": {
    "text": "対象の文書",
    "key": "置き換える値のキー名",
    "value": "置換後の値の文字列"
  },
  "戻り値": {
    "replaced": "置換後の文書"
  },
  "副作用": {
    "なし": "引数を書き換えない"
  },
  "エラー": {
    "runtime_error": "キーが文書に無い場合"
  }
}
*/
std::string replace_json_value(const std::string& text, const std::string& key, const std::string& value) {
    const std::string from = "\"" + key + "\":";
    const std::size_t start = text.find(from);
    if (start == std::string::npos)
        throw std::runtime_error("改ざん対象のキーが原文書に無い: " + key);
    const std::size_t value_start = start + from.size();
    const std::size_t value_end = text.find_first_of(",}", value_start);
    return text.substr(0, value_start) + value + text.substr(value_end);
}

void check_deserialization() {
    using dataset::compute_league_diversity_metrics;
    using dataset::deserialize_league_diversity_metrics;
    using dataset::LeagueContributionRecord;
    using dataset::LeagueOutcomeCounts;
    using dataset::serialize_league_diversity_metrics;

    const std::vector<LeagueContributionRecord> records{make_record("p-a", "alpha", 3, LeagueOutcomeCounts{1, 0, 1}),
                                                        make_record("p-b", "beta", 1, LeagueOutcomeCounts{0, 2, 0}),
                                                        make_record("p-c", "beta", 4)};
    const std::string original = serialize_league_diversity_metrics(compute_league_diversity_metrics(records));

    const auto restored = deserialize_league_diversity_metrics(original);
    check(serialize_league_diversity_metrics(restored) == original, "round trip reproduces the same document");
    check(restored.participants.size() == 3 && restored.participants[0].participant_id == "p-a" &&
              restored.participants[0].family.value_or("") == "alpha" && restored.participants[0].sample_count == 3,
          "round trip restores participant rows");
    check(restored.families.size() == 2 && restored.families[1].participant_count == 2 &&
              restored.effective_families.has_value(),
          "round trip restores family breakdown");
    check(restored.outcomes.has_value() && restored.outcomes->wins == 1 && restored.outcomes->draws == 2,
          "round trip restores outcome summary");

    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1", "\"version\":2")); },
        "unknown version 2 is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1", "\"version\":0")); },
        "version 0 is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1", "\"version\":\"1\""));
        },
        "string version is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1", "\"version\":1.0")); },
        "fractional version is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(
                replace_once(original, "kadoka.league_diversity_metrics", "kadoka.other_metrics"));
        },
        "schema name mismatch is rejected");
    expect_invalid([&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1,", "")); },
                   "document without version is rejected");
    expect_invalid([&] { (void)deserialize_league_diversity_metrics(original.substr(0, original.size() - 1)); },
                   "truncated document is rejected");
    expect_invalid([&] { (void)deserialize_league_diversity_metrics(original + "x"); },
                   "trailing characters are rejected");
    expect_invalid([] { (void)deserialize_league_diversity_metrics("[]"); }, "non-object root is rejected");
    // 先頭ゼロの整数は文法違反として拒否する
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"version\":1", "\"version\":01")); },
        "leading zero in a version number is rejected");
    // 勝敗の件数だけを変えると、記録されたエントロピーと再計算値が食い違うため拒否される
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, "\"draws\":2", "\"draws\":3")); },
        "outcome counts that disagree with the recorded entropy are rejected");

    // 内容だけを改ざんした文書は、型が正しくても整合検査で拒否する
    // 改ざん対象の文字列が原文書にあることを先に確かめ、置換が空振りしないようにする
    const std::string share_text = "\"share\":0.375000";
    const std::string total_text = "\"total_samples\":8";
    const std::string count_text = "\"participant_count\":3,\"effective_participants\"";
    const std::string threshold_text = "\"max_share_threshold\":0.500000";
    const std::string id_text = "\"participant_id\":\"p-b\"";
    const std::string max_id_text = "\"max_share_participant_id\":\"p-c\"";
    check(original.find(share_text) != std::string::npos && original.find(total_text) != std::string::npos &&
              original.find(count_text) != std::string::npos && original.find(threshold_text) != std::string::npos &&
              original.find(id_text) != std::string::npos && original.find(max_id_text) != std::string::npos,
          "改ざん対象の文字列が原文書に含まれる");

    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, share_text, "\"share\":-0.375000")); },
        "negative participant share is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, share_text, "\"share\":1.375000")); },
        "participant share above 1 is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_once(original, total_text, "\"total_samples\":9")); },
        "total_samples that differs from the participant sum is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(
                replace_once(original, count_text, "\"participant_count\":4,\"effective_participants\""));
        },
        "participant_count that differs from the participant list is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(
                replace_once(original, threshold_text, "\"max_share_threshold\":0.200000"));
        },
        "warning false while max share exceeds the threshold is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(replace_once(original, id_text, "\"participant_id\":\"p-a\""));
        },
        "duplicate participant id is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(
                replace_once(original, max_id_text, "\"max_share_participant_id\":\"p-z\""));
        },
        "max share participant that is not listed is rejected");
    // 導出値（有効参加者数・エントロピー・正規化エントロピー・有効系統数）は寄与記録から再計算して照合する
    check(original.find("\"effective_participants\":2.461538") != std::string::npos &&
              original.find("\"effective_families\":1.882353") != std::string::npos,
          "導出値の改ざん対象が原文書の期待値を持つ");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(
                replace_json_value(original, "effective_participants", "2.000000"));
        },
        "effective_participants that differs from the recomputed value is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_json_value(original, "entropy_nats", "0.500000")); },
        "entropy_nats that differs from the recomputed value is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(replace_json_value(original, "normalized_entropy", "0.500000"));
        },
        "normalized_entropy that differs from the recomputed value is rejected");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(replace_json_value(original, "effective_families", "1.000000"));
        },
        "effective_families that differs from the recomputed value is rejected");
    expect_invalid(
        [&] { (void)deserialize_league_diversity_metrics(replace_json_value(original, "effective_families", "null")); },
        "null effective_families while families are listed is rejected");

    // 同率の最大寄与率は、ID順で先の参加者を指す必要がある
    const std::vector<LeagueContributionRecord> tied{
        make_record("p-a", std::nullopt, 2), make_record("p-b", std::nullopt, 2), make_record("p-c", std::nullopt, 1)};
    const std::string tied_original = serialize_league_diversity_metrics(compute_league_diversity_metrics(tied));
    check(tied_original.find("\"max_share_participant_id\":\"p-a\"") != std::string::npos,
          "同率の原文書は先頭の参加者を指す");
    expect_invalid(
        [&] {
            (void)deserialize_league_diversity_metrics(replace_once(
                tied_original, "\"max_share_participant_id\":\"p-a\"", "\"max_share_participant_id\":\"p-b\""));
        },
        "tied max share pointing to a later participant is rejected");
}

} // namespace

/*
{
  "責務": {
    "main": "データセットプール多様性指標の計算・検証・直列化・復元を通しで確認する"
  },
  "処理": [
    "計算規則、入力検証、系統別内訳、結果集計、直列化、復元の検査を順に実行する",
    "検査件数が25件以上であることを確認する",
    "全検査が成功した場合にPASS行を出力する"
  ],
  "戻り値": {
    "exit_code": "全検査成功時0、失敗時1"
  },
  "エラー": {
    "runtime_error": "いずれかの検査が失敗した場合は理由を標準エラーへ出力して1を返す"
  }
}
*/
int main() {
    try {
        check_metrics_math();
        check_validation();
        check_family_breakdown();
        check_outcome_summary();
        check_serialization();
        check_deserialization();
        if (g_checks < 25)
            throw std::runtime_error("expected at least 25 checks");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "league_diversity_metrics_test: FAIL: %s\n", error.what());
        return 1;
    }
    std::printf("league_diversity_metrics_test: PASS %d checks\n", g_checks);
    return 0;
}
