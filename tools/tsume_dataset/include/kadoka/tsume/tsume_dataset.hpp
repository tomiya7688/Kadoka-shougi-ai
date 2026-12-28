#pragma once

#include "kadoka/blame/blame_assignment.hpp"
#include "kadoka/dataset/dataset_recipe_resolver.hpp"
#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/mining/mistake_collector.hpp"
#include "kadoka/position.hpp"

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
  "責務": "AttackKind: 教師が何についての証明かを表す（証明状態とは独立の軸）",
  "フィールド": {
    "mate": "詰みの探索",
    "hisshi": "必至の探索",
    "escape_allowing": "相手の逃れを許す手。証明済みの勝ちにはできない",
    "preparation": "攻撃準備の局面。正負を付けず unknown にする"
  }
}
*/
enum class AttackKind : std::uint8_t { mate, hisshi, escape_allowing, preparation };

/*
{
  "責務": "YoseResult: 実戦で寄せが成功したかの観測を表す。証明ではないため正負のラベルには使わない",
  "フィールド": {
    "not_applicable": "寄せの観測の対象でない",
    "succeeded": "終局までに寄せ切った",
    "failed": "攻め側が負けた",
    "undetermined": "引き分け・時間切れ・反則・中断などで判定できない"
  }
}
*/
enum class YoseResult : std::uint8_t { not_applicable, succeeded, failed, undetermined };

/*
{
  "責務": "GameEnd: 攻め側から見た終局の理由を表す",
  "フィールド": {
    "attacker_mated_defender": "攻め側が詰ませた",
    "defender_resigned": "受け側が投了した",
    "attacker_lost": "攻め側が詰まされた、または投了した",
    "draw": "千日手・持将棋などの引き分け",
    "time_or_illegal": "どちらかの時間切れ・反則",
    "aborted": "中断"
  }
}
*/
enum class GameEnd : std::uint8_t {
    attacker_mated_defender,
    defender_resigned,
    attacker_lost,
    draw,
    time_or_illegal,
    aborted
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
    "evidence_id": "証明記録の内容の sha256（sha256: と小文字16進64桁）。決定的な状態では必須",
    "kind": "何についての証明か",
    "yose": "実戦の寄せの観測",
    "solver_id": "証明器の識別子と版。決定的な状態では必須",
    "source_ref": "棋譜・詰将棋の出典。空にできない",
    "license": "利用条件。空にできない"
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
    AttackKind kind = AttackKind::mate;
    YoseResult yose = YoseResult::not_applicable;
    std::string solver_id;
    std::string source_ref;
    std::string license;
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
    "kind": "何についての証明か",
    "yose": "実戦の寄せの観測",
    "solver_id": "証明器の識別子と版",
    "source_ref": "出典",
    "license": "利用条件"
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
    AttackKind kind = AttackKind::mate;
    YoseResult yose = YoseResult::not_applicable;
    std::string solver_id;
    std::string source_ref;
    std::string license;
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
    "2: 決定的な状態では evidence_id の形式と solver_id を検査し、kind と矛盾する状態を拒否する",
    "3: 証明状態からラベルを決めて入力の値を写す"
  ],
  "引数": { "sample": "詰み教師の入力1件" },
  "戻り値": { "labeled": "ラベル付きの教師" },
  "副作用": "なし",
  "エラー": "必須値の空、evidence_id の形式違反、kind と状態の矛盾は std::invalid_argument"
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
  "責務": "LicenseFilterResult: 利用条件で教師を絞り込んだ結果を保持する",
  "フィールド": {
    "accepted": "許可された利用条件の教師（入力順）",
    "excluded": "許可一覧にないため除外した件数"
  }
}
*/
struct LicenseFilterResult {
    std::vector<TsumeLabeledSample> accepted;
    std::size_t excluded = 0;
};

/*
{
  "責務": "filter_by_license: 呼び出し側が確認済みとした利用条件の教師だけを残す",
  "処理": [
    "1: license が許可一覧と完全一致する教師を残し、他は件数に数える"
  ],
  "引数": { "labeled": "ラベル付きの教師一覧", "allowed": "確認済みの利用条件の一覧" },
  "戻り値": { "result": "残した教師と除外件数" },
  "副作用": "なし"
}
*/
LicenseFilterResult filter_by_license(std::span<const TsumeLabeledSample> labeled,
                                      std::span<const std::string> allowed);

/*
{
  "責務": "position_key_from: 局面から分割漏洩の検査に使う識別子を作る",
  "処理": [
    "1: SFEN から手数を除き、盤面・手番・持ち駒を残す"
  ],
  "引数": { "position": "Core の局面" },
  "戻り値": { "key": "局面の識別子" },
  "副作用": "なし"
}
*/
std::string position_key_from(const shogi::Position& position);

/*
{
  "責務": "judge_yose_result: 終局の理由から寄せの成否を判定する",
  "処理": [
    "1: 詰ませた・相手の投了は succeeded にする",
    "2: 攻め側の負けは failed にする",
    "3: それ以外は undetermined にする"
  ],
  "引数": { "end": "攻め側から見た終局の理由" },
  "戻り値": { "result": "寄せの観測" },
  "副作用": "なし"
}
*/
YoseResult judge_yose_result(GameEnd end);

/*
{
  "責務": "split_without_position_leak: 同じ局面を持つ対局を同じ組にまとめて分割し、局面の漏洩を防ぐ",
  "処理": [
    "1: 局面を共有する対局を推移的に1組にする",
    "2: 組の最小の game_id を単位にして split_by_game で分割する",
    "3: 割り当ての game_id を元の値へ戻し、対局数を数え直す"
  ],
  "引数": { "labeled": "ラベル付きの教師一覧", "seed": "抽選の乱数初期値", "ratios": "分割比率（組の数に適用する）" },
  "戻り値": { "result": "分割結果" },
  "副作用": "なし",
  "エラー": "dataset::split_by_game の検査に従う。空の game_id は std::invalid_argument"
}
*/
dataset::SplitResult split_without_position_leak(std::span<const TsumeLabeledSample> labeled, std::uint64_t seed,
                                                 const dataset::SplitRatios& ratios);

/*
{
  "責務": "attribute_missed_wins: 証明済みの勝ちを逃した手と、その前の攻め側の手へ責任を配る（n手帰属）",
  "処理": [
    "1: 手と逃した手数を検査する",
    "2: 逃した手と偶奇が同じ手（攻め側の手）だけを残す",
    "3: 逃した手数の次の手を崩壊（深刻度1）として assign_blame に渡す"
  ],
  "引数": {
    "moves": "1対局の手（手数の昇順）",
    "missed_plies": "勝ちを逃した手の手数（昇順、同じ攻め側のみ）",
    "config": "遡る手数（両者の手を数える）と減衰"
  },
  "戻り値": { "result": "攻め側の手への責任配分" },
  "副作用": "なし",
  "エラー": "手数が昇順でない、逃した手数が手の一覧にない、攻め側が混在する場合と assign_blame の検査違反は std::invalid_argument"
}
*/
blame::BlameResult attribute_missed_wins(std::span<const blame::MoveRecord> moves,
                                         std::span<const std::size_t> missed_plies, const blame::BlameConfig& config);

} /* namespace kadoka::tsume */
