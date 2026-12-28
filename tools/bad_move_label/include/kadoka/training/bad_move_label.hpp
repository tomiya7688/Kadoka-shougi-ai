#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::training {

// {
//   責務: [BadMoveCandidateInput: 1局面と次の手の結果から悪手候補を判定するための入力を表す],
//   フィールド: [game_id: 対局の識別子] [ply: 手数] [eval_before_cp: 着手前の評価値（手番側の向きでcp）]
//   [eval_after_cp: 着手後の評価値（同じ向き）] [material_loss: 駒損量] [king_safety_drop_cp: 玉の安全度の低下量（cp）]
//   [confidence: 信頼度（0以上1以下）] [provenance: 由来の記録]
//   [judge_id: 判定元の識別子（空不可）] [judge_version: 判定元のバージョン（空不可）]
// }
struct BadMoveCandidateInput {
    std::string game_id;
    std::uint64_t ply = 0;
    double eval_before_cp = 0.0;
    double eval_after_cp = 0.0;
    double material_loss = 0.0;
    double king_safety_drop_cp = 0.0;
    double confidence = 0.0;
    std::string provenance;
    std::string judge_id;
    std::string judge_version;
};

// {
//   責務: [BadMoveThresholds: 悪手候補とみなす各条件の閾値を表す],
//   フィールド: [eval_drop_threshold_cp: 評価の急落の閾値（cp）] [material_loss_threshold: 駒損の閾値]
//   [king_safety_drop_threshold_cp: 玉の安全度低下の閾値（cp）]
//   補足: [既定値は設計上の仮の値で、実測で調整する（#52）。深刻度の比率の割り算にも同じ値を使う]
// }
struct BadMoveThresholds {
    double eval_drop_threshold_cp = 300.0;        // 仮の値: #52
    double material_loss_threshold = 1.0;         // 仮の値: #52
    double king_safety_drop_threshold_cp = 200.0; // 仮の値: #52
};

// {
//   責務: [BadMoveLabel: 悪手候補として採用された局面の教師候補を表す],
//   フィールド: [game_id: 対局の識別子] [ply: 手数] [reasons: 候補になった条件の集合（"eval_drop" / "material_loss" / "king_safety_drop"）]
//   [severity: 深刻度（有限、0以上1未満）。比率 r（各条件の大きさを閾値で割った値の最大）から r / (1 + r) で求める。候補の境界 r = 1 で 0.5]
//   [confidence: 入力の信頼度をそのまま引き継いだ値（深刻度には使わない）] [provenance: 入力の由来をそのまま引き継いだ値]
//   [judge_id: 判定元の識別子] [judge_version: 判定元のバージョン]
//   [eval_drop_cp: 評価の急落量の事実値（eval_before_cp - eval_after_cp。改善は負のまま）]
//   [material_loss: 入力の駒損量] [king_safety_drop_cp: 入力の玉の安全度の低下量（cp）]
//   補足: [閾値が0の条件は、大きさが正なら比率1、0なら比率0とする]
// }
struct BadMoveLabel {
    std::string game_id;
    std::uint64_t ply = 0;
    std::vector<std::string> reasons;
    double severity = 0.0;
    double confidence = 0.0;
    std::string provenance;
    std::string judge_id;
    std::string judge_version;
    double eval_drop_cp = 0.0;
    double material_loss = 0.0;
    double king_safety_drop_cp = 0.0;
};

// {
//   責務: [validate_thresholds: 閾値が悪手判定に使える値か検査する],
//   処理: [1: 各閾値が負でないことを確認する 2: 各閾値が有限であることを確認する 3: 問題なければ入力をそのまま返す],
//   引数: [thresholds: 検査する閾値],
//   戻り値: [BadMoveThresholds: 検査を通った閾値（入力と同じ値）],
//   エラー: [std::invalid_argument: 閾値が負または非有限の場合]
// }
BadMoveThresholds validate_thresholds(const BadMoveThresholds& thresholds);

// {
//   責務: [load_bad_move_thresholds_from_json: JSON文字列の設定から悪手判定の閾値を読み込み、検査する],
//   処理: [1: JSONとして解析する（既定の上限を超える入力は拒否する） 2: トップレベルがオブジェクトであることを確認する 3: 3つの閾値のキーだけを含み、重複・欠落がないことを確認する 4: 各値が数値であることを確認し、数値として変換する 5: validate_thresholds で負・非有限を拒否する],
//   引数: [text: 設定のJSON文字列。形式は {"eval_drop_threshold_cp": 数値, "material_loss_threshold": 数値, "king_safety_drop_threshold_cp": 数値} で、3つのキーをすべて必須とする],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::invalid_argument: JSONの構文違反、キーの欠落・余分なキー、数値でない値、または閾値が負・非有限の場合]
//   補足: [既定値（仮の値: #52）は読み込みに使わない。欠落したキーを既定値で補うと、仮の値が黙って適用されるため]
// }
BadMoveThresholds load_bad_move_thresholds_from_json(std::string_view text);

// {
//   責務: [load_bad_move_thresholds_from_file: 設定ファイルを読み、悪手判定の閾値を読み込む],
//   処理: [1: ファイルをバイナリとして開く 2: 全文を読む 3: load_bad_move_thresholds_from_json で解析・検査する],
//   引数: [path: 設定ファイル（JSON）のパス],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::runtime_error: ファイルを開けない・読めない場合] [std::invalid_argument: 内容が load_bad_move_thresholds_from_json の条件に違反する場合]
// }
BadMoveThresholds load_bad_move_thresholds_from_file(const std::string& path);

// {
//   責務: [generate_bad_move_labels: 悪手候補の入力から教師候補を生成する],
//   処理: [1: 閾値を検査する 2: 全入力について、数値・信頼度・判定元（judge_id と judge_version が空でないこと）を検査する 3: 評価の急落量（eval_before_cp - eval_after_cp）・駒損・玉の安全度低下のいずれかが閾値以上の入力だけを、該当条件を全て reasons に入れ、急落量・駒損・玉の安全度低下の事実値を持たせてラベル化する 4: 候補ごとに比率 r を求める（急落量・駒損・玉の安全度低下の各値を0未満は0とし、閾値で割った値の最大。打ち切りはしない。閾値が0の時は値が正なら1、0なら0）し、深刻度を r / (1 + r) とする 5: 入力順を保つ],
//   引数: [inputs: 悪手候補の入力一覧] [thresholds: 悪手判定の閾値],
//   戻り値: [std::vector<BadMoveLabel>: 候補になった局面のラベル一覧（入力順）],
//   エラー: [std::invalid_argument: 閾値が負または非有限、数値が非有限、信頼度が有限かつ[0,1]の範囲外、または判定元の識別子・バージョンが空の場合]
// }
std::vector<BadMoveLabel> generate_bad_move_labels(const std::vector<BadMoveCandidateInput>& inputs,
                                                   const BadMoveThresholds& thresholds);

} // namespace kadoka::shogi::training
