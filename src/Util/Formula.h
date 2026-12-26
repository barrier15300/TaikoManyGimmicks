#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace tmg {
class Localization;
// 数式を計算できなかったときの例外。what() は、どの式で何が起きたかの説明 (lang で訳したもの)。
// 譜面の読み込みエラーとして、そのままユーザーに見せる。
class FormulaError : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

// 譜面の数式を評価する (math_expr_jit_cpp の math_expr のインタプリタを使う)
//   四則演算・% (整数の剰余)・^ (べき乗)・単項の + / -・括弧・Math.sin などの関数・PI / E などの定数。
//   使える名前・引数の数・% の意味は、math_expr に移す前の Formula と同じ。
//   書き方が正しくない・範囲外の数 (1e400 など) がある・0 で割った・値が数でない (無限大・NaN)・
//   % の値が int の範囲外、のときは FormulaError (std::invalid_argument の一種) を投げる。
class Formula {
public:
    Formula() = delete;
    // lang: エラーの文の訳 (読むだけ)
    static double Evaluate(const std::string& expression, const Localization& lang);
    // 数式で使える組み込みの名前 (譜面エディターの入力の候補)。arguments: 関数の引数の数 (定数は -1)
    class BuiltinName {
    public:
        std::string_view name;
        int arguments;
    };
    static std::vector<BuiltinName> BuiltinNames();
};

// 譜面の #VARIABLE・#FUNCTION で定義した名前も使える数式の環境 (.tmg の譜面 1 つにつき 1 つ。TmgChartParser が持つ)
//   定義は譜面を読む順 (行の順) に効く。値は読み込みのときに計算する (演奏中に計算し直すことはしない)。
//   型は int・double・bool。値を入れるとき・関数の結果は型に合わせる (int は 0 の方へ切り捨て、bool は 0 以外なら 1)。
//   関数は引数の数か型が違えば同じ名前で何個でも定義できる (オーバーロード)。引数の型は「x in int」(省くと double)。
//   関数の中から、定義した時点で定義済みの変数・関数を使える (変数は呼んだときの値を読む)。
//   エラー (同じ名前がある・定義していない名前・式が読めない) は FormulaError を投げる。
class FormulaScope {
public:
    enum class ValueType { Int, Double, Bool };

    // lang: エラーの文の訳 (読むだけ。GradationOf の式が演奏中に使うので、ゲームが終わるまで残るもの)
    explicit FormulaScope(const Localization& lang);
    ~FormulaScope();
    FormulaScope(const FormulaScope&) = delete;
    FormulaScope& operator=(const FormulaScope&) = delete;

    // 定義した名前が 1 つでもあるか (無ければ Formula::Evaluate と同じなので、そちらを使えばよい)
    bool HasDefinitions() const;
    // 定義した変数・関数が、今あるか (無ければ、読み込み中の値 (DefineLiveValue) を使わない式の値は、文だけで決まる)
    bool HasNames() const;
    // Formula::Evaluate と同じ。定義した変数・関数も使える
    double Evaluate(const std::string& expression) const;

    // 変数・関数・曲線 (.tmg の #CURVE) の名前に使えるか (英字か _ で始まる英数字と _。使えなければ FormulaError)
    static void CheckName(const std::string& name, const Localization& lang);

    // "int" "double" "bool" (大文字小文字は問わない)
    static std::optional<ValueType> ParseType(std::string_view text);
    static const char* TypeName(ValueType type);
    // 型に合わせる (int の範囲外は FormulaError)
    static double Convert(double value, ValueType type, const Localization& lang);

    void DefineVariable(const std::string& name, ValueType type, double initial);
    void WriteVariable(const std::string& name, double value);
    void UndefVariable(const std::string& name);
    // 関数の引数 (型を省くと double)
    class Param {
    public:
        std::string name;
        ValueType type = ValueType::Double;
        std::optional<double> defaultValue; // 既定の値 (呼ぶときに省ける。後ろの引数だけに付けられる)
    };
    // 引数の数と型が同じものが無ければ、同じ名前でいくつでも定義できる (呼ぶときは引数の値に合う型のものを選ぶ)。
    // 既定の値のある引数は省ける (省いたものは既定の値。省かずに呼べるものがあれば、そちらを選ぶ)
    void DefineFunction(const std::string& name, const std::vector<Param>& params, ValueType result, const std::string& body);
    // すべてのオーバーロードを消す
    void UndefFunction(const std::string& name);

    // 読み込み中の値 (「NowValue.Scroll」など。TMGVERSION:1 以上の .tmg): 式の中で、SetLiveValue で最後に入れた値を読む
    // (名前に '.' を使える。#VARIABLE では定義・書き換えできない)
    void DefineLiveValue(const std::string& name);
    void SetLiveValue(const std::string& name, double value);

    // ---- GRADATION ----
    // #VARIABLE(Write, v, a~b~…): v に GRADATION の値の並びを持たせる (式の中の v の値は最後の値)
    void WriteVariableGradation(const std::string& name, const std::vector<double>& values);
    // 値の並びを消す (#GRADATION(Start) の後。変数の値は最後の値のまま)
    void ClearGradations();
    // 値の並びの写しを取る・写しのとおりに戻す (変数の名前 → 値の並び。変数の値は変えない)。
    // #LAYERSTART〜#LAYEREND で、範囲ごとに #GRADATION の途中へ戻るのに使う
    using GradationLists = std::map<std::string, std::vector<double>, std::less<>>;
    GradationLists Gradations() const;
    void RestoreGradations(const GradationLists& lists);
    // 式が、値の並びを持つ変数を使っているときの GRADATION の値
    class GradationUse {
    public:
        std::vector<double> values; // 変数の値の並び
        // 式 (変数そのものなら nullptr)。v の値を受け取って式の値を返す (計算できなければ、最後に計算できた値)
        std::shared_ptr<const std::function<double(double)>> formula;
    };
    // 値の並びを持つ変数を使っていなければ nullopt。2 つ以上使っていれば FormulaError
    std::optional<GradationUse> GradationOf(const std::string& expression) const;

private:
    class Impl;
    // (GradationOf が返す式は、譜面を読み終えてこの FormulaScope が消えた後も演奏中に計算するので、
    //  式が使う環境・変数・関数の表 (Impl) を shared_ptr で一緒に持っておく)
    std::shared_ptr<Impl> impl_;
};
}
