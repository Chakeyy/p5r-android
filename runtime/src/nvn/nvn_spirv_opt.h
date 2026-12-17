#pragma once

#include <cstdint>
#include <vector>

namespace nx::nvn {

// Self-verifying in-tree SPIR-V optimizer:
//   1. Local BB store-to-load forwarding + overwritten dead-store removal
//   2. Cooper-Harvey-Kennedy dominator-checked single-store Function-var mem2reg
//   3. Dominator-tree GVN/CSE (OpAccessChain, immutable Uniform/Input OpLoad, pure SSA ops,
//      pure GLSL.std.450 OpExtInst) + exact IEEE-754/NaN-safe local algebraic folds
//   4. Iterative pure-SSA DCE + dead debug-opcode cleanup (preserves descriptor OpNames)
//   5. Strict post-pass SSA textual-order, dominance (incl. OpPhi), and zero-dead-ID verification
// Returns true and swaps `words` only if the module shrinks and passes all self-checks.
bool optimize_spirv_dce(std::vector<uint32_t>& words);

}  // namespace nx::nvn
