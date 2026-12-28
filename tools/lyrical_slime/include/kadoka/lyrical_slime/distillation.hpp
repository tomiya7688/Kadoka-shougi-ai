#pragma once

#include "kadoka/lyrical_slime/core_adapter.hpp"

#include <span>
#include <vector>

namespace kadoka::lyrical_slime {

// { "責務": { "TeacherTarget": "1局面の教師出力（合法手の順の確率と評価値）を表す" } }
struct TeacherTarget {
    std::vector<float> policy;
    float value = 0.0f;
};

/*
{
  "責務": { "DistillationTeacher": "泉・ウィード・プロペラ・ensemble の教師をつなぐ口（#397 #398 #399）" }
}
*/
class DistillationTeacher {
  public:
    // { "責務": { "~DistillationTeacher": "派生クラスを安全に破棄する" } }
    virtual ~DistillationTeacher() = default;

    /*
    {
      "責務": { "teach": "局面の教師出力を返す" },
      "引数": { "position": "局面", "legal": "合法手" },
      "戻り値": "legal と同じ順の確率（合計1）と手番側の評価値（-1 から 1）"
    }
    */
    [[nodiscard]] virtual TeacherTarget teach(const shogi::Position& position,
                                              const std::vector<shogi::Move>& legal) const = 0;
};

/*
{
  "責務": { "distill_heads": "教師出力へ student の Head を近づける（trunk は固定）" },
  "引数": {
    "student": "更新するモデル（43面入力・139種出力）",
    "positions": "学習に使う局面（合法手が無い局面は飛ばす）",
    "teacher": "教師",
    "epochs": "繰り返し回数（1以上）",
    "learning_rate": "学習率"
  },
  "戻り値": "epoch ごとの平均損失",
  "エラー": "使える局面が無い、epochs が0以下、教師出力の大きさ不一致は std::invalid_argument を投げる",
  "副作用": "student の Head の重みを更新する"
}
*/
std::vector<float> distill_heads(BoardMobileNet& student, std::span<const shogi::Position> positions,
                                 const DistillationTeacher& teacher, int epochs, float learning_rate);

} // namespace kadoka::lyrical_slime
