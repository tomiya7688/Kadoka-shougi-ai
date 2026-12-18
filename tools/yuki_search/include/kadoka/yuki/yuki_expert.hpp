#pragma once

// {
//   責務: [ユキムラを賢者メリースライムの「高速 Alpha-Beta Expert」として呼べる境界（Issue #305 完了条件、#443 の ExpertManifest / root evidence に対応）を提供する],
//   依存: [yuki_search.hpp] [kadoka_shogi_core],
//   補足: [score は手番側の視点の cp で、勝率ではない。探索の評価値は estimate、詰みの確定だけを exact とする。証明書は持たない]
// }

#include "kadoka/yuki/yuki_search.hpp"

#include <optional>
#include <string>
#include <vector>

namespace kadoka::yuki {

/*
{
  "責務": {
    "ScoreType": "root evidence の評価値の種類"
  },
  "補足": "Exact は詰みの確定、Estimate は NNUE 探索の推定"
}
*/
enum class ScoreType : std::uint8_t { Exact, LowerBound, UpperBound, Estimate };

/*
{
  "責務": {
    "score_type_name": "ScoreType を固定の英字名にする"
  },
  "処理": [
    "ScoreType を固定の英字名にする"
  ],
  "引数": {
    "type": "種類"
  },
  "戻り値": {
    "値": "名前"
  }
}
*/
[[nodiscard]] const char* score_type_name(ScoreType type) noexcept;

/*
{
  "責務": {
    "ExpertManifest": "Expert が宣言する能力・費用・取消の契約"
  },
  "フィールド": {
    "id": "Expert の識別名",
    "ai_name": "公式 AI の正式名",
    "version": "版",
    "feature_set": "NNUE の特徴集合名",
    "supports_history": "履歴付き局面を受けるか",
    "cancelable": "取消に対応するか",
    "anytime": "途中結果を返せるか",
    "device": "計算資源",
    "memory_bytes": "置換表と重みの概算",
    "cancel_check_nodes": "取消を確認するノード間隔",
    "score_scale": "評価値の尺度",
    "perspective": "評価値の視点",
    "supported_tiers": "対応する時間の帯",
    "best_for": "メリースライムが割り当てを判断するための得意分野"
  }
}
*/
struct ExpertManifest {
    std::string id;
    std::string ai_name;
    std::string version;
    std::string feature_set;
    bool supports_history{true};
    bool cancelable{true};
    bool anytime{true};
    std::string device;
    std::uint64_t memory_bytes{0};
    int cancel_check_nodes{256};
    std::string score_scale;
    std::string perspective;
    std::vector<std::string> supported_tiers;
    std::vector<std::string> best_for;
};

/*
{
  "責務": {
    "ExpertRequest": "Expert への入力"
  },
  "フィールド": {
    "history": "初期局面から現局面までの局面列",
    "limits": "予算と取消",
    "seed": "乱数種（ユキムラは探索に乱数を使わないので記録のみ）"
  }
}
*/
struct ExpertRequest {
    std::vector<shogi::Position> history;
    SearchLimits limits;
    std::uint64_t seed{0};
};

/*
{
  "責務": {
    "RootEvidence": "Expert の出力（root evidence）"
  },
  "フィールド": {
    "expert_id": "識別名",
    "expert_version": "版",
    "model_version": "重みの識別",
    "move": "着手(USI)",
    "pv": "読み筋(USI)",
    "score_cp": "手番視点の cp",
    "score_type": "評価値の種類",
    "completed_depth": "完了した深さ",
    "nodes": "ノード",
    "time_ms": "時間",
    "stop_reason": "停止理由",
    "fallback": "代替手か",
    "partial_used": "途中結果を使ったか",
    "tier": "時間の帯",
    "seed": "乱数種"
  }
}
*/
struct RootEvidence {
    std::string expert_id;
    std::string expert_version;
    std::string model_version;
    std::optional<shogi::Move> move{};
    std::string move_usi;
    std::vector<std::string> pv_usi;
    int score_cp{0};
    ScoreType score_type{ScoreType::Estimate};
    int completed_depth{0};
    std::uint64_t nodes{0};
    std::int64_t time_ms{0};
    StopReason stop{StopReason::Completed};
    bool fallback{false};
    bool partial_used{false};
    std::string tier;
    std::uint64_t seed{0};
};

/*
{
  "責務": {
    "YukiExpert": "探索器を包み、Expert の契約で呼び出せるようにする"
  },
  "フィールド": {
    "evaluator_": "評価器",
    "model_version_": "重みの識別（sha256 など）"
  }
}
*/
class YukiExpert {
  public:
    /*
    {
      "責務": {
        "YukiExpert": "Expert を作る"
      },
      "処理": [
        "Expert を作る"
      ],
      "引数": {
        "evaluator": "評価器（Expert より長く生きること）",
        "model_version": "重みの識別",
        "options": "探索構成",
        "use_tier_profile": "true なら予算から決めた時間の帯の構成を使い、置換表・null move・futility だけ options を優先する。false なら options をそのまま使う"
      },
      "戻り値": []
    }
    */
    YukiExpert(const NnueEvaluator& evaluator, std::string model_version, YukiOptions options,
               bool use_tier_profile = true);

    /*
    {
      "責務": {
        "manifest": "能力と契約の宣言を返す"
      },
      "処理": [
        "能力と契約の宣言を返す"
      ],
      "引数": {},
      "戻り値": {
        "値": "ExpertManifest"
      }
    }
    */
    [[nodiscard]] ExpertManifest manifest() const;

    /*
    {
      "責務": {
        "run": "root evidence を返す。取消・期限・合法手なしでも例外にせず、停止理由を返す"
      },
      "処理": [
        "予算から時間の帯を決め構成を選ぶ",
        "探索する",
        "詰みの確定は exact にする"
      ],
      "引数": {
        "request": "入力"
      },
      "戻り値": {
        "値": "RootEvidence"
      }
    }
    */
    [[nodiscard]] RootEvidence run(const ExpertRequest& request);

  private:
    const NnueEvaluator& evaluator_;
    std::string model_version_;
    YukiOptions base_options_;
    bool use_tier_profile_;
};

/*
{
  "責務": {
    "to_json": "ExpertManifest を JSON 文字列にする"
  },
  "処理": [
    "ExpertManifest を JSON 文字列にする"
  ],
  "引数": {
    "manifest": "宣言"
  },
  "戻り値": {
    "値": "JSON"
  }
}
*/
[[nodiscard]] std::string to_json(const ExpertManifest& manifest);

/*
{
  "責務": {
    "to_json": "RootEvidence を JSON 文字列にする"
  },
  "処理": [
    "RootEvidence を JSON 文字列にする"
  ],
  "引数": {
    "evidence": "出力"
  },
  "戻り値": {
    "値": "JSON"
  }
}
*/
[[nodiscard]] std::string to_json(const RootEvidence& evidence);

} // namespace kadoka::yuki
