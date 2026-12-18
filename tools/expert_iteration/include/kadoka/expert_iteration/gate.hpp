#pragma once

#include "kadoka/expert_iteration/sample.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "教師品質ゲートの閾値を保持する。値は実測前の仮の値で、Issue #313 の実測後に見直す",
  "フィールド": {
    "full_depth": "重み1になる探索深さ（仮の値 #313）",
    "min_weight": "この重み未満のサンプルは拒否する（仮の値 #313）",
    "disagreement_flag": "この不一致度を超えたら disagreement フラグを付ける（仮の値 #313）",
    "contradiction_margin": "強制結果と符号が逆で、この差を超えたら拒否する（仮の値 #313）"
  }
}
*/
struct GateConfig {
    std::uint32_t full_depth = 8;
    double min_weight = 0.05;
    double disagreement_flag = 0.3;
    double contradiction_margin = 0.5;
};

/*
{
  "責務": "1サンプルの品質ゲートの判定（受理、重み、フラグ、拒否理由）を保持する",
  "フィールド": {
    "accepted": "学習に使うなら真",
    "weight": "学習時の重み（0から1）",
    "flags": "shallow_teacher・teacher_disagreement などの注記",
    "reject_reason": "拒否時の理由コード"
  }
}
*/
struct GateDecision {
    bool accepted = false;
    double weight = 0.0;
    std::vector<std::string> flags;
    std::string reject_reason;
};

/*
{
  "責務": "教師の出力を、浅さ・過去の教師精度・確信度に応じて重み付けし、矛盾するものを拒否する",
  "処理": [
    "1: サンプルの検証を通す（失敗なら拒否）",
    "2: 強制局面で最終結果と符号が逆なら拒否する",
    "3: 深さの割合、確信度、教師の過去精度を掛けて重みを作る",
    "4: 浅さと不一致度からフラグを付ける",
    "5: 重みが min_weight 未満なら拒否する"
  ],
  "引数": {
    "sample": "判定するサンプル",
    "config": "閾値",
    "teacher_accuracy": "教師の過去精度（0から1）。未校正の教師は呼び出し側が渡さない",
    "policy_size": "方策空間の大きさ",
    "feature_dim": "特徴量の次元"
  },
  "戻り値": "ゲートの判定"
}
*/
GateDecision evaluate_teacher_sample(const ExItSample& sample, const GateConfig& config, double teacher_accuracy,
                                     std::size_t policy_size, std::size_t feature_dim);

/*
{
  "責務": "局面の状態から、教師を選ぶための入力を保持する",
  "フィールド": {
    "student_confidence": "Student の確信度（0から1）",
    "student_disagreement": "Student と探索の不一致（0から1）",
    "complexity": "局面の複雑さ（0から1）",
    "tactical": "戦術的指標が立っていれば真"
  }
}
*/
struct RouteContext {
    double student_confidence = 0.0;
    double student_disagreement = 0.0;
    double complexity = 0.0;
    bool tactical = false;
};

/*
{
  "責務": "選択候補の教師1つ分の統計（過去精度・費用）を保持する",
  "フィールド": {
    "teacher_id": "教師の識別子",
    "accuracy": "過去精度（0から1）",
    "cost_ms": "1局面あたりの費用（ミリ秒）"
  }
}
*/
struct TeacherOption {
    std::string teacher_id;
    double accuracy = 0.0;
    double cost_ms = 0.0;
};

/*
{
  "責務": "1局面に使う教師数と費用の上限を保持する",
  "フィールド": {
    "max_teachers": "1局面に呼ぶ教師の最大数",
    "max_cost_ms": "1教師あたりの費用上限（ミリ秒）。超える教師は候補から外す"
  }
}
*/
struct RouteBudget {
    std::size_t max_teachers = 1;
    double max_cost_ms = 1000.0;
};

/*
{
  "責務": "局面の状態と教師の統計から、期待される情報利得に費用を割った価値で教師を選ぶ",
  "処理": [
    "1: 情報利得（不確実性・不一致・複雑さ・戦術）を重み付きで作る",
    "2: 費用上限を超える教師を外す",
    "3: 利得×精度÷（1＋費用/上限）で採点し、同点は teacher_id の昇順で並べる",
    "4: 上位 max_teachers 件の id を返す"
  ],
  "引数": {"context": "局面の状態", "options": "教師の候補", "budget": "教師数と費用の上限"},
  "戻り値": "選ばれた teacher_id の列（高い順）"
}
*/
std::vector<std::string> route_teachers(const RouteContext& context, const std::vector<TeacherOption>& options,
                                        const RouteBudget& budget);

/*
{
  "責務": "アクティブ選択の候補1局面の指標を保持する",
  "フィールド": {
    "position_key": "局面の識別子",
    "student_confidence": "Student の確信度（0から1）",
    "disagreement": "Student と教師の不一致（0から1）",
    "regret": "高い損失を生んだ度合い（0から1）",
    "league_loss": "自己リーグで繰り返し負けた敗因に該当すれば真",
    "source": "出所の種類（student_self_play・old_generation・ai_pool・hard_position など）"
  }
}
*/
struct SamplingCandidate {
    std::string position_key;
    double student_confidence = 0.0;
    double disagreement = 0.0;
    double regret = 0.0;
    bool league_loss = false;
    std::string source;
};

/*
{
  "責務": "アクティブ選択の優先度の重みを保持する。値は仮の値（Issue #313）",
  "フィールド": {
    "uncertainty": "不確実性（1 - 確信度）の重み",
    "disagreement": "不一致の重み",
    "regret": "後悔の重み",
    "league_loss": "リーグ敗因の重み"
  }
}
*/
struct ActiveWeights {
    double uncertainty = 0.4;
    double disagreement = 0.3;
    double regret = 0.2;
    double league_loss = 0.1;
};

/*
{
  "責務": "1局面の優先度（学習しやすさ）を重み付き和で求める",
  "処理": ["1: 不確実性・不一致・後悔・リーグ敗因を重みで掛けて足す"],
  "引数": {"candidate": "局面の指標", "weights": "重み"},
  "戻り値": "優先度（大きいほど先に選ぶ）"
}
*/
double active_priority(const SamplingCandidate& candidate, const ActiveWeights& weights);

/*
{
  "責務": "優先度の高い局面から budget 件を選び、計算を学習の伸びしろへ集中する",
  "処理": ["1: 各候補の優先度を求める", "2: 優先度の降順、同点は position_key の昇順で並べる", "3: 先頭 budget 件の添字を返す"],
  "引数": {"candidates": "局面の指標の列", "weights": "重み", "budget": "選ぶ件数"},
  "戻り値": "選んだ候補の添字（優先度の高い順）"
}
*/
std::vector<std::size_t> select_active(const std::vector<SamplingCandidate>& candidates, const ActiveWeights& weights,
                                       std::size_t budget);

/*
{
  "責務": "出所ごとの在庫量から、忘却を防ぐために出所を偏らせず均等に配分する件数を求める",
  "処理": [
    "1: 出所数で total を均等に割り、余りは先頭から1件ずつ配る",
    "2: 在庫が足りない出所の不足分を、在庫に余裕のある出所へ回す",
    "3: 全体の件数が在庫の総和を超える場合は在庫の総和までに抑える"
  ],
  "引数": {"source_sizes": "出所名と在庫量の組", "total": "配分する全体件数"},
  "戻り値": "出所ごとの配分件数（入力と同じ順）"
}
*/
std::vector<std::size_t> balanced_source_quota(const std::vector<std::pair<std::string, std::size_t>>& source_sizes,
                                               std::size_t total);

} // namespace kadoka::expert_iteration
