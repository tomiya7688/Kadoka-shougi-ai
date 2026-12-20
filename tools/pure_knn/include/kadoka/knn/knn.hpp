#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::knn {

// 固定特徴の次元数（盤上の駒種別・色別の枚数 28、持ち駒の種別・色別の枚数 14、手番 1）。Issue #480
inline constexpr std::size_t kKnnFeatureDim = 43;

/*
{
  "責務": { "KnnTrainingConfig": "自己生成の学習局の設定を保持する（外部棋譜は使わない）" },
  "フィールド": {
    "seed": "学習局の着手選択に使う乱数の種。同じ設定なら同じ索引を作る（暫定 preset、#480）",
    "games": "生成する学習局の数。局の ID は 0 から games-1 まで（暫定 preset、#480）",
    "max_plies": "1 局の最大手数。超えたら引分（報酬 0）として打ち切る（暫定 preset、#480）"
  }
}
*/
struct KnnTrainingConfig {
    std::uint64_t seed{1};
    std::uint32_t games{64};
    std::uint32_t max_plies{64};
};

/*
{
  "責務": { "KnnConfig": "k近傍法個体の近傍数・距離重み・未知局面の閾値・除外する局 ID を保持する" },
  "フィールド": {
    "k": "近傍の数。Issue #480 の実装仕様 v1 に合わせて 16（暫定 preset、#480）",
    "epsilon": "距離重み 1/(d+epsilon) の下駄。Issue #480 の実装仕様 v1 に合わせて 1e-6（暫定 preset、#480）",
    "max_distance": "最近傍の距離（標準化空間の L2）がこれを超えたら未知局面として静的評価に戻す（暫定 preset、#480）",
    "score_scale_cp": "静的評価値（cp）を [-1,1] へ写す除数。範囲外は ±1 に丸める（暫定 preset、#480）",
    "training": "索引を作る学習局の設定",
    "excluded_game_id": "対局中に、この ID の学習局を近傍から除外する。空なら除外しない（対局 ID による漏洩防止、#480）"
  },
  "補足": ["索引は個体の生成時に固定し、対局中は変えない（学習型は対局中 checkpoint 固定）"]
}
*/
struct KnnConfig {
    std::size_t k{16};
    double epsilon{1e-6};
    double max_distance{8.0};
    std::int32_t score_scale_cp{1000};
    KnnTrainingConfig training{};
    std::optional<std::uint32_t> excluded_game_id{};
};

/*
{
  "責務": { "KnnSample": "学習局面 1 件の標準化済み特徴・結果・出所の局 ID を保持する" },
  "フィールド": {
    "feature": "標準化済みの固定特徴（kKnnFeatureDim 次元）",
    "label": "その局面の手番側から見た結果。勝ち +1、負け -1、引分 0",
    "game_id": "出所の学習局 ID"
  }
}
*/
struct KnnSample {
    std::vector<double> feature;
    double label{0.0};
    std::uint32_t game_id{0};
};

/*
{
  "責務": { "KnnIndex": "学習局面の索引と、標準化に使った平均・尺度を保持する（対局中は固定）" },
  "フィールド": {
    "mean": "学習局面の特徴ごとの平均（標準化に使う）",
    "scale": "学習局面の特徴ごとの標準偏差。0 の次元は 1 とする",
    "samples": "学習局面の列。空なら未知（静的評価へ戻す）"
  }
}
*/
struct KnnIndex {
    std::vector<double> mean;
    std::vector<double> scale;
    std::vector<KnnSample> samples;
};

/*
{
  "責務": { "KnnPrediction": "1 局面の近傍予測の結果を保持する" },
  "フィールド": {
    "known": "近傍で予測できたか（索引が空、または最近傍が max_distance を超えたら false）",
    "value_mover": "手番側視点の予測値 [-1,1]。known が false のときは 0",
    "nearest_distance": "最近傍の距離。近傍が無いときは無限大",
    "exact_matches": "距離 0 の完全一致の件数",
    "neighbors": "重み付けに使った近傍の件数"
  }
}
*/
struct KnnPrediction {
    bool known{false};
    double value_mover{0.0};
    double nearest_distance{0.0};
    std::size_t exact_matches{0};
    std::size_t neighbors{0};
};

/*
{
  "責務": { "KnnArmStats": "根の 1 手について、評価の出所と根視点の評価値を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "evaluated": "時間・予算の範囲内で評価を完了したか",
    "value_root": "根視点の評価値 [-1,1]。評価済みのときだけ意味を持つ",
    "static_value": "静的 fallback 値（根視点、[-1,1]）",
    "source": "評価の出所（terminal・repetition・knn・static_fallback のいずれか）"
  }
}
*/
struct KnnArmStats {
    Move move{};
    bool evaluated{false};
    double value_root{0.0};
    double static_value{0.0};
    std::string source;
};

/*
{
  "責務": { "KnnOutcome": "1 回の探索の結果と、根の各手の内訳と停止理由を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "stop": "停止理由（complete・node_limit・time_limit・cancel・terminal・no_legal_moves のいずれか）"
  }
}
*/
struct KnnOutcome {
    SearchResult result{};
    std::vector<KnnArmStats> arms;
    std::string stop;
};

/*
{
  "責務": { "knn_feature": "局面を固定の特徴ベクトル（生の枚数、標準化前）に写す" },
  "処理": [
    "盤上の駒を色と種別（玉を含む 14 種）で数える",
    "持ち駒を色と種別（歩〜飛の 7 種）で数える",
    "手番が先手なら 1、後手なら 0 を末尾に置く"
  ],
  "引数": { "position": "特徴を作る局面" },
  "戻り値": { "feature": "kKnnFeatureDim 次元の生の特徴" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
[[nodiscard]] std::vector<double> knn_feature(const Position& position);

/*
{
  "責務": { "build_knn_index": "自己生成の一様ランダム対局から学習局面の索引を作る（外部棋譜は使わない）" },
  "処理": [
    "各学習局を平手から seed 付きの一様ランダム合法手で進める（学習局 ID は 0 から）",
    "Core の終端判定と千日手判定で結果を決め、決まらなければ max_plies で引分にする",
    "各局面の手番側から見た結果をラベルとして付ける",
    "特徴の平均と標準偏差を全学習局面から求め、標準化して索引にする"
  ],
  "引数": { "training": "学習局の設定" },
  "戻り値": { "index": "固定の学習局面索引。games が 0 なら空" },
  "副作用": { "なし": "乱数は seed から作り直す" },
  "エラー": { "std::invalid_argument": "max_plies が 0" }
}
*/
[[nodiscard]] KnnIndex build_knn_index(const KnnTrainingConfig& training);

/*
{
  "責務": { "predict_knn": "1 局面の特徴から距離の近い学習局面を探し、距離重み付き結果平均で手番側の評価値を出す" },
  "処理": [
    "索引の特徴を標準化し、L2 距離を計算する（excluded_game_id の学習局は除く）",
    "距離 0 の完全一致があれば、一致群の結果平均を使う",
    "なければ距離の小さい順（同距離は索引の順）に k 件を取り、重み 1/(d+epsilon) で結果を平均する",
    "索引が空、または最近傍が max_distance を超えたら未知とし known を false にする"
  ],
  "引数": {
    "index": "学習局面の索引",
    "feature": "生の特徴（knn_feature の戻り値）",
    "config": "近傍数・epsilon・閾値・除外 ID の設定"
  },
  "戻り値": { "prediction": "予測値と近傍の情報" },
  "副作用": { "なし": "索引は変更しない" },
  "エラー": {
    "std::invalid_argument": "k が 0、epsilon が 0 以下、max_distance が 0 以下、または特徴の次元が合わない"
  }
}
*/
[[nodiscard]] KnnPrediction predict_knn(const KnnIndex& index, const std::vector<double>& feature,
                                        const KnnConfig& config);

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら +1、そうでなければ -1",
    "敗者があれば、敗者が根の手番なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" },
  "補足": ["勝者と敗者の符号を反転すると報酬も符号が反転する（単体試験で確かめる）"]
}
*/
[[nodiscard]] double terminal_root_reward(const TerminalPositionResult& terminal, Color root);

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）は引分として 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1",
    "None は 0 を返す"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。None の場合は 0" }
}
*/
[[nodiscard]] double repetition_root_reward(RepetitionStatus status, Color root);

/*
{
  "責務": { "static_root_value": "固定の駒価値評価（MaterialEvaluator）を根視点の [-1,1] へ写す（未知局面の fallback）" },
  "処理": [
    "手番側視点の評価値を、根視点へ符号を合わせる",
    "scale_cp で割り、[-1,1] の範囲に丸める"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（正の値であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満" }
}
*/
[[nodiscard]] double static_root_value(const Position& position, Color root, std::int32_t scale_cp);

/*
{
  "責務": { "run_knn": "根の合法手の後継を索引で評価し、評価値が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、末尾が局面と違う、または設定が不正なら例外。根が終端または合法手が無ければ指さずに終える",
    "各根手の静的 fallback 値を求め、最大の手を開始時点の合法 fallback として確保する",
    "根手を順に評価する。各評価の前に中断旗と時間上限を確かめ、node_limit（評価手数の上限）に達したら止める",
    "後継が終端なら Core の終端判定、千日手なら Core の千日手判定から根視点の値を作る",
    "それ以外は predict_knn の手番側値を根視点へ符号反転する。未知なら静的 fallback 値を使う",
    "評価を完了した手の中で根視点の値が最大の手を返す（同点は先頭）。評価が 1 手も無ければ fallback を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価手数の上限（無ければ合法手数）。depth_limit は使わない",
    "config": "個体の設定",
    "index": "固定の学習局面索引",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴・索引は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または設定が不正" }
}
*/
[[nodiscard]] KnnOutcome run_knn(const Position& position, std::span<const Position> history,
                                 const SearchLimits& limits, const KnnConfig& config, const KnnIndex& index,
                                 const std::atomic<bool>& cancel);

/*
{
  "責務": { "KnnEngine": "固定の学習局面索引の近傍平均で合法後継を評価し、最善の合法手を指す名前なしの Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "終局と千日手は Core の判定を優先し、それ以外は索引の近傍予測を使う",
    "node_limit か time_limit で止め、評価を完了した合法手のうち最善を返す"
  ],
  "フィールド": { "config_": "近傍数・閾値・学習設定", "index_": "対局中に固定する学習局面索引", "cancel_": "中断要求の旗" },
  "補足": [
    "索引は生成時に固定するため、同じ設定・同じ入力なら同じ結果になる（#480）",
    "千日手は履歴つき探索で Core の adjudicate_repetition を使う"
  ]
}
*/
class KnnEngine final : public Engine {
  public:
    /*
    {
      "責務": { "KnnEngine": "設定から学習索引を作って Engine を作る" },
      "引数": { "config": "個体の設定。学習局の設定から索引を生成する" },
      "エラー": { "std::invalid_argument": "設定が不正" }
    }
    */
    explicit KnnEngine(KnnConfig config = {});

    /*
    {
      "責務": { "KnnEngine": "設定と既に作った索引から Engine を作る（索引の差し替え試験に使う）" },
      "引数": { "config": "個体の設定", "index": "固定の学習局面索引" },
      "エラー": { "std::invalid_argument": "設定が不正" }
    }
    */
    KnnEngine(KnnConfig config, KnnIndex index);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_knn" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。千日手判定へ実対局の履歴を渡す" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    KnnConfig config_;
    KnnIndex index_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::knn
