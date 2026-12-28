#pragma once

// Core の合法手・王手・千日手判定を、詰み証明探索の節点供給元に載せる。
// 依存: kadoka_shogi_tsume（探索）と kadoka_shogi_core（合法手・王手・千日手）

#include "kadoka/position.hpp"
#include "kadoka/tsume/tsume_search.hpp"

#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tsume {

/*
{
  "責務": { "CoreProof": "Core の指し手で表した証明木の1節点" },
  "フィールド": {
    "move": "親の局面から指した手（根では使わない）",
    "children": "子の列（攻め側は採用した1手、受け側は全合法応手）"
  }
}
*/
struct CoreProof {
    kadoka::shogi::Move move{};
    std::vector<CoreProof> children;
};

/*
{
  "責務": { "CoreGraphSource": "Core の局面から、経路ごとの節点を必要な時に作る。根の手番が攻め側" },
  "処理": [
    "攻め側の節点は合法手のうち王手だけを辺にする（逆王手の局面でも Core の合法手なので回避と王手を同時に満たす）",
    "受け側の節点は合駒を含む全ての合法手を辺にする（打ち歩詰めは Core の合法手生成が除く）",
    "千日手の裁定が出る局面は kRuleEnd、裁定前の反復は kRepetition で打ち切る"
  ],
  "フィールド": {
    "earlier_keys_": "根より前の対局局面の識別文字列",
    "records_": "節点の記録（参照を保つため deque）"
  }
}
*/
class CoreGraphSource final : public GraphSource {
  public:
    /*
    {
      "責務": { "CoreGraphSource": "対局履歴を受け取り、根の節点を用意する" },
      "引数": { "history": "初期局面から根までの局面（時系列。末尾が根）。詰将棋の局面だけなら1要素" },
      "エラー": { "std::invalid_argument": "履歴が空、または受け側の玉が既に王手されている（不正な局面）" }
    }
    */
    explicit CoreGraphSource(std::vector<kadoka::shogi::Position> history);

    /*
    {
      "責務": { "node": "添字の節点を返す。初回は局面を作り、合法手と打ち切りを調べる" },
      "引数": { "index": "根（0）または返した辺の to の添字" },
      "戻り値": { "node": "節点への参照" },
      "副作用": { "records_": "子の節点の記録を追加する" },
      "エラー": { "std::out_of_range": "添字が範囲外" }
    }
    */
    const Node& node(std::size_t index) override;

    /*
    {
      "責務": { "core_proof": "この供給元で得た証明木を、指し手の証明木へ変換する" },
      "引数": { "proof": "この供給元を探索して得た証明木" },
      "戻り値": { "proof": "指し手の証明木" },
      "エラー": { "std::out_of_range": "添字がこの供給元のものではない" }
    }
    */
    [[nodiscard]] CoreProof core_proof(const ProofNode& proof) const;

    /*
    {
      "責務": { "move_to": "親からその節点へ指した手を返す" },
      "引数": { "index": "返した辺の to の添字（根は意味を持たない）" },
      "戻り値": { "move": "指し手" },
      "エラー": { "std::out_of_range": "添字が範囲外" }
    }
    */
    [[nodiscard]] const kadoka::shogi::Move& move_to(std::size_t index) const {
        return records_.at(index).move;
    }

  private:
    /*
    {
      "責務": { "Record": "1節点の記録。局面は初めて参照した時に作る" },
      "フィールド": {
        "node": "探索へ返す節点",
        "parent": "親の添字（根は 0）",
        "move": "親から指した手",
        "position": "この節点の局面（未作成は空）",
        "key": "反復判定用の局面の識別文字列（手数を除く SFEN）",
        "materialized": "打ち切りと辺の列を作り終えたら true"
      }
    }
    */
    struct Record {
        Node node;
        std::size_t parent{0};
        kadoka::shogi::Move move{};
        std::unique_ptr<kadoka::shogi::Position> position;
        std::string key;
        bool materialized{false};
    };

    /*
    {
      "責務": { "materialize": "節点の局面を作り、打ち切りか辺の列を決める" },
      "引数": { "index": "未作成の節点の添字" },
      "副作用": { "records_": "節点を完成させ、子の記録を追加する" }
    }
    */
    void materialize(std::size_t index);

    /*
    {
      "責務": { "find_cut": "節点の局面が、経路や対局履歴の反復・千日手に当たるかを調べる" },
      "引数": { "index": "局面と識別文字列を作り終えた節点の添字" },
      "戻り値": { "cut": "打ち切りの種別" }
    }
    */
    [[nodiscard]] Cut find_cut(std::size_t index) const;

    std::vector<std::string> earlier_keys_;
    std::deque<Record> records_;
};

/*
{
  "責務": { "verify_core_proof": "指し手の証明木を、探索の節点を使わず Core の規則だけで全応手を再検証する" },
  "処理": [
    "攻め側は子が1つで、合法な王手であることを確かめる",
    "受け側は子が全合法応手と1対1で対応することを確かめ、応手がなければ王手されていること（詰み）を確かめる",
    "経路と対局履歴の局面へ戻る線は拒否する"
  ],
  "引数": {
    "history": "初期局面から根までの局面（末尾が根）",
    "proof": "指し手の証明木",
    "error_text": "不正の理由を書く先（nullptr 可）"
  },
  "戻り値": { "plies": "最長線の指し手の数（攻め方と受け方を合わせた手数。1/3/5手詰の数え方）。不正なら nullopt" },
  "エラー": { "std::invalid_argument": "履歴が空" }
}
*/
[[nodiscard]] std::optional<std::size_t> verify_core_proof(const std::vector<kadoka::shogi::Position>& history,
                                                           const CoreProof& proof, std::string* error_text);

} // namespace kadoka::tsume
