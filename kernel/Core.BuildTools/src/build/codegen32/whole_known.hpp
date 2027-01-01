// The numbers that variables hold, in the trees of whole.hpp, put where they are read.
#pragma once

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

// A variable is a number wherever only one store reaches, and that is of a number: over calls, branches and loops. A test this decides goes, with the way that is
// not taken, and then it is looked at again. Two stores that both reach say nothing, even of the same number, and neither does one beside a way on which
// nothing was stored: that is how Visual C++ 2.0 has it (measured). Not in functions with exceptions or setjmp, nor where assembly jumps.
void put_known_numbers(Function& f);

}  // namespace cb::build::codegen32::whole
