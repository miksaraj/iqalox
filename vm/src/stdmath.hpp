#pragma once

#include <cstdint>
#include <span>

#include "object.hpp"

namespace iqalox {

// `std.math`'s natives (docs/PLAN-0.4.md decisions 11 and 26, refined by
// decisions 45-52 at Phase 5 start). `pi`, `e` and `tau` are not here: they
// are `pub var`s in `compiler/src/Stdlib.fs`'s source half, so the compiler
// knows their values (constant folding, the division-by-zero check).
struct NativeSpec {
    const char* name;
    int arity;
    ObjNativeFunction::Fn function;
};

// Every `std.math` native function, registered by `Vm::defineNatives`.
std::span<const NativeSpec> mathNatives();

// `inf` and `nan` are plain float globals, not functions. They stay out of
// the compiler's constants because `compiler/` never folds a non-finite
// value.
inline constexpr const char* kInfName = "inf";
inline constexpr const char* kNanName = "nan";

// The pinned random generator behind `random`, `randomInt` and `seed`:
// xoshiro256** seeded through SplitMix64, as the algorithm's authors
// recommend. Same seed, same sequence, on every platform (docs/PLAN-0.4.md
// §2 item 4). Each `Vm` owns one, seeded from `std::random_device`.
class Random {
public:
    Random();
    explicit Random(uint64_t seed) { reseed(seed); }

    void reseed(uint64_t seed);
    uint64_t next();
    // A float in [0, 1) with 53 random bits.
    double nextDouble() { return static_cast<double>(next() >> 11) * 0x1.0p-53; }
    // A uniform integer in [0, bound), bound > 0, by rejection, so no value
    // is favoured.
    uint64_t below(uint64_t bound);

private:
    uint64_t state_[4];
};

}  // namespace iqalox
