#pragma once

#include "backend/assembly.hpp"

namespace optimization {

bool ScheduleInstructions(riscv_backend::Assembly& code);

} // namespace optimization
