#pragma once

/* {
  "責務": "公開情報（public observation）と手番側の秘匿情報（private hand）を分け、秘匿状態の信念分布（public belief）を値として表す（Issue #224）",
  "依存": "標準ライブラリのみ"
} */

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::belief_search {

/* {
  "責務": "Hypothesis: 秘匿状態の1つの候補と、その重みを表す値オブジェクト",
  "フィールド": {
    "hidden_state": "秘匿状態を一意に表すキー（空文字は不可）",
    "weight": "重み。PublicBelief の構築後は合計1に正規化された確率になる"
  }
} */
struct Hypothesis {
    std::string hidden_state;
    double weight = 0.0;
};

/* {
  "責務": "PlayerView: 手番側が見られる情報を、公開部分と秘匿部分に分けて保持する",
  "フィールド": {
    "public_observation": "相手にも見える公開情報のキー（空文字は不可）",
    "private_hand": "手番側だけが知る秘匿情報のキー（空文字でもよい）"
  },
  "補足": "信念は公開情報ごとに作り、秘匿情報は信念の対象ではなく手番側が既に知る条件として扱う"
} */
struct PlayerView {
    std::string public_observation;
    std::string private_hand;
};

/* {
  "責務": "PublicBelief: 1つの公開情報のもとで、秘匿状態の確率分布を保持し、期待値と最尤の候補を返す",
  "処理": ["1: 公開情報と候補の形を検証する", "2: 重みを合計1に正規化して保持する", "3: 問い合わせに応じて確率・期待値・最尤を返す"],
  "フィールド": {
    "public_observation_": "この信念が条件とする公開情報",
    "hypotheses_": "秘匿状態ごとの正規化済みの候補（入力順を保つ）"
  },
  "エラー": "不正な入力は std::invalid_argument を送出する",
  "補足": "状態を変更しない値オブジェクトで、乱数を使わないため同じ入力なら同じ結果になる。Core の局面・対局評価・学習には依存しない"
} */
class PublicBelief {
  public:
    /* {
      "責務": "PublicBelief: 公開情報と候補の一覧から信念を作る",
      "処理": ["1: 公開情報が空でないかを確かめる", "2: 候補が1件以上で、秘匿状態が空でなく重複しないかを確かめる", "3: 重みが有限で0以上かを確かめる", "4: 重みの合計で割って正規化する"],
      "引数": {"public_observation": "公開情報のキー", "hypotheses": "秘匿状態と重みの一覧"},
      "副作用": "なし",
      "エラー": "公開情報が空、候補が空、秘匿状態が空や重複、重みが非有限や負、重みの合計が0なら invalid_argument"
    } */
    PublicBelief(std::string public_observation, std::vector<Hypothesis> hypotheses);

    /* {
      "責務": "public_observation: この信念が条件とする公開情報を返す",
      "戻り値": {"public_observation": "公開情報のキー"}
    } */
    [[nodiscard]] const std::string& public_observation() const noexcept;

    /* {
      "責務": "hypotheses: 正規化済みの候補の一覧を返す",
      "戻り値": {"hypotheses": "入力順の候補。weight は確率（合計1）"}
    } */
    [[nodiscard]] std::span<const Hypothesis> hypotheses() const noexcept;

    /* {
      "責務": "probability_of: 秘匿状態の確率を返す",
      "処理": ["1: 候補の中から一致するキーを探す", "2: 無ければ0を返す"],
      "引数": {"hidden_state": "秘匿状態のキー"},
      "戻り値": {"probability": "確率（0以上1以下）。信念に無い状態は0"}
    } */
    [[nodiscard]] double probability_of(std::string_view hidden_state) const;

    /* {
      "責務": "expectation: 候補ごとの値の確率重み付き平均を返す",
      "処理": ["1: 値の数が候補の数と一致するかを確かめる", "2: 値が有限かを確かめる", "3: 確率で重み付けして和を求める"],
      "引数": {"values": "候補の順に並んだ値（有限）"},
      "戻り値": {"expectation": "確率重み付き平均"},
      "エラー": "値の数の不一致、または非有限の値は invalid_argument"
    } */
    [[nodiscard]] double expectation(std::span<const double> values) const;

    /* {
      "責務": "most_likely: 確率が最も大きい候補を返す",
      "処理": ["1: 候補を入力順に走査する", "2: 同点は先に現れた候補を残す"],
      "戻り値": {"hypothesis": "最尤の候補。候補は1件以上なので常に値がある"}
    } */
    [[nodiscard]] Hypothesis most_likely() const;

    /* {
      "責務": "accepts: 手番側の見た情報がこの信念の条件と一致するかを判定する",
      "処理": ["1: 公開情報が一致するかを比べる", "2: 秘匿情報は判定に使わない"],
      "引数": {"view": "手番側の見た情報"},
      "戻り値": {"accepts": "公開情報が一致すれば true"},
      "補足": "秘匿情報を判定に使わないことで、公開情報だけで信念を引き当てる規則を保つ"
    } */
    [[nodiscard]] bool accepts(const PlayerView& view) const noexcept;

  private:
    std::string public_observation_;
    std::vector<Hypothesis> hypotheses_;
};

} // namespace kadoka::belief_search
