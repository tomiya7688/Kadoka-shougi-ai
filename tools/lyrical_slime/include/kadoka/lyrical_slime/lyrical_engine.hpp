#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/lyrical_slime/core_adapter.hpp"
#include "kadoka/lyrical_slime/exploration_metrics.hpp"

#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::lyrical_slime {

// { "責務": { "SearchMode": "Full で使う探索方式（policy 順の AlphaBeta、または PUCT）を表す" } }
enum class SearchMode : std::uint8_t {
    AlphaBeta,
    Puct,
};

// { "責務": { "StopReason": "探索が止まった理由を表す" } }
enum class StopReason : std::uint8_t {
    Completed,
    EvalLimit,
    NodeLimit,
    TimeLimit,
    Cancelled,
    NoLegalMoves,
};

// { "責務": { "stop_reason_name": "停止理由を記録用の文字列にする" }, "引数": { "reason": "停止理由" }, "戻り値": "英小文字の名前" }
std::string_view stop_reason_name(StopReason reason);

/*
{
  "責務": { "LyricalConfig": "リリカルスライムの段階・探索方式・候補幅・予算を保持する。数値は全て仮の値（#400）" },
  "フィールド": {
    "tier": "Raw / Integrated / Full",
    "search": "Full の探索方式",
    "max_depth": "AlphaBeta の反復深化の最大深さ",
    "simulations": "PUCT のシミュレーション回数の上限",
    "eval_limit": "1回の着手で許す neural 評価の上限",
    "root_width": "根で policy 上位から取る候補数。0 は全合法手",
    "inner_width": "根以外の候補数。0 は全合法手",
    "dynamic_widening": "true なら余った予算を深さ、根の幅、不確かな分岐の順に配る",
    "include_tactical": "true なら駒取りと成りは policy の順位が低くても候補に入れる（hybrid widening）",
    "use_policy": "false なら policy を順序と事前確率に使わない（value のみの参照版）",
    "uncertainty_margin": "根の上位2手の評価差がこれ未満なら不確かとみなし内側の幅を広げる",
    "c_puct": "PUCT の探索係数",
    "seed": "同点の順序を決める乱数種"
  }
}
*/
struct LyricalConfig {
    EvaluationTier tier = EvaluationTier::Full;
    SearchMode search = SearchMode::AlphaBeta;
    int max_depth = 3;               // 仮の値 #400
    int simulations = 400;           // 仮の値 #400
    std::uint64_t eval_limit = 4000; // 仮の値 #400
    int root_width = 8;              // 仮の値 #400
    int inner_width = 6;             // 仮の値 #400
    bool dynamic_widening = true;
    bool include_tactical = true;
    bool use_policy = true;
    float uncertainty_margin = 0.05f; // 仮の値 #400
    float c_puct = 1.5f;              // 仮の値 #400
    std::uint64_t seed = 0;
};

/*
{
  "責務": { "SearchTrace": "1回の着手の探索量と停止理由を記録する" },
  "フィールド": {
    "neural_evals": "neural 評価の回数",
    "nodes": "訪問した局面の数",
    "unique_nodes": "評価した相異なる局面の数",
    "root_legal": "根の合法手の数",
    "root_candidates": "根で実際に調べた候補の数",
    "completed_depth": "完了した深さ（PUCT は最長の経路長）",
    "simulations": "PUCT のシミュレーション回数",
    "tactical_branches": "根の候補のうち駒取りか成りの数",
    "value": "選んだ手の評価（手番側、-1 から 1）",
    "elapsed_seconds": "経過時間",
    "stop": "停止理由"
  }
}
*/
struct SearchTrace {
    std::uint64_t neural_evals = 0;
    std::uint64_t nodes = 0;
    std::uint64_t unique_nodes = 0;
    std::size_t root_legal = 0;
    std::size_t root_candidates = 0;
    unsigned completed_depth = 0;
    std::uint64_t simulations = 0;
    std::size_t tactical_branches = 0;
    float value = 0.0f;
    double elapsed_seconds = 0.0;
    StopReason stop = StopReason::Completed;
};

/*
{
  "責務": { "LyricalSlimeEngine": "軽量モデルの推論を探索へ変換して着手を選ぶ Core の Engine" },
  "補足": ["モデルは共有して受け取る。蒸留・量子化したモデルも同じ口から差し込める"]
}
*/
class LyricalSlimeEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "LyricalSlimeEngine": "モデルと設定を検査して保持する" },
      "引数": { "model": "43面入力・139種出力のモデル", "config": "探索の設定" },
      "エラー": "モデルが空か入出力が合わない、設定値が不正なら std::invalid_argument を投げる"
    }
    */
    LyricalSlimeEngine(std::shared_ptr<const BoardMobileNet> model, LyricalConfig config);

    // { "責務": { "name": "エンジン名を返す" }, "戻り値": "lyrical_slime" }
    [[nodiscard]] std::string name() const override;

    // { "責務": { "search": "履歴なしで着手を選ぶ" }, "引数": { "position": "局面", "limits": "時間・ノード・深さの上限" }, "戻り値": "着手と探索量" }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "search": "履歴の反復判定を使って着手を選ぶ" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": "着手と探索量。合法手が無い時は投了",
      "エラー": "履歴が空か末尾が局面と一致しなければ std::invalid_argument を投げる",
      "副作用": "直近の trace を置き換える"
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // { "責務": { "history_aware": "履歴を使うことを知らせる" }, "戻り値": "常に true" }
    [[nodiscard]] bool history_aware() const override;

    // { "責務": { "set_cancel_flag": "取消の合図を読むフラグを設定する" }, "引数": { "cancel": "true で探索を止める。null は取消なし" } }
    void set_cancel_flag(const std::atomic<bool>* cancel);

    // { "責務": { "trace": "直近の探索の記録を返す" }, "戻り値": "記録への参照" }
    [[nodiscard]] const SearchTrace& trace() const;

  private:
    std::shared_ptr<const BoardMobileNet> model_;
    LyricalConfig config_;
    const std::atomic<bool>* cancel_ = nullptr;
    SearchTrace trace_;
};

/*
{
  "責務": { "make_registry_participant": "設定と規模から Registry 登録用の参加者情報を作る" },
  "引数": { "config": "探索の設定", "model_config": "モデルの設定", "model_id": "重みの識別子（ASCII）" },
  "戻り値": "検証済みの参加者",
  "エラー": "識別子が不正なら std::invalid_argument を投げる"
}
*/
best::Participant make_registry_participant(const LyricalConfig& config, const BoardMobileNetConfig& model_config,
                                            const std::string& model_id);

// { "責務": { "PureEntry": "単体手法の参照版（#317）の識別子と設定を表す" } }
struct PureEntry {
    std::string_view id;
    EvaluationTier tier;
    LyricalScale scale;
    bool use_policy;
};

// { "責務": { "pure_entries": "Issue #400 の参照版5件を返す" }, "戻り値": "参照版の一覧" }
std::span<const PureEntry> pure_entries();

/*
{
  "責務": { "make_pure_engine": "参照版の識別子からエンジンを作る" },
  "引数": {
    "id": "参照版の識別子",
    "seed": "重みと同点順の乱数種",
    "model": "使う重み。pure_mobilenet_distilled_v1 は蒸留済みの重みが必須。他は null なら seed から作る"
  },
  "戻り値": "エンジン",
  "エラー": "未知の識別子、蒸留版で重みが無い場合は std::invalid_argument を投げる"
}
*/
std::unique_ptr<LyricalSlimeEngine> make_pure_engine(std::string_view id, std::uint64_t seed,
                                                     std::shared_ptr<const BoardMobileNet> model = nullptr);

/*
{
  "責務": { "dashboard_json": "Lyrical Search Dashboard（#323）へ渡す1件分の記録を JSON にする" },
  "引数": {
    "scale_label": "規模の表示名（ASCII、引用符なし）",
    "model": "モデル",
    "config": "探索の設定",
    "trace": "探索の記録",
    "quantization": "重みの丸め方",
    "provenance": "teacher と蒸留の由来（ASCII、引用符なし）"
  },
  "戻り値": "JSON 文字列。Raw/Full Rating と ExplorationGain は未測定なので null",
  "エラー": "文字列に引用符・逆斜線・制御文字があれば std::invalid_argument を投げる"
}
*/
std::string dashboard_json(std::string_view scale_label, const BoardMobileNet& model, const LyricalConfig& config,
                           const SearchTrace& trace, QuantizationMode quantization, std::string_view provenance);

} // namespace kadoka::lyrical_slime
