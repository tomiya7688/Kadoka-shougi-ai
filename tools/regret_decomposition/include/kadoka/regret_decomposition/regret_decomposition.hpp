#pragma once

/* {
  "責務": "悪手の損失（後悔）を、複数の要因（読み抜け・危険の見落とし・評価の誤りなど）の寄与に分解する純粋部分を提供する（Issue #280）",
  "依存": [
    "kadoka_shogi_minimax_regret（realized_regret による損失の算出）",
    "標準ライブラリのみ"
  ],
  "未実装": "要因の判定の学習・局面の解析・Core への接続は未実装（依存: 学習基盤 / Core）"
} */

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::regret_decomposition {

/* {
  "責務": {
    "FactorContribution": "悪手の損失のうち、1つの要因が担う寄与の大きさを、要因名と組にして表す"
  },
  "処理": [
    "要因名と寄与の値を保持する"
  ],
  "フィールド": {
    "factor": "要因の名前（空でない。同じ分解の中で一意）",
    "value": "寄与の大きさ（0以上の有限値）"
  },
  "補足": {
    "要因の例": "読み抜け・危険の見落とし・評価の誤り（Issue #280）。名前は呼び出し側が決める"
  }
} */
struct FactorContribution {
    std::string factor;
    double value = 0.0;
};

/* {
  "責務": {
    "FactorShare": "損失全体に占める1つの要因の割合を表す"
  },
  "処理": [
    "要因名と割合を保持する"
  ],
  "フィールド": {
    "factor": "要因の名前（入力と同じ）",
    "share": "割合（0以上1以下の有限値）"
  }
} */
struct FactorShare {
    std::string factor;
    double share = 0.0;
};

/* {
  "責務": {
    "DecompositionConfig": "寄与の合計と損失の一致を判定する許容誤差を保持する"
  },
  "処理": [
    "許容誤差の既定値を 1e-9 とする（dataset_split の比率の許容誤差と同じ桁）"
  ],
  "フィールド": {
    "tolerance": "合計と損失の差の絶対値の上限（0以上の有限値）"
  }
} */
struct DecompositionConfig {
    double tolerance = 1e-9;
};

/* {
  "責務": {
    "total_loss_of_move": "実際に指した手の悪手の損失（後悔）を、後知恵の最善との差として求める"
  },
  "処理": [
    "minimax_regret の realized_regret で後知恵最善と実際の評価の差を求める",
    "差が負なら損失として扱えないため拒否する"
  ],
  "引数": {
    "hindsight_best_value": "その局面で後から見て最善だった評価値",
    "played_value": "実際に指した手の評価値"
  },
  "戻り値": {
    "loss": "損失（0以上の有限値）"
  },
  "副作用": [],
  "エラー": [
    "非有限の値、または差が負の場合は std::invalid_argument"
  ],
  "補足": "損失の単位は評価値（cp など）と同じ。既存の realized_regret の桁と符号規則に従う"
} */
double total_loss_of_move(double hindsight_best_value, double played_value);

/* {
  "責務": {
    "validate_decomposition": "寄与の一覧が分解の契約（非負・有限・一意な名前・合計と損失の一致）を満たすか検査する"
  },
  "処理": [
    "損失と許容誤差が有限で、損失と許容誤差が 0 以上かを確認する",
    "各寄与の名前が空でなく一意か、値が 0 以上の有限値かを確認する",
    "寄与の合計と損失の差の絶対値が許容誤差以下かを確認する"
  ],
  "引数": {
    "total_loss": "分解する損失（0以上の有限値）",
    "contributions": "要因ごとの寄与の一覧",
    "config": "許容誤差"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": [
    "契約違反があれば std::invalid_argument"
  ]
} */
void validate_decomposition(double total_loss, std::span<const FactorContribution> contributions,
                            const DecompositionConfig& config);

/* {
  "責務": {
    "compute_shares": "寄与の一覧を検査し、損失全体に占める各要因の割合を求める"
  },
  "処理": [
    "validate_decomposition で契約を検査する",
    "寄与の合計で各寄与を割り、割合（非負・合計1）を入力と同じ順序で返す",
    "寄与の合計が 0 の時は割合を定義できないため空の一覧を返す"
  ],
  "引数": {
    "total_loss": "分解する損失（0以上の有限値）",
    "contributions": "要因ごとの寄与の一覧",
    "config": "許容誤差"
  },
  "戻り値": {
    "shares": "要因ごとの割合（入力と同じ順序）。寄与の合計が 0 なら空"
  },
  "副作用": [],
  "エラー": [
    "validate_decomposition と同じ条件で std::invalid_argument"
  ],
  "補足": "割合は損失ではなく寄与の合計で割るため、許容誤差の範囲内の差があっても合計は必ず1になる"
} */
std::vector<FactorShare> compute_shares(double total_loss, std::span<const FactorContribution> contributions,
                                        const DecompositionConfig& config);

/* {
  "責務": {
    "EvidenceSource": "要因の寄与を得た情報源（探索・反事実・特徴量の介入・手製の教師）を表す"
  },
  "処理": [
    "情報源の種類を列挙する"
  ],
  "補足": {
    "理由": "Issue #280 は理由ラベルを handcrafted teacher だけに依存させず、複数の情報源で構成することを求める"
  }
} */
enum class EvidenceSource {
    search,
    counterfactual,
    feature_intervention,
    handcrafted_teacher,
};

/* {
  "責務": {
    "canonical_factor_names": "Issue #280 が挙げた要因名の標準の一覧を返す"
  },
  "処理": [
    "material・tactical・risk・mobility・king_safety・shape の6件を、この順で返す"
  ],
  "引数": {},
  "戻り値": {
    "names": "標準の要因名の一覧"
  },
  "副作用": [],
  "エラー": [],
  "補足": "Issue #280 の『等』を含むため網羅ではない。king safety は空白を含まない king_safety とする（退けた案: 空白入りの名前）。Integrated Model の仕様確定後に見直す"
} */
std::vector<std::string> canonical_factor_names();

/* {
  "責務": {
    "is_canonical_factor": "名前が標準の要因名の一覧に含まれるかを判定する"
  },
  "処理": [
    "canonical_factor_names の中から一致する名前を探す"
  ],
  "引数": {
    "name": "判定する要因名"
  },
  "戻り値": {
    "canonical": "標準の要因名なら true"
  },
  "副作用": [],
  "エラー": [],
  "補足": "判定は補助であり、分解の契約（validate_decomposition）は未知の名前を拒否しない"
} */
bool is_canonical_factor(std::string_view name);

/* {
  "責務": {
    "SourcedDecomposition": "1つの情報源から得た、同じ損失の要因の寄与と、その情報源の重みを表す"
  },
  "処理": [
    "情報源、重み、寄与の一覧を保持する"
  ],
  "フィールド": {
    "source": "寄与を得た情報源",
    "weight": "情報源の重み（有限で正の値）。既定値は 1.0",
    "contributions": "要因ごとの寄与（合計は分解する損失と許容誤差内で一致する）"
  }
} */
struct SourcedDecomposition {
    EvidenceSource source = EvidenceSource::search;
    double weight = 1.0;
    std::vector<FactorContribution> contributions;
};

/* {
  "責務": {
    "MergePolicy": "複数の情報源を合成するときの要求（情報源の数と手製の教師の重みの上限）と許容誤差を保持する"
  },
  "処理": [
    "既定値を保持する"
  ],
  "フィールド": {
    "min_distinct_sources": "必要な異なる情報源の数の下限。既定値は 2（仮の既定値。Issue #280）",
    "max_handcrafted_weight_share": "全体の重みに占める手製の教師の割合の上限（0以上1以下）。既定値は 0.5（仮の既定値。Issue #280）",
    "config": "寄与の合計と損失の一致を判定する許容誤差"
  },
  "補足": {
    "退けた案": "情報源の数を1でも許す案（Issue #280 の『複数source』を満たさないため退けた）。手製の教師の上限を設けない案（手製の教師だけで理由が決まる事態を防げないため退けた）"
  }
} */
struct MergePolicy {
    std::size_t min_distinct_sources = 2;
    double max_handcrafted_weight_share = 0.5;
    DecompositionConfig config{};
};

/* {
  "責務": {
    "merge_source_shares": "同じ損失を分解した複数の情報源の寄与を、重みつきの平均の割合へ合成する"
  },
  "処理": [
    "各情報源の寄与を compute_shares で検査し、割合を求める（損失との一致を含む）",
    "異なる情報源の数が下限に満たなければ拒否する",
    "手製の教師の重みの割合が上限を超えれば拒否する",
    "各情報源の割合を重み（全体に対する比）で足し合わせる。要因が一部の情報源にしかなければ、他の情報源では 0 とみなす",
    "損失が 0 の時は全ての情報源が空の割合を返すため、空を返す"
  ],
  "引数": {
    "total_loss": "分解する損失（0以上の有限値）",
    "sources": "同じ損失を分解した情報源ごとの寄与",
    "policy": "情報源の要求と許容誤差"
  },
  "戻り値": {
    "shares": "合成後の要因ごとの割合（最初に現れた順。合計は1）。損失が 0 なら空"
  },
  "副作用": [],
  "エラー": [
    "情報源が空、重みが有限で正でない、損失または寄与が契約違反、情報源の数の不足、手製の教師の重みの超過、割合の一部だけが空の場合は std::invalid_argument"
  ],
  "補足": "合成しても割合の合計は1になる（各情報源の割合の合計が1で、重みの合計が1のため）。要因名は標準の一覧に限らない"
} */
std::vector<FactorShare> merge_source_shares(double total_loss, std::span<const SourcedDecomposition> sources,
                                             const MergePolicy& policy);

} // namespace kadoka::regret_decomposition
