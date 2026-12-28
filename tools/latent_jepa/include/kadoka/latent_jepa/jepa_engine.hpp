#pragma once

/* {
  "責務": {"jepa_engine": "Core の局面・合法手を JEPA 学習コアへ接続し、独立学習 recipe、WDL・Policy、探索 Engine、Registry 登録を提供する"},
  "依存": ["kadoka_shogi_latent_jepa", "kadoka_shogi_core", "kadoka_shogi_best_manifest"],
  "補足": ["合法性・終局・反復の判定は常に Core が行う。潜在予測は正本にしない"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/latent_jepa/jepa_core.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::latent_jepa {

/* {"責務": {"kObservationDim": "観測特徴の次元（盤81×駒14種×自他2 と持ち駒7種×自他2）"}} */
inline constexpr std::size_t kObservationDim = 81 * 14 * 2 + 14;
/* {"責務": {"kMoveDim": "指し手1件の特徴の次元（移動元81+打ち駒7、移動先81、成り1）"}} */
inline constexpr std::size_t kMoveDim = 88 + 81 + 1;
/* {"責務": {"kActionDim": "行動の次元（自分の手、相手の応手、応手の有無）"}} */
inline constexpr std::size_t kActionDim = 2 * kMoveDim + 1;

/* {
  "責務": {"observation_features": "局面を指定した手番視点の観測特徴にする"},
  "処理": ["後手視点では盤を180度回し、自分と相手を入れ替える", "持ち駒の枚数は最大枚数で割る"],
  "引数": {"position": "局面", "perspective": "視点の手番"},
  "戻り値": {"features": "kObservationDim 件"}
} */
[[nodiscard]] std::vector<double> observation_features(const shogi::Position& position, shogi::Color perspective);

/* {
  "責務": {"action_features": "自分の手と、任意の相手応手を行動特徴にする"},
  "処理": ["指し手を視点に合わせて one-hot にする", "応手があれば後半に入れ、有無の欄を1にする"],
  "引数": {"move": "自分の手", "reply": "相手の応手（無ければ nullptr）", "perspective": "視点の手番"},
  "戻り値": {"features": "kActionDim 件"}
} */
[[nodiscard]] std::vector<double> action_features(const shogi::Move& move, const shogi::Move* reply,
                                                  shogi::Color perspective);

/* {
  "責務": {"JepaRecipe": "独立学習の条件（自己対局・学習回数・seed・モデル設定）を保持する"},
  "フィールド": {
    "seed": "自己対局と初期重みの種", "games": "自己対局の局数", "max_plies": "1局の手数上限（達したら引き分け）",
    "epochs": "学習の周回数", "batch_size": "1更新の遷移数（2以上）", "latent_dim": "潜在の次元",
    "value_learning_rate": "WDL ヘッドの学習率",
    "variance_weight": "分散正則化の重み（ablation で 0 にする）", "covariance_weight": "共分散正則化の重み（同じ）"
  },
  "補足": ["外部棋譜は使わない。学習データは Core の合法手だけによる自己対局で作る"]
} */
struct JepaRecipe {
    std::uint64_t seed = 1;
    std::size_t games = 16;
    std::size_t max_plies = 120;
    std::size_t epochs = 2;
    std::size_t batch_size = 32;
    std::size_t latent_dim = 16;
    double value_learning_rate = 0.05;
    double variance_weight = 25.0;
    double covariance_weight = 1.0;
};

/* {
  "責務": {"Wdl": "勝ち・引き分け・負けの確率を保持する"},
  "フィールド": {"win": "勝ち", "draw": "引き分け", "loss": "負け"}
} */
struct Wdl {
    double win = 0.0;
    double draw = 0.0;
    double loss = 0.0;
};

/* {
  "責務": {"JepaModel": "学習済みの潜在予測器と WDL ヘッドと provenance を保持する"},
  "フィールド": {
    "core": "潜在予測器", "value_weights": "WDL ヘッド（3 × (latent_dim + 1)、末尾はバイアス）",
    "recipe_hash": "recipe の設定 hash", "model_hash": "全重みの hash",
    "transitions": "学習に使った遷移数", "decisive_games": "勝敗がついた自己対局の数"
  }
} */
struct JepaModel {
    LatentJepa core;
    std::vector<double> value_weights{};
    std::string recipe_hash{};
    std::string model_hash{};
    std::size_t transitions = 0;
    std::size_t decisive_games = 0;

    /* {
      "責務": {"wdl": "潜在表現から WDL を求める"},
      "処理": ["線形変換して softmax を取る"],
      "引数": {"latent": "latent_dim 件"},
      "戻り値": {"wdl": "確率"},
      "エラー": {"invalid_argument": "件数が一致しない"}
    } */
    [[nodiscard]] Wdl wdl(std::span<const double> latent) const;

    /* {
      "責務": {"memory_bytes": "推論と学習で保持する重みのバイト数を返す"},
      "処理": ["W、V、EMA 教師、WDL ヘッドの件数を double の大きさで数える"],
      "戻り値": {"bytes": "バイト数"}
    } */
    [[nodiscard]] std::size_t memory_bytes() const noexcept;
};

/* {
  "責務": {"train_model": "recipe だけから決定的にモデルを学習する"},
  "処理": [
    "合法手の自己対局（詰みがあれば指し、駒取りを優先し、それ以外は一様）を作る",
    "1手先と、相手応手つきの2手先の遷移で潜在予測器を学習する",
    "EMA 教師の潜在と対局結果で WDL ヘッドを学習する"
  ],
  "引数": {"recipe": "学習条件"},
  "戻り値": {"model": "学習済みモデルと provenance"},
  "エラー": {"invalid_argument": "局数・手数・周回が0、batch が2未満、または遷移が2件未満", "runtime_error": "重みが発散した"}
} */
[[nodiscard]] JepaModel train_model(const JepaRecipe& recipe);

/* {
  "責務": {"ReplyAggregation": "複数の未来（相手応手ごとの予測）のまとめ方"},
  "フィールド": {"worst": "最も悪い未来を採る", "mean": "平均を採る"}
} */
enum class ReplyAggregation { worst, mean };

/* {
  "責務": {"JepaSearchConfig": "探索の条件を保持する"},
  "フィールド": {
    "reply_limit": "1手あたりに調べる相手応手の上限（0 は全件）", "aggregation": "複数未来のまとめ方",
    "policy_temperature": "Policy の softmax 温度（正）", "seed": "応手の順を決める種"
  }
} */
struct JepaSearchConfig {
    std::size_t reply_limit = 0;
    ReplyAggregation aggregation = ReplyAggregation::worst;
    double policy_temperature = 0.25;
    std::uint64_t seed = 1;
};

/* {
  "責務": {"PolicyEntry": "合法手ごとの評価値と Policy 確率を保持する"},
  "フィールド": {"move": "合法手", "score": "勝率差 [-1, 1]", "probability": "softmax の確率", "futures": "評価した未来の数"}
} */
struct PolicyEntry {
    shogi::Move move{};
    double score = 0.0;
    double probability = 0.0;
    std::size_t futures = 0;
};

/* {
  "責務": {"JepaEngine": "潜在予測と WDL で合法手を選ぶ Engine"},
  "フィールド": {"model_": "モデル", "config_": "探索条件", "cancel_": "取消の問い合わせ", "policy_": "直近の Policy"},
  "補足": [
    "node は潜在予測1回。深さ1は自分の手、深さ2は相手応手まで。depth_limit の既定は2",
    "期限・node・取消で打ち切ったときは、完了した深さの結果を返す。無ければ評価済みの最善、それも無ければ先頭の合法手"
  ]
} */
class JepaEngine final : public shogi::Engine {
  public:
    /* {
      "責務": {"JepaEngine": "モデルと探索条件を受け取る"},
      "処理": ["条件を検査して保持する"],
      "引数": {"model": "学習済みモデル", "config": "探索条件"},
      "エラー": {"invalid_argument": "温度が正でない"}
    } */
    explicit JepaEngine(JepaModel model, const JepaSearchConfig& config = {});

    /* {"責務": {"name": "Engine 名を返す"}, "戻り値": {"name": "latent_jepa"}} */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {"search": "履歴なしで着手を選ぶ"},
      "処理": ["空の履歴で共通の探索を行う"],
      "引数": {"position": "局面", "limits": "時間・node・深さ"},
      "戻り値": {"result": "着手。合法手が無ければ投了"}
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {"責務": {"history_aware": "反復の判定に履歴を使うことを示す"}, "戻り値": {"value": "true"}} */
    [[nodiscard]] bool history_aware() const override;

    /* {
      "責務": {"search": "履歴つきで着手を選ぶ"},
      "処理": ["各合法手の1手先を評価する", "相手応手ごとの未来を評価してまとめる", "詰み・反復は Core の判定を使う"],
      "引数": {"request": "局面・制限・履歴"},
      "戻り値": {"result": "着手"}
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /* {"責務": {"set_cancel": "取消の問い合わせ先を設定する"}, "引数": {"cancel": "true で打ち切る関数"}} */
    void set_cancel(std::function<bool()> cancel);

    /* {"責務": {"policy": "直近の探索の Policy を返す"}, "戻り値": {"entries": "評価した手（打ち切り前に評価できた分）"}} */
    [[nodiscard]] const std::vector<PolicyEntry>& policy() const noexcept;

  private:
    /* {
      "責務": {"run": "探索の本体"},
      "処理": ["深さ1、深さ2の順に評価し、完了した深さを採る"],
      "引数": {"position": "局面", "limits": "制限", "history": "末尾が現局面の履歴（空でもよい）"},
      "戻り値": {"result": "着手"}
    } */
    shogi::SearchResult run(const shogi::Position& position, const shogi::SearchLimits& limits,
                            std::span<const shogi::Position> history);

    JepaModel model_;
    JepaSearchConfig config_{};
    std::function<bool()> cancel_{};
    std::vector<PolicyEntry> policy_{};
};

/* {
  "責務": {"register_jepa_participant": "モデルと探索条件を競技個体として Registry に登録する"},
  "処理": ["model_hash と設定 hash から ID を作って登録する"],
  "引数": {"registry": "登録先", "model": "モデル", "config": "探索条件"},
  "戻り値": {"id": "個体ID"},
  "補足": ["登録は第2回リーグの参加承認ではない"]
} */
kadoka::best::ParticipantId register_jepa_participant(kadoka::best::ParticipantRegistry& registry,
                                                      const JepaModel& model, const JepaSearchConfig& config);

/* {
  "責務": {"SideStats": "対局実験の片側の成績と資源を保持する"},
  "フィールド": {
    "wins": "勝ち", "moves": "探索回数", "total_ms": "探索時間の合計", "max_ms": "探索時間の最大",
    "nodes": "node の合計", "over_deadline": "期限と猶予を超えた回数"
  }
} */
struct SideStats {
    std::size_t wins = 0;
    std::size_t moves = 0;
    double total_ms = 0.0;
    double max_ms = 0.0;
    std::uint64_t nodes = 0;
    std::size_t over_deadline = 0;
};

/* {
  "責務": {"MatchReport": "先後交換対局の結果を保持する"},
  "フィールド": {"games": "局数", "draws": "勝者のいない局", "subject": "対象側", "opponent": "相手側"}
} */
struct MatchReport {
    std::size_t games = 0;
    std::size_t draws = 0;
    SideStats subject{};
    SideStats opponent{};
};

/* {
  "責務": {"PairedMatchConfig": "先後交換対局の条件を保持する"},
  "フィールド": {
    "pairs": "開始局面の数（局数は2倍）", "opening_plies": "開始局面を作る無作為な手数",
    "max_plies": "1局の手数上限", "limits": "両者に同じ探索制限", "grace_ms": "期限超過の猶予",
    "seed": "開始局面の種"
  }
} */
struct PairedMatchConfig {
    std::size_t pairs = 1;
    std::size_t opening_plies = 4;
    std::uint32_t max_plies = 120;
    shogi::SearchLimits limits{};
    double grace_ms = 50.0;
    std::uint64_t seed = 1;
};

/* {
  "責務": {"play_paired_matches": "同じ開始局面を先後入れ替えて共通の headless 対局で戦わせ、強さ・速度・停止遵守を測る"},
  "処理": ["合法手の無作為な開始局面を作る", "両方の手番で1局ずつ指す", "探索ごとの時間と node を数える"],
  "引数": {"subject": "対象 Engine", "opponent": "相手 Engine（任意の Engine を接続できる）", "config": "条件"},
  "戻り値": {"report": "成績と測定値"}
} */
[[nodiscard]] MatchReport play_paired_matches(shogi::Engine& subject, shogi::Engine& opponent,
                                              const PairedMatchConfig& config);

} // namespace kadoka::latent_jepa
