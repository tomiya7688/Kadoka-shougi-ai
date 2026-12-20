#include "kadoka/league_index/league_database_index.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::league_index {

namespace {

/*
{
  "責務": { "usi_min_index": "合法手のうち USI の辞書順で最小の手の位置を返す（統計が使えない時の既定）" },
  "処理": [
    "各手を move_to_usi で文字列にする",
    "最小の文字列の位置を選ぶ"
  ],
  "引数": { "moves": "空でない合法手の列" },
  "戻り値": { "index": "選んだ位置" },
  "補足": ["合法手だけを返すため、統計の有無や中断に関係なく安全な既定値になる"]
}
*/
std::size_t usi_min_index(const std::vector<Move>& moves) {
    std::size_t best = 0;
    std::string best_text = move_to_usi(moves[0]);
    for (std::size_t i = 1; i < moves.size(); ++i) {
        std::string text = move_to_usi(moves[i]);
        if (text < best_text) {
            best = i;
            best_text = std::move(text);
        }
    }
    return best;
}

} // namespace

/*
{
  "責務": { "LeagueIndexEngine": "凍結済みの索引を受けて Engine を作る" },
  "引数": { "index": "凍結済みの索引。寿命は共有ポインタで保つ" },
  "エラー": { "std::invalid_argument": "索引が空の指定（nullptr）" }
}
*/
LeagueIndexEngine::LeagueIndexEngine(std::shared_ptr<const LeagueDatabaseIndex> index) : index_(std::move(index)) {
    if (!index_) {
        throw std::invalid_argument("league index engine needs an index");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "league_database_index" }
}
*/
std::string LeagueIndexEngine::name() const {
    return std::string(kLeagueIndexRegistryId);
}

/*
{
  "責務": { "search": "索引で着手を選び、合法手を必ず返す" },
  "処理": [
    "根が終端なら best_move を既定値のままにし、理由を info へ書く",
    "合法手を Core で列挙し、無ければ理由を info へ書く",
    "中断旗が立っていれば統計を使わず USI 最小の合法手を返す",
    "索引で選び、選べなければ USI 最小の合法手を返す"
  ],
  "引数": {
    "position": "着手を決める局面",
    "limits": "時間・ノードの上限。本 Engine は即時に決めるため使わない"
  },
  "戻り値": { "result": "best_move は合法手。info は段階と停止理由" },
  "副作用": { "状態": "なし" }
}
*/
SearchResult LeagueIndexEngine::search(const Position& position, const SearchLimits& /*limits*/) {
    SearchResult result;

    // 根が終端なら指す手が無いため、理由だけ返す（終局は Core の判定のみ）
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "league_database_index stop=terminal";
        return result;
    }

    // 合法手は Core の列挙だけを使う
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "league_database_index stop=no_legal_moves";
        return result;
    }

    // 中断されていれば統計を使わず、合法手の既定値を返す
    if (cancel_.load(std::memory_order_relaxed)) {
        result.best_move = moves[usi_min_index(moves)];
        result.info = "league_database_index stop=cancel";
        return result;
    }

    // 統計で選ぶ。選べなければ既定値（#346 の設計どおり、合法手だけを返す）
    const std::optional<IndexSelection> chosen = index_->select(position, moves);
    if (chosen) {
        result.best_move = moves[chosen->move_index];
        result.info = "league_database_index stop=selected level=" + std::string(index_level_name(chosen->level)) +
                      " samples=" + std::to_string(chosen->samples);
    } else {
        result.best_move = moves[usi_min_index(moves)];
        result.info = "league_database_index stop=fallback level=fallback";
    }
    return result;
}

/*
{
  "責務": { "request_cancel": "中断を要求する。次の着手から統計を使わない" },
  "副作用": { "cancel_": "true になる" }
}
*/
void LeagueIndexEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void LeagueIndexEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

} // namespace kadoka::shogi::league_index
