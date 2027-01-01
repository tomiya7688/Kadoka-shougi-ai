#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::exploration {

/* {
  "責務": {
    "BehaviorDescriptor": "個体の挙動を次元の揃った有限の実数列で表す"
  },
  "フィールド": {
    "values": "各次元の値。同じ探索内では次元数を揃え、各値は有限であること"
  }
} */
struct BehaviorDescriptor {
    std::vector<double> values;
};

/* {
  "責務": {
    "RelabelStatus": "保存個体の強AI再評価の進み具合を表す"
  },
  "フィールド": {
    "pending": "未再評価。探索元として保持するだけで教師には使わない",
    "relabeled": "再評価済み。教師化するかは別の設計で判断する"
  }
} */
enum class RelabelStatus : std::uint8_t { pending, relabeled };

/* {
  "責務": {
    "NoveltyPolicy": "近傍数・採用閾値・容量と、経験からの閾値調整の設定を保持する"
  },
  "フィールド": {
    "neighbor_count": "新規性の平均距離を取る近傍数。1以上",
    "admission_threshold": "この値以上の新規性を採用する閾値。min_thresholdからmax_thresholdの範囲内",
    "min_threshold": "閾値調整の下限",
    "max_threshold": "閾値調整の上限",
    "target_admission_rate": "目標とする採用率。0以上1以下",
    "adjustment_step": "採用率の誤差1あたりに閾値を動かす量。0以上で有限",
    "capacity": "保存できる個体数の上限。1以上"
  }
} */
struct NoveltyPolicy {
    std::size_t neighbor_count = 15;
    double admission_threshold = 0.25;
    double min_threshold = 0.0;
    double max_threshold = 1.0;
    double target_admission_rate = 0.1;
    double adjustment_step = 0.05;
    std::size_t capacity = 256;
};

/* {
  "責務": {
    "NoveltyCandidate": "新規性を評価する個体の挙動と勝率を渡す"
  },
  "フィールド": {
    "id": "個体ID。空と重複は不可",
    "behavior": "挙動の記述子",
    "win_rate": "勝率。0以上1以下。記録にのみ使い採用判定には使わない"
  }
} */
struct NoveltyCandidate {
    std::string id;
    BehaviorDescriptor behavior;
    double win_rate = 0.0;
};

/* {
  "責務": {
    "NoveltyEntry": "新規性アーカイブに保存された探索元個体を表す"
  },
  "フィールド": {
    "candidate_id": "保存時の個体ID",
    "behavior": "保存時の挙動記述子",
    "novelty": "保存時に計算した新規性",
    "win_rate": "保存時の勝率。記録のみ",
    "relabel_status": "強AI再評価の進み具合",
    "exploration_only": "常にtrue。この個体を教師ラベルへ直接使わない不変条件"
  }
} */
struct NoveltyEntry {
    std::string candidate_id;
    BehaviorDescriptor behavior;
    double novelty = 0.0;
    double win_rate = 0.0;
    RelabelStatus relabel_status = RelabelStatus::pending;
    bool exploration_only = true;
};

/* {
  "責務": {
    "AdmissionDecision": "1個体の採否と、差し替えた既存個体を返す"
  },
  "フィールド": {
    "admitted": "保存されたか",
    "novelty": "計算した新規性",
    "replaced_id": "容量上限のため差し替えた既存個体のID。差し替えが無ければ空"
  }
} */
struct AdmissionDecision {
    bool admitted = false;
    double novelty = 0.0;
    std::optional<std::string> replaced_id;
};

/* {
  "責務": {
    "novelty_score": "候補と参照集合の近傍距離から新規性を計算する"
  },
  "処理": [
    "候補と参照個体の次元数と有限性を検証する",
    "参照個体ごとのユークリッド距離を求める",
    "近いものから neighbor_count 件（参照数が少なければ全件）の平均を返す"
  ],
  "引数": {
    "candidate": "評価する挙動",
    "reference": "比較対象の挙動の列",
    "neighbor_count": "平均を取る近傍数"
  },
  "戻り値": {
    "score": "近傍距離の平均。参照が空なら0"
  },
  "エラー": {
    "invalid_argument": "neighbor_countが0、次元不一致、非有限値"
  },
  "副作用": {
    "引数": "変更しない"
  }
} */
double novelty_score(const BehaviorDescriptor& candidate, std::span<const BehaviorDescriptor> reference,
                     std::size_t neighbor_count);

/* {
  "責務": {
    "adjusted_threshold": "直近の採用率と目標との差から次の採用閾値を決める"
  },
  "処理": [
    "提示数が0なら現在の閾値を範囲内へ収めて返す",
    "採用率を採用数÷提示数で求める",
    "閾値へ adjustment_step × (採用率 − 目標採用率) を加え、範囲内へ収める"
  ],
  "引数": {
    "policy": "現在の設定",
    "offered": "直近の提示数",
    "admitted": "直近の採用数"
  },
  "戻り値": {
    "threshold": "次の採用閾値"
  },
  "エラー": {
    "invalid_argument": "採用数が提示数を超える、またはpolicyが不正"
  },
  "補足": [
    "採用率が目標より高ければ閾値を上げ、低ければ下げる。直近の結果による調整であり、機械学習は使わない"
  ]
} */
double adjusted_threshold(const NoveltyPolicy& policy, std::size_t offered, std::size_t admitted);

/* {
  "責務": {
    "allows_direct_teacher_label": "保存個体を教師ラベルへ直接使ってよいかを判定する。探索元に限定された個体は使えない"
  },
  "処理": [
    "exploration_only が true なら直接の教師利用を拒否する",
    "false の個体だけ許可する（現状、アーカイブが作る個体は常に true）"
  ],
  "引数": {
    "entry": "判定する保存個体"
  },
  "戻り値": {
    "allowed": "直接の教師ラベル利用を許すならtrue"
  },
  "補足": [
    "強AIによる再評価（relabeled）の有無は判定に使わない。教師化の可否は別の設計で判断する（#212）"
  ]
} */
bool allows_direct_teacher_label(const NoveltyEntry& entry);

/* {
  "責務": {
    "NoveltyArchive": "勝率と独立に挙動の新規性で探索元個体を保存する。Quality-Diversity archiveとは別の型にする"
  },
  "フィールド": {
    "policy_": "現在の設定（閾値は tune_threshold で変わる）",
    "entries_": "保存済みの探索元個体",
    "offered_since_tune_": "前回の閾値調整以降の提示数",
    "admitted_since_tune_": "前回の閾値調整以降の採用数"
  },
  "処理": [
    "提示個体のIDと挙動を検証する",
    "保存済みと現在の集団を参照に新規性を計算する",
    "空のアーカイブへは初回として保存し、それ以外は閾値以上の新規性を採用する",
    "容量が上限なら最も新規性の低い既存個体と比べて高い場合だけ差し替える"
  ],
  "補足": [
    "勝率は記録のみで採用判定に使わない。保存個体は exploration_only を持ち教師ラベルに直接使わない"
  ]
} */
class NoveltyArchive {
  public:
    /* {
  "責務": {
    "NoveltyArchive": "設定を検証して空のアーカイブを作る"
  },
  "処理": [
    "policyを検証する",
    "空の保存領域と計数を初期化する"
  ],
  "引数": {
    "policy": "近傍数・閾値・容量などの設定"
  },
  "戻り値": [],
  "エラー": {
    "invalid_argument": "policyが不正な場合"
  }
} */
    explicit NoveltyArchive(NoveltyPolicy policy);

    /* {
  "責務": {
    "offer": "1個体の新規性を計算し、閾値と容量に従って保存するか決める"
  },
  "処理": [
    "IDと勝率と挙動を検証し、保存済みIDとの重複を拒否する",
    "保存済み個体と集団を参照にして新規性を求める",
    "空なら初回として採用し、以後は閾値以上なら採用する",
    "容量が上限なら最も低い新規性の個体と比較して差し替える"
  ],
  "引数": {
    "candidate": "評価する個体",
    "population": "同じ世代の他個体の挙動（参照用。保存しない）"
  },
  "戻り値": {
    "decision": "採否・新規性・差し替えたID"
  },
  "エラー": {
    "invalid_argument": "空IDや重複ID、範囲外の勝率、次元不一致、非有限値"
  },
  "副作用": {
    "entries_": "採用時に更新する",
    "計数": "提示数と採用数を増やす"
  }
} */
    AdmissionDecision offer(const NoveltyCandidate& candidate, std::span<const BehaviorDescriptor> population);

    /* {
  "責務": {
    "tune_threshold": "直近の採用率から採用閾値を調整し、計数を空にする"
  },
  "処理": [
    "adjusted_threshold で次の閾値を求める",
    "policy_ の閾値へ反映し計数を0に戻す"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": {
    "policy_.admission_threshold": "調整後の閾値へ変更する",
    "計数": "0に戻す"
  }
} */
    void tune_threshold();

    /* {
  "責務": {
    "entries": "保存済みの探索元個体を保存順で返す"
  },
  "処理": [
    "entries_ への参照を返す"
  ],
  "引数": [],
  "戻り値": {
    "entries": "保存順の個体列"
  }
} */
    const std::vector<NoveltyEntry>& entries() const noexcept;

    /* {
  "責務": {
    "policy": "現在の設定を返す"
  },
  "処理": [
    "policy_ への参照を返す"
  ],
  "引数": [],
  "戻り値": {
    "policy": "現在の閾値を含む設定"
  }
} */
    const NoveltyPolicy& policy() const noexcept;

  private:
    NoveltyPolicy policy_;
    std::vector<NoveltyEntry> entries_;
    std::size_t offered_since_tune_ = 0;
    std::size_t admitted_since_tune_ = 0;
};

} /* namespace kadoka::exploration */
