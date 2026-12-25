#pragma once

/* { "責務": { "prince_objective": "私だけの王子様の Check-Avoidance 目的（CheckAversion・プリセット・Strength Guard と Outcome Floor を伴う選択規則）を、診断値を入力とする純粋関数として提供する（#410）" }, "依存": [ "check_horizon", "標準ライブラリ" ], "補足": [ "プリセットの係数は暫定値であり、league 実測の後に定義する（#410）", "CheckAvoidanceTax・Outcome Floor の算出（詰み・敗勢の判定）は本モジュールの外で行い、結果を入力とする" ] } */

#include "kadoka/prince_check_avoidance/check_horizon.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace kadoka::prince_check {

/* { "責務": { "PrinceProfile": "王子様の4つのプリセットを表す" }, "値": { "Sane": "PRINCE_SANE。詰み・敗勢の回避を優先し、その範囲で王手回避を重視する", "Strict": "PRINCE_STRICT。王手イベントへの負担を大きくし、通常評価の損失を小さな範囲に限る", "NeverCheckMe": "NEVER_CHECK_ME。王手経路の数を第一に、通常評価を同点の決着に使う", "PureCheckAvoidance": "PURE_CHECK_AVOIDANCE。通常評価を使わず王手回避だけを観察する（Outcome Floor も適用しない）" } } */
enum class PrinceProfile : std::uint8_t {
    Sane,
    Strict,
    NeverCheckMe,
    PureCheckAvoidance,
};

/* { "責務": { "PrinceWeights": "CheckAversion とスコアの係数、Strength Guard、選択方式を表す" }, "フィールド": { "lambda_check": "CheckAversion に掛ける係数（大きいほど王手回避を重視）", "weight_within1": "P(Check≤1) の係数", "weight_within3": "P(Check≤3) の係数", "weight_route": "王手経路数（CheckRouteCount）1本あたりの係数", "base_weight": "通常評価（センチポーン）の係数。PURE では 0", "max_base_loss_cp": "Strength Guard。基準評価の最大から許す損失（センチポーン）。無しなら制限しない", "lexicographic": "true なら王手経路数・CheckAversion の順に比べ、通常評価は同点の決着に使う", "respect_outcome_floor": "true なら Outcome Floor を満たす候補を優先する" } } */
struct PrinceWeights {
    double lambda_check{0.0};
    double weight_within1{0.0};
    double weight_within3{0.0};
    double weight_route{0.0};
    double base_weight{0.0};
    std::optional<int> max_base_loss_cp{};
    bool lexicographic{false};
    bool respect_outcome_floor{true};
};

/* { "責務": { "PrinceCandidate": "選択の候補1手（元の合法手の添字・基準評価・CheckAversion・経路数・Outcome Floor 違反）を表す" }, "フィールド": { "index": "合法手の並びの添字（同点の決着に使う）", "base_cp": "基準評価（手番側視点のセンチポーン）", "check_aversion": "CheckAversion（check_aversion の結果）", "route_count": "候補手の後の王手経路数", "outcome_floor_violated": "詰み・敗勢など Outcome Floor を破る場合 true（呼び出し側の探索結果）" } } */
struct PrinceCandidate {
    std::size_t index{0};
    int base_cp{0};
    double check_aversion{0.0};
    std::size_t route_count{0};
    bool outcome_floor_violated{false};
};

/* { "責務": { "preset_weights": "プリセットの係数（暫定値）を返す" }, "処理": [ "プリセットごとに係数を返す", "係数は league 実測の後に定義し直す（#410）" ], "引数": { "profile": "プリセット" }, "戻り値": { "weights": "係数と Strength Guard と選択方式" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] PrinceWeights preset_weights(PrinceProfile profile);

/* { "責務": { "check_aversion": "候補手の王手診断値から CheckAversion を求める" }, "処理": [ "w1*P(Check≤1) + w3*P(Check≤3) + route*経路数 を計算する" ], "引数": { "profile": "候補手の王手診断値", "weights": "係数" }, "戻り値": { "aversion": "CheckAversion（大きいほど王手を受けやすい）" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] double check_aversion(const CandidateCheckProfile& profile, const PrinceWeights& weights);

/* { "責務": { "prince_score": "候補手のスコア（base_weight*基準評価 - lambda*CheckAversion）を求める" }, "処理": [ "基準評価に base_weight を掛ける", "CheckAversion に lambda を掛けて引く" ], "引数": { "candidate": "候補手", "weights": "係数" }, "戻り値": { "score": "スコア（大きいほど良い）" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] double prince_score(const PrinceCandidate& candidate, const PrinceWeights& weights);

/* { "責務": { "select_prince_index": "Outcome Floor と Strength Guard の制約の内で王子様の目的が最良の候補の添字を選ぶ" }, "処理": [ "respect_outcome_floor なら、Outcome Floor を破らない候補があればそれだけに絞る", "max_base_loss_cp があれば、絞った候補の基準評価の最大から許す損失の内に残す", "lexicographic なら経路数・CheckAversion の昇順、基準評価の降順、添字の昇順で選ぶ", "そうでなければスコアが最大の候補を選ぶ（同点は添字の小さい方）" ], "引数": { "candidates": "候補の列", "weights": "係数と制約" }, "戻り値": { "index": "選んだ候補の index。候補が空なら nullopt" }, "副作用": {}, "エラー": { "invalid_argument": "CheckAversion または lambda が非有限、または係数が負の場合" } } */
[[nodiscard]] std::optional<std::size_t> select_prince_index(std::span<const PrinceCandidate> candidates,
                                                             const PrinceWeights& weights);

/* { "責務": { "PrinceGameResult": "1局の王子様側の結果を表す（勝敗は王子様側の視点）" } } */
enum class PrinceGameResult { Win, Draw, Loss };

/* { "責務": { "PrinceGameRecord": "1局分の王手被弾数と結果を表す。回避率と敗率の集計の入力（#410）" }, "フィールド": { "checks_received": "王子様側が受けた王手の回数", "result": "王子様側の結果" }, "補足": [ "回避率と敗率は別々に集計し、一つの値に合成しない" ] } */
struct PrinceGameRecord {
    std::size_t checks_received{0};
    PrinceGameResult result{PrinceGameResult::Draw};
};

/* { "責務": { "PrinceGameSummary": "王子様の対局群の王手回避率・敗率・王手被弾数を別々に表す（#410）" }, "フィールド": { "games": "局数", "games_without_check": "王手を一度も受けなかった局数", "check_avoidance_rate": "王手を一度も受けなかった局の割合（0 から 1）", "loss_rate": "敗けた局の割合（0 から 1）", "checks_per_game": "1局あたりの王手被弾数の平均" }, "補足": [ "3 つの値は別々の指標であり、勝率を含む合成値は作らない", "league 実測の前の集計であり、対局の実行は行わない" ] } */
struct PrinceGameSummary {
    std::size_t games{0};
    std::size_t games_without_check{0};
    double check_avoidance_rate{0.0};
    double loss_rate{0.0};
    double checks_per_game{0.0};
};

/* { "責務": { "summarize_prince_games": "対局群から王手回避率・敗率・1局あたりの王手被弾数を別々に集計する" }, "処理": [ "局数が 0 なら invalid_argument を投げる（仮の値を作らない）", "王手を受けなかった局数・敗けた局数・王手被弾の総数を数える", "各指標を局数で割り、回避率・敗率・1局あたりの被弾数を別々の値として返す" ], "引数": { "records": "1局ごとの記録の列" }, "戻り値": { "summary": "別々に集計した指標" }, "副作用": {}, "エラー": { "invalid_argument": "records が空の場合" } } */
[[nodiscard]] PrinceGameSummary summarize_prince_games(std::span<const PrinceGameRecord> records);

} // namespace kadoka::prince_check
