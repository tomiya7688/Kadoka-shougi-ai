#pragma once

/*
{
  "責務": { "yunomi_kobato": "湯のみコウモリの対局ロジック: 経路つきの局面と学習済みモデルで候補手を選び、無ければ αβ 探索へ退く（#57）" },
  "依存": ["kadoka_shogi_path_evaluator（候補評価）", "kadoka_shogi_alpha_beta（退避の探索）", "kadoka_shogi_core（合法手・局面）"]
}
*/

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/path_evaluator/path_evaluator.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::yunomi_kobato {

/*
{
  "責務": { "YunomiState": "対局中の局面・経路・学習済みモデル・探索の深さを保持する" },
  "フィールド": {
    "position": "現在の局面",
    "history": "初期局面からの経路（PathHistory）。position コマンドの moves で更新する",
    "evaluator": "学習済みモデルの評価器。SampleFile を読んでいない時は null（未学習）",
    "max_depth": "αβ 探索の最大の深さ（1以上）。既定は 3",
    "multipv": "MultiPV の値（1以上）。2 以上なら go の時に候補手を info multipv で列挙する（開始局面の多様化用）"
  },
  "副作用": { "なし": "" }
}
*/
struct YunomiState {
    shogi::Position position = shogi::Position::startpos();
    std::unique_ptr<shogi::ai_package::FullMovePathHistory> history;
    std::unique_ptr<path_evaluator::PathAwareEvaluator> evaluator;
    int max_depth = 3;
    int multipv = 1;
};

/*
{
  "責務": { "BestMove": "選んだ手と、その理由（使った情報源）を組にする" },
  "フィールド": {
    "usi": "選んだ手のUSI表記（手が無ければ resign）",
    "source": "情報源の名前。学習済みモデルの情報源（trainer_history など）か、退避の alpha_beta"
  }
}
*/
struct BestMove {
    std::string usi{};
    std::string source{};
};

/*
{
  "責務": { "make_initial_state": "平手の開始局面と空の経路で、未学習の状態を作る" },
  "処理": ["startpos を局面にする", "その SFEN を初期局面とする経路を作る", "モデル無しの状態にする"],
  "引数": {},
  "戻り値": { "state": "初期状態" },
  "副作用": { "なし": "" }
}
*/
YunomiState make_initial_state();

/*
{
  "責務": { "apply_position": "position コマンドの局面と指し手列から、局面と経路を作り直す" },
  "処理": ["startpos か sfen の初期局面を作る", "moves の各手を合法性つきで適用し、経路に記録する", "途中で失敗したら状態を変えない"],
  "引数": {
    "state": "局面と経路の作成結果を書き込む対象",
    "tokens": "position コマンドの語の列（先頭は position）"
  },
  "戻り値": { "ok": "作れたら true。失敗時は false" },
  "副作用": { "state": "成功時だけ局面と経路を置き換える", "標準エラー": "不正な指定の理由を書く" },
  "エラー": { "不正な形式・不正な手": "false を返す（例外は投げない）" }
}
*/
bool apply_position(YunomiState& state, const std::vector<std::string>& tokens);

/*
{
  "責務": { "load_model": "経路つき sample の JSON Lines からモデルを作り、評価器を置き換える" },
  "処理": ["同じ sample を経路つき（history_aware）と局面のみ（position_only）の TrainerV1 へ読み込む", "両方を情報源にした評価器を作る", "成功時だけ state の評価器を置き換える"],
  "引数": {
    "state": "評価器を置き換える対象",
    "path": "sample の JSON Lines ファイル"
  },
  "戻り値": {},
  "副作用": { "state": "成功時だけ評価器を置き換える" },
  "エラー": {
    "std::runtime_error": "ファイルを開けない場合",
    "std::invalid_argument": "行の内容が不正な場合（state は変えない）"
  }
}
*/
void load_model(YunomiState& state, const std::string& path);

/*
{
  "責務": { "legal_usi_moves": "現在の局面の合法手を USI 表記の列にする" },
  "処理": ["generate_legal_moves で合法手を作る", "各手を USI の文字列にする"],
  "引数": { "state": "局面（変更しない）" },
  "戻り値": { "moves": "合法手の USI 表記（生成順）" },
  "副作用": { "なし": "" }
}
*/
std::vector<std::string> legal_usi_moves(const YunomiState& state);

/*
{
  "責務": { "choose_bestmove": "現在の局面の候補手から、学習済みモデルまたは αβ 探索で1手を選ぶ" },
  "処理": [
    "合法手を USI の列にする。無ければ resign",
    "評価器があり、経路の統計が使える（source が empty でない）なら、評価値の最も高い手を選ぶ",
    "それ以外は αβ 探索で最善手を選ぶ（未学習の時の退避）"
  ],
  "引数": {
    "state": "局面・経路・評価器（変更しない）",
    "node_limit": "αβ 探索のノード数の上限（1以上）",
    "time_limit_ms": "1 手の思考時間（ミリ秒）。無ければ時間制限なし"
  },
  "戻り値": { "move": "選んだ手と情報源" },
  "副作用": { "なし": "" },
  "エラー": { "探索の設定が不正": "std::invalid_argument（呼び出し側で報告する）" }
}
*/
BestMove choose_bestmove(const YunomiState& state, std::int64_t node_limit, std::optional<std::int64_t> time_limit_ms);

} // namespace kadoka::yunomi_kobato
