#pragma once

/*
{
  "責務": "案山子のユキナのCNN枝・GNN枝・升整列融合・Policy/WDL・着手決定をCPU推論として提供する",
  "依存": ["kadoka_shogi_core", "kadoka_shogi_yukina_fusion", "kadoka_shogi_yukina_relation_graph"],
  "補足": [
    "重みはseedから決定的に作る未学習の値。学習基盤との重み受け渡しは未接続（#404）",
    "GNNの入力は暫定の関係グラフ。熊のリンのGraphSchema（#403）への差し替えは未接続（#404）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/yukina_fusion/relation_graph.hpp"
#include "kadoka/yukina_fusion/yukina_fusion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace kadoka::yukina_fusion {

/*
{
  "責務": { "NetworkConfig": "ネットワークの大きさとseedを保持する。既定値はYukina-Mの提案値（実測前、#404）" },
  "フィールド": {
    "cnn_channels": "CNN枝のチャンネル数",
    "cnn_blocks": "CNN枝の残差ブロック数（0ならstemのみ）",
    "gnn_dim": "GNN枝のノード埋め込み次元",
    "gnn_layers": "関係別メッセージ伝播の層数（1以上）",
    "fused_dim": "両枝を射影する融合次元",
    "seed": "重みを決定的に作るseed"
  }
}
*/
struct NetworkConfig {
    std::size_t cnn_channels = kYukinaMCnnChannels;
    std::size_t cnn_blocks = 6; // 実測前の提案値（#404）
    std::size_t gnn_dim = kYukinaMGnnDim;
    std::size_t gnn_layers = 4; // 実測前の提案値（#404）
    std::size_t fused_dim = kYukinaMFusedDim;
    std::uint32_t seed = 404;
};

/*
{
  "責務": "どの枝をどう使うかを表す（ablationの切り替え）",
  "値": {
    "Fusion": "升整列ゲート融合（v0の本命）",
    "Late": "両枝を全升平均してから結合する対照（late fusion）",
    "CnnOnly": "CNN枝だけ",
    "GnnOnly": "GNN枝だけ"
  }
}
*/
enum class FusionMode : std::uint8_t { Fusion, Late, CnnOnly, GnnOnly };

/*
{
  "責務": "升ノード以外（駒・持駒ノード）の情報の渡し方を表す（比較用）",
  "値": {
    "SquareMessage": "辺を通じて対応する升へ伝えるだけ",
    "AttentionGlobal": "辺の伝播に加え、駒・持駒ノードのattention poolを全升へ足す"
  }
}
*/
enum class NonSquarePooling : std::uint8_t { SquareMessage, AttentionGlobal };

/*
{
  "責務": "全ての関係の種類を有効にするbit列を表す（bit位置はRelationKindの値）"
}
*/
inline constexpr std::uint32_t kAllRelations = 0x1FU;

/*
{
  "責務": { "EvaluationOptions": "1回の推論の切り替えを保持する" },
  "フィールド": {
    "mode": "使う枝と融合方式",
    "pooling": "駒・持駒ノードの扱い",
    "relation_mask": "使う関係の種類のbit列（relation ablation用）",
    "cnn_available": "CNN枝が使えるか（欠損時のfallback用）",
    "gnn_available": "GNN枝が使えるか（欠損時のfallback用）"
  }
}
*/
struct EvaluationOptions {
    FusionMode mode = FusionMode::Fusion;
    NonSquarePooling pooling = NonSquarePooling::SquareMessage;
    std::uint32_t relation_mask = kAllRelations;
    bool cnn_available = true;
    bool gnn_available = true;
};

/*
{
  "責務": { "MoveScore": "合法手1つとPolicy確率を保持する" },
  "フィールド": { "usi": "着手のUSI表記", "probability": "合法手内で正規化した確率" }
}
*/
struct MoveScore {
    std::string usi;
    double probability = 0.0;
};

/*
{
  "責務": { "LatencySplit": "推論の区間ごとの実時間（ミリ秒）を保持する" },
  "フィールド": {
    "cnn_ms": "CNN枝",
    "gnn_ms": "GNN枝（関係グラフ構築を含む）",
    "fusion_ms": "融合",
    "head_ms": "合法手生成とPolicy/WDL"
  }
}
*/
struct LatencySplit {
    double cnn_ms = 0.0;
    double gnn_ms = 0.0;
    double fusion_ms = 0.0;
    double head_ms = 0.0;
};

/*
{
  "責務": { "Evaluation": "1局面の推論結果と診断値を保持する" },
  "フィールド": {
    "policy": "合法手の確率。USI順（合法手が無ければ空）",
    "wdl": "手番側から見た勝ち・引き分け・負けの確率",
    "gate_mean": "升ごとのゲート平均（盤面添字順、長さ81）。Fusion以外は空",
    "branch_distance": "升ごとの両枝の射影特徴のRMS差（盤面添字順）。両枝を使う時だけ長さ81",
    "mode_used": "実際に使った方式",
    "fallback": "枝の欠損で方式を切り替えたか",
    "latency": "区間ごとの実時間"
  }
}
*/
struct Evaluation {
    std::vector<MoveScore> policy;
    std::array<double, 3> wdl{};
    std::vector<double> gate_mean;
    std::vector<double> branch_distance;
    FusionMode mode_used = FusionMode::Fusion;
    bool fallback = false;
    LatencySplit latency;
};

/*
{
  "責務": "着手決定が終わった理由を表す",
  "値": {
    "Completed": "指定した評価を全て終えた",
    "BudgetExhausted": "評価回数の上限で打ち切った",
    "Cancelled": "取消要求で止めた",
    "NoLegalMoves": "合法手が無い（終局）"
  }
}
*/
enum class StopReason : std::uint8_t { Completed, BudgetExhausted, Cancelled, NoLegalMoves };

/*
{
  "責務": { "DecisionRequest": "着手決定の条件を保持する" },
  "フィールド": {
    "options": "推論の切り替え",
    "search_width": "Policy上位の何手を1手先のValueで読み直すか（0ならPolicyだけで決める）",
    "max_evaluations": "推論回数の上限（根を含む）",
    "stop": "取消要求"
  }
}
*/
struct DecisionRequest {
    EvaluationOptions options;
    std::size_t search_width = 0;
    std::size_t max_evaluations = 64; // 実測前の提案値（#404）
    std::stop_token stop;
};

/*
{
  "責務": { "Decision": "着手決定の結果と固有traceを保持する" },
  "フィールド": {
    "move": "選んだ手のUSI表記（合法手が無い、または推論前の取消では空）",
    "stop_reason": "停止理由",
    "evaluations": "実行した推論回数",
    "root": "根の局面の推論結果（推論していなければ空）"
  }
}
*/
struct Decision {
    std::optional<std::string> move;
    StopReason stop_reason = StopReason::Completed;
    std::size_t evaluations = 0;
    std::optional<Evaluation> root;
};

/*
{
  "責務": "案山子のユキナのHybridネットワーク（CNN枝・GNN枝・融合・Policy/WDL）を保持し推論する",
  "処理": [
    "手番側が下段に来る向きへ盤面を揃えて特徴を作る（先後で同じ重みを使う）",
    "CNN枝は9x9の残差畳み込み、GNN枝は関係と向きごとのメッセージ伝播を行う",
    "両枝を融合次元へ射影し、指定の方式で融合してPolicy/WDLを出す"
  ],
  "フィールド": { "config_": "大きさとseed", "weights_": "層ごとの重み（固定の順）" }
}
*/
class YukinaNetwork final {
  public:
    /*
    {
      "責務": "設定に従いseedから重みを作る",
      "引数": { "config": "大きさとseed" },
      "エラー": { "std::invalid_argument": "cnn_blocks以外の大きさが0" }
    }
    */
    explicit YukinaNetwork(const NetworkConfig& config);

    /*
    {
      "責務": "1局面を推論する",
      "引数": { "position": "Core局面", "options": "切り替え" },
      "戻り値": { "evaluation": "Policy/WDLと診断値" },
      "エラー": { "std::invalid_argument": "指定の方式に必要な枝が全て欠損している" }
    }
    */
    [[nodiscard]] Evaluation evaluate(const kadoka::shogi::Position& position,
                                      const EvaluationOptions& options = {}) const;

    /*
    {
      "責務": "局面の着手を決める（任意で1手先のValueを読む）",
      "処理": [
        "取消と合法手の有無を確かめる",
        "根を推論し、search_widthが1以上ならPolicy上位の手を子局面のValueで比べる",
        "同点はPolicy確率、次にUSI順で決める"
      ],
      "引数": { "position": "Core局面", "request": "着手決定の条件" },
      "戻り値": { "decision": "手・停止理由・trace" },
      "エラー": { "std::invalid_argument": "max_evaluationsが0、または必要な枝が全て欠損" }
    }
    */
    [[nodiscard]] Decision decide(const kadoka::shogi::Position& position, const DecisionRequest& request = {}) const;

    /*
    {
      "責務": "構成に使った設定を返す",
      "戻り値": { "config": "大きさとseed" }
    }
    */
    [[nodiscard]] const NetworkConfig& config() const noexcept;

  private:
    NetworkConfig config_;
    std::vector<std::vector<double>> weights_;
};

} // namespace kadoka::yukina_fusion
