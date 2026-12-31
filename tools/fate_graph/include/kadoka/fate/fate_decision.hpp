#pragma once

/*
{
  "責務": { "fate_decision": "1手の着手決定（Pure/Reference を含む）、手番内の解析共有、SpecialtyObjective、テレメトリ、オフライン再分析を提供する" },
  "依存": ["core_adapter", "kadoka_shogi_specialty（SpecialtyObjective）"],
  "補足": ["#378 の TurnContext と Registry・対局評価への接続は行わない（依存: #378・#205）"]
}
*/

#include "kadoka/fate/core_adapter.hpp"
#include "kadoka/specialty/objective.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::fate {

/*
{
  "責務": { "FateVariant": "公式 default と Issue の Pure/Reference 6種を表す" },
  "補足": [
    "Default は強さの下限あり。Pure は下限を外し、名前が指す成分だけを得点にする",
    "FutureEventDetector は消えた未来の危険の和、PrerequisiteExtractor は壊した前提の数、FateGraph は必要度×共有依存、CriticalPrerequisite は臨界度最大の1前提、FateBreakObjective は全式、SharedDependencyBreaker は共有依存2以上の前提だけ"
  ]
}
*/
enum class FateVariant : std::uint8_t {
    Default,
    FutureEventDetector,
    PrerequisiteExtractor,
    FateGraphOnly,
    CriticalPrerequisite,
    FateBreakObjective,
    SharedDependencyBreaker,
};

/*
{
  "責務": { "variant_name": "識別名を返す" },
  "引数": { "variant": "変種" },
  "戻り値": ["pure_*_v1 または fate_guide_v1"]
}
*/
[[nodiscard]] std::string_view variant_name(FateVariant variant);

/*
{
  "責務": { "FateDecisionConfig": "着手決定の設定" },
  "フィールド": {
    "analysis": "解析の予算",
    "selection": "top_n・強さの下限（max_fate_nodes は analysis の値で上書きする）",
    "variant": "公式か Pure/Reference"
  }
}
*/
struct FateDecisionConfig {
    FateAnalysisConfig analysis{};
    FateSelectionConfig selection{};
    FateVariant variant{FateVariant::Default};
};

/*
{
  "責務": { "FateTurnContext": "同じ局面・設定・版の解析を1回だけ作り、候補の間で共有する" },
  "処理": ["1: 局面の SFEN・解析設定・検出器と抽出器の版を鍵にする", "2: 鍵が同じ間は保持した解析を返す"],
  "補足": ["#378 の TurnContext へはこの型を持たせて接続する（未接続）。取消された解析は保持しない"]
}
*/
class FateTurnContext {
  public:
    /*
    {
      "責務": { "get": "局面の解析を返す。無ければ作る" },
      "引数": { "position": "こちらの手番の局面", "config": "解析の予算", "cancelled": "取消の確認" },
      "戻り値": { "解析": "次の get まで有効な参照" }
    }
    */
    const FateAnalysis& get(const shogi::Position& position, const FateAnalysisConfig& config,
                            const std::function<bool()>& cancelled = {});

    // { "責務": { "builds": "解析を作り直した回数を返す" } }
    [[nodiscard]] std::size_t builds() const noexcept {
        return builds_;
    }

  private:
    std::string key_;
    FateAnalysis analysis_;
    std::size_t builds_{0};
};

// { "責務": { "FateDecisionStop": "着手決定が止まった理由" } }
enum class FateDecisionStop : std::uint8_t { Selected, NoThreat, NoLegalMoves, Cancelled };

/*
{
  "責務": { "FateDecision": "着手決定の結果と固有 trace" },
  "フィールド": {
    "stop": "停止理由（NoThreat は未来が無く基礎評価の最善手を選んだ）",
    "move": "選んだ手。NoLegalMoves と Cancelled では空",
    "trace_json": "決定的な JSON のテレメトリ（未来・前提の臨界度・費用・共有依存・候補の得点）"
  }
}
*/
struct FateDecision {
    FateDecisionStop stop{FateDecisionStop::NoLegalMoves};
    std::optional<shogi::Move> move;
    std::string trace_json;
};

/*
{
  "責務": { "decide_fate_move": "相手の筋の収集、グラフ構築、前提破壊の選択を1回で行う" },
  "引数": {
    "position": "こちらの手番の局面",
    "config": "設定",
    "context": "手番内の解析共有",
    "cancelled": "取消の確認"
  },
  "戻り値": { "結果": "FateDecision" },
  "エラー": { "std::invalid_argument": "設定が不正" },
  "補足": ["乱数を使わず、同じ入力には同じ結果を返す。seed は受け取らない"]
}
*/
[[nodiscard]] FateDecision decide_fate_move(const shogi::Position& position, const FateDecisionConfig& config,
                                            FateTurnContext& context, const std::function<bool()>& cancelled = {});

/*
{
  "責務": { "FateBreakObjective": "候補手の前提破壊を SpecialtyObjective として評価する（#378 の接続口）" },
  "処理": ["1: 候補の着手前局面の解析を共有する", "2: 前提破壊の得点を臨界度の総和で割り [-1,1] に収める"],
  "補足": ["脅威がない局面は score 0・confidence 0。評価は解析キャッシュ以外の状態を変えない。スレッド間で共有しない"]
}
*/
class FateBreakObjective final : public specialty::SpecialtyObjective {
  public:
    /*
    {
      "責務": { "FateBreakObjective": "解析の予算を指定して作る" },
      "引数": { "config": "解析の予算" }
    }
    */
    explicit FateBreakObjective(FateAnalysisConfig config = {}) : config_(config) {}

    /*
    {
      "責務": { "evaluate": "候補1手を評価する" },
      "引数": { "candidate": "候補の文脈", "episode": "使わない" },
      "戻り値": { "結果": "score・confidence・metrics" },
      "エラー": { "std::invalid_argument": "before が空、または指し手が合法手でない" }
    }
    */
    [[nodiscard]] specialty::ObjectiveResult evaluate(const specialty::CandidateContext& candidate,
                                                      const specialty::EpisodeState& episode) const override;

  private:
    FateAnalysisConfig config_;
    mutable FateTurnContext context_;
};

/*
{
  "責務": { "FateCausalRecord": "オフライン因果再分析の教師1件" },
  "フィールド": {
    "position_sfen": "事象より前の局面",
    "event_type": "実際に起きた事象",
    "prerequisite": "前提",
    "necessity": "必要度",
    "destroyability": "この前提を壊しつつ事象も消す合法手の割合",
    "actual_outcome": "対局の結果（呼び出し側が与える）"
  }
}
*/
struct FateCausalRecord {
    std::string position_sfen;
    FutureEventType event_type{FutureEventType::MateAttack};
    PrerequisiteKey prerequisite{};
    double necessity{0.0};
    double destroyability{0.0};
    double actual_outcome{0.0};
};

/*
{
  "責務": { "reanalyze_position": "実際に起きた相手の筋から、介入（全合法手）で因果ラベルを作る" },
  "処理": [
    "1: 事象より前の局面と実際の筋で解析する",
    "2: 前提ごとに、前提を壊して事象が消える手の割合を数える"
  ],
  "引数": {
    "position": "事象より前の、こちらの手番の局面",
    "actual_line": "実際に指された相手の筋",
    "outcome": "対局の結果",
    "config": "解析の予算"
  },
  "戻り値": ["前提ごとのラベル。事象を検出できなければ空"]
}
*/
[[nodiscard]] std::vector<FateCausalRecord> reanalyze_position(const shogi::Position& position,
                                                               const ThreatLine& actual_line, double outcome,
                                                               const FateAnalysisConfig& config = {});

} // namespace kadoka::fate
