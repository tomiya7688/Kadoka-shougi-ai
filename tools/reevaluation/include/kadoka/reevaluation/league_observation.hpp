#pragma once

#include "kadoka/reevaluation/weight_tuning.hpp"

#include <string>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "リーグ対局の勝敗TSVから、根拠ごとの対局数と負け数を集計して観測の一覧を組み立てる",
  "処理": [
    "1: 1行目が固定の列名ヘッダと完全一致するか確かめる（#212 の列順は下の定義に従う）",
    "2: 空行を読み飛ばし、各行を9列に分ける",
    "3: 信頼度・uncertainty・不一致・根拠数を有限の数値として読む。不一致の列が空なら未提供（nullopt）とする",
    "4: outcome が win か loss かを確かめ、対局数を1増やす（loss なら負け数も1増やす）",
    "5: SampleKey と根拠の全項目が同じ行をひとまとめにし、対局数と負け数を集計する",
    "6: 集計した各観測の SampleKey と根拠を検証し、キーの辞書順で返す"
  ],
  "引数": {
    "tsv": "1行目を列名ヘッダ、2行目以降を1対局1行とするTSV本文。改行はLFまたはCRLF"
  },
  "戻り値": "根拠ごとに集計したリーグ観測の一覧。データ行が無い場合は空の一覧",
  "副作用": "なし",
  "エラー": "ヘッダ不一致、列数不一致、数値の解釈失敗、outcome が win/loss 以外、検証に失敗した観測があればstd::invalid_argument。空の文字列（ヘッダが無い入力）も拒否する"
} */
std::vector<LeagueReevaluationObservation> build_league_observations_from_tsv(const std::string& tsv);

} /* namespace kadoka::reevaluation */
