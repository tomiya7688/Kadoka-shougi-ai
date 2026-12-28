#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/mine_fox/experience_store.hpp"
#include "kadoka/mine_fox/exploration_policy.hpp"
#include "kadoka/mine_fox/learner.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::mine_fox {

// Registry 上の識別子。Issue #504 の公式AI名「一人ぼっちのキツネ コン」に対応する ASCII 名。
inline constexpr std::string_view kFoxRegistryId = "lonely_fox_kon";

/*
{
  "責務": { "TraceCandidate": "固有 trace に残す1候補ぶんの記録" },
  "フィールド": {
    "move_usi": "USI 着手",
    "q": "Q 見積り",
    "visits": "有効訪問回数 N(s,a)",
    "uncertainty": "不確実性",
    "confidence": "確信度",
    "exploration_bonus": "探索 bonus"
  }
}
*/
struct TraceCandidate {
    std::string move_usi;
    double q{0.5};
    double visits{0.0};
    double uncertainty{1.0};
    double confidence{0.0};
    double exploration_bonus{0.0};
};

/*
{
  "責務": { "FoxTrace": "1回の着手選択の固有 trace を保持する" },
  "フィールド": {
    "position_key": "局面キー",
    "state_value": "V(s)",
    "state_visits": "N(s)",
    "candidates": "候補ごとの記録",
    "selected_move": "選んだ着手",
    "reason": "選択の理由",
    "model_version": "学習・checkpoint の版",
    "generation": "世代"
  }
}
*/
struct FoxTrace {
    std::string position_key;
    double state_value{0.5};
    double state_visits{0.0};
    std::vector<TraceCandidate> candidates;
    std::string selected_move;
    SelectionReason reason{SelectionReason::Exploit};
    std::string model_version;
    std::uint64_t generation{0};
};

/*
{
  "責務": { "trace_to_json": "trace を1行の JSON 文字列へ変換する" },
  "引数": { "trace": "変換する trace" },
  "戻り値": { "json": "position_key・候補・選択・理由・版を含む JSON" }
}
*/
[[nodiscard]] std::string trace_to_json(const FoxTrace& trace);

/*
{
  "責務": { "FoxEngineConfig": "コンのプレイ設定を保持する" },
  "フィールド": {
    "seed": "乱数の種（暫定 preset、#504）",
    "exploration": "探索戦略",
    "weights": "出自の重み",
    "confidence_k": "確信度の半飽和回数（暫定 preset、#504）",
    "score_scale_cp": "Q の 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#504）"
  }
}
*/
struct FoxEngineConfig {
    std::uint64_t seed{1};
    ExplorationConfig exploration{};
    SourceWeights weights{};
    double confidence_k{4.0};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "FoxEngine": "一人ぼっちのキツネ コン。現在局面のキーだけから V/Q を引いて着手を選ぶ Engine" },
  "処理": [
    "Core の合法手だけを候補にし、局面キーで ExperienceStore を引く",
    "ExplorationPolicy で exploit と explore を混ぜて1手を選ぶ",
    "選択ごとに固有 trace を残す"
  ],
  "フィールド": { "store_": "共有する経験表", "policy_": "探索戦略", "rng_": "乱数列", "last_trace_": "直近の trace" },
  "補足": ["履歴・着手列は入力にしない。SearchRequest の履歴は検証だけ行い使わない", "探索中に store は更新しない。学習は learner が対局後に行う"]
}
*/
class FoxEngine final : public Engine {
  public:
    /*
    {
      "責務": { "FoxEngine": "store と設定を受けて Engine を作る" },
      "引数": { "store": "経験表（null 不可）", "config": "プレイ設定" },
      "エラー": { "std::invalid_argument": "store が null、または設定が不正" }
    }
    */
    explicit FoxEngine(std::shared_ptr<ExperienceStore> store, FoxEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "lonely_fox_kon" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法手のみから1手を選ぶ" },
      "処理": [
        "終局または合法手が無ければ手を返さず理由を info へ書く",
        "各合法手の Q・N・確信度を局面キーで引く",
        "未知局面でも未試行の候補を bonus で選べる",
        "trace を記録し、選んだ手と Q 由来の評価値を返す"
      ],
      "引数": { "position": "対象局面", "limits": "使わない（探索をしない）" },
      "戻り値": { "result": "best_move は合法手。nodes は候補数。info は理由とキー" },
      "副作用": { "rng_": "進む", "last_trace_": "更新される" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "last_trace": "直近の着手選択の trace を返す" },
      "戻り値": { "trace": "まだ選択していなければ空の trace" }
    }
    */
    [[nodiscard]] const FoxTrace& last_trace() const noexcept;

    /*
    {
      "責務": { "store": "共有している経験表を返す" },
      "戻り値": { "store": "経験表" }
    }
    */
    [[nodiscard]] const std::shared_ptr<ExperienceStore>& store() const noexcept;

  private:
    std::shared_ptr<ExperienceStore> store_;
    FoxEngineConfig config_;
    ExplorationPolicy policy_;
    FoxRng rng_;
    FoxTrace last_trace_{};
};

/*
{
  "責務": { "SelfPlayConfig": "自己対局の設定を保持する" },
  "フィールド": {
    "games": "対局数",
    "seed": "対局の乱数の種（暫定 preset、#504）",
    "max_plies": "打ち切り手数。超えたら引分（暫定 preset、#504）",
    "engine": "プレイ設定。seed は対局ごとに上書きする",
    "learner": "学習設定"
  }
}
*/
struct SelfPlayConfig {
    std::uint32_t games{1};
    std::uint64_t seed{1};
    std::uint32_t max_plies{256};
    FoxEngineConfig engine{};
    LearnerConfig learner{};
};

/*
{
  "責務": { "SelfPlayReport": "自己対局の集計を保持する" },
  "フィールド": {
    "games": "対局数", "black_wins": "先手勝ち", "white_wins": "後手勝ち", "draws": "引分",
    "plies": "指した手の総数", "positions_after": "終了後の局面数", "aggregation_ratio": "終了後の経験集約率",
    "game_moves": "対局ごとの開始局面からの USI 着手列。履歴あり/なしの ablation 集計に使い、学習入力にはしない"
  }
}
*/
struct SelfPlayReport {
    std::uint32_t games{0};
    std::uint32_t black_wins{0};
    std::uint32_t white_wins{0};
    std::uint32_t draws{0};
    std::uint64_t plies{0};
    std::size_t positions_after{0};
    double aggregation_ratio{0.0};
    std::vector<std::vector<std::string>> game_moves{};
};

/*
{
  "責務": { "run_self_play": "コン同士で対局し、終局から store を学習する" },
  "処理": [
    "対局ごとに先後2つの FoxEngine を作り、合法手・終局・千日手を Core の判定で進める",
    "着手ごとに PositionExperience を作り、終局後に学習する",
    "全対局の後に世代を 1 進める"
  ],
  "引数": { "store": "学習対象の経験表", "config": "自己対局の設定", "opening": "開始局面" },
  "戻り値": { "report": "集計" },
  "副作用": { "store": "学習され、世代が進む" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
SelfPlayReport run_self_play(const std::shared_ptr<ExperienceStore>& store, const SelfPlayConfig& config,
                             const Position& opening);

} // namespace kadoka::shogi::mine_fox
