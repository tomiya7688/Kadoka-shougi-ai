#pragma once

// {
//   責務: [根の合法手に対してGumbel noiseと逐次半減（Sequential Halving）で少量の評価予算を配分し、着手を1つ返す純粋ロジックを提供する（#312 エゴギターマシーン）],
//   依存: [標準ライブラリのみ],
//   補足: [局面・合法手の生成、NN推論、終局判定は含まない。評価値は呼び出し側が関数で渡す]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace kadoka::gumbel_root {

// {
//   責務: [RootSearchConfig: 根探索の固定条件（seed・予算・初期候補数・評価の係数）を保持する],
//   フィールド: [seed: Gumbel noiseを生成する乱数seed（同じseedと入力なら同じ結果）] [budget: 評価回数の上限（1以上）] [initial_candidates: 初期候補数m（1以上。予算より多ければ予算まで縮小する）] [value_scale: 評価値に掛ける係数（0以上の有限値。提案値1.0・#312で実測して決める）]
// }
struct RootSearchConfig {
    std::uint64_t seed = 0;
    std::uint32_t budget = 1;
    std::uint32_t initial_candidates = 1;
    double value_scale = 1.0;
};

// {
//   責務: [RootSearchResult: 根探索の結果（選んだ手・使った評価回数・完了した round 数・中断の有無）を保持する],
//   フィールド: [action: 選んだ合法手の添字] [evaluations: 使った評価回数] [rounds_completed: 完了した逐次半減の round 数] [cancelled: 取消で途中終了したか]
// }
struct RootSearchResult {
    std::size_t action = 0;
    std::uint32_t evaluations = 0;
    std::uint32_t rounds_completed = 0;
    bool cancelled = false;
};

// {
//   責務: [RootValueFn: 合法手の添字を受け取り、その手を指した後の手番視点の評価値を返す関数の型],
//   引数: [action: 合法手の添字],
//   戻り値: [value: 有限の評価値]
// }
using RootValueFn = std::function<double(std::size_t action)>;

// {
//   責務: [RootCancelFn: 探索を途中で止めるべきかを返す関数の型（時間切れや取消の判定に使う）],
//   引数: [なし],
//   戻り値: [cancel: trueなら取消する]
// }
using RootCancelFn = std::function<bool()>;

// {
//   責務: [search_root: policy対数確率から候補を選び、Gumbel noiseと逐次半減で予算を配分して着手を1つ返す],
//   処理: [1: 設定と入力を検証する] [2: seedから合法手ごとのGumbel noiseを作る] [3: g+logitで初期候補をm件（予算以下）に絞る] [4: 各roundで残候補に予算を配分して評価する] [5: g+logit+value_scale*平均評価で候補を半分に絞る] [6: 残候補が1つか予算が尽きたら最良を返す] [7: 取消された時は評価済みの候補から最良を返す],
//   引数: [logits: 合法手ごとのpolicyの対数確率（有限値。空でもよい）] [config: 根探索の固定条件] [value: 合法手ごとの評価値の関数] [cancel: 取消判定の関数（省略可）],
//   戻り値: [result: 選んだ手と統計。合法手が無ければnullopt],
//   副作用: [valueとcancelを呼び出す（評価回数は予算以内）],
//   エラー: [予算が0・初期候補数が0・value_scaleが負または非有限・logitsに非有限値・評価値が非有限ならinvalid_argument]
// }
[[nodiscard]] std::optional<RootSearchResult> search_root(std::span<const double> logits,
                                                          const RootSearchConfig& config, const RootValueFn& value,
                                                          const RootCancelFn& cancel = {});

} // namespace kadoka::gumbel_root
