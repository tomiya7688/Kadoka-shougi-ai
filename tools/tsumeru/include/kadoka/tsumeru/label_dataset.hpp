#pragma once

/* {
  "責務": { "専用教師データ（#194）": "詰み証明の結果から正・負・未確定のラベルと根拠を作り、対局単位で再現可能に分割し、検証の失敗を収集する" },
  "依存": ["mate_proof.hpp（証明と再検証）"],
  "補足": [
    "負のラベルは王手限定の探索で N 手以内の詰みが無いことを意味する。一般の不詰ではない",
    "未確定（循環・予算切れ）は負にも正にもしない",
    "学習の recipe と dataset_registry への登録は未実施（doc/ai/tsumeru_yatsu/ に記録）"
  ]
} */

#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "TsumeLabel": "局面の教師ラベルを表す" },
  "値": {
    "Positive": "攻め側の N 手以内の詰みが証明され、再検証も通った",
    "Negative": "王手限定の探索で N 手以内の詰みが無いと判定された",
    "Unknown": "循環・予算切れ等で確定できなかった"
  }
} */
enum class TsumeLabel : std::uint8_t {
    Positive,
    Negative,
    Unknown,
};

/* {
  "責務": { "VerificationState": "証明の再検証の結果を表す" },
  "値": {
    "NotApplicable": "証明が無い（負・未確定のラベル）",
    "Verified": "証明木の再検証が通った",
    "Failed": "証明木の再検証が失敗した（誤判定の候補として収集する）"
  }
} */
enum class VerificationState : std::uint8_t {
    NotApplicable,
    Verified,
    Failed,
};

/* {
  "責務": { "LabelRecord": "1局面の教師データ（局面・対局ID・出自・ラベル・根拠）を保持する" },
  "フィールド": {
    "sfen": "局面（手番を含む SFEN）",
    "game_id": "対局 ID。分割の単位",
    "provenance": "出自（生成元の名前や版）",
    "label": "ラベル",
    "mate_moves": "判定に使った攻め側の手数 N",
    "proof_nodes": "証明に展開した局面の数",
    "verification": "再検証の状態",
    "proof_tree": "Positive のときだけ、証明木を serialize_mate_proof で書いた文字列（それ以外は空）"
  }
} */
struct LabelRecord {
    std::string sfen{};
    std::string game_id{};
    std::string provenance{};
    TsumeLabel label = TsumeLabel::Unknown;
    unsigned mate_moves = 0;
    std::uint64_t proof_nodes = 0;
    VerificationState verification = VerificationState::NotApplicable;
    std::string proof_tree{};
};

/* {
  "責務": { "serialize_mate_proof": "証明木を1行の文字列にする（#194 の証明木の記録）" },
  "処理": [
    "節は 攻め側の手(USI) に続けて ( 防御応手(USI):子の節 を , で区切ったもの ) と書く",
    "防御側に応手が無い節（詰み）は空の括弧 () と書く"
  ],
  "引数": { "proof": "記録する証明木" },
  "戻り値": { "text": "証明木の文字列" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string serialize_mate_proof(const MateProof& proof);

/* {
  "責務": { "parse_mate_proof": "serialize_mate_proof の文字列を証明木に戻す（局面は根の手番の局面）" },
  "処理": [
    "各節の手を、その節の局面の合法手として USI から読む",
    "形式が崩れていれば失敗を返す（証明木の内容の正しさは verify_mate_proof で別に確かめる）"
  ],
  "引数": {
    "root": "根の局面（攻め側の手番）",
    "text": "serialize_mate_proof の文字列"
  },
  "戻り値": { "proof": "読めた証明木。形式が崩れていれば空" },
  "副作用": "なし",
  "エラー": "なし（形式の誤りは空で返す）"
} */
[[nodiscard]] std::optional<MateProof> parse_mate_proof(const shogi::Position& root, std::string_view text);

/* {
  "責務": { "DatasetSplit": "対局単位で分けた学習・検証・テストの教師データを保持する" },
  "フィールド": { "train": "学習", "valid": "検証", "test": "テスト" }
} */
struct DatasetSplit {
    std::vector<LabelRecord> train{};
    std::vector<LabelRecord> valid{};
    std::vector<LabelRecord> test{};
};

/* {
  "責務": { "label_position": "局面を証明して1件の教師データを作る" },
  "処理": [
    "prove_mate_in で N 手以内の詰みを調べる",
    "証明できたら証明木を再検証し、通ればラベル Positive、失敗なら Unknown と Failed を付ける",
    "不詰なら Negative、それ以外は Unknown にする"
  ],
  "引数": {
    "position": "攻め側の手番の局面",
    "mate_moves": "攻め側の手数 N（1以上）",
    "budget": "証明のノード上限",
    "game_id": "対局 ID",
    "provenance": "出自"
  },
  "戻り値": { "record": "教師データ1件" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、または予算が 0" }
} */
[[nodiscard]] LabelRecord label_position(const shogi::Position& position, unsigned mate_moves,
                                         const ProofBudget& budget, std::string game_id, std::string provenance);

/* {
  "責務": { "split_by_game": "対局 ID の番号で、同じ対局の局面を同じ分割へ入れる" },
  "処理": [
    "対局 ID と seed から FNV-1a と混合で番号を作る",
    "番号を 10 で割った余りが 0 から 7 なら学習、8 なら検証、9 ならテスト"
  ],
  "引数": {
    "records": "教師データ",
    "seed": "分割の seed（同じ seed なら同じ分割）"
  },
  "戻り値": { "split": "学習・検証・テストの分割" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] DatasetSplit split_by_game(const std::vector<LabelRecord>& records, std::uint64_t seed);

/* {
  "責務": { "collect_verification_failures": "再検証に失敗した教師データを誤判定の候補として集める" },
  "引数": { "records": "教師データ" },
  "戻り値": { "failures": "verification が Failed の記録（元の順）" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::vector<LabelRecord> collect_verification_failures(const std::vector<LabelRecord>& records);

} // namespace kadoka::tsumeru
