#pragma once

#include "backend/assembly.hpp"

namespace optimization {

bool OptimizePeephole(riscv_backend::Assembly& code);

} // namespace optimization
