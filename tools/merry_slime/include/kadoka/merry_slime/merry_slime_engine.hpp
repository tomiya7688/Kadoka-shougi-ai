#pragma once

/*
{
  "責務": { "merry_slime_engine": "賢者メリースライムの最小Engine骨格。評価成分を交換可能な部品として統合し、根の合法手を既存のαβ探索で採点して、randomizer設定に従って最終手を選ぶ" },
  "依存": {
    "kadoka_shogi_core": "合法手の生成と終局判定",
    "kadoka_shogi_alpha_beta": "αβ探索と評価関数の境界",
    "kadoka_shogi_score_fusion": "正規化と加重平均",
    "kadoka_shogi_engine": "Engine の境界"
  }
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

/*
{
  "責務": { "DeterminismMode": "同じ入力に同じ手を返す保証の強さを選ぶ" },
  "フィールド": {
    "Logical": "同一build・同一設定で同じ手を返す。時間制限を許す",
    "Strict": "時間制限を禁じ、randomizerを無効にした検証用の完全決定論モード"
  }
}
*/
enum class DeterminismMode : std::uint8_t {
    Logical,
    Strict,
};

/*
{
  "責務": { "RandomizerConfig": "最終選択で実質同等の候補から乱数で選ぶための設定を保持する" },
  "フィールド": {
    "margin_cp": "同等とみなす評価差（cp、0以上）。0なら randomizer=0 として決定論的に先頭の最善手を選ぶ",
    "seed": "乱数の種。同じ候補と同じ種なら同じ手を返す"
  },
  "補足": [
    "randomizer は探索の中の枝選択には使わず、根の候補の最終選択だけに使う"
  ]
}
*/
struct RandomizerConfig {
    std::int32_t margin_cp = 0;
    std::uint64_t seed = 1;
};

/*
{
  "責務": { "MerrySlimeConfig": "探索の既定の深さ・評価の換算・randomizer・決定論モードを保持する" },
  "フィールド": {
    "default_depth": "depth_limit が無いときの根の探索深さ（1以上、既定2）",
    "output_scale_cp": "統合した正規化値（値/尺度の加重平均）をcpへ戻す倍率（正の有限値、既定1000）",
    "randomizer": "最終選択のrandomizer設定",
    "determinism": "決定論モード"
  },
  "補足": [
    "既定値は初期版の暫定値。調整は別Issueで行う（#16）"
  ]
}
*/
struct MerrySlimeConfig {
    unsigned default_depth = 2;
    double output_scale_cp = 1000.0;
    RandomizerConfig randomizer{};
    DeterminismMode determinism = DeterminismMode::Logical;
};

/*
{
  "責務": { "ComponentScore": "評価成分1つの評価値と、統合時の尺度・重み・信頼度を保持する" },
  "フィールド": {
    "value_cp": "評価値（cp、有限値）。欠損なら nullopt",
    "scale_cp": "正規化の尺度（正の有限値）",
    "weight": "重み（0以上の有限値）",
    "confidence": "信頼度（0以上1以下）"
  }
}
*/
struct ComponentScore {
    std::optional<double> value_cp{};
    double scale_cp = 1000.0;
    double weight = 1.0;
    double confidence = 1.0;
};

/*
{
  "責務": { "ScoreComponent": "局面を評価する交換可能な成分（ML・手書き・定跡等）の共通境界" },
  "処理": [
    "局面を受け取る",
    "尺度・重み・信頼度つきの評価値を返す"
  ]
}
*/
class ScoreComponent {
  public:
    /*
    {
      "責務": { "~ScoreComponent": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": { "なし": "" }
    }
    */
    virtual ~ScoreComponent() = default;

    /*
    {
      "責務": { "name": "成分の表示名を返す" },
      "戻り値": { "name": "成分の名前" }
    }
    */
    [[nodiscard]] virtual std::string name() const = 0;

    /*
    {
      "責務": { "score": "局面の評価成分を返す" },
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "手番側の視点の評価値と統合パラメータ。評価できない時は value_cp を nullopt にする" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] virtual ComponentScore score(const shogi::Position& position) const = 0;
};

/*
{
  "責務": { "EvaluatorComponent": "既存の alpha_beta::Evaluator を1つの評価成分として包む" },
  "フィールド": {
    "name_": "成分の表示名",
    "evaluator_": "包む評価関数（共有）",
    "scale_cp_": "尺度",
    "weight_": "重み",
    "confidence_": "信頼度"
  }
}
*/
class EvaluatorComponent final : public ScoreComponent {
  public:
    /*
    {
      "責務": { "EvaluatorComponent": "評価関数と統合パラメータを受け取り成分を作る" },
      "引数": {
        "name": "成分の表示名",
        "evaluator": "包む評価関数（空不可）",
        "scale_cp": "尺度（正の有限値）",
        "weight": "重み（0以上の有限値）",
        "confidence": "信頼度（0以上1以下）"
      },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "evaluatorが空、または尺度・重み・信頼度が範囲外" }
    }
    */
    EvaluatorComponent(std::string name, std::shared_ptr<const alpha_beta::Evaluator> evaluator, double scale_cp,
                       double weight, double confidence);

    /*
    {
      "責務": { "name": "成分の表示名を返す" },
      "戻り値": { "name": "成分の名前" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "score": "包んだ評価関数の値を、設定した尺度・重み・信頼度つきで返す" },
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "評価値（cp）と統合パラメータ" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] ComponentScore score(const shogi::Position& position) const override;

  private:
    std::string name_;
    std::shared_ptr<const alpha_beta::Evaluator> evaluator_;
    double scale_cp_;
    double weight_;
    double confidence_;
};

/*
{
  "責務": { "RootCandidate": "根の合法手1つと、その採点による評価値（根の手番側の視点のcp）を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "score_cp": "根の手番側の視点の評価値（cp）"
  }
}
*/
struct RootCandidate {
    shogi::Move move{};
    std::int32_t score_cp = 0;
};

/*
{
  "責務": { "select_root_candidate": "根の候補から最終の1手を選ぶ。randomizer=0なら決定論的に先頭の最善手を選ぶ" },
  "処理": [
    "候補が空なら例外を投げる",
    "最善の評価値を求める",
    "margin_cp が 0 なら最善の先頭を返す",
    "最善から margin_cp 以内の候補（同等集合）を候補の順に集める",
    "同等集合が1つならその手を返す",
    "同等集合から種で作った乱数で1つ選ぶ。乱数は呼び出しごとに種から作り直す"
  ],
  "引数": {
    "candidates": "根の候補（合法手の順）",
    "config": "randomizer設定"
  },
  "戻り値": { "index": "選んだ候補の添字" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "候補が空、または margin_cp が負" },
  "補足": [
    "乱数は剰余で添字を選ぶ。処理系の分布実装に依存しない"
  ]
}
*/
[[nodiscard]] std::size_t select_root_candidate(std::span<const RootCandidate> candidates,
                                                const RandomizerConfig& config);

/*
{
  "責務": { "MerrySlimeEvaluator": "評価成分を正規化して加重平均し、1つの評価値（cp）にする評価関数" },
  "処理": [
    "各成分の評価を求める",
    "ScoreFusion の加重平均で統合する",
    "統合値を cp へ戻し、int の範囲に丸める",
    "使える成分が無ければ 0 を返す"
  ],
  "フィールド": {
    "components_": "評価成分（共有）",
    "output_scale_cp_": "統合値を cp へ戻す倍率",
    "fusion_": "加重平均の統合器"
  }
}
*/
class MerrySlimeEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": { "MerrySlimeEvaluator": "評価成分と換算倍率を受け取り評価関数を作る" },
      "引数": {
        "components": "評価成分（空不可、要素に null を含まない）",
        "output_scale_cp": "換算倍率（正の有限値）"
      },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "成分が空・null を含む、または換算倍率が正の有限値でない" }
    }
    */
    MerrySlimeEvaluator(std::vector<std::shared_ptr<const ScoreComponent>> components, double output_scale_cp);

    /*
    {
      "責務": { "evaluate": "局面を各成分で評価して統合し、手番側の視点の cp を返す" },
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "手番側の視点の統合評価値（cp）。全成分が欠損なら 0" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "成分の尺度・重み・信頼度・評価値が不正" },
      "補足": [
        "欠損の成分は統合から外す。全欠損は中立の 0 とする（仕様）",
        "毎回の統合で一時的な配列を作る。探索の hot path への最適化は未実施"
      ]
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    std::vector<std::shared_ptr<const ScoreComponent>> components_;
    double output_scale_cp_;
    score_fusion::WeightedFusion fusion_{};
};

/*
{
  "責務": { "MerrySlimeEngine": "評価成分の統合評価で根の各合法手を既存αβ探索で採点し、randomizer設定に従って最終手を選ぶ単体Engine" },
  "処理": [
    "depth_limit（無ければ default_depth）を解決し、1以上か確かめる",
    "Strict で時間制限があれば拒否する",
    "根の合法手を生成し、根が終局または合法手が無ければ指さずに返す",
    "根の各手の子局面を終局判定し、終局でなければ子の探索結果を反転して採点する",
    "時間上限に達したら残りの根手を評価せず打ち切る",
    "採点できた候補から select_root_candidate で1手を選ぶ",
    "1手も採点できなければ合法手の先頭を返す"
  ],
  "フィールド": {
    "config_": "探索の既定設定",
    "evaluator_": "評価成分の統合評価関数"
  },
  "補足": [
    "履歴は使わない（history_aware は false）。千日手の履歴依存判定は #217 の接続後に行う",
    "node_limit は根の1手あたりの探索ノード上限。time_limit は全体の上限"
  ]
}
*/
class MerrySlimeEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "MerrySlimeEngine": "評価成分と設定を受け取り Engine を作る" },
      "引数": {
        "components": "評価成分（空不可）",
        "config": "探索・randomizer・決定論モードの設定"
      },
      "副作用": { "なし": "" },
      "エラー": {
        "std::invalid_argument": "成分が不正、default_depth が 0、換算倍率が不正、randomizer.margin_cp が負、または Strict かつ margin_cp が 0 以外"
      }
    }
    */
    MerrySlimeEngine(std::vector<std::shared_ptr<const ScoreComponent>> components, MerrySlimeConfig config = {});

    /*
    {
      "責務": { "name": "Engine の表示名を返す" },
      "戻り値": { "name": "merry_slime" },
      "副作用": { "なし": "" },
      "エラー": { "なし": "" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面の最善手を、評価成分の統合と既存αβ探索で求める" },
      "処理": [
        "depth_limit（無ければ default_depth）が1以上か確かめる",
        "Strict で時間制限があれば拒否する",
        "根の合法手を生成し、根が終局または合法手が無ければ指さずに返す",
        "根の各手を採点する",
        "select_root_candidate で最終手を選ぶ"
      ],
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "深さ・ノード・時間の制限"
      },
      "戻り値": { "result": "最善手・評価値（根の手番側 cp）・ノード数・深さ・停止理由を含む探索結果" },
      "副作用": { "なし": "局面は変更しない" },
      "エラー": {
        "std::invalid_argument": "depth_limit が 0、Strict で時間制限を指定、または node_limit が 0"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    MerrySlimeConfig config_;
    MerrySlimeEvaluator evaluator_;
};

} // namespace kadoka::merry_slime
