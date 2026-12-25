#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/obake_kadoka/kadoka_player.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::obake_kadoka {

// {
//   責務: [KadokaEngine: KadokaPlayer を headless 対局の Engine として動かす接続口（段階 2）]
//   フィールド: [
//     player: 重み・記憶・気散らしを持つかどか本体,
//     last_choice: 直前に search が返した提案（拒否・受理の報告に使う）
//   ]
//   補足: Core と Runtime に Kadoka 専用の分岐は入れない。拒否は observe_move_feedback の一般的な口で受け取る
// }
class KadokaEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [KadokaEngine: 設定と seed から headless 対局用の Engine を作る]
    //   引数: [
    //     config: かどかの設定,
    //     seed: 提案の乱数 seed
    //   ]
    //   戻り値: [なし]
    //   副作用: なし
    //   エラー: 設定が不正なら KadokaPlayer の構築と同じく std::invalid_argument
    // }
    KadokaEngine(KadokaConfig config, std::uint64_t seed);

    // {
    //   責務: [name: 対局記録に残る探索器の名前を返す]
    //   引数: [なし]
    //   戻り値: [ "obake_kadoka" ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 現在の局面からかどかの 1 手を提案する]
    //   処理: [
    //     1 局面を観測に変換する,
    //     2 上限に達していれば Core の合法手一覧を渡す,
    //     3 KadokaPlayer::propose で提案を得る,
    //     4 投了や終局は resign として返す
    //   ]
    //   引数: [
    //     position: 探索対象の局面,
    //     limits: 探索制限（かどかは使わない）
    //   ]
    //   戻り値: [ 提案の手、または resign ]
    //   副作用: 乱数と一局の記憶の内部状態を進める。直前の提案を覚える
    //   エラー: sfen の不正は propose と同じく std::invalid_argument
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [observe_move_feedback: Runtime の受理・拒否を直前の提案へ反映する]
    //   引数: [
    //     position: 提案された局面（未使用。将来の検証用）,
    //     move: Runtime が扱った手,
    //     accepted: 受理なら true、IllegalMove なら false
    //   ]
    //   戻り値: [なし]
    //   副作用: 直前の提案と手が一致する時だけ KadokaPlayer::report を呼び、直前提案を消す
    //   エラー: なし
    // }
    void observe_move_feedback(const shogi::Position& position, const shogi::Move& move, bool accepted) override;

    // {
    //   責務: [player: かどか本体を読み取り専用で返す]
    //   引数: [なし]
    //   戻り値: [KadokaPlayer への参照]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] const KadokaPlayer& player() const;

  private:
    KadokaPlayer player_;
    KadokaChoice last_choice_{};
};

// {
//   責務: [presentation_lines: 提案の理由コードと気散らしを表示用の台詞へ変える（演出の層。手は変えない）]
//   処理: [
//     1 presentation が無効なら空を返す,
//     2 理由コードを selected_here、can_capture、many_places の順に台詞へ変える,
//     3 気散らしが起きていれば mikan、window、sound の台詞を末尾に足す
//   ]
//   引数: [
//     choice: 提案（理由と気散らしを読む）,
//     presentation_enabled: 演出を出すか（false なら何も出さず、提案は同じまま）
//   ]
//   戻り値: [ 台詞の列。対応しない理由や無効時は空 ]
//   副作用: なし
//   エラー: なし
//   補足: presentation OFF でも decision は変わらないことを試験で確かめる
// }
[[nodiscard]] std::vector<std::string> presentation_lines(const KadokaChoice& choice, bool presentation_enabled);

// {
//   責務: [KadokaGameResult: かどかから見た一局の結果（演出の勝敗台詞の入力）]
//   値: [
//     Win: かどかの勝ち,
//     Loss: かどかの負け,
//     Draw: 引き分け（台詞は出さない）
//   ]
//   副作用: なし
//   エラー: なし
// }
enum class KadokaGameResult { Win, Loss, Draw };

// {
//   責務: [result_line: 一局の結果を勝敗の台詞へ変える（演出の層。decision には使わない）]
//   処理: [
//     1 presentation が無効なら空を返す,
//     2 Win なら「かった うれしい」、Loss なら「まけた」を返す,
//     3 Draw は空を返す
//   ]
//   引数: [
//     result: かどかから見た一局の結果,
//     presentation_enabled: 演出を出すか
//   ]
//   戻り値: [ 台詞。出さない時は空 ]
//   副作用: なし
//   エラー: なし
//   補足: 勝敗の結果は局の記憶へ入れない。GUI への接続は段階 2 以降（未完了節）
// }
[[nodiscard]] std::string result_line(KadokaGameResult result, bool presentation_enabled);

} // namespace kadoka::obake_kadoka
