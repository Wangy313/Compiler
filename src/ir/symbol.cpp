
#include "symbol.hpp"

#include <utility>

namespace semantic {

void SymbolTable::EnterScope() {
    symbols.emplace_back();
}

void SymbolTable::ExitScope() {
    if (!symbols.empty()) {
        symbols.pop_back();
    }
}

// 插入标量常量
bool SymbolTable::InsertConst(const std::string& name, int32_t value) {
    SymbolInfo info;
    info.kind = SymbolKind::Constant;
    info.const_value = value;
    return symbols.back().emplace(name, std::move(info)).second;
}

// 插入常量数组
bool SymbolTable::InsertConstArray(const std::string& name, const std::string& ir_name,
                                   const std::vector<int32_t>& dimensions,
                                   const std::vector<int32_t>& values) {
    SymbolInfo info;
    info.kind = SymbolKind::Constant;
    info.ir_name = ir_name;
    info.is_array = true;
    info.dimensions = dimensions;
    info.const_values = values;
    return symbols.back().emplace(name, std::move(info)).second;
}

// 插入标量变量
bool SymbolTable::InsertVariable(const std::string& name, const std::string& ir_name) {
    SymbolInfo info;
    info.kind = SymbolKind::Variable;
    info.ir_name = ir_name;
    return symbols.back().emplace(name, std::move(info)).second;
}

// 插入普通数组变量
bool SymbolTable::InsertArrayVariable(const std::string& name, const std::string& ir_name,
                                      const std::vector<int32_t>& dimensions) {
    SymbolInfo info;
    info.kind = SymbolKind::Variable;
    info.ir_name = ir_name;
    info.is_array = true;
    info.dimensions = dimensions;
    return symbols.back().emplace(name, std::move(info)).second;
}

// 插入数组形参
bool SymbolTable::InsertArrayParameter(const std::string& name, const std::string& ir_name,
                                       const std::vector<int32_t>& dimensions) {
    SymbolInfo info;
    info.kind = SymbolKind::Variable;
    info.ir_name = ir_name;
    info.is_array = true;
    info.is_array_param = true;
    info.dimensions = dimensions;
    return symbols.back().emplace(name, std::move(info)).second;
}

// 判断当前作用域是否存在符号
bool SymbolTable::Contains(const std::string& name) const {
    if (symbols.empty()) {
        return false;
    }
    const auto& current = symbols.back();
    return current.find(name) != current.end();
}

// 查询变量或常量
const SymbolInfo* SymbolTable::Lookup(const std::string& name) const {
    for (auto it = symbols.rbegin(); it != symbols.rend(); ++it) {
        auto symbol = it->find(name);
        if (symbol != it->end()) {
            return &symbol->second;
        }
    }
    return nullptr;
}

// 清空符号表
void SymbolTable::Clear() {
    symbols.clear();
}

} // namespace semantic
