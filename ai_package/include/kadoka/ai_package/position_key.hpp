#pragma once

#include <string>
#include <string_view>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": { "PositionKey": "盤面・成り・先後・持駒・手番から現在局面を正準文字列として表す学習キー" },
  "フィールド": { "canonical_": "手数を除き持駒を固定順に並べたSFEN先頭3欄の文字列" },
  "処理": [
    "SFENの盤面・手番・持駒欄を検証する",
    "持駒を先後と駒種の固定順に並べ替える",
    "手数欄を除いた正準文字列を保持する"
  ],
  "補足": [
    "異なる棋譜から同一局面へ到達しても同じキーになる",
    "持駒差・手番差・成り差は別のキーになる",
    "棋譜の途中経路は入力に含めない"
  ]
}
*/
class PositionKey {
  public:
    /*
    {
      "責務": { "from_sfen": "SFEN文字列から局面キーを作る" },
      "処理": [
        "空白で区切り、欄数が3または4であることを確認する",
        "盤面欄の段数・駒種・成り記号・各段の升数を検証する",
        "手番欄をbまたはwとして検証する",
        "持駒欄を正準順へ並べ替える",
        "手数欄があれば数字だけか検証して捨てる"
      ],
      "引数": { "sfen": "USI形式のSFEN（手数欄は省略可）" },
      "戻り値": { "key": "正準化された局面キー" },
      "エラー": { "std::invalid_argument": "SFENの欄・駒種・升数・手番・持駒が不正" }
    }
    */
    static PositionKey from_sfen(std::string_view sfen);

    /*
    {
      "責務": { "value": "正準化された局面キー文字列を参照する" },
      "処理": [ "保持している正準文字列を返す" ],
      "引数": {},
      "戻り値": { "value": "盤面 手番 持駒 の形式の文字列" },
      "補足": [ "保存形式のキーとしても使う" ]
    }
    */
    [[nodiscard]] const std::string& value() const noexcept;

    /*
    {
      "責務": { "side_to_move_is_black": "手番が先手かどうかを返す" },
      "処理": [ "正準文字列の手番欄を判定する" ],
      "戻り値": { "result": "先手番ならtrue" }
    }
    */
    [[nodiscard]] bool side_to_move_is_black() const noexcept;

    friend bool operator==(const PositionKey& lhs, const PositionKey& rhs) noexcept = default;

  private:
    /*
    {
      "責務": { "PositionKey": "検証済みの正準文字列から局面キーを作る" },
      "処理": [ "正準文字列を保持する" ],
      "引数": { "canonical": "検証済みの正準文字列" },
      "戻り値": {}
    }
    */
    explicit PositionKey(std::string canonical);

    std::string canonical_{};
};

} // namespace kadoka::shogi::ai_package
