// toolchain/asm/asm_value.hpp -- the numeric expression the small-CPU assemblers of the Odyssey 2 (8048) and Channel F (F8) read.
//
//     asm_value::eval("label+2", labels, lenient)       `$1F`, `0x1F`, `%101`, decimal, labels, `+` and `-`, and `<` / `>` before a term for its low / high byte
//
// With `lenient`, a name that is not in `labels` is 0 (an assembler's first pass needs only sizes). Throws ParseError for anything it cannot read.
// (The reader itself is toolchain/asm/asm_expr.hpp's, with asm_expr::kOdysseySyntax.)
#pragma once

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/error.hpp"
#include "core/text.hpp"
#include "toolchain/asm/asm_expr.hpp"
#include "toolchain/asm/labels.hpp"

namespace cb::decompile::asm_value {

inline std::int64_t eval(std::string_view expr, const NameLabels& labels, bool lenient = false) {
    return asm_expr::eval(expr, labels, asm_expr::kOdysseySyntax, 0, lenient);
}

}  // namespace cb::decompile::asm_value
