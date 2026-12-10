#pragma once

#include <iosfwd>
#include <string>

namespace riscv_backend {

void GenerateRiscv(const std::string& ir, std::ostream& out, bool enable_reg_cache = false);

} // namespace riscv_backend
