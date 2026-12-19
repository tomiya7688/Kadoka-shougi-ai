#include "kadoka/gaka/artwork_artifact.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::gaka {
namespace {

/* {
  "責務": "json_string: 文字列を JSON の文字列リテラルにする",
  "処理": ["1: 引用符と逆斜線を逃がす", "2: 制御文字を \\u00XX に逃がす", "3: それ以外はそのまま写す"],
  "引数": "text: 対象の文字列",
  "戻り値": "引用符で囲んだ JSON 文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char ch : text) {
        const auto code = static_cast<unsigned char>(ch);
        if (ch == '"')
            out += "\\\"";
        else if (ch == '\\')
            out += "\\\\";
        else if (code < 0x20U) {
            char buffer[7];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(code));
            out += buffer;
        } else
            out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

/* {
  "責務": "json_number: 有限な数値を JSON の数値にする（17桁で往復できる表記）",
  "処理": ["1: 有限か確かめる", "2: %.17g で書く"],
  "引数": "value: 数値",
  "戻り値": "JSON の数値文字列",
  "副作用": "なし",
  "エラー": "有限でない数値は std::invalid_argument"
} */
std::string json_number(double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("artwork_to_json: non-finite number");
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

} // namespace

/* {
  "責務": "ArtworkRecorder: 対局の進行に合わせて制作過程を記録し、作品 artifact を作る",
  "処理": ["1: 設定と意図を検査する", "2: 空の記録で始める"],
  "引数": ["preset: 描画 preset", "config: 絵評価器の設定", "intent: 作品の意図"],
  "戻り値": "なし（コンストラクタ）",
  "副作用": "なし",
  "エラー": "不正な設定や意図は std::invalid_argument"
} */
ArtworkRecorder::ArtworkRecorder(RenderPreset preset, ArtEvaluatorConfig config, ArtworkIntent intent)
    : preset_(preset), config_(config), intent_(std::move(intent)) {
    validate_art_evaluator_config(config_);
    validate_artwork_intent(intent_);
}

/* {
  "責務": "start: 初期盤面から記録を始める",
  "処理": ["1: 記録を作り直す", "2: 初期盤面の SFEN を制作過程に入れる", "3: 初期盤面の ArtScore を最終値の仮置きにする（#370）"],
  "引数": "initial: 初期盤面",
  "戻り値": "なし",
  "副作用": "記録を書き換える",
  "エラー": "なし"
} */
void ArtworkRecorder::start(const shogi::Position& initial) {
    artwork_ = GakaArtwork{};
    artwork_.preset = std::string(preset_id(preset_));
    artwork_.mode = intent_.mode == PaintingMode::Target ? "target" : "free";
    if (intent_.mode == PaintingMode::Target)
        artwork_.target_id = intent_.target_id;

    const std::string sfen = initial.to_sfen();
    artwork_.progress_sfens.push_back(sfen);
    artwork_.final_position = sfen;
    artwork_.final_art_score = art_score_of_position(initial, preset_, config_).score;
    started_ = true;
}

/* {
  "責務": "record: 1手後の盤面と進みを記録する",
  "処理": ["1: 記録が始まっているか確かめる", "2: 盤面の SFEN を制作過程に入れる", "3: 進みを曲線に入れる", "4: 最終 ArtScore と手数を更新する"],
  "引数": ["after: 指した後の盤面", "art_progress: その手の ArtProgress"],
  "戻り値": "なし",
  "副作用": "記録を書き換える",
  "エラー": "start の前に呼ぶと std::logic_error"
} */
void ArtworkRecorder::record(const shogi::Position& after, double art_progress) {
    if (!started_)
        throw std::logic_error("ArtworkRecorder::record called before start");
    const std::string sfen = after.to_sfen();
    artwork_.progress_sfens.push_back(sfen);
    artwork_.art_progress_curve.push_back(art_progress);
    artwork_.final_position = sfen;
    artwork_.final_art_score = art_score_of_position(after, preset_, config_).score;
    ++artwork_.move_count;
}

/* {
  "責務": "finish: 記録から作品 artifact を作る",
  "処理": ["1: start 済みか確かめる", "2: 作品の識別子と版を埋める", "3: 記録した作品を返す"],
  "引数": "game_id: 対局の識別子",
  "戻り値": "GakaArtwork",
  "副作用": "なし",
  "エラー": "start の前に呼ぶと std::logic_error"
} */
GakaArtwork ArtworkRecorder::finish(const std::string& game_id) const {
    if (!started_)
        throw std::logic_error("ArtworkRecorder::finish called before start");
    GakaArtwork result = artwork_;
    result.game_id = game_id;
    result.renderer_version = kBoardArtRendererVersion;
    result.evaluator_version = kArtEvaluatorVersion;
    return result;
}

/* {
  "責務": "artwork_to_json: 作品 artifact を JSON 文字列にする",
  "処理": ["1: metadata を順に書く", "2: 曲線と制作過程を配列にする", "3: target_id は無ければ null にする"],
  "引数": "artwork: 作品 artifact",
  "戻り値": "JSON 文字列",
  "副作用": "なし",
  "エラー": "有限でない数値は std::invalid_argument"
} */
std::string artwork_to_json(const GakaArtwork& artwork) {
    std::string out = "{";
    out += "\"game_id\":" + json_string(artwork.game_id);
    out += ",\"renderer_version\":" + std::to_string(artwork.renderer_version);
    out += ",\"preset\":" + json_string(artwork.preset);
    out += ",\"evaluator_version\":" + std::to_string(artwork.evaluator_version);
    out += ",\"mode\":" + json_string(artwork.mode);
    out += ",\"target_id\":" + (artwork.target_id ? json_string(*artwork.target_id) : std::string("null"));
    out += ",\"final_art_score\":" + json_number(artwork.final_art_score);
    out += ",\"final_position\":" + json_string(artwork.final_position);
    out += ",\"move_count\":" + std::to_string(artwork.move_count);

    out += ",\"art_progress_curve\":[";
    for (std::size_t i = 0; i < artwork.art_progress_curve.size(); ++i) {
        if (i > 0)
            out += ",";
        out += json_number(artwork.art_progress_curve[i]);
    }
    out += "]";

    out += ",\"progress_sfens\":[";
    for (std::size_t i = 0; i < artwork.progress_sfens.size(); ++i) {
        if (i > 0)
            out += ",";
        out += json_string(artwork.progress_sfens[i]);
    }
    out += "]}";
    return out;
}

} // namespace kadoka::gaka
