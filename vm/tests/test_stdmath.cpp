// docs/PLAN-0.4.md Phase 5: std.math (decisions 11, 26 and 45-52).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "numeric.hpp"
#include "object.hpp"
#include "stdmath.hpp"
#include "vm.hpp"

using namespace iqalox;
using Catch::Matchers::ContainsSubstring;

namespace {

const double kInf = std::numeric_limits<double>::infinity();
const double kNan = std::numeric_limits<double>::quiet_NaN();

Value call(Vm& vm, const std::string& name, std::vector<Value> args) {
    const Value* fn = vm.getGlobal(name);
    REQUIRE(fn != nullptr);
    REQUIRE(isObj(*fn));
    REQUIRE(asObj(*fn)->type == ObjType::NativeFunction);
    auto* native = static_cast<ObjNativeFunction*>(asObj(*fn));
    REQUIRE(native->arity == static_cast<int>(args.size()));
    return native->function(vm, args);
}

std::string errorOf(Vm& vm, const std::string& name, std::vector<Value> args) {
    try {
        call(vm, name, std::move(args));
    } catch (const RuntimeError& e) {
        return e.what();
    }
    FAIL("expected a runtime error from " << name);
    return "";
}

Value i(int64_t n) { return smallIntValue(n); }
Value f(double d) { return doubleValue(d); }

// Exact equality including the int/float distinction and -0.0's sign.
bool same(const Value& a, const Value& b) {
    if (isDouble(a) && isDouble(b)) {
        double x = asDouble(a), y = asDouble(b);
        if (std::isnan(x) || std::isnan(y)) return std::isnan(x) && std::isnan(y);
        return x == y && std::signbit(x) == std::signbit(y);
    }
    return valuesEqual(a, b);
}

Value big(Vm& vm, const std::string& decimal) {
    numeric::BigInt n;
    mpz_set_str(n.get(), decimal.c_str(), 10);
    return numeric::integerValue(vm, std::move(n));
}

Value vector(Vm& vm, std::vector<Value> elements) {
    auto* v = vm.allocate<ObjVector>();
    v->elements = std::move(elements);
    return objValue(v);
}

}  // namespace

TEST_CASE("int truncates toward zero, exactly, and rejects inf, nan and strings", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "int", {f(3.7)}), i(3)));
    REQUIRE(same(call(vm, "int", {f(-3.7)}), i(-3)));
    REQUIRE(same(call(vm, "int", {i(5)}), i(5)));
    REQUIRE(stringify(call(vm, "int", {f(1e20)})) == "100000000000000000000");
    REQUIRE_THAT(errorOf(vm, "int", {f(kInf)}), ContainsSubstring("can't convert inf to an integer"));
    REQUIRE_THAT(errorOf(vm, "int", {f(kNan)}), ContainsSubstring("can't convert nan"));
    REQUIRE_THAT(errorOf(vm, "int", {objValue(vm.allocate<ObjString>("3"))}), ContainsSubstring("parseInt"));
    REQUIRE_THAT(errorOf(vm, "int", {NilValue}), ContainsSubstring("must be a number, got nil"));
}

TEST_CASE("float converts, and an integer beyond the double range is an error", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "float", {i(3)}), f(3.0)));
    REQUIRE(same(call(vm, "float", {f(-0.0)}), f(-0.0)));
    Value huge = big(vm, "1" + std::string(400, '0'));
    REQUIRE_THAT(errorOf(vm, "float", {huge}), ContainsSubstring("too large to convert to float"));
}

TEST_CASE("isInt and isFloat are the only type tests and accept anything", "[stdmath]") {
    Vm vm;
    REQUIRE(asBool(call(vm, "isInt", {i(1)})));
    REQUIRE(asBool(call(vm, "isInt", {big(vm, "99999999999999999999999")})));
    REQUIRE_FALSE(asBool(call(vm, "isInt", {f(1.0)})));
    REQUIRE(asBool(call(vm, "isFloat", {f(1.0)})));
    REQUIRE_FALSE(asBool(call(vm, "isFloat", {NilValue})));
}

TEST_CASE("abs and sign keep their argument's type", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "abs", {i(-3)}), i(3)));
    REQUIRE(same(call(vm, "abs", {f(-2.5)}), f(2.5)));
    REQUIRE(stringify(call(vm, "abs", {i(std::numeric_limits<int64_t>::min())})) == "9223372036854775808");
    REQUIRE(same(call(vm, "sign", {i(-7)}), i(-1)));
    REQUIRE(same(call(vm, "sign", {i(0)}), i(0)));
    REQUIRE(same(call(vm, "sign", {big(vm, "100000000000000000000")}), i(1)));
    REQUIRE(same(call(vm, "sign", {f(-2.5)}), f(-1.0)));
    REQUIRE(same(call(vm, "sign", {f(0.0)}), f(0.0)));
    REQUIRE(same(call(vm, "sign", {f(-0.0)}), f(-0.0)));
    REQUIRE(same(call(vm, "sign", {f(kNan)}), f(kNan)));
}

TEST_CASE("min and max: numbers only, nan wins, ties return the first argument", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "min", {i(2), f(1.5)}), f(1.5)));
    REQUIRE(same(call(vm, "max", {i(2), f(1.5)}), i(2)));
    REQUIRE(same(call(vm, "min", {i(1), f(1.0)}), i(1)));
    REQUIRE(same(call(vm, "min", {f(1.0), i(1)}), f(1.0)));
    REQUIRE(same(call(vm, "max", {f(1.0), i(1)}), f(1.0)));
    REQUIRE(same(call(vm, "min", {f(kNan), i(1)}), f(kNan)));
    REQUIRE(same(call(vm, "min", {i(1), f(kNan)}), f(kNan)));
    REQUIRE(same(call(vm, "max", {i(1), f(kNan)}), f(kNan)));
    Value s = objValue(vm.allocate<ObjString>("a"));
    REQUIRE_THAT(errorOf(vm, "min", {s, s}), ContainsSubstring("min: argument must be a number, got string"));
}

TEST_CASE("minOf and maxOf scan a vector of numbers", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "maxOf", {vector(vm, {f(2.0), i(2), i(1)})}), f(2.0)));
    REQUIRE(same(call(vm, "minOf", {vector(vm, {i(3), f(-1.5), i(7)})}), f(-1.5)));
    REQUIRE(same(call(vm, "maxOf", {vector(vm, {i(3), f(kNan), i(7)})}), f(kNan)));
    REQUIRE_THAT(errorOf(vm, "minOf", {vector(vm, {})}), ContainsSubstring("minOf: the vector is empty"));
    REQUIRE_THAT(errorOf(vm, "maxOf", {vector(vm, {i(1), NilValue})}),
                 ContainsSubstring("elements must be numbers, got nil"));
    REQUIRE_THAT(errorOf(vm, "maxOf", {i(1)}), ContainsSubstring("must be a vector"));
}

TEST_CASE("clamp: bounds, nan, and lo > hi", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "clamp", {i(5), i(0), i(3)}), i(3)));
    REQUIRE(same(call(vm, "clamp", {i(-5), f(0.5), i(3)}), f(0.5)));
    REQUIRE(same(call(vm, "clamp", {i(2), i(0), i(3)}), i(2)));
    REQUIRE(same(call(vm, "clamp", {f(kNan), i(0), i(3)}), f(kNan)));
    REQUIRE(same(call(vm, "clamp", {i(1), i(0), f(kNan)}), f(kNan)));
    REQUIRE_THAT(errorOf(vm, "clamp", {i(5), i(10), i(0)}), ContainsSubstring("clamp: lo (10) is greater than hi (0)."));
}

TEST_CASE("rounding returns exact ints; round breaks ties to even", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "round", {f(2.5)}), i(2)));
    REQUIRE(same(call(vm, "round", {f(3.5)}), i(4)));
    REQUIRE(same(call(vm, "round", {f(-2.5)}), i(-2)));
    REQUIRE(same(call(vm, "round", {f(-0.5)}), i(0)));
    REQUIRE(same(call(vm, "round", {f(2.4999999999999996)}), i(2)));
    REQUIRE(same(call(vm, "round", {f(4503599627370497.0)}), i(4503599627370497)));
    REQUIRE(same(call(vm, "floor", {f(-0.5)}), i(-1)));
    REQUIRE(same(call(vm, "ceil", {f(-0.5)}), i(0)));
    REQUIRE(same(call(vm, "trunc", {f(-1.9)}), i(-1)));
    REQUIRE(same(call(vm, "floor", {i(7)}), i(7)));
    REQUIRE(stringify(call(vm, "floor", {f(1e30)})) == "1000000000000000019884624838656");
    REQUIRE_THAT(errorOf(vm, "ceil", {f(-kInf)}), ContainsSubstring("ceil: can't convert -inf to an integer."));
    REQUIRE_THAT(errorOf(vm, "round", {f(kNan)}), ContainsSubstring("round: can't convert nan"));
}

TEST_CASE("float functions give IEEE results outside their domain", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "sqrt", {i(16)}), f(4.0)));
    REQUIRE(std::isnan(asDouble(call(vm, "sqrt", {i(-1)}))));
    REQUIRE(same(call(vm, "log", {i(0)}), f(-kInf)));
    REQUIRE(std::isnan(asDouble(call(vm, "log", {i(-2)}))));
    REQUIRE(std::isnan(asDouble(call(vm, "asin", {i(2)}))));
    REQUIRE(same(call(vm, "exp", {i(1000)}), f(kInf)));
    REQUIRE(same(call(vm, "log2", {i(1024)}), f(10.0)));
    REQUIRE(same(call(vm, "log10", {i(1000)}), f(3.0)));
    REQUIRE(same(call(vm, "atan2", {i(0), i(-1)}), f(std::atan2(0.0, -1.0))));
    REQUIRE(same(call(vm, "cos", {i(0)}), f(1.0)));
    REQUIRE_THAT(errorOf(vm, "sin", {NilValue}), ContainsSubstring("sin: argument must be a number"));
}

TEST_CASE("gcd, lcm, isqrt: integers only, Python's signs", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "gcd", {i(-4), i(6)}), i(2)));
    REQUIRE(same(call(vm, "gcd", {i(0), i(0)}), i(0)));
    REQUIRE(same(call(vm, "lcm", {i(-4), i(6)}), i(12)));
    REQUIRE(same(call(vm, "lcm", {i(0), i(6)}), i(0)));
    REQUIRE(same(call(vm, "isqrt", {i(99)}), i(9)));
    REQUIRE(stringify(call(vm, "isqrt", {big(vm, "100000000000000000000000000000000000000")})) ==
            "10000000000000000000");
    REQUIRE_THAT(errorOf(vm, "isqrt", {i(-1)}), ContainsSubstring("must not be negative"));
    REQUIRE_THAT(errorOf(vm, "gcd", {f(4.0), i(6)}), ContainsSubstring("gcd: argument must be an integer, got float"));
}

TEST_CASE("modPow: floored result, modular inverse for a negative exponent", "[stdmath]") {
    Vm vm;
    REQUIRE(same(call(vm, "modPow", {i(2), i(10), i(1000)}), i(24)));
    REQUIRE(same(call(vm, "modPow", {i(2), i(10), i(-7)}), i(-5)));
    REQUIRE(same(call(vm, "modPow", {i(-2), i(3), i(5)}), i(2)));
    REQUIRE(same(call(vm, "modPow", {i(3), i(-1), i(7)}), i(5)));
    REQUIRE(same(call(vm, "modPow", {i(3), i(-2), i(7)}), i(4)));
    REQUIRE(same(call(vm, "modPow", {i(5), i(0), i(1)}), i(0)));
    REQUIRE(same(call(vm, "modPow", {i(2), i(-1), i(1)}), i(0)));
    REQUIRE(stringify(call(vm, "modPow", {i(3), big(vm, "1000000000000000000000000"), i(1000000007)})) ==
            "677911266");
    REQUIRE_THAT(errorOf(vm, "modPow", {i(2), i(-1), i(4)}), ContainsSubstring("2 has no inverse modulo 4"));
    REQUIRE_THAT(errorOf(vm, "modPow", {i(2), i(3), i(0)}), ContainsSubstring("modulus must not be zero"));
}

TEST_CASE("isNan and isInf: false for ints, an error for non-numbers", "[stdmath]") {
    Vm vm;
    REQUIRE(asBool(call(vm, "isNan", {f(kNan)})));
    REQUIRE_FALSE(asBool(call(vm, "isNan", {i(1)})));
    REQUIRE(asBool(call(vm, "isInf", {f(-kInf)})));
    REQUIRE_FALSE(asBool(call(vm, "isInf", {f(1e308)})));
    REQUIRE_THAT(errorOf(vm, "isNan", {NilValue}), ContainsSubstring("must be a number"));
}

TEST_CASE("inf and nan are float globals", "[stdmath]") {
    Vm vm;
    REQUIRE(same(*vm.getGlobal("inf"), f(kInf)));
    REQUIRE(std::isnan(asDouble(*vm.getGlobal("nan"))));
}

TEST_CASE("the generator is xoshiro256** seeded through SplitMix64", "[stdmath][random]") {
    // Reference values from an independent implementation of both published
    // algorithms; these pin the sequence on every platform.
    Random r(42);
    REQUIRE(r.next() == 0x15780b2e0c2ec716ULL);
    REQUIRE(r.next() == 0x6104d9866d113a7eULL);
    REQUIRE(r.next() == 0xae17533239e499a1ULL);
    Random zero(0);
    REQUIRE(zero.next() == 0x99ec5f36cb75f2b4ULL);
    REQUIRE(zero.next() == 0xbf6e1f784956452aULL);
}

TEST_CASE("seed makes random and randomInt repeatable", "[stdmath][random]") {
    Vm vm;
    call(vm, "seed", {i(42)});
    REQUIRE(same(call(vm, "random", {}), f(0.08386297105988216)));
    call(vm, "seed", {i(7)});
    std::vector<int64_t> rolls;
    for (int k = 0; k < 5; ++k) rolls.push_back(asSmallInt(call(vm, "randomInt", {i(1), i(6)})));
    REQUIRE(rolls == std::vector<int64_t>{1, 3, 1, 5, 3});
    // Only the low 64 bits of a seed count.
    call(vm, "seed", {big(vm, "18446744073709551658")});  // 2^64 + 42
    REQUIRE(same(call(vm, "random", {}), f(0.08386297105988216)));
    call(vm, "seed", {i(-1)});
    Value a = call(vm, "random", {});
    call(vm, "seed", {big(vm, "18446744073709551615")});  // 2^64 - 1
    REQUIRE(same(call(vm, "random", {}), a));
}

TEST_CASE("randomInt stays within any inclusive range, however large", "[stdmath][random]") {
    Vm vm;
    call(vm, "seed", {i(1)});
    for (int k = 0; k < 200; ++k) {
        int64_t n = asSmallInt(call(vm, "randomInt", {i(-3), i(3)}));
        REQUIRE(n >= -3);
        REQUIRE(n <= 3);
    }
    REQUIRE(same(call(vm, "randomInt", {i(5), i(5)}), i(5)));
    Value lo = big(vm, "-1267650600228229401496703205376");  // -(2^100)
    Value hi = big(vm, "1267650600228229401496703205376");
    bool sawBig = false;
    for (int k = 0; k < 50; ++k) {
        Value n = call(vm, "randomInt", {lo, hi});
        // Evaluated outside REQUIRE: MSVC can't compare a partial_ordering
        // with 0 inside Catch's expression decomposition.
        bool inRange = numeric::compare(n, lo) >= 0 && numeric::compare(n, hi) <= 0;
        REQUIRE(inRange);
        sawBig = sawBig || !isSmallInt(n);
    }
    REQUIRE(sawBig);
    // The full int64 range is 2^64 values: one draw, no rejection.
    Value full = call(vm, "randomInt", {i(std::numeric_limits<int64_t>::min()), i(std::numeric_limits<int64_t>::max())});
    REQUIRE(isSmallInt(full));
    REQUIRE_THAT(errorOf(vm, "randomInt", {i(2), i(1)}), ContainsSubstring("randomInt: lo (2) is greater than hi (1)."));
    REQUIRE_THAT(errorOf(vm, "randomInt", {f(1.0), i(2)}), ContainsSubstring("must be an integer, got float"));
    REQUIRE_THAT(errorOf(vm, "seed", {f(1.0)}), ContainsSubstring("seed: argument must be an integer"));
}

TEST_CASE("random is at least 0 and below 1", "[stdmath][random]") {
    Vm vm;
    for (int k = 0; k < 1000; ++k) {
        double d = asDouble(call(vm, "random", {}));
        REQUIRE(d >= 0.0);
        REQUIRE(d < 1.0);
    }
}
