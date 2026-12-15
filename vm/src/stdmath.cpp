#include "stdmath.hpp"

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "numeric.hpp"
#include "object.hpp"
#include "vm.hpp"

namespace iqalox {

namespace {

using numeric::BigInt;

[[noreturn]] void fail(const std::string& message) { throw RuntimeError(message); }

// --- Argument checks ---------------------------------------------------------

const Value& number(const char* fn, const Value& v) {
    if (!numeric::isNumber(v)) fail(std::string(fn) + ": argument must be a number, got " + typeName(v) + ".");
    return v;
}

// Integers only: a float is an error even when whole (decision 52).
const Value& integer(const char* fn, const Value& v) {
    if (!numeric::isInteger(v)) fail(std::string(fn) + ": argument must be an integer, got " + typeName(v) + ".");
    return v;
}

double floatOf(const char* fn, const Value& v) { return numeric::toDouble(number(fn, v)); }

bool isNanValue(const Value& v) { return isDouble(v) && std::isnan(asDouble(v)); }

bool less(const Value& a, const Value& b) { return numeric::compare(a, b) < 0; }

// --- 64-bit <-> BigInt (mini-gmp's `long` setters are 32-bit on Windows) ----

BigInt fromUint64(uint64_t n) {
    BigInt result;
    mpz_import(result.get(), 1, -1, sizeof n, 0, 0, &n);
    return result;
}

// n mod 2^64, i.e. n's low 64 bits in two's complement.
uint64_t low64(const BigInt& n) {
    BigInt r;
    mpz_fdiv_r_2exp(r.get(), n.get(), 64);
    uint64_t out = 0;
    mpz_export(&out, nullptr, -1, sizeof out, 0, 0, r.get());
    return out;
}

// --- Float -> integer --------------------------------------------------------

// An integral double as an exact integer Value. `fn` names the caller for
// the inf/nan error (decision 26: the rounding functions reject them).
Value integralValue(Vm& vm, const char* fn, double d) {
    if (std::isnan(d) || std::isinf(d)) {
        fail(std::string(fn) + ": can't convert " + numeric::formatFloat(d) + " to an integer.");
    }
    if (d >= -0x1.0p62 && d <= 0x1.0p62) return smallIntValue(static_cast<int64_t>(d));
    BigInt result;
    mpz_set_d(result.get(), d);
    return numeric::integerValue(vm, std::move(result));
}

// Round half to even (decision 26), independent of the FPU rounding mode.
double roundHalfEven(double x) {
    double down = std::floor(x);
    double fraction = x - down;  // exact for every double
    if (fraction < 0.5) return down;
    if (fraction > 0.5) return down + 1.0;
    return std::fmod(down, 2.0) == 0.0 ? down : down + 1.0;
}

template <double (*Round)(double)>
Value rounding(Vm& vm, const char* fn, const Value& v) {
    if (numeric::isInteger(number(fn, v))) return v;
    return integralValue(vm, fn, Round(asDouble(v)));
}

double floorOf(double x) { return std::floor(x); }
double ceilOf(double x) { return std::ceil(x); }
double truncOf(double x) { return std::trunc(x); }

// --- Types & conversion ------------------------------------------------------

Value nativeInt(Vm& vm, const std::vector<Value>& args) {
    const Value& v = args[0];
    if (isObj(v) && asObj(v)->type == ObjType::String) {
        fail("int: can't convert a string; use std.string.parseInt.");
    }
    return rounding<truncOf>(vm, "int", v);
}

Value nativeFloat(Vm&, const std::vector<Value>& args) {
    const Value& v = args[0];
    if (isObj(v) && asObj(v)->type == ObjType::String) {
        fail("float: can't convert a string; use std.string.parseFloat.");
    }
    return doubleValue(floatOf("float", v));
}

Value nativeIsInt(Vm&, const std::vector<Value>& args) { return boolValue(numeric::isInteger(args[0])); }

Value nativeIsFloat(Vm&, const std::vector<Value>& args) { return boolValue(numeric::isFloat(args[0])); }

// --- Basic -------------------------------------------------------------------

Value nativeAbs(Vm& vm, const std::vector<Value>& args) {
    const Value& v = number("abs", args[0]);
    if (isDouble(v)) return doubleValue(std::fabs(asDouble(v)));
    return less(v, smallIntValue(0)) ? numeric::negate(vm, v) : v;
}

// Same type as its argument (decision 46): `sign -2.5 == -1.0`, and a float
// zero or nan is returned as it is.
Value nativeSign(Vm&, const std::vector<Value>& args) {
    const Value& v = number("sign", args[0]);
    if (isDouble(v)) {
        double d = asDouble(v);
        if (std::isnan(d) || d == 0.0) return v;
        return doubleValue(std::copysign(1.0, d));
    }
    auto order = numeric::compare(v, smallIntValue(0));
    return smallIntValue(order < 0 ? -1 : (order > 0 ? 1 : 0));
}

// min/max: numbers only (decision 47); nan wins whichever position it is in
// (decision 48); a tie returns the earlier argument (decision 51).
Value pick(const char* fn, const Value& a, const Value& b, bool wantMax) {
    number(fn, a);
    number(fn, b);
    if (isNanValue(a)) return a;
    if (isNanValue(b)) return b;
    return (wantMax ? less(a, b) : less(b, a)) ? b : a;
}

Value nativeMin(Vm&, const std::vector<Value>& args) { return pick("min", args[0], args[1], false); }

Value nativeMax(Vm&, const std::vector<Value>& args) { return pick("max", args[0], args[1], true); }

Value pickOf(const char* fn, const Value& v, bool wantMax) {
    if (!isObj(v) || asObj(v)->type != ObjType::Vector) {
        fail(std::string(fn) + ": argument must be a vector, got " + typeName(v) + ".");
    }
    const auto& elements = static_cast<ObjVector*>(asObj(v))->elements;
    if (elements.empty()) fail(std::string(fn) + ": the vector is empty.");
    for (const Value& element : elements) {
        if (!numeric::isNumber(element)) {
            fail(std::string(fn) + ": elements must be numbers, got " + typeName(element) + ".");
        }
    }
    Value best = elements[0];
    for (const Value& element : elements) {
        if (isNanValue(element)) return element;
        if (wantMax ? less(best, element) : less(element, best)) best = element;
    }
    return best;
}

Value nativeMinOf(Vm&, const std::vector<Value>& args) { return pickOf("minOf", args[0], false); }

Value nativeMaxOf(Vm&, const std::vector<Value>& args) { return pickOf("maxOf", args[0], true); }

// lo > hi is an error (decision 50); nan wins (decision 48).
Value nativeClamp(Vm&, const std::vector<Value>& args) {
    const Value& x = number("clamp", args[0]);
    const Value& lo = number("clamp", args[1]);
    const Value& hi = number("clamp", args[2]);
    if (isNanValue(x)) return x;
    if (isNanValue(lo)) return lo;
    if (isNanValue(hi)) return hi;
    if (less(hi, lo)) {
        fail("clamp: lo (" + stringify(lo) + ") is greater than hi (" + stringify(hi) + ").");
    }
    if (less(x, lo)) return lo;
    if (less(hi, x)) return hi;
    return x;
}

// --- Rounding (ints out; inf/nan is an error) ---------------------------------

Value nativeFloor(Vm& vm, const std::vector<Value>& args) { return rounding<floorOf>(vm, "floor", args[0]); }
Value nativeCeil(Vm& vm, const std::vector<Value>& args) { return rounding<ceilOf>(vm, "ceil", args[0]); }
Value nativeRound(Vm& vm, const std::vector<Value>& args) { return rounding<roundHalfEven>(vm, "round", args[0]); }
Value nativeTrunc(Vm& vm, const std::vector<Value>& args) { return rounding<truncOf>(vm, "trunc", args[0]); }

// --- Floats out (IEEE results outside the domain, decision 45) ----------------

#define IQALOX_FLOAT_FN(NativeName, iqxName, expr)                         \
    Value NativeName(Vm&, const std::vector<Value>& args) {                \
        double x = floatOf(iqxName, args[0]);                              \
        return doubleValue(expr);                                          \
    }

IQALOX_FLOAT_FN(nativeSqrt, "sqrt", std::sqrt(x))
IQALOX_FLOAT_FN(nativeExp, "exp", std::exp(x))
IQALOX_FLOAT_FN(nativeLog, "log", std::log(x))
IQALOX_FLOAT_FN(nativeLog2, "log2", std::log2(x))
IQALOX_FLOAT_FN(nativeLog10, "log10", std::log10(x))
IQALOX_FLOAT_FN(nativeSin, "sin", std::sin(x))
IQALOX_FLOAT_FN(nativeCos, "cos", std::cos(x))
IQALOX_FLOAT_FN(nativeTan, "tan", std::tan(x))
IQALOX_FLOAT_FN(nativeAsin, "asin", std::asin(x))
IQALOX_FLOAT_FN(nativeAcos, "acos", std::acos(x))
IQALOX_FLOAT_FN(nativeAtan, "atan", std::atan(x))

#undef IQALOX_FLOAT_FN

Value nativeAtan2(Vm&, const std::vector<Value>& args) {
    double y = floatOf("atan2", args[0]);
    double x = floatOf("atan2", args[1]);
    return doubleValue(std::atan2(y, x));
}

// --- Integer ------------------------------------------------------------------

Value nativeGcd(Vm& vm, const std::vector<Value>& args) {
    BigInt a = numeric::toBigInt(integer("gcd", args[0]));
    BigInt b = numeric::toBigInt(integer("gcd", args[1]));
    BigInt result;
    mpz_gcd(result.get(), a.get(), b.get());
    return numeric::integerValue(vm, std::move(result));
}

Value nativeLcm(Vm& vm, const std::vector<Value>& args) {
    BigInt a = numeric::toBigInt(integer("lcm", args[0]));
    BigInt b = numeric::toBigInt(integer("lcm", args[1]));
    if (a.bitLength() + b.bitLength() > numeric::kMaxIntegerBits + 1) fail("Integer result too large.");
    BigInt result;
    mpz_lcm(result.get(), a.get(), b.get());
    return numeric::integerValue(vm, std::move(result));
}

Value nativeIsqrt(Vm& vm, const std::vector<Value>& args) {
    BigInt n = numeric::toBigInt(integer("isqrt", args[0]));
    if (mpz_sgn(n.get()) < 0) fail("isqrt: argument must not be negative, got " + n.toString() + ".");
    BigInt result;
    mpz_sqrt(result.get(), n.get());
    return numeric::integerValue(vm, std::move(result));
}

// b^e mod m, with the result floored like `%` (its sign follows m). A
// negative e uses b's inverse mod m (decision 49).
Value nativeModPow(Vm& vm, const std::vector<Value>& args) {
    BigInt base = numeric::toBigInt(integer("modPow", args[0]));
    BigInt exponent = numeric::toBigInt(integer("modPow", args[1]));
    BigInt modulus = numeric::toBigInt(integer("modPow", args[2]));
    if (mpz_sgn(modulus.get()) == 0) fail("modPow: modulus must not be zero.");
    BigInt m;
    mpz_abs(m.get(), modulus.get());
    BigInt result;
    if (mpz_cmp_ui(m.get(), 1) == 0) return smallIntValue(0);
    if (mpz_sgn(exponent.get()) < 0) {
        BigInt inverse;
        if (mpz_invert(inverse.get(), base.get(), m.get()) == 0) {
            fail("modPow: " + base.toString() + " has no inverse modulo " + m.toString() +
                 ", so a negative exponent is undefined.");
        }
        mpz_neg(exponent.get(), exponent.get());
        base = std::move(inverse);
    }
    mpz_powm(result.get(), base.get(), exponent.get(), m.get());  // in [0, |m|)
    if (mpz_sgn(modulus.get()) < 0 && mpz_sgn(result.get()) != 0) {
        mpz_add(result.get(), result.get(), modulus.get());  // into (m, 0]
    }
    return numeric::integerValue(vm, std::move(result));
}

// --- Float specials -------------------------------------------------------------

Value nativeIsNan(Vm&, const std::vector<Value>& args) {
    const Value& v = number("isNan", args[0]);
    return boolValue(isDouble(v) && std::isnan(asDouble(v)));
}

Value nativeIsInf(Vm&, const std::vector<Value>& args) {
    const Value& v = number("isInf", args[0]);
    return boolValue(isDouble(v) && std::isinf(asDouble(v)));
}

// --- Random ---------------------------------------------------------------------

Value nativeRandom(Vm& vm, const std::vector<Value>&) { return doubleValue(vm.random.nextDouble()); }

// A uniform integer in [lo, hi], both inclusive. Ranges of any size: beyond
// 64 bits, whole random words are drawn and the excess rejected.
Value nativeRandomInt(Vm& vm, const std::vector<Value>& args) {
    BigInt lo = numeric::toBigInt(integer("randomInt", args[0]));
    BigInt hi = numeric::toBigInt(integer("randomInt", args[1]));
    if (mpz_cmp(lo.get(), hi.get()) > 0) {
        fail("randomInt: lo (" + lo.toString() + ") is greater than hi (" + hi.toString() + ").");
    }
    BigInt span;  // hi - lo + 1, at least 1
    mpz_sub(span.get(), hi.get(), lo.get());
    mpz_add_ui(span.get(), span.get(), 1);
    // Draw exactly as many bits as span - 1 needs, rejecting draws >= span.
    BigInt largest;
    mpz_sub_ui(largest.get(), span.get(), 1);
    uint64_t bits = largest.bitLength();
    BigInt offset;
    if (bits < 64) {
        offset = fromUint64(vm.random.below(low64(span)));
    } else if (bits == 64) {
        uint64_t top = low64(largest);
        offset = fromUint64(top == UINT64_MAX ? vm.random.next() : vm.random.below(top + 1));
    } else {
        do {
            offset = BigInt();
            for (uint64_t drawn = 0; drawn < bits; drawn += 64) {
                mpz_mul_2exp(offset.get(), offset.get(), 64);
                BigInt word = fromUint64(vm.random.next());
                mpz_add(offset.get(), offset.get(), word.get());
            }
            mpz_fdiv_r_2exp(offset.get(), offset.get(), static_cast<mp_bitcnt_t>(bits));
        } while (mpz_cmp(offset.get(), span.get()) >= 0);
    }
    mpz_add(offset.get(), offset.get(), lo.get());
    return numeric::integerValue(vm, std::move(offset));
}

// Any integer seeds the generator; only its low 64 bits (two's complement)
// matter, so `seed n` and `seed (n + 2 ^ 64)` give the same sequence.
Value nativeSeed(Vm& vm, const std::vector<Value>& args) {
    vm.random.reseed(low64(numeric::toBigInt(integer("seed", args[0]))));
    return NilValue;
}

constexpr NativeSpec kMathNatives[] = {
    {"int", 1, nativeInt},         {"float", 1, nativeFloat},   {"isInt", 1, nativeIsInt},
    {"isFloat", 1, nativeIsFloat}, {"abs", 1, nativeAbs},       {"sign", 1, nativeSign},
    {"clamp", 3, nativeClamp},     {"min", 2, nativeMin},       {"max", 2, nativeMax},
    {"minOf", 1, nativeMinOf},     {"maxOf", 1, nativeMaxOf},   {"floor", 1, nativeFloor},
    {"ceil", 1, nativeCeil},       {"round", 1, nativeRound},   {"trunc", 1, nativeTrunc},
    {"sqrt", 1, nativeSqrt},       {"exp", 1, nativeExp},       {"log", 1, nativeLog},
    {"log2", 1, nativeLog2},       {"log10", 1, nativeLog10},   {"sin", 1, nativeSin},
    {"cos", 1, nativeCos},         {"tan", 1, nativeTan},       {"asin", 1, nativeAsin},
    {"acos", 1, nativeAcos},       {"atan", 1, nativeAtan},     {"atan2", 2, nativeAtan2},
    {"gcd", 2, nativeGcd},         {"lcm", 2, nativeLcm},       {"isqrt", 1, nativeIsqrt},
    {"modPow", 3, nativeModPow},   {"isNan", 1, nativeIsNan},   {"isInf", 1, nativeIsInf},
    {"random", 0, nativeRandom},   {"randomInt", 2, nativeRandomInt}, {"seed", 1, nativeSeed},
};

uint64_t splitMix64(uint64_t& x) {
    uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

}  // namespace

std::span<const NativeSpec> mathNatives() { return kMathNatives; }

Random::Random() {
    std::random_device device;
    reseed((static_cast<uint64_t>(device()) << 32) ^ device());
}

void Random::reseed(uint64_t seed) {
    for (uint64_t& word : state_) word = splitMix64(seed);
}

// xoshiro256** 1.0 (Blackman and Vigna, public domain reference code).
uint64_t Random::next() {
    uint64_t result = rotl(state_[1] * 5, 7) * 9;
    uint64_t t = state_[1] << 17;
    state_[2] ^= state_[0];
    state_[3] ^= state_[1];
    state_[1] ^= state_[2];
    state_[0] ^= state_[3];
    state_[2] ^= t;
    state_[3] = rotl(state_[3], 45);
    return result;
}

uint64_t Random::below(uint64_t bound) {
    // Accept only draws under the largest multiple of bound, so every
    // residue is equally likely.
    uint64_t threshold = (uint64_t{0} - bound) % bound;  // 2^64 mod bound
    for (;;) {
        uint64_t x = next();
        if (x >= threshold) return x % bound;
    }
}

}  // namespace iqalox
