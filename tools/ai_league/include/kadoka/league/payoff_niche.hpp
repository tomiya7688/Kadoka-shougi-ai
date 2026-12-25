#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::league {

/* {
  "責務": {
    "kPayoffTolerance": "得点行列の整合検査で許容する誤差"
  }
} */
inline constexpr double kPayoffTolerance = 1e-9;

/* {
  "責務": {
    "kSupportWeightThreshold": "Nash重みがこの値を超える参加者を支持集合（ニッチ）に含める"
  }
} */
inline constexpr double kSupportWeightThreshold = 1e-9;

/* {
  "責務": {
    "kMaxPayoffParticipants": "扱う参加者数の上限。三つ組の走査と単体法の行列の大きさを抑える"
  }
} */
inline constexpr std::size_t kMaxPayoffParticipants = 1000;

/* {
  "責務": {
    "PayoffMatrix": "参加者同士の対局期待得点を行優先の正方行列として保持する"
  },
  "フィールド": {
    "ids": "参加者IDの並び。行と列の添字に対応する。空のIDと重複は不可",
    "score": "n×nの行優先配列。score[i*n+j] は ids[i] の ids[j] に対する期待得点（0以上1以下）"
  },
  "補足": [
    "対角は0.5、score[i*n+j] + score[j*n+i] は1でなければならない",
    "この行列は対称ゼロ和ゲームの利得であり、各対局の勝率や平均得点から作る"
  ]
} */
struct PayoffMatrix {
    std::vector<std::string> ids;
    std::vector<double> score;
};

/* {
  "責務": {
    "NonTransitivityOptions": "循環判定で勝ちとみなす得点の閾値を保持する"
  },
  "フィールド": {
    "win_margin": "i が j に勝つとみなす条件 score[i*n+j] > 0.5 + win_margin の余裕。0以上0.5未満"
  },
  "補足": [
    "既定値0は、期待得点が0.5を超える組を勝ちとして扱う",
    "0.5 以下の組は辺を作らず、その組を含む三つ組は循環とみなさない"
  ]
} */
struct NonTransitivityOptions {
    double win_margin = 0.0;
};

/* {
  "責務": {
    "NonTransitivityReport": "得点行列の非推移性（戦略循環）の測定結果を保持する"
  },
  "フィールド": {
    "participant_count": "参加者数",
    "total_triples": "参加者から3名を選ぶ組合せの数",
    "cyclic_triples": "勝ち関係が巡回している三つ組の数（A>B>C>A の形）",
    "transitivity": "1 - cyclic_triples / total_triples。三つ組が無い場合は1",
    "cyclic_groups": "強連結成分のうち2名以上のもの。各成分はIDの入力順に並ぶ",
    "has_cycle": "循環が1つでも存在するかどうか"
  },
  "補足": [
    "引き分けの組は辺を作らないため、その組を含む三つ組は total_triples には数えるが循環には数えない",
    "cyclic_groups が空なら、勝ち関係は全体として推移的である"
  ]
} */
struct NonTransitivityReport {
    std::uint32_t participant_count = 0;
    std::uint64_t total_triples = 0;
    std::uint64_t cyclic_triples = 0;
    double transitivity = 1.0;
    std::vector<std::vector<std::string>> cyclic_groups;
    bool has_cycle = false;
};

/* {
  "責務": {
    "NicheResult": "対称ゼロ和ゲームのNash均衡から得た戦略的ニッチを保持する"
  },
  "フィールド": {
    "niche_ids": "Nash重みが kSupportWeightThreshold を超える参加者ID。入力の並び順",
    "weights": "Nash重み。PayoffMatrix::ids と同じ順で、合計は1",
    "exploitability": "最も強い純粋戦略の、この重みに対する得点から0.5を引いた値。Nash均衡では0に近い"
  },
  "補足": [
    "ニッチは Nash 支持集合 1 つとして定義する。複数ニッチへの分割は本構造では扱わない"
  ]
} */
struct NicheResult {
    std::vector<std::string> niche_ids;
    std::vector<double> weights;
    double exploitability = 0.0;
};

/* {
  "責務": {
    "NicheChampion": "ニッチ内で最も評価の高い参加者を保持する"
  },
  "フィールド": {
    "participant_id": "選ばれた参加者ID",
    "index": "PayoffMatrix::ids における添字",
    "rating": "選ばれた参加者の評価値"
  }
} */
struct NicheChampion {
    std::string participant_id;
    std::size_t index = 0;
    double rating = 0.0;
};

/* {
  "責務": {
    "analyze_non_transitivity": "得点行列から勝ち関係の循環を検出し、推移性を測る"
  },
  "処理": [
    "得点行列と閾値を検査する",
    "閾値を超える組を勝ちの辺とする",
    "Warshall法で到達可能性を求め、強連結成分を列挙する",
    "全三つ組を走査し、巡回する三つ組を数える"
  ],
  "引数": {
    "matrix": "検査済みの対称ゼロ和の得点行列",
    "options": "勝ちとみなす閾値"
  },
  "戻り値": "非推移性の測定結果",
  "エラー": {
    "invalid_argument": "行列が不正、または閾値が 0 以上 0.5 未満でないとき"
  }
} */
NonTransitivityReport analyze_non_transitivity(const PayoffMatrix& matrix, const NonTransitivityOptions& options);

/* {
  "責務": {
    "find_game_theoretic_niche": "対称ゼロ和ゲームのNash均衡を求め、その支持集合をニッチとして返す"
  },
  "処理": [
    "得点行列を検査し、利得に1を足して正の行列 B にする",
    "max sum(y) s.t. B y <= 1, y >= 0 を単体法（Bland則）で解く",
    "y を正規化して Nash 重みを得る",
    "純粋戦略の得点から exploitability を求める"
  ],
  "引数": {
    "matrix": "対称ゼロ和の得点行列"
  },
  "戻り値": "ニッチ（支持集合）、Nash重み、exploitability",
  "エラー": {
    "invalid_argument": "行列が不正なとき",
    "runtime_error": "単体法が上限回数内に収束しないとき"
  },
  "補足": [
    "対称ゼロ和ゲームでは、行と列の最適戦略が一致するため、列側の解を Nash 重みとして用いる"
  ]
} */
NicheResult find_game_theoretic_niche(const PayoffMatrix& matrix);

/* {
  "責務": {
    "select_niche_champion": "ニッチ（Nash重みが正の参加者）のうち評価値が最も高い参加者を選ぶ"
  },
  "処理": [
    "ratings の長さと有限性を検査する",
    "重みが kSupportWeightThreshold を超える参加者を候補とする",
    "評価値が最大の候補を選ぶ。同値なら入力の並びで先の参加者を選ぶ"
  ],
  "引数": {
    "matrix": "ニッチを求めた得点行列",
    "niche": "find_game_theoretic_niche の結果",
    "ratings": "matrix.ids と同じ順の評価値"
  },
  "戻り値": "ニッチの代表",
  "エラー": {
    "invalid_argument": "ratings の長さが違う、値が有限でない、またはニッチが空のとき"
  },
  "補足": [
    "ニッチの外の参加者は評価値が高くても選ばない。これは多様性を保つための規則である"
  ]
} */
NicheChampion select_niche_champion(const PayoffMatrix& matrix, const NicheResult& niche,
                                    const std::vector<double>& ratings);

/* {
  "責務": {
    "MatchOutcome": "1局の対局結果を、先手側の得点（1勝・0.5引き分け・0敗）つきで保持する"
  },
  "フィールド": {
    "first_id": "先手側の参加者ID",
    "second_id": "後手側の参加者ID。first_id と異なること",
    "first_points": "先手側が得た得点。0、0.5、1のいずれか"
  }
} */
struct MatchOutcome {
    std::string first_id;
    std::string second_id;
    double first_points = 0.5;
};

/* {
  "責務": {
    "build_payoff_matrix": "対局結果の一覧から、参加者同士の期待得点の得点行列を作る"
  },
  "処理": [
    "参加者IDを検査し、各対局の両者が参加者であり、同一でないことを確かめる",
    "各対局の先手側得点を組ごとに合計し、対局数で割って先手側の期待得点とする",
    "後手側の期待得点は1から引いて対称にし、対角は0.5とする"
  ],
  "引数": {
    "ids": "参加者IDの並び。得点行列の行と列の順になる",
    "outcomes": "対局結果の一覧"
  },
  "戻り値": "得点行列",
  "エラー": {
    "invalid_argument": "IDが不正、対局の参加者が不明か同一、得点が0・0.5・1以外、または対局の無い組があるとき"
  },
  "補足": [
    "対局の無い組は期待得点が定まらないため、推測で埋めず拒否する",
    "同じ組の対局が複数あれば、その平均を用いる"
  ]
} */
PayoffMatrix build_payoff_matrix(const std::vector<std::string>& ids, const std::vector<MatchOutcome>& outcomes);

/* {
  "責務": {
    "HallOfFame": "ニッチの代表を重複なく並べた殿堂の名簿を保持する（メモリ上の値。永続化は #236 の担当）"
  },
  "フィールド": {
    "member_ids": "殿堂に入った参加者IDの並び。登録順で、同じIDは1回だけ入る"
  }
} */
struct HallOfFame {
    std::vector<std::string> member_ids;
};

/* {
  "責務": {
    "register_niche_champions": "ニッチの代表を殿堂へ登録する。殿堂に既にあるIDは追加しない"
  },
  "処理": [
    "代表を入力の並びで順に見る",
    "殿堂に同じIDが無ければ末尾へ追加する",
    "追加した件数を数える"
  ],
  "引数": {
    "hall": "登録先の殿堂。追加された結果に書き換わる",
    "champions": "登録する代表の一覧"
  },
  "戻り値": "新たに追加した件数",
  "副作用": "hall.member_ids に末尾追加する",
  "補足": [
    "殿堂の保存先と名簿への反映は未実装（依存: #236 のアーカイブ）。本関数は登録規則だけを定める"
  ]
} */
std::size_t register_niche_champions(HallOfFame& hall, const std::vector<NicheChampion>& champions);

} /* namespace kadoka::league */
