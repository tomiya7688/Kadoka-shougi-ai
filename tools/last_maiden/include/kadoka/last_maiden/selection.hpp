#pragma once

#include "kadoka/last_maiden/rarity_model.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::last_maiden {

/*
{
  "責務": { "Preset": "希少性の強さの preset（#350 の SAFE_RARE・RARE・DEEP_RARE・CHAOTIC_DISCOVERY）" },
  "補足": ["公式 default は RARE。勝率を完全には捨てない"]
}
*/
enum class Preset : std::uint8_t {
    SafeRare,
    Rare,
    DeepRare,
    ChaoticDiscovery,
};

/*
{
  "責務": { "PresetParams": "preset ごとの勝率の許容幅と品質の床を保持する。値はすべて既定値（#350）" },
  "フィールド": {
    "epsilon_win": "勝率の許容幅。Pwin(a) >= max Pwin - epsilon_win の手だけ希少度比較へ回す（既定値 #350）",
    "dropout_cp": "最善評価からこの cp 以上下がる手は品質の床を通らない（既定値 #350）",
    "catastrophic_floor_cp": "評価がこの値未満の手は品質の床を通らない（既定値 #350）"
  }
}
*/
struct PresetParams {
    double epsilon_win{0.05};
    int dropout_cp{150};
    int catastrophic_floor_cp{-800};
};

/*
{
  "責務": { "preset_params": "preset から許容幅と床の値を返す" },
  "処理": ["SafeRare・Rare・DeepRare・ChaoticDiscovery ごとの既定値を返す（#350）"],
  "引数": { "preset": "preset" },
  "戻り値": { "params": "許容幅と床。値は既定値（#350）" }
}
*/
[[nodiscard]] PresetParams preset_params(Preset preset);

/*
{
  "責務": { "preset_name": "preset を保存用の固定名にする" },
  "引数": { "preset": "preset" },
  "戻り値": { "name": "safe_rare・rare・deep_rare・chaotic_discovery のいずれか" }
}
*/
[[nodiscard]] const char* preset_name(Preset preset);

/*
{
  "責務": { "win_probability": "評価値 cp を勝率の近似へ写す" },
  "処理": ["1 / (1 + exp(-cp / 600)) を返す。600 は既定値の尺度（#350）"],
  "引数": { "score_cp": "手番側の評価値（cp）" },
  "戻り値": { "probability": "(0,1) の勝率近似" }
}
*/
[[nodiscard]] double win_probability(int score_cp);

/*
{
  "責務": { "Classification": "候補手の分類（#350 Golden Novelty・DEAD_END 等）" },
  "補足": ["COMMON は希少でない手。PLAYABLE_RARE・NEUTRAL_RARE は希少だが強さの条件で分かれる"]
}
*/
enum class Classification : std::uint8_t {
    Common,
    PlayableRare,
    NeutralRare,
    GoldenNovelty,
    DeadEnd,
};

/*
{
  "責務": { "classification_name": "分類を保存用の固定名にする" },
  "引数": { "classification": "分類" },
  "戻り値": { "name": "common・playable_rare・neutral_rare・golden_novelty・dead_end のいずれか" }
}
*/
[[nodiscard]] const char* classification_name(Classification classification);

/*
{
  "責務": { "Candidate": "根手1つの判定に必要な事実（探索と推定の結果）をまとめる" },
  "フィールド": {
    "move_key": "着手キー（USI 形式）",
    "evaluated": "予算内で評価が終わったか。未評価の手は選ばれない",
    "score_cp": "再解析の評価値（手番側の視点。最善応手を想定した minimax 値）",
    "mate_loss": "詰まされる、または即詰みを許すなどの致命的な損失があるか",
    "rarity": "MoveUncommonness（発見 credit 込み）",
    "probability": "推定確率（希少の判定に使う）",
    "coverage": "被覆状態",
    "downstream_novelty": "着手後の未踏の割合（0 から 1）",
    "novelty_horizon": "既知の高密度領域へ戻るまでの手数の推定",
    "opponent_response_rarity": "着手後の相手応手の期待希少度（未観測は一様の事前）"
  }
}
*/
struct Candidate {
    std::string move_key;
    bool evaluated{true};
    int score_cp{0};
    bool mate_loss{false};
    double rarity{0.0};
    double probability{1.0};
    CoverageState coverage{CoverageState::Common};
    double downstream_novelty{0.0};
    double novelty_horizon{0.0};
    double opponent_response_rarity{0.0};
};

/*
{
  "責務": { "best_score": "評価済みの候補の最大評価値を返す" },
  "処理": ["evaluated の候補だけを走査して最大の score_cp を返す"],
  "引数": { "candidates": "根手の候補" },
  "戻り値": { "score": "最大評価値。評価済みが無ければ空" }
}
*/
[[nodiscard]] std::optional<int> best_score(const std::vector<Candidate>& candidates);

/*
{
  "責務": { "passes_quality_floor": "品質の床（合法・詰みの回避・壊滅的損失の回避・評価の床）を通るかを判定する" },
  "処理": [
    "未評価、または mate_loss なら false",
    "評価値が catastrophic_floor_cp 未満なら false",
    "評価値が最善から dropout_cp 以上低ければ false",
    "それ以外は true"
  ],
  "引数": { "candidate": "判定する候補", "best_cp": "最善の評価値", "params": "preset の値" },
  "戻り値": { "passes": "床を通れば true" }
}
*/
[[nodiscard]] bool passes_quality_floor(const Candidate& candidate, int best_cp, const PresetParams& params);

/*
{
  "責務": { "classify_candidate": "候補を Common・PlayableRare・NeutralRare・GoldenNovelty・DeadEnd に分類する" },
  "処理": [
    "確率が rare_probability 未満でなければ COMMON",
    "床を通らなければ DEAD_END（記録として残し、DB から消さない）",
    "勝率の許容幅の中で、子孫の未踏度が golden_downstream 以上なら GOLDEN_NOVELTY",
    "許容幅の中なら PLAYABLE_RARE、それ以外は NEUTRAL_RARE"
  ],
  "引数": {
    "candidate": "候補",
    "best_cp": "最善の評価値",
    "in_candidate_set": "勝率の許容幅の中か",
    "params": "preset の値",
    "config": "希少度の閾値"
  },
  "戻り値": { "classification": "分類" },
  "補足": ["golden_downstream は 0.5（既定値 #350）。未踏の割合が半分以上の枝を金の新規性とする"]
}
*/
[[nodiscard]] Classification classify_candidate(const Candidate& candidate, int best_cp, bool in_candidate_set,
                                                const PresetParams& params, const RarityConfig& config);

/*
{
  "責務": { "golden_novelty_score": "金の新規性の指標（Rarity × Quality × DownstreamNovelty）を返す" },
  "処理": ["rarity × 床までの余裕（0〜1）× downstream_novelty を返す。床を通らなければ 0"],
  "引数": { "candidate": "候補", "best_cp": "最善の評価値", "params": "preset の値" },
  "戻り値": { "score": "0 以上の指標" }
}
*/
[[nodiscard]] double golden_novelty_score(const Candidate& candidate, int best_cp, const PresetParams& params);

/*
{
  "責務": { "select_rare_strong": "強い手の許容幅の中で最も珍しい手の添字を選ぶ（LastMaiden の本選択）" },
  "処理": [
    "評価済みの最善評価値を求め、床を通る候補だけを残す",
    "残りの候補の最大勝率から epsilon_win 以内の手を C とする",
    "C の中で rarity 最大の手を選ぶ。同点は novelty_amplification（相手の新規性を含む。#350）が大きい手、次に勝率が高い手、さらに seed 付きハッシュの小さい手"
  ],
  "引数": {
    "candidates": "根手の候補",
    "preset": "preset",
    "seed": "同点の決定に使う乱数の種"
  },
  "戻り値": { "index": "選んだ候補の添字。床を通る手が無ければ空" }
}
*/
[[nodiscard]] std::optional<std::size_t> select_rare_strong(const std::vector<Candidate>& candidates, Preset preset,
                                                            std::uint64_t seed);

/*
{
  "責務": { "PureReference": "比較用の純粋な選択規則（#350 Pure/Reference）" },
  "補足": [
    "InverseFrequencyPolicy: 床も勝率の許容幅も使わず、希少度だけで選ぶ",
    "RareMoveSelector: 床を通る手の中で希少度だけで選ぶ",
    "DownstreamNovelty: 床を通る手の中で未踏の子孫割合が最大の手を選ぶ",
    "CoverageDirected: VIRGIN と DEEP_VIRGIN を優先し、その中で希少度が最大の手を選ぶ",
    "GoldenNoveltyFilter: 金の新規性だけを通し、その中で指標が最大の手を選ぶ。無ければ空"
  ]
}
*/
enum class PureReference : std::uint8_t {
    InverseFrequencyPolicy,
    RareMoveSelector,
    DownstreamNovelty,
    CoverageDirected,
    GoldenNoveltyFilter,
};

/*
{
  "責務": { "pure_reference_name": "比較用規則の登録名を返す" },
  "引数": { "reference": "比較用規則" },
  "戻り値": { "name": "pure_inverse_frequency_policy_v1 などの固定名" }
}
*/
[[nodiscard]] const char* pure_reference_name(PureReference reference);

/*
{
  "責務": { "select_pure_reference": "比較用の純粋な規則で候補を1つ選ぶ" },
  "処理": ["規則ごとの条件で候補を絞り、同点は tie_break の順で決める"],
  "引数": {
    "reference": "比較用規則",
    "candidates": "根手の候補",
    "preset": "床の値に使う preset",
    "seed": "同点の決定に使う乱数の種"
  },
  "戻り値": { "index": "選んだ添字。条件を満たす手が無ければ空" }
}
*/
[[nodiscard]] std::optional<std::size_t> select_pure_reference(PureReference reference,
                                                               const std::vector<Candidate>& candidates, Preset preset,
                                                               std::uint64_t seed);

/*
{
  "責務": { "kCoverageStateCount": "被覆状態の総数（CoverageState の要素数）を保持する（#350 Coverage Map の集約用）" },
  "補足": ["CoverageState の最後の要素の添字に 1 を足した値。状態を増やした時に自動で追従する"]
}
*/
inline constexpr std::size_t kCoverageStateCount = static_cast<std::size_t>(CoverageState::Colonized) + 1;

/*
{
  "責務": { "CoverageSummary": "根手の被覆状態の件数を状態ごとに保持する（Coverage Map の根手の辺の集約。#350）" },
  "フィールド": {
    "counts": "CoverageState の添字ごとの件数。全要素を 0 で初期化する"
  },
  "補足": ["局面全体の地図は未実装（依存: 全局面を走査する Coverage 走査。Core の合法手列挙を使う）"]
}
*/
struct CoverageSummary {
    std::array<std::size_t, kCoverageStateCount> counts{};
};

/*
{
  "責務": { "novelty_amplification": "自分の希少度・相手応手の期待希少度・未踏の割合を足し、相手まで未知へ引き込む度合いを返す（#350 の NoveltyAmplification）" },
  "処理": [
    "rarity・opponent_response_rarity・downstream_novelty の各項を、0 未満なら 0 に切り上げる",
    "3 つの項の和を返す"
  ],
  "引数": { "candidate": "候補" },
  "戻り値": { "amplification": "0 以上の指標。単位は希少度と同じ（自然対数）" },
  "補足": ["select_rare_strong の希少度の同点処理（novelty_tie）にだけ使う。主指標は希少度のまま（#350）。効果の対局評価は未実装（依存: 対局評価）"]
}
*/
[[nodiscard]] double novelty_amplification(const Candidate& candidate);

/*
{
  "責務": { "summarize_coverage": "根手の被覆状態を状態ごとに数える（#350 Coverage Map の集約）" },
  "処理": ["各候補の coverage に対応する添字の件数を 1 増やす"],
  "引数": { "candidates": "根手の候補" },
  "戻り値": { "summary": "状態ごとの件数。候補が空なら全て 0" }
}
*/
[[nodiscard]] CoverageSummary summarize_coverage(const std::vector<Candidate>& candidates);

} // namespace kadoka::shogi::last_maiden
