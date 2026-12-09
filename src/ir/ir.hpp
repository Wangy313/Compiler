#pragma once

#include <string>

class BaseAST;

namespace ir {
std::string GenerateIR(const BaseAST& root);
}
