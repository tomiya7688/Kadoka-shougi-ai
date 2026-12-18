#include "kadoka/tsumeru/label_dataset.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cstddef>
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
            record.proof_tree = serialize_mate_proof(*result.proof);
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
  "責務": { "serialize_node": "証明木の1節を文字列にする（再帰）" },
  "処理": ["攻め側の手を書き、( の中に 防御応手:子の節 を , で並べる"],
  "引数": { "node": "節" },
  "戻り値": { "text": "節の文字列" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string serialize_node(const MateProof& node) {
    std::string text = shogi::move_to_usi(node.attacker_move) + "(";
    for (std::size_t index = 0; index < node.branches.size(); ++index) {
        if (index != 0) {
            text += ",";
        }
        text +=
            shogi::move_to_usi(node.branches[index].defender_move) + ":" + serialize_node(node.branches[index].next);
    }
    return text + ")";
}

/* {
  "責務": { "ParseCursor": "文字列の読み取り位置を保持する" },
  "フィールド": { "text": "読む文字列", "index": "次に読む位置" }
} */
struct ParseCursor {
    std::string_view text{};
    std::size_t index = 0;
};

/* {
  "責務": { "read_until": "区切り文字の直前までの文字列を読み、区切り文字を読み飛ばす" },
  "引数": { "cursor": "読み取り位置", "delimiter": "区切り文字" },
  "戻り値": { "token": "読んだ文字列。区切りが無ければ空を返す" },
  "副作用": "cursor.index を進める",
  "エラー": "なし"
} */
std::string read_until(ParseCursor& cursor, const char delimiter) {
    const std::size_t end = cursor.text.find(delimiter, cursor.index);
    if (end == std::string_view::npos) {
        return "";
    }
    std::string token(cursor.text.substr(cursor.index, end - cursor.index));
    cursor.index = end + 1;
    return token;
}

/* {
  "責務": { "parse_node": "文字列から証明木の1節を読む（再帰）" },
  "処理": [
    "攻め側の手を、局面の合法手として USI から読む",
    "( から ) までの防御応手と子の節を読む"
  ],
  "引数": { "position": "節の局面（攻め側の手番）", "cursor": "読み取り位置" },
  "戻り値": { "node": "読めた節。形式が崩れていれば空" },
  "副作用": "cursor.index を進める",
  "エラー": "なし"
} */
std::optional<MateProof> parse_node(const shogi::Position& position, ParseCursor& cursor) {
    const std::string attacker_text = read_until(cursor, '(');
    const std::optional<shogi::Move> attacker = shogi::move_from_usi(position, attacker_text);
    if (!attacker.has_value()) {
        return std::nullopt;
    }
    MateProof node{*attacker, {}};
    const shogi::Position after = position.after_move(*attacker);
    while (cursor.index < cursor.text.size() && cursor.text[cursor.index] != ')') {
        const std::string reply_text = read_until(cursor, ':');
        const std::optional<shogi::Move> reply = shogi::move_from_usi(after, reply_text);
        if (!reply.has_value()) {
            return std::nullopt;
        }
        std::optional<MateProof> next = parse_node(after.after_move(*reply), cursor);
        if (!next.has_value()) {
            return std::nullopt;
        }
        node.branches.push_back(DefenseBranch{*reply, std::move(*next)});
        if (cursor.index < cursor.text.size() && cursor.text[cursor.index] == ',') {
            ++cursor.index;
        }
    }
    if (cursor.index >= cursor.text.size()) {
        return std::nullopt;
    }
    ++cursor.index;
    return node;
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

/* {
  "責務": { "serialize_mate_proof": "証明木を1行の文字列にする（#194 の証明木の記録）" },
  "処理": ["根の節から serialize_node で書く"],
  "引数": { "proof": "記録する証明木" },
  "戻り値": { "text": "証明木の文字列" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string serialize_mate_proof(const MateProof& proof) {
    return serialize_node(proof);
}

/* {
  "責務": { "parse_mate_proof": "serialize_mate_proof の文字列を証明木に戻す（局面は根の手番の局面）" },
  "処理": [
    "根の節を parse_node で読む",
    "最後まで読み切れなければ空を返す"
  ],
  "引数": {
    "root": "根の局面（攻め側の手番）",
    "text": "serialize_mate_proof の文字列"
  },
  "戻り値": { "proof": "読めた証明木。形式が崩れていれば空" },
  "副作用": "なし",
  "エラー": "なし（形式の誤りは空で返す）"
} */
std::optional<MateProof> parse_mate_proof(const shogi::Position& root, std::string_view text) {
    ParseCursor cursor{text, 0};
    std::optional<MateProof> proof = parse_node(root, cursor);
    if (!proof.has_value() || cursor.index != text.size()) {
        return std::nullopt;
    }
    return proof;
}

} // namespace kadoka::tsumeru
