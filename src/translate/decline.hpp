// translate/decline.hpp -- what a back end does not write: a Decline, whose message is the reason. The program is then refused
// with that reason (translate conform's "refused"), never written wrong. Thrown from deep inside a body and caught where a member
// or a program is isolated from the rest.
#pragma once

#include <string>

#include "core/error.hpp"

namespace cb::translate {

class Decline : public Error {
public:
    explicit Decline(const std::string& reason) : Error(reason) {}
    CB_ERROR_BOILERPLATE(Decline)
};

}  // namespace cb::translate
