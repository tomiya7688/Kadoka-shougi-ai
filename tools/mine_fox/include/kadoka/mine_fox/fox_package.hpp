#pragma once

#include "kadoka/mine_fox/fox_engine.hpp"

#include <filesystem>
#include <iosfwd>
#include <string>
#include <string_view>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "save_checkpoint_file": "store の checkpoint をファイルへ保存する" },
  "処理": ["同じディレクトリの一時ファイル（path に .tmp を付けた名前）へ書き、改名で置き換える"],
  "引数": { "store": "保存する経験表", "path": "保存先" },
  "副作用": { "path": "作成または置換される" },
  "エラー": { "std::runtime_error": "書き込みか改名に失敗した" }
}
*/
void save_checkpoint_file(const ExperienceStore& store, const std::filesystem::path& path);

/*
{
  "責務": { "load_checkpoint_file": "checkpoint ファイルを検証して store へ復元する" },
  "引数": { "path": "読み込むファイル" },
  "戻り値": { "store": "復元した経験表" },
  "エラー": { "std::runtime_error": "ファイルを開けないか読めない", "std::invalid_argument": "内容が壊れている" }
}
*/
[[nodiscard]] ExperienceStore load_checkpoint_file(const std::filesystem::path& path);

/*
{
  "責務": { "decide_player_action": "Player API の観測 JSON を受け、行動 JSON を返す" },
  "処理": [
    "観測の SFEN だけから局面を作り、コンに1手を選ばせる",
    "手を返せない終局局面では resign を返す"
  ],
  "引数": { "engine": "コンの Engine", "observation_json": "serialize_player_observation の形式" },
  "戻り値": { "action_json": "serialize_player_action の形式" },
  "副作用": { "engine": "乱数列と last_trace が更新される" },
  "エラー": { "std::invalid_argument": "観測 JSON か SFEN が不正" }
}
*/
[[nodiscard]] std::string decide_player_action(FoxEngine& engine, std::string_view observation_json);

/*
{
  "責務": { "serve_process_protocol": "Runtime の外部プロセス backend の行プロトコルで着手を返し続ける" },
  "処理": [
    "request 行から end 行までを1依頼として読む",
    "sfen 行の局面でコンに選ばせ、result・move か action・score_cp・nodes・depth・info・end を書く",
    "持将棋の合意の問い合わせ（interaction mutual_impasse_offer）には decline を返す",
    "着手を選んだ依頼ごとに、trace の出力先があれば trace の JSON を1行書く"
  ],
  "引数": {
    "input": "依頼の入力", "output": "応答の出力", "engine": "コンの Engine",
    "trace": "trace の出力先。null なら出力しない"
  },
  "戻り値": { "handled": "応答した依頼の数。入力の終端で戻る" },
  "副作用": { "engine": "乱数列と last_trace が更新される", "output": "応答ごとに flush する" },
  "エラー": { "std::invalid_argument": "request の番号、sfen、end のどれかが欠けるか不正" }
}
*/
std::size_t serve_process_protocol(std::istream& input, std::ostream& output, FoxEngine& engine,
                                   std::ostream* trace = nullptr);

} // namespace kadoka::shogi::mine_fox
