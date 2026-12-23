#pragma once

/* {
  "責務": "DreamerV3型 World Model（#226）の想像ロールアウトのうち、行動列の展開・報酬と終端の割引合計・最善計画の選択という純粋部分を提供する。世界モデルのNN学習本体は未実装（依存: 学習基盤）",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <functional>
#include <vector>

namespace kadoka::imagination {

/* {
  "責務": "想像空間の状態を、世界モデルが出す潜在特徴ベクトルとして表す",
  "フィールド": {
    "features": "潜在特徴。長さは世界モデルが決める"
  }
} */
struct Latent {
    std::vector<double> features;
};

/* {
  "責務": "想像ロールアウトで使う世界モデルの3つの関数（遷移・報酬・終端）を束ねる。学習済みの NN は呼び出し側が差し込む",
  "フィールド": {
    "step": "潜在状態と行動から次の潜在状態を返す（遷移）",
    "reward": "潜在状態から報酬の予測値を返す",
    "terminal": "潜在状態が終端である確率を [0, 1] で返す"
  },
  "補足": "NN 学習本体は未実装（依存: 学習基盤）。Tetris 環境は main に未実装のため、実環境との接続も後続とする"
} */
struct WorldModel {
    std::function<Latent(const Latent&, std::size_t)> step;
    std::function<double(const Latent&)> reward;
    std::function<double(const Latent&)> terminal;
};

/* {
  "責務": "想像ロールアウトの計画条件（地平線・割引率・列挙の上限）を保持する",
  "フィールド": {
    "horizon": "想像する行動の長さ（ステップ数）。1以上",
    "discount": "割引率 γ。[0, 1] の有限値",
    "max_sequences": "列挙する行動列の総数の上限。超えたら拒否する（組合せ爆発の防止）"
  },
  "補足": "既定値は DreamerV3 の想像地平線 H=15 と割引率 γ=0.997 に合わせる。max_sequences は組合せ爆発を防ぐ安全側の上限で、根拠は報告に明記する"
} */
struct RolloutConfig {
    std::size_t horizon = 15;
    double discount = 0.997;
    std::size_t max_sequences = 1000000;
};

/* {
  "責務": "1つの行動列を想像した結果（割引合計・生存確率・使ったステップ数）を表す",
  "フィールド": {
    "total_return": "終端で打ち切った割引報酬の合計",
    "survival": "最後まで終端に当たらなかった確率",
    "steps_used": "実際に想像したステップ数（地平線以下）"
  }
} */
struct ImaginedReturn {
    double total_return = 0.0;
    double survival = 1.0;
    std::size_t steps_used = 0;
};

/* {
  "責務": "選んだ最善の行動列と、その想像結果を表す",
  "フィールド": {
    "actions": "行動の列（先頭が今の手）",
    "value": "その行動列の想像結果の割引合計",
    "evaluated": "評価した行動列の数"
  }
} */
struct ImaginationPlan {
    std::vector<std::size_t> actions;
    double value = 0.0;
    std::size_t evaluated = 0;
};

/* {
  "責務": "行動の種類数と地平線から、全ての行動列を辞書順で列挙する",
  "処理": [
    "行動数^地平線の総数を検査し、上限を超えれば拒否する",
    "各行動列を辞書順で列に加える"
  ],
  "引数": {
    "num_actions": "行動の種類数。1以上",
    "horizon": "行動列の長さ。1以上",
    "max_sequences": "列挙する総数の上限"
  },
  "戻り値": "全ての行動列（各要素は horizon 個の行動）",
  "副作用": "なし",
  "エラー": "num_actions か horizon が 0、または総数が max_sequences を超える時は std::invalid_argument",
  "補足": "総数は行動数の累乗なので、総数の計算で溢れないよう段階的に検査する"
} */
std::vector<std::vector<std::size_t>> enumerate_action_sequences(std::size_t num_actions, std::size_t horizon,
                                                                 std::size_t max_sequences);

/* {
  "責務": "1つの行動列を世界モデルの中で想像し、割引報酬の合計を求める",
  "処理": [
    "各ステップで遷移し、報酬を生存確率と割引係数で重み付けして加える",
    "終端確率で生存確率を減らし、生存確率が0になれば打ち切る"
  ],
  "引数": {
    "model": "遷移・報酬・終端の関数",
    "start": "想像を始める潜在状態",
    "actions": "行動の列",
    "config": "割引率と地平線の条件"
  },
  "戻り値": "割引合計・生存確率・使ったステップ数",
  "副作用": "なし",
  "エラー": "model の関数が未設定、割引率が範囲外、終端確率が [0, 1] の外、または報酬・終端が有限でない時は std::invalid_argument",
  "補足": "終端に当たった後の報酬は数えない（生存確率で重み付けするため）"
} */
ImaginedReturn imagine_sequence(const WorldModel& model, const Latent& start, const std::vector<std::size_t>& actions,
                                const RolloutConfig& config);

/* {
  "責務": "全ての行動列を想像し、割引合計が最大の行動列を最善計画として選ぶ",
  "処理": [
    "行動数と地平線から行動列を列挙する",
    "各行動列を想像し、割引合計が最大のものを選ぶ",
    "同点は辞書順で先頭の行動列を選ぶ（決定的な結果にするため）"
  ],
  "引数": {
    "model": "遷移・報酬・終端の関数",
    "start": "想像を始める潜在状態",
    "num_actions": "行動の種類数。1以上",
    "config": "割引率・地平線・列挙の上限"
  },
  "戻り値": "最善の行動列とその割引合計、評価した数",
  "副作用": "なし",
  "エラー": "enumerate_action_sequences と imagine_sequence の条件に従う",
  "補足": "列挙は全探索なので小さい地平線と行動数の検証用。大きい場合の近似（ビーム・サンプリング）は後続の #226 作業とする"
} */
ImaginationPlan plan_best_sequence(const WorldModel& model, const Latent& start, std::size_t num_actions,
                                   const RolloutConfig& config);

} // namespace kadoka::imagination
