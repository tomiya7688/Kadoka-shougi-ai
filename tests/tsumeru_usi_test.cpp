// つめるやつの USI 境界と通常対局の入口（#196）、共通 Registry への登録（#196）、教師データの Dataset Recipe（#194）を検証する。
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/tsumeru_dataset.hpp"
#include "kadoka/tsumeru/tsumeru_participant.hpp"
#include "kadoka/tsumeru/tsumeru_usi.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Position;

// 1手詰の局面（mate_proof テストと同じ）
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "bestmove_of": "USI の出力から bestmove の語を取り出す" },
  "引数": { "output": "USI の出力全体" },
  "戻り値": { "move": "bestmove の語。無ければ空" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string bestmove_of(const std::string& output) {
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("bestmove ", 0) == 0) {
            return line.substr(9);
        }
    }
    return "";
}

/* {
  "責務": { "is_legal_text": "USI の手が、局面の合法手として読めるかを確かめる" },
  "引数": { "root": "局面", "text": "USI の手" },
  "戻り値": { "legal": "合法手なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_legal_text(const Position& root, const std::string& text) {
    const std::optional<kadoka::shogi::Move> move = kadoka::shogi::move_from_usi(root, text);
    if (!move.has_value()) {
        return false;
    }
    for (const kadoka::shogi::Move& legal : kadoka::shogi::generate_legal_moves(root)) {
        if (legal.from == move->from && legal.to == move->to && legal.drop_piece == move->drop_piece &&
            legal.promote == move->promote) {
            return true;
        }
    }
    return false;
}

void test_usi_handshake_and_legal_bestmove() {
    std::istringstream in("usi\nisready\nposition startpos\ngo nodes 300\nquit\n");
    std::ostringstream out;
    kadoka::tsumeru::run_tsumeru_usi(in, out);
    const std::string text = out.str();
    require(text.find("usiok") != std::string::npos, "usi に usiok を返すべき");
    require(text.find("readyok") != std::string::npos, "isready に readyok を返すべき");
    const std::string move = bestmove_of(text);
    require(!move.empty() && move != "resign", "平手で bestmove を返すべき");
    require(is_legal_text(Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"), move),
            "bestmove は合法手のはず");
}

void test_usi_applies_moves_before_go() {
    // 7g7f を指した後の局面でも合法手を返す（指し手の列を反映する）
    std::istringstream in("position startpos moves 7g7f\ngo nodes 300\nquit\n");
    std::ostringstream out;
    kadoka::tsumeru::run_tsumeru_usi(in, out);
    const Position after =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1")
            .after_move(*kadoka::shogi::move_from_usi(
                Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"), "7g7f"));
    require(is_legal_text(after, bestmove_of(out.str())), "指し手を反映した後の局面の合法手を返すべき");
}

void test_usi_finds_mate_in_one() {
    std::istringstream in(std::string("position sfen ") + kMateInOne + "\ngo nodes 2000\nquit\n");
    std::ostringstream out;
    kadoka::tsumeru::run_tsumeru_usi(in, out);
    const std::string move = bestmove_of(out.str());
    require(move != "resign" && !move.empty(), "1手詰の局面で bestmove を返すべき");
    require(is_legal_text(Position::from_sfen(kMateInOne), move), "1手詰の bestmove は合法手のはず");
}

void test_usi_ignores_broken_position() {
    // 不正な position は無視し、直前の局面（平手）で探索する
    std::istringstream in("position sfen broken\ngo nodes 300\nquit\n");
    std::ostringstream out;
    kadoka::tsumeru::run_tsumeru_usi(in, out);
    require(is_legal_text(Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"),
                          bestmove_of(out.str())),
            "不正な position の後も平手の合法手を返すべき");
}

void test_participant_registers_and_restores() {
    // #196: つめるやつは独立した個体として登録でき、保存して戻しても同じ ID で見つかる
    const kadoka::best::Participant participant =
        kadoka::tsumeru::make_tsumeru_participant(kadoka::tsumeru::TsumeruEngineConfig{});
    require(kadoka::best::validate_participant(participant).empty(), "つめるやつの個体は検査を通るべき");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    require(registry.find(participant.id) != nullptr, "登録した個体は ID で見つかるべき");
    const kadoka::best::ParticipantRegistry restored =
        kadoka::best::deserialize_registry(kadoka::best::serialize_registry(registry));
    const kadoka::best::Participant* found = restored.find(participant.id);
    require(found != nullptr && found->family == "tsumeru", "保存して戻した個体も見つかるべき");
    require(found->kind == kadoka::best::ParticipantKind::experimental, "種別は experimental のはず");
}

void test_participant_id_changes_with_config() {
    kadoka::tsumeru::TsumeruEngineConfig other;
    other.node_limit = 4000;
    const auto base = kadoka::tsumeru::make_tsumeru_participant(kadoka::tsumeru::TsumeruEngineConfig{});
    const auto changed = kadoka::tsumeru::make_tsumeru_participant(other);
    require(!(base.id == changed.id), "設定が変わったら個体の ID も変わるべき");
}

void test_recipe_accepts_positive_and_negative_only() {
    // #194: 正例と負例だけを使い、未確定を教師にしない
    kadoka::tsumeru::validate_tsumeru_recipe(kadoka::tsumeru::default_tsumeru_recipe());
    bool rejected_unknown = false;
    try {
        kadoka::tsumeru::validate_tsumeru_recipe({{"tsumeru_unknown", "v1", 1.0}});
    } catch (const std::invalid_argument&) {
        rejected_unknown = true;
    }
    require(rejected_unknown, "未確定の dataset は recipe に入れないべき");
    bool rejected_nan = false;
    try {
        kadoka::tsumeru::validate_tsumeru_recipe(
            {{"tsumeru_positive", "v1", std::numeric_limits<double>::quiet_NaN()}});
    } catch (const std::invalid_argument&) {
        rejected_nan = true;
    }
    require(rejected_nan, "非有限の重みは拒否するべき");
    bool rejected_zero = false;
    try {
        kadoka::tsumeru::validate_tsumeru_recipe({{"tsumeru_positive", "v1", 0.0}, {"tsumeru_negative", "v1", 0.0}});
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    require(rejected_zero, "全部0の重みは拒否するべき");
}

void test_dataset_metadata_is_registered() {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "kadoka_tsumeru_dataset_test";
    std::filesystem::remove_all(directory);
    kadoka::dataset::DatasetRegistry registry(directory);
    const kadoka::dataset::DatasetMetadata positive = kadoka::tsumeru::make_tsumeru_dataset_metadata(
        kadoka::tsumeru::kTsumeruPositiveDatasetId, kadoka::dataset::DatasetRole::training, "2026-12-18T00:00:00Z");
    require(registry.add(positive), "正例の metadata は登録できるべき");
    const std::optional<kadoka::dataset::DatasetMetadata> loaded =
        kadoka::dataset::DatasetRegistry(directory).get(kadoka::tsumeru::kTsumeruPositiveDatasetId);
    require(loaded.has_value() && loaded->generator_model_id == "tsumeru", "登録した metadata は読み直せるべき");
    bool rejected = false;
    try {
        static_cast<void>(kadoka::tsumeru::make_tsumeru_dataset_metadata(
            "tsumeru_unknown", kadoka::dataset::DatasetRole::training, "2026-12-18T00:00:00Z"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "未確定の dataset の metadata は作らないべき");
    std::filesystem::remove_all(directory);
}

} // namespace

int main() {
    test_usi_handshake_and_legal_bestmove();
    test_usi_applies_moves_before_go();
    test_usi_finds_mate_in_one();
    test_usi_ignores_broken_position();
    test_participant_registers_and_restores();
    test_participant_id_changes_with_config();
    test_recipe_accepts_positive_and_negative_only();
    test_dataset_metadata_is_registered();
    return 0;
}
