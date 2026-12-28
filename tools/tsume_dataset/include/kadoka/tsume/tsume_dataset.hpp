#pragma once

#include "kadoka/blame/blame_assignment.hpp"
#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/mining/mistake_collector.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::tsume {

/*
{
  "責務": "ProofStatus: 詰み・攻撃の探索が到達した証明状態を表す",
  "フィールド": {
    "proved_mate": "詰みまたは必至の証明が得られた（正例の根拠）",
    "disproved_attack": "不詰の証明などで攻撃の成立が反証された（負例の根拠）",
    "budget_exhausted": "探索の予算が尽きて結論が出なかった（unknown）",
    "cycle_detected": "循環により結論が出なかった（unknown）",
    "not_examined": "まだ検査していない（unknown）"
  }
}
*/
enum class ProofStatus : std::uint8_t { proved_mate, disproved_attack, budget_exhausted, cycle_detected, not_examined };

/*
{
  "責務": "TsumeLabel: 教師の正負と、結論が出ないことを表す",
  "フィールド": {
    "positive": "証明済みの勝ち（詰み・必至）",
    "negative": "証明済みの不成立（不詰・攻撃の反証）",
    "unknown": "未証明。負例にはしない"
  }
}
*/
enum class TsumeLabel : std::uint8_t { positive, negative, unknown };

/*
{
  "責務": "TsumeCategory: 教師がどの主張を扱うかの区分。正負（証明状態）とは独立した軸にする",
  "フィールド": {
    "unspecified": "未指定。教師にできない（暗黙の区分を作らない）",
    "mate": "詰み（王手の連続で詰ませられる）",
    "brinkmate": "必至（受けがなく次に詰ませられる）",
    "escape_allowing_move": "証明済みの勝ちがある局面で、逃れを許した手",
    "yose": "寄せの成功（positive）・失敗（negative）",
    "attack_preparation": "攻撃準備。次の攻撃手段の成立を主張する局面"
  }
}
*/
enum class TsumeCategory : std::uint8_t {
    unspecified,
    mate,
    brinkmate,
    escape_allowing_move,
    yose,
    attack_preparation
};

/*
{
  "責務": "TsumeSample: 詰み教師の元になる1局面と、その証明状態を表す",
  "フィールド": {
    "provenance": "出所（データセットID、版、サンプルID）",
    "game_id": "対局の識別子。分割の単位になる",
    "position_key": "局面の識別子。呼び出し側が定める（同一局面の分割漏洩の検査に使う）",
    "ply": "手数",
    "status": "証明状態",
    "evidence_id": "証明記録への参照。決定的な状態（proved_mate・disproved_attack）では空にできない",
    "category": "扱う主張の区分。unspecified は拒否する",
    "source_ref": "棋譜・詰将棋の出典の参照。空にできない",
    "license": "利用条件。取り込み側が確認した値を入れる。空にできない",
    "move_id": "escape_allowing_move の場合の逃れを許した手。他の区分では空でよい",
    "win_evidence_id": "escape_allowing_move が負例の場合の、着手前に勝ちがあった証明記録への参照"
  }
}
*/
struct TsumeSample {
    mining::SampleProvenance provenance;
    std::string game_id;
    std::string position_key;
    std::uint64_t ply = 0;
    ProofStatus status = ProofStatus::not_examined;
    std::string evidence_id;
    TsumeCategory category = TsumeCategory::unspecified;
    std::string source_ref;
    std::string license;
    std::string move_id;
    std::string win_evidence_id;
};

/*
{
  "責務": "TsumeLabeledSample: 証明状態から決めた正負のラベル付きの教師を表す",
  "フィールド": {
    "provenance": "元サンプルの出所",
    "game_id": "対局の識別子",
    "position_key": "局面の識別子",
    "ply": "手数",
    "label": "正負または unknown",
    "status": "元になった証明状態",
    "evidence_id": "証明記録への参照",
    "category": "扱う主張の区分",
    "source_ref": "出典の参照",
    "license": "利用条件",
    "move_id": "逃れを許した手（該当する区分のみ）",
    "win_evidence_id": "着手前の勝ちの証明記録（該当する区分のみ）"
  }
}
*/
struct TsumeLabeledSample {
    mining::SampleProvenance provenance;
    std::string game_id;
    std::string position_key;
    std::uint64_t ply = 0;
    TsumeLabel label = TsumeLabel::unknown;
    ProofStatus status = ProofStatus::not_examined;
    std::string evidence_id;
    TsumeCategory category = TsumeCategory::unspecified;
    std::string source_ref;
    std::string license;
    std::string move_id;
    std::string win_evidence_id;
};

/*
{
  "責務": "TsumeLabelCounts: ラベルごとの件数を保持する",
  "フィールド": {
    "positive": "正例の件数",
    "negative": "負例の件数",
    "unknown": "unknown の件数"
  }
}
*/
struct TsumeLabelCounts {
    std::size_t positive = 0;
    std::size_t negative = 0;
    std::size_t unknown = 0;
};

/*
{
  "責務": "TsumeOutcome: 正負のラベルと、後続の対局・探索で攻撃が成立したかの結果を表す（誤判定収集の入力）",
  "フィールド": {
    "provenance": "対象の教師の出所",
    "label": "教師のラベル。unknown は収集の対象外",
    "attack_succeeded": "後続で攻撃（詰み・寄せ）が成立したか",
    "observed_confidence": "後続の結果の信頼度（0以上1以下）"
  }
}
*/
struct TsumeOutcome {
    mining::SampleProvenance provenance;
    TsumeLabel label = TsumeLabel::unknown;
    bool attack_succeeded = false;
    double observed_confidence = 0.0;
};

/*
{
  "責務": "TsumeFailureResult: 誤判定の収集結果と、unknown として除外した件数を保持する",
  "フィールド": {
    "collection": "mistake_collector の収集結果（件数の内訳と収集した不一致）",
    "unknown_excluded": "unknown のため収集の対象から外した件数"
  }
}
*/
struct TsumeFailureResult {
    mining::CollectionResult collection;
    std::size_t unknown_excluded = 0;
};

/*
{
  "責務": "is_decisive: 証明状態が正負の結論を与えるかを判定する",
  "処理": [
    "1: proved_mate と disproved_attack のときだけ true を返す",
    "2: それ以外（予算切れ・循環・未検査）は false を返す"
  ],
  "引数": { "status": "判定する証明状態" },
  "戻り値": { "decisive": "結論が出ていれば true" },
  "副作用": "なし"
}
*/
bool is_decisive(ProofStatus status);

/*
{
  "責務": "label_from_status: 証明状態を教師のラベルへ対応づける",
  "処理": [
    "1: proved_mate は positive にする",
    "2: disproved_attack は negative にする",
    "3: それ以外は unknown にする（未証明を負例にしない）"
  ],
  "引数": { "status": "証明状態" },
  "戻り値": { "label": "対応する教師ラベル" },
  "副作用": "なし"
}
*/
TsumeLabel label_from_status(ProofStatus status);

/*
{
  "責務": "label_sample: 1件の詰み教師の入力を検査し、ラベル付きの教師にする",
  "処理": [
    "1: 出所の3つの識別子、game_id、position_key、source_ref、license が空でないことを確認する",
    "2: 決定的な状態なのに evidence_id が空なら拒否する",
    "3: 区分が unspecified なら拒否する",
    "4: escape_allowing_move は move_id を必須にし、proved_mate を拒否し、負例では win_evidence_id を必須にする",
    "5: 証明状態からラベルを決めて入力の値を写す"
  ],
  "引数": { "sample": "詰み教師の入力1件" },
  "戻り値": { "labeled": "ラベル付きの教師" },
  "副作用": "なし",
  "エラー": "必須の値の空、区分の未指定や矛盾、証明記録の不足は std::invalid_argument"
}
*/
TsumeLabeledSample label_sample(const TsumeSample& sample);

/*
{
  "責務": "label_samples: 詰み教師の入力一覧を検査してラベルを付け、出所の順に整列する",
  "処理": [
    "1: 各入力を label_sample で検査する",
    "2: 出所の重複を拒否する",
    "3: 出所（dataset_id、dataset_revision、sample_id の辞書順）で整列する"
  ],
  "引数": { "samples": "詰み教師の入力一覧" },
  "戻り値": { "labeled": "出所の順に整列したラベル付きの教師一覧" },
  "副作用": "なし",
  "エラー": "入力の不正、または出所の重複で std::invalid_argument"
}
*/
std::vector<TsumeLabeledSample> label_samples(std::span<const TsumeSample> samples);

/*
{
  "責務": "count_labels: ラベルごとの件数を数える",
  "処理": [
    "1: 各教師のラベルを数える"
  ],
  "引数": { "labeled": "ラベル付きの教師一覧" },
  "戻り値": { "counts": "正例・負例・unknown の件数" },
  "副作用": "なし"
}
*/
TsumeLabelCounts count_labels(std::span<const TsumeLabeledSample> labeled);

/*
{
  "責務": "make_record_id: 出所から分割用のレコードIDを作る。区切りを長さで示し、異なる出所が同じIDにならないようにする",
  "処理": [
    "1: dataset_id、dataset_revision、sample_id の各値の長さと値を順に連結する"
  ],
  "引数": { "provenance": "出所" },
  "戻り値": { "record_id": "分割用のレコードID" },
  "副作用": "なし"
}
*/
std::string make_record_id(const mining::SampleProvenance& provenance);

/*
{
  "責務": "split_labeled_samples: ラベル付きの教師を対局単位で再現可能に分割する",
  "処理": [
    "1: 各教師を出所から作ったレコードIDと game_id の組にする",
    "2: dataset::split_by_game で同じ対局を同じ分割へ入れる"
  ],
  "引数": { "labeled": "ラベル付きの教師一覧", "seed": "抽選の乱数初期値", "ratios": "分割比率" },
  "戻り値": { "result": "分割結果（割り当てと件数）" },
  "副作用": "なし",
  "エラー": "dataset::split_by_game の検査に従う（比率の不正、空の game_id など）"
}
*/
dataset::SplitResult split_labeled_samples(std::span<const TsumeLabeledSample> labeled, std::uint64_t seed,
                                           const dataset::SplitRatios& ratios);

/*
{
  "責務": "find_position_leaks: 同じ局面が複数の分割に入っている局面の識別子を列挙する（分割の漏洩の検出）",
  "処理": [
    "1: 各教師のレコードIDから分割を引く",
    "2: 局面の識別子ごとに、入っている分割の集合を求める",
    "3: 2つ以上の分割に入っている局面の識別子を辞書順に返す"
  ],
  "引数": { "labeled": "ラベル付きの教師一覧", "split": "分割結果" },
  "戻り値": { "keys": "漏洩している局面の識別子の一覧。空なら漏洩なし" },
  "副作用": "なし",
  "エラー": "分割結果に対応しない教師がある場合は std::invalid_argument"
}
*/
std::vector<std::string> find_position_leaks(std::span<const TsumeLabeledSample> labeled,
                                             const dataset::SplitResult& split);

/*
{
  "責務": "collect_tsume_failures: 正負のラベルと後続の結果を比べ、誤判定を mistake_collector で収集する",
  "処理": [
    "1: unknown の結果は収集せず unknown_excluded に数える",
    "2: positive は予測を危険（攻撃が成立する）、negative は予測を安全（成立しない）として判定の組にする",
    "3: 後続で攻撃が成立したかを観測の危険・安全にして mistake_collector の collect_mistakes へ渡す"
  ],
  "引数": { "outcomes": "後続結果の一覧", "thresholds": "収集と優先度の閾値" },
  "戻り値": { "result": "収集結果と unknown の除外件数" },
  "副作用": "なし",
  "エラー": "collect_mistakes の検査に従う（信頼度の範囲外、出所の空・重複など）"
}
*/
TsumeFailureResult collect_tsume_failures(std::span<const TsumeOutcome> outcomes,
                                          const mining::MistakeThresholds& thresholds);

/*
{
  "責務": "TsumeRecipeSource: 詰み教師の専用 recipe に含める1つのDatasetと混合比を表す",
  "フィールド": {
    "dataset_id": "Datasetの安定ID。空は不可",
    "expected_digest": "固定するdigest。空なら固定しない（専用 recipe は固定digestを必須にするため解決で拒否される）",
    "weight": "混合比。有限かつ正の値である必要がある（検査は解決時に行う）"
  }
}
*/
struct TsumeRecipeSource {
    std::string dataset_id;
    std::string expected_digest;
    double weight = 1.0;
};

/*
{
  "責務": "make_tsume_recipe: 詰み教師の専用 Dataset Recipe を作る。用途は training に固定し、全 source の digest 固定を必須にする",
  "処理": [
    "1: source が空なら拒否する",
    "2: 各 source の dataset_id が空なら拒否する",
    "3: 用途 training・require_pinned_digest を true にした recipe を作り、source を写す"
  ],
  "引数": { "sources": "混合に使う Dataset の一覧" },
  "戻り値": { "recipe": "dataset::resolve_dataset_recipe に渡せる専用 recipe" },
  "副作用": "なし",
  "補足": "Dataset の登録（dataset pool への追加）と digest の確定は #196 で行う。この関数は宣言の形だけを作る",
  "エラー": "source が空、または dataset_id が空の場合は std::invalid_argument"
}
*/
dataset::DatasetRecipe make_tsume_recipe(std::span<const TsumeRecipeSource> sources);

/*
{
  "責務": "attribute_missed_wins: 勝ちを逃した手を起点に、その手と直前の手へ n-step で責任を配る（tools/blame を再利用）",
  "処理": [
    "1: game_id が一致し、区分が escape_allowing_move で負例の教師を集める",
    "2: 各教師の手数の手が moves にあり、着手識別子が一致することを確認する",
    "3: 手の直後（手数+1）の深刻度1の崩壊イベントにして assign_blame へ渡す"
  ],
  "引数": {
    "game_id": "対象の対局",
    "moves": "その対局の攻撃側の着手（手数の昇順）。相手の手は含めない",
    "labeled": "ラベル付きの教師一覧（他の対局や区分を含んでよい）",
    "config": "遡る範囲 n（horizon、手数単位）と減衰"
  },
  "戻り値": { "result": "手ごとの責任配分" },
  "副作用": "なし",
  "エラー": "game_id が空、該当する手がない、手数が上限、または assign_blame の検査違反は std::invalid_argument"
}
*/
blame::BlameResult attribute_missed_wins(const std::string& game_id, std::span<const blame::MoveRecord> moves,
                                         std::span<const TsumeLabeledSample> labeled, const blame::BlameConfig& config);

} /* namespace kadoka::tsume */
