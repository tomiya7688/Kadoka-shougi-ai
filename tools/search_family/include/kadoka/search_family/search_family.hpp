#pragma once

/* {
  "責務": {"search_family": "探索ファミリ（αβ・MCTS・Expectimax・Beam）を共通の設定契約と停止条件で扱う"},
  "依存": ["標準ライブラリのみ"]
}
*/

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::search_family {

/* {
  "責務": {"SearchFamily": "探索ファミリの種類を表す列挙体"},
  "補足": ["Minimax/NegaMax は AlphaBeta の窓を広げた特殊形として AlphaBeta に含める"]
}
*/
enum class SearchFamily {
    AlphaBeta,
    Mcts,
    Expectimax,
    Beam,
};

/* {
  "責務": {"StopReason": "探索を止めた理由を表す列挙体"},
  "補足": ["Continue は停止しないことを表す", "TimeLimitReached は経過時間の上限（max_time）に達したことを表す（#210）"]
}
*/
enum class StopReason {
    Continue,
    NodeBudgetExhausted,
    DepthLimitReached,
    ConfidenceReached,
    TimeLimitReached,
};

/* {
  "責務": {"FamilyConfig": "探索ファミリに共通の設定（計算予算・停止条件）を保持する"},
  "フィールド": {
    "family": "探索ファミリの種類",
    "max_nodes": "計算予算としてのノード数の上限。1以上が必要",
    "max_depth": "探索深さの上限。nullopt なら深さで止めない。指定時は1以上",
    "min_confidence": "この信頼度以上で止める。nullopt なら信頼度で止めない。指定時は0以上1以下の有限値",
    "max_time": "経過時間の上限（ミリ秒）。nullopt なら時間で止めない。指定時は1ms以上。時計の読み取りは呼び出し側が行い、Progress::elapsed で渡す（#210）"
  },
  "補足": ["max_nodes に既定値は置かない。呼び出し側が必ず指定する（既定値は代表ゲームの baseline 後に決める）"]
}
*/
struct FamilyConfig {
    SearchFamily family = SearchFamily::AlphaBeta;
    std::uint64_t max_nodes = 0;
    std::optional<std::uint32_t> max_depth;
    std::optional<double> min_confidence;
    std::optional<std::chrono::milliseconds> max_time;
};

/* {
  "責務": {"Progress": "探索の途中経過（累計ノード数・到達深さ・信頼度）を保持する"},
  "フィールド": {
    "nodes_used": "これまでに使ったノード数の累計",
    "depth_reached": "これまでに到達した最大の深さ",
    "confidence": "現在の最善手の信頼度。0以上1以下の有限値",
    "elapsed": "探索の開始からの経過時間（ミリ秒）。0以上。呼び出し側が計測して渡す。既定値は0（#210）"
  }
}
*/
struct Progress {
    std::uint64_t nodes_used = 0;
    std::uint32_t depth_reached = 0;
    double confidence = 0.0;
    std::chrono::milliseconds elapsed{0};
};

/* {
  "責務": {"StopResult": "探索停止の結果（理由・反復回数・最終の経過）を保持する"},
  "フィールド": {
    "reason": "停止理由",
    "iterations": "探索の反復回数",
    "progress": "停止時の経過"
  }
}
*/
struct StopResult {
    StopReason reason = StopReason::Continue;
    std::uint64_t iterations = 0;
    Progress progress;
};

/* {
  "責務": {"StepFunction": "1反復分の探索を実行し、累計の経過を返す関数の型"},
  "引数": {"iteration": "0から始まる反復番号"},
  "戻り値": {"progress": "反復後の累計の経過"}
}
*/
using StepFunction = std::function<Progress(std::uint64_t iteration)>;

/* {
  "責務": {"family_name": "探索ファミリの識別名を返す"},
  "処理": ["1: 列挙値を名前に対応させる", "2: 未知の値は拒否する"],
  "引数": {"family": "探索ファミリ"},
  "戻り値": {"name": "alpha_beta・mcts・expectimax・beam のいずれか"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の列挙値"}
}
*/
[[nodiscard]] std::string family_name(SearchFamily family);

/* {
  "責務": {"stop_reason_name": "停止理由の識別名を返す"},
  "処理": ["1: 列挙値を名前に対応させる", "2: 未知の値は拒否する"],
  "引数": {"reason": "停止理由"},
  "戻り値": {"name": "continue・node_budget_exhausted・depth_limit_reached・confidence_reached・time_limit_reached のいずれか"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の列挙値"}
}
*/
[[nodiscard]] std::string stop_reason_name(StopReason reason);

/* {
  "責務": {"validate_config": "探索の設定が契約を満たすか検査する"},
  "処理": ["1: 探索ファミリが既知か確かめる", "2: max_nodes が1以上か確かめる", "3: max_depth が指定されていれば1以上か確かめる", "4: min_confidence が指定されていれば0以上1以下の有限値か確かめる", "5: max_time が指定されていれば1ms以上か確かめる"],
  "引数": {"config": "検査する設定"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "いずれかの条件を満たさない"}
}
*/
void validate_config(const FamilyConfig& config);

/* {
  "責務": {"validate_progress": "途中経過の信頼度が0以上1以下の有限値で、経過時間が0以上か検査する"},
  "処理": ["1: 信頼度が有限か確かめる", "2: 信頼度が0以上1以下か確かめる", "3: 経過時間が0以上か確かめる"],
  "引数": {"progress": "検査する経過"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "信頼度が有限でないか、0未満か1を超える、または経過時間が負"}
}
*/
void validate_progress(const Progress& progress);

/* {
  "責務": {"decide_stop": "現在の経過で探索を止めるべきか判定する"},
  "処理": ["1: 設定と経過を検査する", "2: ノード数が予算に達していれば NodeBudgetExhausted を返す", "3: 深さが上限に達していれば DepthLimitReached を返す", "4: 信頼度が閾値以上なら ConfidenceReached を返す", "5: max_time が指定され経過時間がそれ以上なら TimeLimitReached を返す", "6: いずれも満たさなければ Continue を返す"],
  "引数": {"config": "探索の設定", "progress": "現在の経過"},
  "戻り値": {"reason": "停止理由。止めない場合は Continue"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "設定または経過が契約を満たさない"},
  "補足": ["時間は最後に判定する。ノード数・深さ・信頼度だけで決まる停止は、経過時間に依らず同じ結果になる（#210）"]
}
*/
[[nodiscard]] StopReason decide_stop(const FamilyConfig& config, const Progress& progress);

/* {
  "責務": {"visit_share_confidence": "MCTS 系の信頼度として、最善の子の訪問数が全体に占める割合を返す"},
  "処理": ["1: 全体の訪問数が1以上か確かめる", "2: 最善の子の訪問数が全体以下か確かめる", "3: 割合を返す"],
  "引数": {"best_visits": "最善の子の訪問数", "total_visits": "子の訪問数の合計"},
  "戻り値": {"share": "0以上1以下の割合"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "全体の訪問数が0、または最善の子の訪問数が全体を超える"}
}
*/
[[nodiscard]] double visit_share_confidence(std::uint64_t best_visits, std::uint64_t total_visits);

/* {
  "責務": {"run_until_stop": "探索ファミリに共通の停止条件で、step を繰り返し実行して止める"},
  "処理": ["1: 設定を検査する", "2: 停止条件を判定し、止めるなら結果を返す", "3: step を1回実行して経過を検査する", "4: ノード数が増えていなければ拒否する（止まらない探索を防ぐ）", "5: 経過時間が減っていれば拒否する", "6: 経過を更新して2へ戻る"],
  "引数": {"config": "探索の設定", "step": "1反復分の探索を行う関数"},
  "戻り値": {"result": "停止理由・反復回数・停止時の経過"},
  "副作用": "step を呼び出した回数だけ探索が進む",
  "エラー": {"invalid_argument": "設定が不正、step が空、経過が不正、ノード数が増えない、または経過時間が減る"},
  "補足": ["予算は反復の前に判定するため、最後の反復で上限を超えることがある"]
}
*/
[[nodiscard]] StopResult run_until_stop(const FamilyConfig& config, const StepFunction& step);

/* {
  "責務": {"default_family_config": "探索ファミリの仮の共通設定を返す（#210。代表ゲームの baseline 後に置き換える）"},
  "処理": ["1: 探索ファミリごとに仮の計算予算・深さ・信頼度の閾値を選ぶ（#210）", "2: 選んだ設定が validate_config を満たすことを確かめる"],
  "引数": {"family": "探索ファミリ"},
  "戻り値": {"config": "その探索ファミリの仮の設定（#210）"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の探索ファミリ"},
  "補足": ["各数値は #210 の仮の値。退けた案と理由は設計書 SEARCH_FAMILY_V1 の既定値の節に書く"]
}
*/
[[nodiscard]] FamilyConfig default_family_config(SearchFamily family);

/* {
  "責務": {"family_technique_id": "探索ファミリを ai_technique の 'family.technique@version' 形式の識別子にする"},
  "処理": ["1: family を 'search'、technique を family_name の値として組み立てる", "2: 識別子が is_valid_technique_id を満たすか確かめる"],
  "引数": {"family": "探索ファミリ", "version": "手法の版（英数字・'.'・'_'・'-' のみ）"},
  "戻り値": {"id": "例: search.alpha_beta@1"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の探索ファミリ、または版の形式が不正"}
}
*/
[[nodiscard]] std::string family_technique_id(SearchFamily family, std::string_view version);

} // namespace kadoka::search_family
