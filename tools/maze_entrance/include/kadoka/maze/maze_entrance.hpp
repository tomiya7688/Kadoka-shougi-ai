#pragma once

/*
{
  "責務": [
    "迷宮の入口（#326）の着手選択を提供する。安全条件と勝勢条件の内側で、相手にとって判断が難しい手を選ぶ"
  ],
  "依存": [
    "kadoka_shogi_core（合法手・局面遷移・終局判定）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::maze {

/*
{
  "責務": {
    "ComplexityPredictor": "候補手の特徴量から非対称複雑性の予測値を出す線形モデルを表す（学習で得た重みを保持する）"
  },
  "処理": [
    "予測値は weights と特徴量の内積とする",
    "重みは fit_predictor の結果か、手動で指定した値を使う。選択中には変更しない"
  ],
  "フィールド": {
    "weights": "特徴量ごとの重み（順序は kFeatureCount の意味に従う）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct ComplexityPredictor {
    std::array<double, 4> weights{1.0, -1.0, 0.0,
                                  0.0}; // 初期値 #326: 相手の有力手数 - 自分の有力手数（固定の代理指標と同じ）
};

/*
{
  "責務": {
    "TrainingRecord": "学習用の一件（候補手の特徴量と、対局や試行で観測した非対称複雑性の目標値）を表す"
  },
  "フィールド": {
    "features": "特徴量 [相手の有力手数, 自分の有力手数, 2手先の評価, 応手数]",
    "target": "観測した目標値（例: 相手の実測探索負荷 - 自分の実測探索負荷）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct TrainingRecord {
    std::array<double, 4> features{};
    double target{0.0};
};

/*
{
  "責務": {
    "fit_predictor": "学習用の記録から、リッジ回帰の閉形式解で重みを求める。明示的に呼ばれた時だけ使う"
  },
  "処理": [
    "正規方程式 (XᵀX + ridge·I) w = Xᵀy を Gauss 消去法で解く",
    "記録が空、または行列が特異なら初期値の重みを返す"
  ],
  "引数": {
    "records": "学習用の記録",
    "ridge": "正則化の係数（0 以上）"
  },
  "戻り値": [
    "学習した予測器"
  ],
  "副作用": [
    "なし（選択処理からは呼ばれない）"
  ],
  "エラー": [
    "ridge が負か有限でない時は初期値の予測器を返す"
  ]
}
*/
ComplexityPredictor fit_predictor(const std::vector<TrainingRecord>& records, double ridge);

/*
{
  "責務": {
    "MazeObservation": "対局や試行で観測した一手の記録を表す。TrainingRecord の元になる（学習用データの入口）"
  },
  "フィールド": {
    "position": "手番側の局面（採った手を指す前）",
    "move": "採った手（局面の合法手であること）",
    "result": "最終結果を手番側の視点で表す（勝ち 1.0、引き分け 0.5、負け 0.0）。記録の生成では使わない",
    "played_value": "採った手の観測された評価（手番側の視点）。記録の生成では使わない",
    "opponent_nodes": "相手の実測探索負荷（nodes）",
    "self_nodes": "自分の実測探索負荷（nodes）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MazeObservation {
    shogi::Position position{};
    shogi::Move move{};
    double result{0.5};
    double played_value{0.0};
    double opponent_nodes{0.0};
    double self_nodes{0.0};
};

struct MazeConfig; // 後で定義する（build_* の引数で使う）

/*
{
  "責務": {
    "build_training_record": "一件の観測を、学習用の記録（特徴量と目標値）に変換する"
  },
  "処理": [
    "設定が無効、局面が終局、手が合法でない、または手後に詰まされる時は記録を作らない",
    "特徴量は選択と同じ定義（相手の有力手数、自分の有力手数、2手先の評価、応手数）で求める",
    "目標値は opponent_nodes - self_nodes とする"
  ],
  "引数": {
    "observation": "観測した一手",
    "config": "特徴量の計算に使う設定（plausible_band を使う）"
  },
  "戻り値": [
    "学習用の記録（作れなければ nullopt）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（作れない観測は nullopt で返す）"
  ]
}
*/
[[nodiscard]] std::optional<TrainingRecord> build_training_record(const MazeObservation& observation,
                                                                  const MazeConfig& config);

/*
{
  "責務": {
    "build_training_records": "観測の一覧を、決定的に学習用の記録の一覧へ変換する。fit_predictor にそのまま渡せる"
  },
  "処理": [
    "max_records が 0 か観測数以下なら、すべての観測を順に変換する",
    "観測数が max_records を超える時は、seed から作る固定の擬似乱数で部分集合を選ぶ。選んだ観測は元の順序を保つ",
    "各観測を build_training_record で変換し、作れなかった観測は除く"
  ],
  "引数": {
    "observations": "対局データの観測の一覧",
    "config": "特徴量の計算に使う設定",
    "max_records": "記録の上限（0 は上限なし）",
    "seed": "部分集合を選ぶ固定の seed（同じ入力と seed なら同じ結果）"
  },
  "戻り値": [
    "学習用の記録の一覧"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（作れない観測は除く）"
  ]
}
*/
[[nodiscard]] std::vector<TrainingRecord> build_training_records(const std::vector<MazeObservation>& observations,
                                                                 const MazeConfig& config, std::size_t max_records,
                                                                 std::uint64_t seed);

/*
{
  "責務": {
    "TimeControl": "持ち時間の区分（ultra-fast / fast / normal / long）を表す"
  },
  "処理": [
    "UltraFast: 検討する候補手の上限が最も小さい",
    "Long: 候補手の上限を設けない"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
enum class TimeControl : std::uint8_t {
    UltraFast,
    Fast,
    Normal,
    Long,
};

/*
{
  "責務": {
    "MazeVariant": "選択方式を表す。Full は非対称複雑性、PureSafeSelector は相手側の複雑性のみを使う"
  },
  "処理": [
    "Full: AsymmetricComplexity（相手の有力分岐数 - 自分の有力分岐数）で選ぶ",
    "PureSafeSelector: 安全な手の中で相手の有力分岐数だけで選ぶ（比較用）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
enum class MazeVariant : std::uint8_t {
    Full,
    PureSafeSelector,
};

/*
{
  "責務": {
    "MazeFailure": "迷宮の結果の失敗分類（#326 の failure taxonomy のうち本実装で判定できるもの）を表す"
  },
  "処理": [
    "None: 失敗として分類しない",
    "UnsoundComplexity: 選んだ手が最善の評価から許容幅を超えて落ちた（複雑だが悪い局面）",
    "ComplexityOverpay: 非対称複雑性が 0 以下で、複雑にしただけになった"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
enum class MazeFailure : std::uint8_t {
    None,
    UnsoundComplexity,
    ComplexityOverpay,
};

/*
{
  "責務": {
    "MazeConfig": "迷宮の入口の固定の規則（閾値と候補の上限）を表す。学習や自動更新による変更は行わない"
  },
  "フィールド": {
    "safety_loss_limit": "2手先の評価で許す材料の減少量（歩1枚=1）。超える手は除外する",
    "winning_threshold": "勝勢とみなす材料差（歩1枚=1）",
    "winning_floor": "勝勢のとき残すべき 2手先の評価の下限",
    "tolerance": "最善評価からこの幅以内の手を『十分強い手』とみなす",
    "plausible_band": "最善応手からこの幅以内の応手を有力な分岐とみなす",
    "max_candidates": "検討する候補手の上限。0 は上限なし",
    "variant": "選択方式"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MazeConfig {
    double safety_loss_limit{3.0}; // 初期値。#326 の閾値は実測後に定義する
    double winning_threshold{3.0}; // 初期値 #326
    double winning_floor{1.0};     // 初期値 #326
    double tolerance{1.0};         // 初期値 #326
    double plausible_band{1.0};    // 初期値 #326
    std::size_t max_candidates{0};
    MazeVariant variant{MazeVariant::Full};
    ComplexityPredictor predictor{}; // Full の選択に使う予測器（選択中は変更しない）
};

/*
{
  "責務": {
    "config_for_time_control": "持ち時間の区分に応じた固定設定を返す（候補手の上限だけを変える）"
  },
  "処理": [
    "UltraFast: 候補手8手まで、Fast: 16手、Normal: 32手、Long: 上限なし"
  ],
  "引数": {
    "time_control": "持ち時間の区分"
  },
  "戻り値": [
    "その区分の MazeConfig（既定値の他の項目は初期値のまま）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
MazeConfig config_for_time_control(TimeControl time_control);

/*
{
  "責務": {
    "ComplexityVector": "一つの候補手について、相手側と自分側の複雑性を別々に記録する"
  },
  "フィールド": {
    "opponent_plausible": "相手の有力応手数（最善応手から plausible_band 以内の応手数）",
    "self_plausible": "相手の最善応手の後の、自分の有力手数",
    "asymmetric": "opponent_plausible - self_plausible",
    "value": "2手先の材料差（自分の視点）。詰まされた手は -1000、詰ませた手は +1000",
    "worst_reply_index": "相手が最も良くなる応手の合法手内の番号（応手が無い時は -1）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct ComplexityVector {
    int opponent_plausible{0};
    int self_plausible{0};
    int asymmetric{0};
    double predicted{0.0}; // 予測器による非対称複雑性（Full の選択に使う）
    double value{0.0};
    int worst_reply_index{-1};
};

/*
{
  "責務": {
    "MazeTelemetry": "一回の選択の計測値（相手側・自分側の計算量の代理値を含む）を表す"
  },
  "フィールド": {
    "legal_moves": "合法手の総数",
    "candidates_examined": "検討した候補手の数（上限適用後）",
    "replies_examined": "2手先の評価で調べた応手の総数（自分側の計算量の代理値）",
    "rejected_self_mate": "手後に相手の1手で詰まされる手の数",
    "rejected_drop": "最善評価から安全幅を超えて落ちる手の数",
    "opponent_compute_proxy": "選んだ手の後の相手の有力応手数（相手側の計算量の代理値）",
    "self_compute_proxy": "選んだ手の後の自分の有力手数（自分側の計算量の代理値）",
    "exchange_rate_proxy": "opponent_compute_proxy / max(1, self_compute_proxy)。実測の nodes に置き換える前の代理値",
    "cache_hit": "MazeMemory から結果を返したか"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MazeTelemetry {
    std::size_t legal_moves{0};
    std::size_t candidates_examined{0};
    std::size_t replies_examined{0};
    std::size_t rejected_self_mate{0};
    std::size_t rejected_drop{0};
    int opponent_compute_proxy{0};
    int self_compute_proxy{0};
    double exchange_rate_proxy{0.0};
    bool cache_hit{false};
};

/*
{
  "責務": {
    "MazeResult": "迷宮の入口の一回の着手選択の結果を表す"
  },
  "フィールド": {
    "move": "選んだ手（合法手がなければ nullopt）",
    "chosen": "選んだ手の複雑性と評価",
    "best_value": "安全な候補の中の最善評価",
    "survival_fallback": "安全条件を満たす手が無く、評価の最も高い手を選んだか",
    "winning_envelope_applied": "勝勢の条件で候補を絞ったか",
    "stop_reason": "手が無い理由（手があれば空）",
    "failure": "本実装で判定できる失敗分類",
    "telemetry": "計測値"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MazeResult {
    std::optional<shogi::Move> move{};
    ComplexityVector chosen{};
    double best_value{0.0};
    bool survival_fallback{false};
    bool winning_envelope_applied{false};
    std::string stop_reason{};
    MazeFailure failure{MazeFailure::None};
    MazeTelemetry telemetry{};
};

/*
{
  "責務": {
    "MazeMemory": "同じ局面の選択結果を保存し、次の同一局面で再計算しないための記憶を表す"
  },
  "フィールド": {
    "entries": "局面の SFEN から選択結果への対応"
  },
  "副作用": [
    "store で entries に追加される"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct MazeMemory {
    std::unordered_map<std::string, MazeResult> entries{};
};

/*
{
  "責務": {
    "validate_maze_config": "設定値が有限かつ範囲内かを検査する"
  },
  "処理": [
    "safety_loss_limit・winning_threshold・tolerance・plausible_band は 0 以上の有限値であることを確かめる",
    "winning_floor は有限値であることを確かめる"
  ],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": [
    "true なら有効、false なら無効"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし（無効な値は false で返す）"
  ]
}
*/
[[nodiscard]] bool validate_maze_config(const MazeConfig& config);

/*
{
  "責務": {
    "material_diff": "局面の材料差（指定した色の視点。持駒を含む。歩=1）を返す"
  },
  "処理": [
    "盤上の駒と持駒の価値を、指定した色の合計から相手の合計を引く"
  ],
  "引数": {
    "position": "評価する局面",
    "color": "視点の色"
  },
  "戻り値": [
    "材料差（正なら指定した色が多い）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] double material_diff(const shogi::Position& position, shogi::Color color);

/*
{
  "責務": {
    "choose_maze_move": "迷宮の入口の着手を選ぶ。安全条件と勝勢条件を満たす手のうち、設定の方式で最も迷宮になる手を選ぶ"
  },
  "処理": [
    "合法手を取り、上限を超える候補は取り味の手を先に残して切る",
    "手後の相手の応手から、相手が最も良くなる応手の評価（2手先）を求める。手後に詰まされる手は除外する",
    "最善評価から安全幅を超えて落ちる手を除外し、勝勢では勝勢の下限を下回る手を除外する",
    "残った手の中の、最善評価から tolerance 以内の手で、方式に従う非対称複雑性が最大の手を選ぶ"
  ],
  "引数": {
    "position": "手番側の局面",
    "config": "固定の規則",
    "memory": "同一局面の結果を再利用する記憶（nullptr なら使わない）"
  },
  "戻り値": [
    "選択結果（手が無い時は stop_reason を持つ）"
  ],
  "副作用": [
    "memory が non-null なら、新しい結果を memory に追加する"
  ],
  "エラー": [
    "config が無効なら stop_reason に invalid_config を入れて返す"
  ]
}
*/
[[nodiscard]] MazeResult choose_maze_move(const shogi::Position& position, const MazeConfig& config,
                                          MazeMemory* memory = nullptr);

/*
{
  "責務": {
    "classify_failure": "選択結果を失敗分類する（本実装で判定できるものだけ）"
  },
  "処理": [
    "手が無ければ None",
    "選んだ手の評価が最善から tolerance を超えて低ければ UnsoundComplexity",
    "Full の非対称複雑性が 0 以下なら ComplexityOverpay"
  ],
  "引数": {
    "result": "選択結果",
    "config": "選択時に使った設定"
  },
  "戻り値": [
    "失敗分類"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] MazeFailure classify_failure(const MazeResult& result, const MazeConfig& config);

} // namespace kadoka::maze
