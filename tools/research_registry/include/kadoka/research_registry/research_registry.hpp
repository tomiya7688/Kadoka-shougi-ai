#pragma once

// AI の設計思想・論文・実験・採否理由を、根拠の関係つきで登録する純粋な台帳。
// 根拠（evidence）の辺は「ある項目が別の項目を根拠として参照する」向きに張り、循環・自己参照・存在しない参照を拒否する。
// ファイル入出力・時刻・乱数には依存せず、同じ入力には常に同じ結果を返す。

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::research_registry {

/*
{
  "責務": {
    "EntryKind": "台帳の項目の種類を表す"
  },
  "処理": [
    "philosophy: AI の設計思想",
    "paper: 参照論文",
    "experiment: 実験と結果",
    "decision: 採用・不採用の理由"
  ],
  "補足": [
    "取り込み元（論文の自動取得・実験の自動記録）は未実装 (#293) で、種類だけを扱う",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class EntryKind : std::uint8_t {
    philosophy,
    paper,
    experiment,
    decision,
};

/*
{
  "責務": {
    "Entry": "台帳の1項目（識別子・種類・要約・根拠の識別子の列）を保持する"
  },
  "フィールド": {
    "id": "項目の一意な識別子（英数字で始まり、英数字・.・_・- のみ。128文字以下）",
    "kind": "項目の種類",
    "summary": "本文の要約（空でない、4096バイト以下）",
    "evidence_ids": "根拠として参照する項目の識別子の列（登録順を保持し、重複は持たない）"
  },
  "補足": [
    "値として完結し、台帳を参照しない"
  ]
}
*/
struct Entry {
    std::string id{};
    EntryKind kind{};
    std::string summary{};
    std::vector<std::string> evidence_ids{};

    friend bool operator==(const Entry&, const Entry&) = default;
};

/*
{
  "責務": {
    "ResearchRegistry": "項目を識別子順に保持し、根拠の辺の検査と根拠のたどりを行う"
  },
  "フィールド": {
    "entries_": "識別子をキーとする項目の表（キー順で列挙されるため決定的）"
  },
  "補足": [
    "不変条件: 根拠の辺は存在する項目だけを指し、循環と自己参照を持たない"
  ]
}
*/
class ResearchRegistry {
  public:
    /*
    {
      "責務": {
        "add": "新しい項目を登録する"
      },
      "処理": [
        "項目の識別子・種類・要約を検証する",
        "識別子の重複を拒否する",
        "根拠の識別子が自己参照・重複・未登録でないか検査する",
        "検査を通った項目を登録する"
      ],
      "引数": {
        "entry": "登録する項目"
      },
      "戻り値": {},
      "副作用": {
        "entries_": "項目を1件追加する（失敗時は変更しない）"
      },
      "エラー": {
        "std::invalid_argument": "識別子・要約が不正、識別子の重複、自己参照、重複した根拠、未登録の根拠のいずれか"
      },
      "補足": [
        "新しい項目は、まだ誰からも根拠として参照されていないため、登録時に循環は生じない"
      ]
    }
    */
    void add(Entry entry);

    /*
    {
      "責務": {
        "link": "既存の項目 from に、既存の項目 to を根拠として追加する"
      },
      "処理": [
        "両方の識別子が登録済みか確認する",
        "自己参照と既に張られた根拠の重複を拒否する",
        "to から from へ根拠をたどり、到達すれば循環として拒否する",
        "検査を通った根拠を from の根拠の列の末尾に追加する"
      ],
      "引数": {
        "from_id": "根拠を追加される項目の識別子",
        "to_id": "根拠として参照する項目の識別子"
      },
      "戻り値": {},
      "副作用": {
        "entries_": "from の evidence_ids に to を1件追加する（失敗時は変更しない）"
      },
      "エラー": {
        "std::out_of_range": "from_id または to_id が未登録",
        "std::invalid_argument": "自己参照、既に張られた根拠の重複、循環"
      }
    }
    */
    void link(std::string_view from_id, std::string_view to_id);

    /*
    {
      "責務": {
        "find": "識別子に対応する項目を返す"
      },
      "処理": [
        "識別子で表を検索する"
      ],
      "引数": {
        "id": "検索する項目の識別子"
      },
      "戻り値": {
        "entry": "見つかった項目へのポインタ。無ければ nullptr"
      },
      "副作用": {},
      "エラー": {},
      "補足": [
        "返すポインタは次の add または link まで有効"
      ]
    }
    */
    [[nodiscard]] const Entry* find(std::string_view id) const;

    /*
    {
      "責務": {
        "trace_evidence": "ある項目から根拠として直接・間接に参照される項目の全集合を返す"
      },
      "処理": [
        "起点の項目が登録済みか確認する",
        "根拠の辺を深さ優先でたどり、到達した識別子を重複なく集める",
        "起点自身は結果に含めず、識別子の昇順に並べて返す"
      ],
      "引数": {
        "id": "根拠をたどる起点の項目の識別子"
      },
      "戻り値": {
        "ids": "根拠の識別子の昇順の列（根拠が無ければ空）"
      },
      "副作用": {},
      "エラー": {
        "std::out_of_range": "起点の識別子が未登録"
      },
      "補足": [
        "同じ入力からは常に同じ順序の結果を返す"
      ]
    }
    */
    [[nodiscard]] std::vector<std::string> trace_evidence(std::string_view id) const;

    /*
    {
      "責務": {
        "ids": "登録済みの項目の識別子を昇順に返す"
      },
      "処理": [
        "表のキー順に識別子を集める"
      ],
      "引数": {},
      "戻り値": {
        "ids": "識別子の昇順の列"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<std::string> ids() const;

    /*
    {
      "責務": {
        "size": "登録済みの項目数を返す"
      },
      "処理": [
        "表の要素数を返す"
      ],
      "引数": {},
      "戻り値": {
        "count": "登録済みの項目数"
      },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t size() const;

  private:
    // 識別子をキーとする項目の表。キー順に並ぶため、列挙が決定的になる。
    std::map<std::string, Entry, std::less<>> entries_{};
};

/*
{
  "責務": {
    "is_valid_id": "項目の識別子が利用可能な形式か判定する"
  },
  "処理": [
    "空、128文字超、連続するドット（..）を拒否する",
    "先頭は英字か数字に限る",
    "以降は英数字・.・_・- のみ許可する"
  ],
  "引数": {
    "value": "検査する識別子"
  },
  "戻り値": {
    "valid": "利用可能ならtrue"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "規則は tools/model_registry の valid_key（ファイル名にも使うID）と同じ。共通化は未実装 (#293)"
  ]
}
*/
[[nodiscard]] bool is_valid_id(std::string_view value);

} // namespace kadoka::research_registry
