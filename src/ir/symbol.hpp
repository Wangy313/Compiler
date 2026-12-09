
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace semantic {

// 符号类型
enum class SymbolKind { Constant, Variable };

// 符号信息
struct SymbolInfo {
    SymbolKind kind = SymbolKind::Variable;
    int32_t const_value = 0;     // 标量常量值
    std::string ir_name;         // 对应的 Koopa IR 地址
    bool is_array = false;       // 是否为数组
    bool is_array_param = false; // 是否为数组形参
    // 普通数组：保存全部维度，例如 [2, 3]
    // 数组形参：保存省略第一维后的维度，例如 [3]
    std::vector<int32_t> dimensions;   // 数组维度
    std::vector<int32_t> const_values; // 常量数组的展开元素值，按行优先顺序存储
};

// 符号表
class SymbolTable {
  public:
    // 加入
    void EnterScope();

    // 弹出
    void ExitScope();

    // 标量常量
    bool InsertConst(const std::string& name, int32_t value);

    // 常量数组
    bool InsertConstArray(const std::string& name, const std::string& ir_name,
                          const std::vector<int32_t>& dimensions,
                          const std::vector<int32_t>& values);

    // 标量变量
    bool InsertVariable(const std::string& name, const std::string& ir_name);

    // 普通数组变量
    bool InsertArrayVariable(const std::string& name, const std::string& ir_name,
                             const std::vector<int32_t>& dimensions);

    // 数组形参
    bool InsertArrayParameter(const std::string& name, const std::string& ir_name,
                              const std::vector<int32_t>& dimensions);

    // 判断当前作用域是否存在符号
    bool Contains(const std::string& name) const;

    // 查询符号
    const SymbolInfo* Lookup(const std::string& name) const;

    // 清空符号表
    void Clear();

  private:
    std::vector<std::unordered_map<std::string, SymbolInfo>> symbols;
};

} // namespace semantic
