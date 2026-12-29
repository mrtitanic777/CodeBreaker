#include "build/front/target.hpp"

namespace cb::build::front {

Target Target::bits16(Model model) {
    Target t;
    t.model = model;
    return t;
}

Target Target::bits32() {
    Target t;
    t.machine = Machine::Bits32;
    t.model = Model::Flat;
    t.version = 900;
    t.processor = 4;
    t.packing = 8;
    return t;
}

}  // namespace cb::build::front
