#pragma once

// {
//   責務: [POSIX上で子プロセスを起動し、出力の取り出し・終了待ち・強制終了を行う ProcessLauncher を提供する],
//   依存: [kadoka/ai_package/sandboxed_runner.hpp（ProcessLauncher・ProcessSession）, kadoka/ai_package/sandbox_backend.hpp（起動設定）]
// }

#include "kadoka/ai_package/sandbox_backend.hpp"
#include "kadoka/ai_package/sandboxed_runner.hpp"

#include <memory>
#include <string>

namespace kadoka::shogi::ai_package {

// {
//   責務: [PosixProcessLauncher: pipe と fork・exec で子プロセスを起動し、ProcessSession を返す],
//   処理: [1: 標準出力と標準エラーの pipe を作る] [2: fork して子を専用のプロセスグループにし、作業ディレクトリ・環境・入出力を整え exec する] [3: 親側の端を非ブロッキングにしてセッションを返す],
//   フィールド: [なし（状態を持たない）]
// }
class PosixProcessLauncher final : public ProcessLauncher {
  public:
    // {
    //   責務: [launch: 起動設定どおりに子プロセスを起動する],
    //   処理: [1: 実行ファイルが絶対パスか確かめる] [2: pipe を作り fork する] [3: 子で exec し、失敗時は終了コード127で終える] [4: 親では子の pid と pipe を持つセッションを返す],
    //   引数: [launch: 起動設定（実行ファイル・引数・作業ディレクトリ・環境変数）] [error: 失敗時の理由],
    //   戻り値: [session: 起動できたセッション。失敗時は nullptr],
    //   副作用: [子プロセスを1つ生成する],
    //   エラー: [起動できない場合は error に理由を入れて nullptr を返す（例外は投げない）]
    // }
    [[nodiscard]] std::unique_ptr<ProcessSession> launch(const SandboxLaunchConfig& launch,
                                                         std::string& error) override;
};

} // namespace kadoka::shogi::ai_package
