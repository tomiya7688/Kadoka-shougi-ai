#pragma once

/*
{
  "責務": {
    "program_evaluator": "ProgramEvaluator: 検査済みの評価式を alpha_beta::Evaluator として使い、内訳の trace を出す"
  },
  "補足": [
    "依存: [dsl.hpp（式）] [feature_library.hpp（特徴量）] [alpha_beta_search.hpp（Evaluator の境界）]"
  ]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/feature_library.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {

// 評価値の上限の絶対値。詰みの点（kMateScore）と区別するため、その半分に抑える。#319 仮の値。
inline constexpr int kProgramScoreLimit = 500000;

/*
{
  "責務": {
    "TraceTerm": "評価式の直下の1項の内訳（正準テキストと値）を保持する"
  },
  "フィールド": {
    "text": "項の正準テキスト",
    "value": "項の値"
  }
}
*/
struct TraceTerm {
    std::string text{};
    std::int64_t value = 0;
};

/*
{
  "責務": {
    "SubtreeTerm": "評価式の任意の節点1つの内訳（位置・正準テキストと値）を保持する"
  },
  "フィールド": {
    "path": "根からの位置。根は \"/\"、子は親の位置に添字を \"/\" で続ける（例: \"/0/1\"）",
    "text": "節点を部分木として書いた正準テキスト",
    "value": "その部分木の値"
  }
}
*/
struct SubtreeTerm {
    std::string path{};
    std::string text{};
    std::int64_t value = 0;
};

/*
{
  "責務": {
    "ProgramTrace": "1局面の評価の内訳（総合値・直下の項・if の枝・特徴量・全節点）を保持する"
  },
  "フィールド": {
    "total": "総合値（評価関数の戻り値の元）",
    "terms": "根の直下の項",
    "branch": "根が if のとき選ばれた枝（then か else。それ以外は空）",
    "features": "特徴量ベクトル",
    "nodes": "木の全節点の内訳（根を含む先行順。根の要素の value は total と一致する）"
  }
}
*/
struct ProgramTrace {
    std::int64_t total = 0;
    std::vector<TraceTerm> terms{};
    std::string branch{};
    FeatureVector features{};
    std::vector<SubtreeTerm> nodes{};
};

/*
{
  "責務": {
    "ProgramEvaluator": "検査済みの評価式で手番側の視点の整数スコアを返す評価関数"
  },
  "フィールド": {
    "program_": "検査済みの式",
    "hash_": "式の hash（生成時に計算する）"
  }
}
*/
class ProgramEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": {
        "ProgramEvaluator": "式を検査して評価関数を作る"
      },
      "処理": [
        "1: check_program で検査する",
        "2: hash を計算する",
        "3: 式を保持する"
      ],
      "引数": {
        "program": "評価式"
      },
      "戻り値": {
        "evaluator": "作った評価関数"
      },
      "副作用": {},
      "エラー": {
        "std::invalid_argument": "検査に失敗したら"
      }
    }
    */
    explicit ProgramEvaluator(Node program);

    /*
    {
      "責務": {
        "evaluate": "局面を手番側の視点の整数スコアにする（±kProgramScoreLimit に収める）"
      },
      "処理": [
        "1: 特徴量を計算する",
        "2: 式を評価する",
        "3: 上限の範囲へ収める"
      ],
      "引数": {
        "position": "評価する局面（変更しない）"
      },
      "戻り値": {
        "score": "手番側の視点のスコア"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /*
    {
      "責務": {
        "program": "保持している式を返す"
      },
      "処理": [
        "1: 式への参照を返す"
      ],
      "引数": {},
      "戻り値": {
        "program": "式"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const Node& program() const noexcept {
        return program_;
    }

    /*
    {
      "責務": {
        "hash": "式の hash を返す"
      },
      "処理": [
        "1: 生成時に計算した値を返す"
      ],
      "引数": {},
      "戻り値": {
        "hash": "16桁の16進"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const std::string& hash() const noexcept {
        return hash_;
    }

  private:
    Node program_;
    std::string hash_;
};

/*
{
  "責務": {
    "trace_program": "局面の評価の内訳を作る（根の直下の項、if の枝、特徴量、木の全節点）"
  },
  "処理": [
    "1: 特徴量を計算する",
    "2: 根の直下の項を評価する",
    "3: 根が if なら枝を決める",
    "4: 木の全節点を先行順に評価して nodes に入れる",
    "5: 総合値を評価して返す"
  ],
  "引数": {
    "program": "検査済みの式",
    "position": "局面"
  },
  "戻り値": {
    "trace": "内訳"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の式は不定。呼び出し前に check_program を通す）"
  ]
}
*/
[[nodiscard]] ProgramTrace trace_program(const Node& program, const shogi::Position& position);

} // namespace kadoka::evaluation_program
