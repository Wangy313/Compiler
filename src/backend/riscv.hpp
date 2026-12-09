#pragma once

#include <iosfwd>
#include <string>

namespace riscv_backend {

    void GenerateRiscv(const std::string &ir, std::ostream &out);

} // namespace riscv_backend
