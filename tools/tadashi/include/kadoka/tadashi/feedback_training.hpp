#pragma once

#include "kadoka/position.hpp"
#include "kadoka/tadashi/legality_network.hpp"

#include <cstddef>
#include <limits>
#include <cstdint>
#include <random>
#include <vector>

namespace kadoka::shogi::tadashi {

// Curriculum の段階。局面の分布だけを変え、ルールの説明は与えない（Issue #318）。
enum class CurriculumStage : std::uint8_t {
    Sparse = 1,
    SinglePiece,
    Capture,
    Promotion,
    Drop,
    Check,
    PawnRestriction,
    RareEdge,
    FullGame,
};

/*
{
  "責務": { "opponent_king_capturable": "手番でない側の玉が取られる状態（不正局面）かを判定する。Core の合法手生成は、この状態を例外にするため事前に除く" },
  "引数": { "position": "判定する局面" },
  "戻り値": { "capturable": "玉を取る擬似合法手があれば true" }
}
*/
[[nodiscard]] bool opponent_king_capturable(const Position& position);

/*
{
  "責務": { "generate_stage_position": "段階に応じた局面を1つ作る（環境側の手続き的生成）" },
  "処理": [
    "玉を互いに隣接しない位置へ置き、段階ごとの駒数・駒種・持ち駒の分布から駒を置く",
    "FullGame は開始局面から Core の合法手を使ってランダムに指した局面を返す（環境側だけが合法手を読む）"
  ],
  "引数": { "stage": "局面の段階", "rng": "乱数生成器" },
  "戻り値": { "position": "生成した局面" },
  "エラー": { "std::invalid_argument": "生成した SFEN が Core で読めない（実装の不具合）" }
}
*/
[[nodiscard]] Position generate_stage_position(CurriculumStage stage, std::mt19937_64& rng);

/*
{
  "責務": { "generate_positions": "段階と件数から局面の列を作る。seed が同じなら同じ列になる" },
  "引数": { "stage": "局面の段階", "count": "作る件数", "seed": "乱数の種" },
  "戻り値": { "positions": "局面の列" }
}
*/
[[nodiscard]] std::vector<Position> generate_positions(CurriculumStage stage, std::size_t count, std::uint64_t seed);

/*
{
  "責務": { "legal_action_ids": "環境側の判定器として、局面の合法手を行動語彙の番号の昇順の列にする" },
  "処理": ["Core の generate_legal_moves を使い、各手を encode_action する"],
  "引数": { "position": "判定する局面" },
  "戻り値": { "ids": "合法手の番号の昇順の列" },
  "補足": ["学習器へは渡さない。評価と環境の判定にだけ使う"]
}
*/
[[nodiscard]] std::vector<ActionId> legal_action_ids(const Position& position);

/*
{
  "責務": { "legality_reward": "合法・違法の二値だけを報酬にする。勝敗・駒取り・王手などの情報は受け取らない" },
  "引数": { "legal": "合法なら true" },
  "戻り値": { "reward": "合法なら +1、違法なら -1" },
  "補足": ["この関数の引数は bool だけであり、対局結果を混ぜる経路は存在しない（Issue #318 の禁止事項）"]
}
*/
[[nodiscard]] inline float legality_reward(bool legal) noexcept {
    return legal ? 1.0f : -1.0f;
}

/*
{
  "責務": { "FeedbackConfig": "closed loop の学習の予算と重みを保持する" },
  "フィールド": {
    "learning_rate": "SGD の学習率（暫定値 #318。実測後に定義する）",
    "legal_loss_weight": "合法の例の損失の重み。クラス不均衡の調整に使う",
    "illegal_loss_weight": "違法の例の損失の重み",
    "exploration_rate": "提案を一様ランダムな行動にする確率（暫定値 #318）",
    "policy_temperature": "提案の softmax の温度（暫定値 #318。0 より大きいこと）",
    "max_proposals_per_position": "1局面あたりの提案数の上限。合法が出た時点で終わる（拒否予算）",
    "baseline_rate": "報酬の移動平均の更新率（報酬のみから作る）",
    "policy_attempts_per_position": "1局面のうち、提案ヘッドから引いてよい提案の回数の上限。残りの予算は一様ランダムの探索になる（softmax が高価なため。Issue #318）",
    "replay_capacity": "合法の例を保存する再利用バッファの大きさ。0 なら再利用しない（Issue #318）",
    "replay_per_step": "1回の提案ごとに、バッファから選んで追加で学習する合法の例の数（Issue #318）",
    "seed": "提案の乱数の種"
  }
}
*/
struct FeedbackConfig {
    float learning_rate{0.01f};                  // Issue #318: 0.05 から変更。全件違法の収束の是正
    float legal_loss_weight{50.0f};              // Issue #318: 1 から変更。合法は約 0.4% のため不均衡を補う
    float illegal_loss_weight{1.0f};
    float exploration_rate{0.5f};                // Issue #318: 0.1 から変更。合法の例を集める
    float policy_temperature{1.0f};
    std::size_t max_proposals_per_position{500}; // Issue #318: 4 から変更。局面あたりの合法の例を増やす
    float baseline_rate{0.05f};
    std::size_t policy_attempts_per_position{2}; // Issue #318: 新設。提案ヘッドの softmax の費用を抑える
    std::size_t replay_capacity{0};
    std::size_t replay_per_step{0};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "ReplayEntry": "再利用バッファの1件。環境が合法と判定した（盤面特徴量, 行動）の組を保持する" },
  "フィールド": { "board": "board_features の結果", "action": "合法と判定された行動の番号" }
}
*/
struct ReplayEntry {
    std::vector<std::uint32_t> board{};
    ActionId action{0};
};

/*
{
  "責務": { "ProposalRecord": "1回の提案と環境の判定を記録する（raw proposal telemetry の1件）" },
  "フィールド": {
    "position_index": "局面の列の中の番号",
    "action": "提案された行動の番号",
    "legal": "環境の判定（合法なら true）",
    "from_policy": "提案ヘッドの softmax からの提案なら true。一様ランダムの探索なら false",
    "reward": "legality_reward の値"
  }
}
*/
struct ProposalRecord {
    std::size_t position_index{0};
    ActionId action{0};
    bool legal{false};
    bool from_policy{false};
    float reward{0.0f};
};

/*
{
  "責務": { "TrainingReport": "学習1回の集計を保持する" },
  "フィールド": {
    "positions": "学習に使った局面数",
    "proposals": "提案の総数",
    "legal_proposals": "合法と判定された提案数",
    "illegal_rejections": "違法と判定された提案数（拒否）",
    "exhausted_positions": "予算内に合法が出なかった局面数",
    "policy_proposals": "提案ヘッドからの提案数",
    "telemetry": "keep_telemetry が true の時だけ記録する提案の列",
    "final_baseline": "学習終了時の報酬の移動平均"
  }
}
*/
struct TrainingReport {
    std::size_t positions{0};
    std::size_t proposals{0};
    std::size_t legal_proposals{0};
    std::size_t illegal_rejections{0};
    std::size_t exhausted_positions{0};
    std::size_t policy_proposals{0};
    std::vector<ProposalRecord> telemetry{};
    float final_baseline{0.0f};
};

/*
{
  "責務": { "FeedbackTrainer": "モデル自身の提案を環境へ渡し、合法・違法の二値フィードバックだけで2つのヘッドを更新する学習器" },
  "処理": [
    "局面ごとに、提案ヘッドの softmax（または探索用の一様ランダム）から行動を1つ提案する",
    "環境が合法か違法かの bit だけを返す。合法なら次の局面へ、違法なら予算内で次の提案へ進む",
    "合法性ヘッドは二値交差エントロピーで、提案ヘッドは報酬の移動平均を引いた REINFORCE で更新する"
  ],
  "フィールド": { "net_": "更新対象のネットワーク（寿命は呼び出し側）", "config_": "予算と重み", "rng_": "提案用の乱数" },
  "補足": [
    "学習器は局面の合法手の列を受け取らない。環境側の legal_action_ids だけが合法手を読む",
    "報酬は legality_reward の ±1 だけで、勝敗や駒取りは入力に存在しない",
    "一様ランダムの探索で出た提案は提案ヘッドを更新しない（方策勾配の対象外）"
  ]
}
*/
class FeedbackTrainer {
  public:
    /*
    {
      "責務": { "FeedbackTrainer": "ネットワークと設定を受けて学習器を作る" },
      "引数": { "net": "更新するネットワーク", "config": "学習の設定" },
      "エラー": { "std::invalid_argument": "温度が 0 以下、学習率が負、または提案数が 0" }
    }
    */
    FeedbackTrainer(LegalityNetwork& net, FeedbackConfig config);

    /*
    {
      "責務": { "train": "局面の列を順に使い、提案と判定と更新を行う" },
      "処理": [
        "各局面で合法手を環境側から得て、提案の上限まで提案と判定を繰り返す",
        "合法が出たら次の局面へ進み、出なければ exhausted として次へ進む"
      ],
      "引数": { "positions": "学習に使う局面の列", "keep_telemetry": "提案の記録を残すか" },
      "戻り値": { "report": "学習の集計" },
      "副作用": { "net": "パラメータが更新される" }
    }
    */
    [[nodiscard]] TrainingReport train(const std::vector<Position>& positions, bool keep_telemetry = false);

  private:
    LegalityNetwork& net_;
    FeedbackConfig config_;
    std::mt19937_64 rng_;
    float baseline_{0.0f};
    std::vector<ReplayEntry> replay_{};
    std::size_t replay_cursor_{0};
};

} // namespace kadoka::shogi::tadashi
