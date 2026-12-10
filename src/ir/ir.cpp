#include "ir/ir.hpp"
#include "front/ast.hpp"
#include "symbol.hpp"
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string.h>
#include <unordered_map>
#include <vector>

namespace ir {
namespace {

class Generator {
  public:
    std::string Generate(const BaseAST& root) {
        EmitBuiltinDecls(); // 统一处理内置函数注册和 IR 声明。
        Emit(root);
        return out.str();
    }

  private:
    std::ostringstream out;        // IR文本
    int next_temp = 0;             // 函数中间结果编号
    int next_label = 0;            // 基本块编号
    semantic::SymbolTable symbols; // 变量符号表
    bool block_terminated = false; // 当前基本块是否已经终结
    struct LoopInfo {
        std::string entry_label; // continue 的跳转目标
        std::string end_label;   // break 的跳转目标
    };
    std::vector<LoopInfo> loop_stack;  // 循环栈
    bool current_func_is_void = false; // 函数是否为 void 类型
    struct ParamInfo {                 // 函数形参信息
        bool is_array = false;
        std::vector<int32_t> dimensions; // 数组形参保存省略第一维之后的维度
    };
    struct FunctionInfo { // 函数信息
        bool is_void = false;
        size_t param_count = 0;
        std::vector<ParamInfo> params; // 保存每个形参的类型信息
    };
    std::unordered_map<std::string, FunctionInfo> functions; // 函数符号表

    void EmitBuiltinDecls() {
        // 注册内置函数信息
        functions.emplace("getint", FunctionInfo{false, 0, {}});
        functions.emplace("getch", FunctionInfo{false, 0, {}});
        functions.emplace("putint", FunctionInfo{true, 1, {}});
        functions.emplace("putch", FunctionInfo{true, 1, {}});

        // 新增计时函数
        functions.emplace("starttime", FunctionInfo{true, 0, {}});
        functions.emplace("stoptime", FunctionInfo{true, 0, {}});

        // getarray(int a[])
        ParamInfo getarray_param;
        getarray_param.is_array = true;
        functions.emplace("getarray", FunctionInfo{false, 1, {getarray_param}});

        // putarray(int n, int a[])
        ParamInfo putarray_scalar;
        ParamInfo putarray_array;
        putarray_array.is_array = true;
        functions.emplace("putarray", FunctionInfo{true, 2, {putarray_scalar, putarray_array}});

        // 生成 Koopa IR 声明
        out << "decl @getint(): i32\n";
        out << "decl @getch(): i32\n";
        out << "decl @putint(i32)\n";
        out << "decl @putch(i32)\n";
        out << "decl @getarray(*i32): i32\n";
        out << "decl @putarray(i32, *i32)\n";

        // 新增计时函数声明
        out << "decl @starttime()\n";
        out << "decl @stoptime()\n";

        out << "\n";
    }

    // 生成左值对应的内存地址
    std::string EmitLValAddress(const LValAST& lval) {
        const auto* info = symbols.Lookup(lval.ident);
        if (info == nullptr) {
            throw std::runtime_error("Undefined symbol: " + lval.ident);
        }
        // 普通标量变量
        if (!info->is_array) {
            if (!lval.indices.empty()) {
                throw std::runtime_error("Scalar cannot be indexed");
            }
            if (info->kind == semantic::SymbolKind::Constant) {
                throw std::runtime_error("Scalar constant has no address");
            }
            return info->ir_name;
        }
        // 计算数组实际维度
        // 普通数组：[2, 3]，维度为 2
        // 数组形参 a[][3]，保存的维度为 [3]，
        // 实际维度为 2
        size_t rank = info->dimensions.size();
        if (info->is_array_param) {
            rank += 1;
        }
        // 当前阶段要求必须完整访问到数组元素
        if (lval.indices.size() != rank) {
            throw std::runtime_error("Invalid array index count");
        }
        // 从数组基地址开始计算
        std::string address = info->ir_name;
        // 逐维计算元素地址
        for (size_t i = 0; i < lval.indices.size(); i++) {
            // 计算当前维度的下标
            std::string index = EmitExpr(*lval.indices[i]);
            std::string result = "%" + std::to_string(next_temp++);
            // 数组形参的第一维使用 getptr  后续维度使用 getelemptr
            // 普通数组的所有维度均使用 getelemptr
            if (info->is_array_param && i == 0) {
                out << "  " << result << " = getptr " << address << ", " << index << "\n";
            } else {
                out << "  " << result << " = getelemptr " << address << ", " << index << "\n";
            }
            address = result;
        }
        return address;
    }

    // 接收AST表达式节点，返回Koopa IR
    std::string EmitExpr(const ExprAST& expr) {
        if (auto number = dynamic_cast<const NumberAST*>(&expr)) {
            return std::to_string(number->number);
        }
        if (auto lval = dynamic_cast<const LValAST*>(&expr)) {
            const auto* info = symbols.Lookup(lval->ident);
            if (info == nullptr) {
                throw std::runtime_error("Undefined symbol: " + lval->ident);
            }
            // 标量常量：直接返回编译期数值
            if (info->kind == semantic::SymbolKind::Constant && !info->is_array) {
                if (!lval->indices.empty()) {
                    throw std::runtime_error("Scalar constant cannot be indexed");
                }
                return std::to_string(info->const_value);
            }
            // 获取变量或数组元素的地址
            std::string address = EmitLValAddress(*lval);
            // 读取对应地址中的数值
            std::string result = "%" + std::to_string(next_temp++);
            out << "  " << result << " = load " << address << "\n";
            return result;
        }

        if (auto unary = dynamic_cast<const UnaryExprAST*>(&expr)) { // 一元表达式
            const auto operand = EmitExpr(*unary->operand);
            if (unary->op == '+') {
                return operand;
            }
            const auto result = "%" + std::to_string(next_temp++);
            if (unary->op == '-') {
                out << "  " << result << " = sub 0, " << operand << "\n";
            } else if (unary->op == '!') {
                out << "  " << result << " = eq " << operand << ", 0\n";
            } else {
                throw std::runtime_error("Unsupported unary operator");
            }
            return result;
        }

        if (auto binary = dynamic_cast<const BinaryExprAST*>(&expr)) { // 二元表达式
            const auto left = EmitExpr(*binary->lhs);
            const std::string& op = binary->op;
            // Koopa IR 只支持按位与或, 而不支持逻辑与或, 需要先转换为0/1
            if (op == "&&" || op == "||") {
                int id = next_label++; // 分配唯一的基本块编号
                std::string rhs_label = "%logic_rhs_" + std::to_string(id);
                std::string end_label = "%logic_end_" + std::to_string(id);
                // 分配临时内存，用来保存逻辑运算结果
                std::string result_addr = "%" + std::to_string(next_temp++);
                out << "  " << result_addr << " = alloc i32\n";
                if (op == "&&") {
                    out << "  store 0, " << result_addr << "\n";
                    out << "  br " << left << ", " << rhs_label << ", " << end_label << "\n";
                } else {
                    out << "  store 1, " << result_addr << "\n";
                    out << "  br " << left << ", " << end_label << ", " << rhs_label << "\n";
                }
                out << rhs_label << ":\n";
                block_terminated = false;
                const auto right = EmitExpr(*binary->rhs);
                std::string right_bool = "%" + std::to_string(next_temp++);
                out << "  " << right_bool << " = ne " << right << ", 0\n";
                out << "  store " << right_bool << ", " << result_addr << "\n";
                out << "  jump " << end_label << "\n";
                out << end_label << ":\n";
                block_terminated = false;
                std::string result = "%" + std::to_string(next_temp++);
                out << "  " << result << " = load " << result_addr << "\n";
                return result;
            }
            // 普通二元运算直接计算右操作数
            const auto right = EmitExpr(*binary->rhs);
            // 算术运算和比较运算
            std::string ir_op;
            if (op == "+")
                ir_op = "add";
            else if (op == "-")
                ir_op = "sub";
            else if (op == "*")
                ir_op = "mul";
            else if (op == "/")
                ir_op = "div";
            else if (op == "%")
                ir_op = "mod";
            else if (op == "<")
                ir_op = "lt";
            else if (op == ">")
                ir_op = "gt";
            else if (op == "<=")
                ir_op = "le";
            else if (op == ">=")
                ir_op = "ge";
            else if (op == "==")
                ir_op = "eq";
            else if (op == "!=")
                ir_op = "ne";
            else {
                throw std::runtime_error("Unsupported binary operator: " + op);
            }

            const auto result = "%" + std::to_string(next_temp++); // 生成当前计算指令
            out << "  " << result << " = " << ir_op << " " << left << ", " << right << "\n";
            return result;
        }
        if (auto call = dynamic_cast<const CallExprAST*>(&expr)) {
            return EmitCallExpr(*call);
        }
        throw std::runtime_error("Unsupported expression");
    }

    void Emit(const BaseAST& node) { // Emit 只写文本；遇到需要取值的表达式时，再交给 EmitExpr。
        if (auto unit = dynamic_cast<const CompUnitAST*>(&node)) {
            symbols.Clear();
            symbols.EnterScope();
            for (const auto& item : unit->items) {
                if (auto decl = dynamic_cast<const VarDeclAST*>(item.get())) { // 全局变量
                    EmitGlobalVarDecl(*decl);
                } else if (auto decl = dynamic_cast<const ConstDeclAST*>(item.get())) { // 全局常量
                    EmitConstDecl(*decl, true);
                } else {
                    Emit(*item); // 函数定义等其他节点
                }
            }
            functions.clear();
            symbols.ExitScope();
        } else if (auto function = dynamic_cast<const FuncDefAST*>(&node)) {
            EmitFuncDef(*function);
        } else if (auto block = dynamic_cast<const BlockAST*>(&node)) {
            symbols.EnterScope();
            for (const auto& item : block->items) {
                if (block_terminated) { // return 之后不再生成指令
                    break;
                }
                Emit(*item);
            }
            symbols.ExitScope();
        } else if (auto stmt = dynamic_cast<const StmtAST*>(&node)) {
            if (stmt->expr) {
                if (current_func_is_void) {
                    throw std::runtime_error("Void function returns a value");
                }
                const auto result = EmitExpr(*stmt->expr);
                out << "  ret " << result << "\n";
            } else {
                if (!current_func_is_void) {
                    throw std::runtime_error("Int function returns no value");
                }
                out << "  ret\n";
            }
            block_terminated = true;
        } else if (auto decl = dynamic_cast<const ConstDeclAST*>(&node)) {
            EmitConstDecl(*decl);
        } else if (auto decl = dynamic_cast<const VarDeclAST*>(&node)) {
            EmitVarDecl(*decl);
        } else if (auto decl = dynamic_cast<const AssignStmtAST*>(&node)) {
            EmitAssignStmt(*decl);
        } else if (auto stmt = dynamic_cast<const ExprStmtAST*>(&node)) {
            if (stmt->expr != nullptr) {
                if (auto call = dynamic_cast<const CallExprAST*>(stmt->expr.get())) {
                    EmitCallExpr(*call, true);
                } else {
                    EmitExpr(*stmt->expr);
                }
            }
        } else if (auto stmt = dynamic_cast<const IfStmtAST*>(&node)) {
            EmitIfStmt(*stmt);
        } else if (auto stmt = dynamic_cast<const WhileStmtAST*>(&node)) {
            EmitWhileStmt(*stmt);
        } else if (auto stmt = dynamic_cast<const BreakStmtAST*>(&node)) {
            EmitBreakStmt(*stmt);
        } else if (auto stmt = dynamic_cast<const ContinueStmtAST*>(&node)) {
            EmitContinueStmt(*stmt);
        } else {
            // std::cout << "Type: " << typeid(*node).name() << std::endl;
            // std::string s = typeid(node).name();
            throw std::runtime_error("Unsupported AST node");
        }
    }

    // 常量编译期求值函数
    int32_t EvalConst(const ExprAST& expr) {
        if (auto number = dynamic_cast<const NumberAST*>(&expr)) {
            return number->number;
        }

        if (auto lval = dynamic_cast<const LValAST*>(&expr)) {
            const auto* info = symbols.Lookup(lval->ident);
            if (info == nullptr) {
                throw std::runtime_error("Undefined constant: " + lval->ident);
            }
            if (info->kind != semantic::SymbolKind::Constant) {
                throw std::runtime_error("Variable used in constant expression: " + lval->ident);
            }
            if (!info->is_array) { // 普通标量常量
                if (!lval->indices.empty()) {
                    throw std::runtime_error("Scalar constant cannot be indexed");
                }
                return info->const_value;
            }
            if (lval->indices.size() != info->dimensions.size()) { // 常量数组
                throw std::runtime_error("Invalid constant array index count");
            }
            size_t offset = 0; // 将多维下标转换为线性下标
            for (size_t i = 0; i < lval->indices.size(); ++i) {
                // 下标也必须在编译期求值
                int32_t index = EvalConst(*lval->indices[i]);
                int32_t dim = info->dimensions[i];
                if (index < 0 || index >= dim) {
                    throw std::runtime_error("Constant array index out of bounds");
                }
                offset = offset * dim + index;
            }
            // 从符号表中获取常量数组元素
            return info->const_values.at(offset);
        }

        if (auto unary = dynamic_cast<const UnaryExprAST*>(&expr)) {
            int32_t value = EvalConst(*unary->operand);
            switch (unary->op) {
            case '+':
                return value;
            case '-':
                return -value;
            case '!':
                return !value;
            default:
                throw std::runtime_error("Unsupported unary operator");
            }
        }
        if (auto binary = dynamic_cast<const BinaryExprAST*>(&expr)) {
            const std::string& op = binary->op;
            if (op == "&&") { // 逻辑与：左边为假就不求值右边
                int32_t left = EvalConst(*binary->lhs);
                if (left == 0) {
                    return 0;
                }
                return EvalConst(*binary->rhs) != 0;
            }
            if (op == "||") { // 逻辑或：左边为真就不求值右边
                int32_t left = EvalConst(*binary->lhs);
                if (left != 0) {
                    return 1;
                }
                return EvalConst(*binary->rhs) != 0;
            }
            int32_t left = EvalConst(*binary->lhs);
            int32_t right = EvalConst(*binary->rhs);
            // 算术运算
            if (op == "+")
                return left + right;
            if (op == "-")
                return left - right;
            if (op == "*")
                return left * right;
            if (op == "/" || op == "%") {
                if (right == 0) {
                    throw std::runtime_error("Division by zero in constant expression");
                }
                if (op == "/")
                    return left / right;
                return left % right;
            }
            // 比较运算
            if (op == "<")
                return left < right;
            if (op == ">")
                return left > right;
            if (op == "<=")
                return left <= right;
            if (op == ">=")
                return left >= right;
            if (op == "==")
                return left == right;
            if (op == "!=")
                return left != right;
            throw std::runtime_error("Unsupported binary operator: " + op);
        }
        throw std::runtime_error("Unsupported constant expression");
    }

    // 获取标量初始化表达式
    const ExprAST& GetScalarInitExpr(const InitValAST& init) {
        if (init.is_list || init.expr == nullptr) {
            throw std::runtime_error("Invalid scalar initializer");
        }
        return *init.expr;
    }

    // 编译期计算数组各维度的长度
    std::vector<int32_t> EvalDimensions(const std::vector<std::unique_ptr<ExprAST>>& dimensions) {
        std::vector<int32_t> result;
        for (const auto& dim : dimensions) {
            int32_t value = EvalConst(*dim);
            if (value < 0) {
                throw std::runtime_error("Invalid array dimension");
            }
            result.push_back(value);
        }
        return result;
    }

    // 根据数组维度生成 Koopa IR - global @a = alloc [[i32, 3], 2], zeroinit
    std::string BuildArrayType(const std::vector<int32_t>& dimensions) {
        std::string type = "i32";
        for (auto it = dimensions.rbegin(); it != dimensions.rend(); ++it) {
            type = "[" + type + ", " + std::to_string(*it) + "]";
        }
        return type;
    }

    // 计算各层数组包含的元素数量
    std::vector<size_t> BuildSuffixSizes(const std::vector<int32_t>& dimensions) {
        std::vector<size_t> sizes(dimensions.size() + 1, 1);
        for (size_t i = dimensions.size(); i > 0; --i) {
            if (dimensions[i - 1] <= 0) {
                throw std::runtime_error("Unsupported non-positive array dimension");
            }
            size_t dim = static_cast<size_t>(dimensions[i - 1]);
            if (sizes[i] > std::numeric_limits<size_t>::max() / dim) {
                throw std::runtime_error("Array size overflow");
            }
            sizes[i - 1] = sizes[i] * dim;
        }
        return sizes;
    }

    // 递归展开数组初始化器
    void FlattenInitList(const InitValAST& init, const std::vector<size_t>& sizes, size_t depth,
                         size_t start, std::vector<const ExprAST*>& result) {
        if (!init.is_list) {
            throw std::runtime_error("Expected initializer list");
        }
        size_t rank = sizes.size() - 1;
        size_t cursor = start;
        size_t end = start + sizes[depth];
        for (const auto& element : init.elements) {
            if (cursor >= end) {
                throw std::runtime_error("Too many array initializers");
            }
            if (!element->is_list) {
                // 普通表达式，占用一个元素位置
                if (!element->expr) {
                    throw std::runtime_error("Invalid initializer expression");
                }
                result[cursor] = element->expr.get();
                ++cursor;
            } else {
                // 查找当前位置对应的子数组层级
                size_t next_depth = depth + 1;
                while (next_depth < rank && (cursor - start) % sizes[next_depth] != 0) {
                    ++next_depth;
                }
                if (next_depth >= rank) {
                    throw std::runtime_error("Invalid nested initializer");
                }
                if (sizes[next_depth] > end - cursor) {
                    throw std::runtime_error("Too many array initializers");
                }
                // 递归初始化子数组
                FlattenInitList(*element, sizes, next_depth, cursor, result);
                // 无论显式初始化多少元素，
                // 都跳过整个子数组
                cursor += sizes[next_depth];
            }
        }
    }

    // 将数组初始化器展开为一维表达式序列
    std::vector<const ExprAST*> FlattenArrayInit(const InitValAST& init,
                                                 const std::vector<int32_t>& dimensions) {
        auto sizes = BuildSuffixSizes(dimensions);
        // nullptr 表示隐式初始化为 0
        std::vector<const ExprAST*> result(sizes[0], nullptr);
        FlattenInitList(init, sizes, 0, 0, result);
        return result;
    }

    // 根据线性下标生成数组元素地址
    std::string EmitArrayElementAddress(const std::string& ir_name,
                                        const std::vector<size_t>& sizes, size_t offset) {
        std::string address = ir_name;
        for (size_t d = 0; d + 1 < sizes.size(); ++d) {
            // 将线性下标转换为当前维度的下标
            size_t index = offset / sizes[d + 1];
            offset %= sizes[d + 1];
            std::string result = "%" + std::to_string(next_temp++);
            out << "  " << result << " = getelemptr " << address << ", " << index << "\n";
            address = result;
        }
        return address;
    }

    // 生成局部数组初始化指令
    void EmitLocalArrayInit(const std::string& ir_name, const std::vector<int32_t>& dimensions,
                            const InitValAST& init) {
        auto values = FlattenArrayInit(init, dimensions);
        auto sizes = BuildSuffixSizes(dimensions);
        for (size_t i = 0; i < values.size(); ++i) {
            // 计算当前元素的初始化值
            std::string value = "0";
            if (values[i] != nullptr) {
                value = EmitExpr(*values[i]);
            }
            std::string address = EmitArrayElementAddress(ir_name, sizes, i);
            out << "  store " << value << ", " << address << "\n";
        }
    }

    // 递归构造 Koopa 聚合初始化器 - 将一维数组重新折叠成多维树状结构
    std::string BuildAggregateInit(const std::vector<int32_t>& dimensions,
                                   const std::vector<int32_t>& values, size_t depth,
                                   size_t& offset) {
        // 已经到达单个整数元素
        if (depth == dimensions.size()) {
            return std::to_string(values.at(offset++));
        }
        std::string result = "{";
        for (int32_t i = 0; i < dimensions[depth]; ++i) {
            if (i != 0) {
                result += ", ";
            }
            result += BuildAggregateInit(dimensions, values, depth + 1, offset);
        }
        result += "}";
        return result;
    }

    // 编译期计算数组初始化值
    std::vector<int32_t> EvalArrayInit(const InitValAST& init,
                                       const std::vector<int32_t>& dimensions) {
        auto expressions = FlattenArrayInit(init, dimensions);
        std::vector<int32_t> values(expressions.size(), 0);
        for (size_t i = 0; i < expressions.size(); ++i) {
            if (expressions[i] != nullptr) {
                values[i] = EvalConst(*expressions[i]);
            }
        }
        return values;
    }

    // 生成常量声明的 IR
    void EmitConstDecl(const ConstDeclAST& decl, bool is_global = false) {
        for (const auto& def : decl.defs) {
            // 检查重复定义
            if (symbols.Contains(def->ident) || (is_global && functions.count(def->ident))) {
                throw std::runtime_error("Duplicate symbol: " + def->ident);
            }
            // 普通标量常量
            if (def->dimensions.empty()) {
                int32_t value = EvalConst(GetScalarInitExpr(*def->init));
                symbols.InsertConst(def->ident, value);
                continue;
            }
            auto dimensions = EvalDimensions(def->dimensions);   // 计算数组维度
            auto values = EvalArrayInit(*def->init, dimensions); // 编译期计算所有初始化值
            std::string type = BuildArrayType(dimensions);       // 构造 Koopa 数组类型
            std::string ir_name;
            if (is_global) {
                ir_name = "@" + def->ident; // 全局常量数组
                size_t offset = 0;
                std::string init = BuildAggregateInit(dimensions, values, 0, offset);
                out << "global " << ir_name << " = alloc " << type << ", " << init << "\n";
            } else {
                ir_name = "%" + std::to_string(next_temp++); // 局部常量数组
                out << "  " << ir_name << " = alloc " << type << "\n";
                EmitLocalConstArrayInit(ir_name, dimensions, values);
            }
            symbols.InsertConstArray(def->ident, ir_name, dimensions, values); // 注册常量数组符号
        }
    }

    // 生成局部变量声明的 IR
    void EmitVarDecl(const VarDeclAST& decl) {
        for (const auto& def : decl.defs) {
            if (symbols.Contains(def->ident)) {
                throw std::runtime_error("Duplicate symbol: " + def->ident);
            }
            // 计算数组维度
            auto dimensions = EvalDimensions(def->dimensions);
            // 为变量分配 IR 名称
            std::string ir_name = "%" + std::to_string(next_temp++);
            // 生成变量类型
            std::string type = BuildArrayType(dimensions);
            // 生成 alloc 指令
            out << "  " << ir_name << " = alloc " << type << "\n";
            if (dimensions.empty()) {
                // 普通标量变量
                symbols.InsertVariable(def->ident, ir_name);
                if (def->init != nullptr) {
                    std::string value = EmitExpr(GetScalarInitExpr(*def->init));
                    out << "  store " << value << ", " << ir_name << "\n";
                }
            } else {
                // 数组变量
                symbols.InsertArrayVariable(def->ident, ir_name, dimensions);
                if (def->init != nullptr) {
                    EmitLocalArrayInit(ir_name, dimensions, *def->init);
                }
            }
        }
    }

    // 初始化局部常量数组
    void EmitLocalConstArrayInit(const std::string& ir_name, const std::vector<int32_t>& dimensions,
                                 const std::vector<int32_t>& values) {
        auto sizes = BuildSuffixSizes(dimensions);
        for (size_t i = 0; i < values.size(); ++i) {
            std::string address = EmitArrayElementAddress(ir_name, sizes, i);
            out << "  store " << values[i] << ", " << address << "\n";
        }
    }

    // 生成全局变量声明的 IR
    void EmitGlobalVarDecl(const VarDeclAST& decl) {
        for (const auto& def : decl.defs) {
            if (symbols.Contains(def->ident) || functions.count(def->ident)) {
                throw std::runtime_error("Duplicate symbol: " + def->ident);
            }
            // 计算数组维度
            auto dimensions = EvalDimensions(def->dimensions);
            // 全局变量使用 @ 开头
            std::string ir_name = "@" + def->ident;
            // 生成变量类型
            std::string type = BuildArrayType(dimensions);
            out << "global " << ir_name << " = alloc " << type << ", ";
            if (dimensions.empty()) {
                // 普通全局变量
                if (def->init != nullptr) {
                    int32_t value = EvalConst(GetScalarInitExpr(*def->init));
                    out << value << "\n";
                } else {
                    out << "zeroinit\n";
                }
                symbols.InsertVariable(def->ident, ir_name);
            } else {
                // 全局数组
                if (def->init != nullptr) {
                    auto values = EvalArrayInit(*def->init, dimensions);
                    size_t offset = 0;
                    out << BuildAggregateInit(dimensions, values, 0, offset) << "\n";
                } else {
                    out << "zeroinit\n";
                }
                symbols.InsertArrayVariable(def->ident, ir_name, dimensions);
            }
        }
    }

    // 赋值语句
    void EmitAssignStmt(const AssignStmtAST& decl) {
        const auto* info = symbols.Lookup(decl.lval->ident);
        if (info == nullptr) {
            throw std::runtime_error("Undefined symbol: " + decl.lval->ident);
        }
        if (info->kind != semantic::SymbolKind::Variable) {
            throw std::runtime_error("Cannot assign to constant: " + decl.lval->ident);
        }
        // 计算右侧表达式
        std::string value = EmitExpr(*decl.expr);
        // 计算左侧变量或数组元素地址
        std::string address = EmitLValAddress(*decl.lval);
        // 写入数据
        out << "  store " << value << ", " << address << "\n";
    }

    // IF语句
    void EmitIfStmt(const IfStmtAST& stmt) {
        int id = next_label++; // 为当前 if 分配唯一编号
        std::string then_label = "%then_" + std::to_string(id);
        std::string else_label = "%else_" + std::to_string(id);
        std::string end_label = "%end_" + std::to_string(id);
        std::string cond = EmitExpr(*stmt.cond); // 生成条件表达式
        if (stmt.else_stmt) {                    // 生成条件跳转
            out << "  br " << cond << ", " << then_label << ", " << else_label << "\n";
        } else {
            out << "  br " << cond << ", " << then_label << ", " << end_label << "\n";
        }
        out << then_label << ":\n"; // 生成真分支
        block_terminated = false;
        Emit(*stmt.then_stmt);
        bool then_terminated = block_terminated; // 记录真分支是否已经终结
        if (!then_terminated) {                  // 如果真分支没有 return，则跳转到 end
            out << "  jump " << end_label << "\n";
        }
        bool else_terminated = false; // 生成假分支
        if (stmt.else_stmt) {
            out << else_label << ":\n";
            block_terminated = false;
            Emit(*stmt.else_stmt);
            else_terminated = block_terminated;
            if (!else_terminated) { // 如果假分支没有 return，则跳转到 end
                out << "  jump " << end_label << "\n";
            }
        }
        if (then_terminated && else_terminated) { // 判断是否需要生成汇合基本块
            block_terminated = true; // 两个分支均已终结，后续代码不可达
        } else {
            out << end_label << ":\n"; // 至少存在一条可以继续执行的路径
            block_terminated = false;
        }
    }

    // 循环语句
    void EmitWhileStmt(const WhileStmtAST& stmt) {
        int id = next_label++;
        std::string entry_label = "%while_entry_" + std::to_string(id);
        std::string body_label = "%while_body_" + std::to_string(id);
        std::string end_label = "%while_end_" + std::to_string(id);
        // 跳转到循环条件
        out << "  jump " << entry_label << "\n";
        block_terminated = true;
        // 生成循环条件
        out << entry_label << ":\n";
        block_terminated = false;
        const auto cond = EmitExpr(*stmt.cond);
        out << "  br " << cond << ", " << body_label << ", " << end_label << "\n";
        block_terminated = true;
        // 生成循环体
        out << body_label << ":\n";
        block_terminated = false;
        // 当前循环信息入栈
        loop_stack.push_back({entry_label, end_label});
        Emit(*stmt.body);
        // 当前循环信息出栈
        loop_stack.pop_back();
        // 如果当前基本块未终结，跳回条件判断
        if (!block_terminated) {
            out << "  jump " << entry_label << "\n";
            block_terminated = true;
        }
        // 生成循环结束基本块
        out << end_label << ":\n";
        block_terminated = false;
    }

    // break 语句
    void EmitBreakStmt(const BreakStmtAST& stmt) {
        if (loop_stack.empty()) { // break 必须出现在循环内部
            throw std::runtime_error("Break outside loop");
        }
        const auto& loop = loop_stack.back();       // 获取最近一层循环
        out << "  jump " << loop.end_label << "\n"; // 跳转到循环结束位置
        block_terminated = true;                    // 当前基本块已经终结
    }

    // continue 语句
    void EmitContinueStmt(const ContinueStmtAST& stmt) {
        if (loop_stack.empty()) { // continue 必须出现在循环内部
            throw std::runtime_error("Continue outside loop");
        }
        const auto& loop = loop_stack.back();         // 获取最近一层循环
        out << "  jump " << loop.entry_label << "\n"; // 跳回循环条件判断位置
        block_terminated = true;                      // 当前基本块已经终结
    }

    // 函数定义
    void EmitFuncDef(const FuncDefAST& function) {
        next_temp = 0;
        next_label = 0;
        block_terminated = false;
        loop_stack.clear();

        const auto* type = static_cast<const FuncTypeAST*>(function.func_type.get());

        current_func_is_void = type->is_void;

        // 检查函数名是否重复
        if (functions.count(function.ident) || symbols.Contains(function.ident)) {
            throw std::runtime_error("Duplicate symbol: " + function.ident);
        }

        // 收集所有形参的类型信息
        std::vector<ParamInfo> param_infos;

        for (const auto& param : function.params) {
            ParamInfo info;
            info.is_array = param->is_array;
            // 数组形参的第一维已经省略
            // 这里只计算剩余维度
            if (info.is_array) {
                info.dimensions = EvalDimensions(param->dimensions);
            }
            param_infos.push_back(std::move(info));
        }

        // 注册函数信息
        functions.emplace(function.ident,
                          FunctionInfo{current_func_is_void, function.params.size(), param_infos});

        // 生成函数签名
        out << "fun @" << function.ident << "(";

        for (size_t i = 0; i < function.params.size(); i++) {
            const auto& param = function.params[i];
            if (i != 0) {
                out << ", ";
            }
            std::string param_type = "i32";
            if (param_infos[i].is_array) {
                // 数组形参使用指针类型
                param_type = "*" + BuildArrayType(param_infos[i].dimensions);
            }
            out << "%arg_" << i << ": " << param_type;
        }
        out << ")";
        if (!current_func_is_void) {
            out << ": i32";
        }
        out << " {\n";
        out << "%entry:\n";

        // 进入函数作用域
        symbols.EnterScope();

        // 注册函数形参
        for (size_t i = 0; i < function.params.size(); i++) {
            const auto& param = function.params[i];
            const std::string& name = param->ident;
            if (symbols.Contains(name)) {
                throw std::runtime_error("Duplicate parameter: " + name);
            }
            std::string arg_name = "%arg_" + std::to_string(i);
            if (param_infos[i].is_array) {
                // 数组形参本身就是指针
                // 不需要重新 alloc 数组
                symbols.InsertArrayParameter(name, arg_name, param_infos[i].dimensions);
            } else {
                // 普通标量形参仍然使用栈槽
                std::string ir_name = "%" + std::to_string(next_temp++);
                out << "  " << ir_name << " = alloc i32\n";
                out << "  store " << arg_name << ", " << ir_name << "\n";
                symbols.InsertVariable(name, ir_name);
            }
        }

        // 生成函数体
        Emit(*function.block);

        if (!block_terminated) {
            if (current_func_is_void) {
                out << "  ret\n";
            } else {
                out << "  ret 0\n";
            }
            block_terminated = true;
        }

        // 退出函数作用域
        symbols.ExitScope();
        out << "}\n\n";
    }

    // 函数调用
    std::string EmitCallExpr(const CallExprAST& call, bool allow_void = false) {
        auto it = functions.find(call.ident);
        if (it == functions.end()) {
            throw std::runtime_error("Undefined function: " + call.ident);
        }
        const auto& info = it->second;
        if (call.args.size() != info.param_count) { // 检查函数调用传参的数量
            throw std::runtime_error("Invalid argument count: " + call.ident);
        }
        if (info.is_void && !allow_void) { // 检查 void 函数是否被错误地用于表达式
            throw std::runtime_error("Void function used as a value");
        }
        std::vector<std::string> args;
        for (size_t i = 0; i < call.args.size(); i++) {
            // 判断当前形参是不是数组
            if (i < info.params.size() && info.params[i].is_array) {
                // 数组实参：传递地址
                args.push_back(EmitArrayArgument(*call.args[i], info.params[i]));
            } else {
                args.push_back(EmitExpr(*call.args[i])); // 普通参数：传递计算结果
            }
        }
        std::string result;
        if (!info.is_void) {
            result = "%" + std::to_string(next_temp++);
            out << "  " << result << " = ";
        } else {
            out << "  ";
        }
        out << "call @" << call.ident << "(";
        for (size_t i = 0; i < args.size(); i++) {
            if (i != 0) {
                out << ", ";
            }
            out << args[i];
        }
        out << ")\n";
        return result;
    }
    // SysY库函数
    void RegisterBuiltinFunctions() {
        functions.emplace("getint", FunctionInfo{false, 0});
        functions.emplace("getch", FunctionInfo{false, 0});
        functions.emplace("putint", FunctionInfo{true, 1});
        functions.emplace("putch", FunctionInfo{true, 1});
    }

    // 生成数组实参：返回数组首元素地址，而不是数组元素的值
    std::string EmitArrayArgument(const ExprAST& arg, const ParamInfo& formal) {
        // 1. 数组实参必须是左值，例如 arr 或 arr[i]
        auto lval = dynamic_cast<const LValAST*>(&arg);
        if (lval == nullptr) {
            throw std::runtime_error("Array argument must be an array lvalue");
        }
        // 2. 查询实际数组的信息
        const auto* actual = symbols.Lookup(lval->ident);
        if (actual == nullptr) {
            throw std::runtime_error("Undefined array: " + lval->ident);
        }
        if (!actual->is_array) {
            throw std::runtime_error("Scalar cannot be used as array argument");
        }
        // 3. 计算实际数组的维度
        // 普通数组：[2, 3]，实际维度为 2
        // 数组形参 a[][3]，保存维度 [3]，实际维度为 2
        size_t rank = actual->dimensions.size();
        if (actual->is_array_param) {
            rank++;
        }
        size_t used = lval->indices.size();
        // 必须保留至少一维，不能把单个元素当作数组传递
        if (used >= rank) {
            throw std::runtime_error("Array argument has no remaining dimension");
        }
        // 4. 检查传入数组与函数形参的剩余维度是否一致
        //
        // 普通数组：
        //   arr[2][3] -> 传 arr 时，形参看到的维度是 [3]
        //   arr[1]    -> 传 arr[1] 时，形参看到的维度是 []
        //
        // 数组形参：
        //   a[][3] -> 直接传 a 时，形参看到的维度是 [3]
        //   a[1]   -> 传 a[1] 时，形参看到的维度是 []

        size_t suffix_begin = actual->is_array_param ? used : used + 1;
        std::vector<int32_t> actual_dims(actual->dimensions.begin() + suffix_begin,
                                         actual->dimensions.end());
        if (actual_dims != formal.dimensions) {
            throw std::runtime_error("Array argument dimension mismatch");
        }
        // 5. 从数组基地址开始计算
        std::string address = actual->ir_name;
        for (size_t i = 0; i < used; i++) {
            std::string index = EmitExpr(*lval->indices[i]);
            std::string result = "%" + std::to_string(next_temp++);
            // 数组形参的第一维使用 getptr
            // 其他维度使用 getelemptr
            if (actual->is_array_param && i == 0) {
                out << "  " << result << " = getptr " << address << ", " << index << "\n";
            } else {
                out << "  " << result << " = getelemptr " << address << ", " << index << "\n";
            }
            address = result;
        }
        // 6. 数组退化：获取当前子数组的首元素地址
        // 普通数组即使没有显式下标，也需要 getelemptr 0。
        // 数组形参没有显式下标时，本身已经是正确的指针。
        if (!actual->is_array_param || used > 0) {
            std::string result = "%" + std::to_string(next_temp++);
            out << "  " << result << " = getelemptr " << address << ", 0\n";
            address = result;
        }
        return address;
    }
};

} // namespace

std::string GenerateIR(const BaseAST& root) {
    return Generator{}.Generate(root);
}

} // namespace ir
