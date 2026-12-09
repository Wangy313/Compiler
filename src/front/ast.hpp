#pragma once

#include <memory>
#include <string>
#include <vector>

// 所有 AST 节点的共同基类
class BaseAST {
  public:
    virtual ~BaseAST() = default;
    virtual void DumpAST() const = 0;
};

// 表达式的共同基类
class ExprAST : public BaseAST {};

// 整数节点
class NumberAST : public ExprAST {
  public:
    int number;
    explicit NumberAST(int value) : number(value) {}
    void DumpAST() const override;
};

// 初始化器
class InitValAST : public BaseAST {
  public:
    bool is_list = false; // 是否为花括号列表
    std::unique_ptr<ExprAST> expr;
    std::vector<std::unique_ptr<InitValAST>> elements;
    void DumpAST() const override;
};

// 函数形参节点
class FuncFParamAST : public BaseAST {
  public:
    std::string ident;
    bool is_array = false;                            // 是否为数组形参
    std::vector<std::unique_ptr<ExprAST>> dimensions; // 数组形参后续维度，不包含省略的第一维
    void DumpAST() const override;
};

// 左值
class LValAST : public ExprAST {
  public:
    std::string ident;
    std::vector<std::unique_ptr<ExprAST>> indices; // 数组下标
    void DumpAST() const override;
};

// 常量定义
class ConstDefAST : public BaseAST {
  public:
    std::string ident;
    std::vector<std::unique_ptr<ExprAST>> dimensions; // 数组维度
    std::unique_ptr<InitValAST> init;                 // 常量初始化器
    void DumpAST() const override;
};

// 常量声明
class ConstDeclAST : public BaseAST {
  public:
    std::vector<std::unique_ptr<ConstDefAST>> defs; // vector因为一条声明可以包含多个常量
    void DumpAST() const override;
};

// 变量定义
class VarDefAST : public BaseAST {
  public:
    std::string ident;
    std::vector<std::unique_ptr<ExprAST>> dimensions; // 数组维度，例如 a[2][3]
    std::unique_ptr<InitValAST> init;                 // 初始化器
    void DumpAST() const override;
};

// 变量声明，例如 int x = 10, y = 20;
class VarDeclAST : public BaseAST {
  public:
    std::vector<std::unique_ptr<VarDefAST>> defs;
    void DumpAST() const override;
};

// 赋值语句
class AssignStmtAST : public BaseAST {
  public:
    std::unique_ptr<LValAST> lval;
    std::unique_ptr<ExprAST> expr;
    void DumpAST() const override;
};

// 表达式语句
// expr == nullptr 表示空语句 ;
class ExprStmtAST : public BaseAST {
  public:
    std::unique_ptr<ExprAST> expr;
    void DumpAST() const override;
};

// IF语句
class IfStmtAST : public BaseAST {
  public:
    std::unique_ptr<ExprAST> cond;      // 条件表达式
    std::unique_ptr<BaseAST> then_stmt; // true
    std::unique_ptr<BaseAST> else_stmt; // false nullptr 表示没有 else 分支
    void DumpAST() const override;
};

// 循环语句
class WhileStmtAST : public BaseAST {
  public:
    std::unique_ptr<ExprAST> cond; // 条件表达式
    std::unique_ptr<BaseAST> body; // 循环体
    void DumpAST() const override;
};

// Break语句
class BreakStmtAST : public BaseAST {
  public:
    void DumpAST() const override;
};

// Continue语句
class ContinueStmtAST : public BaseAST {
  public:
    void DumpAST() const override;
};

// 一元表达式节点
class UnaryExprAST : public ExprAST {
  public:
    char op = '+';
    std::unique_ptr<ExprAST> operand;
    void DumpAST() const override;
};

// 二元表达式节点
class BinaryExprAST : public ExprAST {
  public:
    std::string op = "+";
    std::unique_ptr<ExprAST> lhs;
    std::unique_ptr<ExprAST> rhs;
    void DumpAST() const override;
};

// 函数返回类型
class FuncTypeAST : public BaseAST {
  public:
    bool is_void = false;
    void DumpAST() const override;
};

// return语句，例如 return 0;
class StmtAST : public BaseAST {
  public:
    std::unique_ptr<ExprAST> expr;
    int number = 0;
    void DumpAST() const override; // override - 重写父类的函数
};

// 函数体 - 代码块，例如 { return 0; }
class BlockAST : public BaseAST {
  public:
    std::vector<std::unique_ptr<BaseAST>> items;
    void DumpAST() const override;
};

// 函数定义，例如 int main() {...}
class FuncDefAST : public BaseAST {
  public:
    std::unique_ptr<BaseAST> func_type;
    std::string ident;
    std::vector<std::unique_ptr<FuncFParamAST>> params; // 参数名
    std::unique_ptr<BaseAST> block;
    void DumpAST() const override;
};

// 函数调用表达式
class CallExprAST : public ExprAST {
  public:
    std::string ident;                          // 函数名称
    std::vector<std::unique_ptr<ExprAST>> args; // 参数
    void DumpAST() const override;
};

// 整个程序
class CompUnitAST : public BaseAST {
  public:
    std::vector<std::unique_ptr<BaseAST>> items;
    void DumpAST() const override;
};
