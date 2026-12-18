#include "kadoka/tsumeru/label_dataset.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::tsumeru {

namespace {

/* {
  "責務": { "game_bucket": "対局 ID と seed から 0 から 9 の番号を決める（分割の単位）" },
  "処理": ["seed を混ぜた FNV-1a の初期値で対局 ID のハッシュを求め、混合してから 10 で割った余りを返す"],
  "引数": {
    "game_id": "対局 ID",
    "seed": "分割の seed"
  },
  "戻り値": { "bucket": "0 から 9 の番号" },
  "副作用": "なし",
  "エラー": "なし"
} */
unsigned game_bucket(const std::string& game_id, const std::uint64_t seed) {
    std::uint64_t hash = 1469598103934665603ULL ^ seed;
    for (const unsigned char byte : game_id) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    hash ^= hash >> 33U;
    hash *= 0xFF51AFD7ED558CCDULL;
    hash ^= hash >> 33U;
    return static_cast<unsigned>(hash % 10U);
}

} // namespace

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
LabelRecord label_position(const shogi::Position& position, const unsigned mate_moves, const ProofBudget& budget,
                           std::string game_id, std::string provenance) {
    const MateSearchResult result = prove_mate_in(position, mate_moves, budget);
    LabelRecord record;
    record.sfen = position.to_sfen();
    record.game_id = std::move(game_id);
    record.provenance = std::move(provenance);
    record.mate_moves = mate_moves;
    record.proof_nodes = result.nodes;

    if (result.status == ProofStatus::Proved) {
        if (result.proof && verify_mate_proof(position, *result.proof, mate_moves)) {
            record.label = TsumeLabel::Positive;
            record.verification = VerificationState::Verified;
        } else {
            record.label = TsumeLabel::Unknown;
            record.verification = VerificationState::Failed;
        }
    } else if (result.status == ProofStatus::NoMateWithinDepth) {
        record.label = TsumeLabel::Negative;
    } else {
        record.label = TsumeLabel::Unknown;
    }
    return record;
}

/* {
  "責務": { "split_by_game": "対局 ID の番号で、同じ対局の局面を同じ分割へ入れる" },
  "処理": [
    "対局 ID と seed から番号を作る",
    "番号が 0 から 7 なら学習、8 なら検証、9 ならテスト"
  ],
  "引数": {
    "records": "教師データ",
    "seed": "分割の seed（同じ seed なら同じ分割）"
  },
  "戻り値": { "split": "学習・検証・テストの分割" },
  "副作用": "なし",
  "エラー": "なし"
} */
DatasetSplit split_by_game(const std::vector<LabelRecord>& records, const std::uint64_t seed) {
    DatasetSplit split;
    for (const LabelRecord& record : records) {
        const unsigned bucket = game_bucket(record.game_id, seed);
        if (bucket <= 7U) {
            split.train.push_back(record);
        } else if (bucket == 8U) {
            split.valid.push_back(record);
        } else {
            split.test.push_back(record);
        }
    }
    return split;
}

/* {
  "責務": { "collect_verification_failures": "再検証に失敗した教師データを誤判定の候補として集める" },
  "引数": { "records": "教師データ" },
  "戻り値": { "failures": "verification が Failed の記録（元の順）" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<LabelRecord> collect_verification_failures(const std::vector<LabelRecord>& records) {
    std::vector<LabelRecord> failures;
    for (const LabelRecord& record : records) {
        if (record.verification == VerificationState::Failed) {
            failures.push_back(record);
        }
    }
    return failures;
}

} // namespace kadoka::tsumeru
