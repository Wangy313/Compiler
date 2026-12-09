#include "front/ast.hpp"

#include <iostream>

void NumberAST::DumpAST() const {
    std::cout << "NumberAST { " << number << " }";
}

void InitValAST::DumpAST() const {
    if (is_list) {
        std::cout << "{ ";
        for (size_t i = 0; i < elements.size(); i++) {
            elements[i]->DumpAST();
            if (i + 1 < elements.size()) {
                std::cout << ", ";
            }
        }
        std::cout << " }";
    } else {
        if (expr != nullptr) {
            expr->DumpAST();
        }
    }
}

void FuncFParamAST::DumpAST() const {
    std::cout << "FuncFParamAST { " << ident;
    if (is_array) {
        std::cout << "[]";
        for (const auto& dim : dimensions) {
            std::cout << "[";
            dim->DumpAST();
            std::cout << "]";
        }
    }
    std::cout << " }";
}

void LValAST::DumpAST() const {
    std::cout << "LValAST { " << ident;
    for (const auto& index : indices) {
        std::cout << "[";
        index->DumpAST();
        std::cout << "]";
    }
    std::cout << " }";
}

void ConstDefAST::DumpAST() const {
    std::cout << "ConstDefAST { " << ident;
    for (const auto& dim : dimensions) {
        std::cout << "[";
        dim->DumpAST();
        std::cout << "]";
    }
    std::cout << " = ";
    if (init != nullptr) {
        init->DumpAST();
    }
    std::cout << " }";
}

void ConstDeclAST::DumpAST() const {
    std::cout << "ConstDeclAST { ";
    for (const auto& def : defs) {
        def->DumpAST();
        std::cout << " ";
    }
    std::cout << " }";
}

void VarDefAST::DumpAST() const {
    std::cout << "VarDefAST { " << ident;
    for (const auto& dim : dimensions) {
        std::cout << "[";
        dim->DumpAST();
        std::cout << "]";
    }
    if (init != nullptr) {
        std::cout << " = ";
        init->DumpAST();
    }
    std::cout << " }";
}

void VarDeclAST::DumpAST() const {
    std::cout << "VarDeclAST { ";
    for (const auto& def : defs) {
        def->DumpAST();
        std::cout << " ";
    }
    std::cout << " }";
}

void AssignStmtAST::DumpAST() const {
    std::cout << "AssignStmtAST { ";
    lval->DumpAST();
    std::cout << " = ";
    expr->DumpAST();
    std::cout << " }";
}

void ExprStmtAST::DumpAST() const {
    std::cout << "ExprStmtAST { ";
    if (expr != nullptr) {
        expr->DumpAST();
    }
    std::cout << " }";
}

void IfStmtAST::DumpAST() const {
    std::cout << "IfStmtAST { ";
    std::cout << "cond: ";
    cond->DumpAST();
    std::cout << ", then: ";
    then_stmt->DumpAST();
    if (else_stmt != nullptr) {
        std::cout << ", else: ";
        else_stmt->DumpAST();
    }
    std::cout << " }";
}

void WhileStmtAST::DumpAST() const {
    std::cout << "WhileStmtAST { ";
    std::cout << "cond: ";
    cond->DumpAST();
    std::cout << ", body: ";
    body->DumpAST();
    std::cout << " }";
}

void BreakStmtAST::DumpAST() const {
    std::cout << "BreakStmtAST { }";
}

void ContinueStmtAST::DumpAST() const {
    std::cout << "ContinueStmtAST { }";
}

void UnaryExprAST::DumpAST() const {
    std::cout << "UnaryExprAST { " << op << ", ";
    operand->DumpAST();
    std::cout << " }";
}

void BinaryExprAST::DumpAST() const {
    std::cout << "BinaryExprAST { ";
    lhs->DumpAST();
    std::cout << ", " << op << ", ";
    rhs->DumpAST();
    std::cout << " }";
}

void FuncTypeAST::DumpAST() const {
    std::cout << "FuncTypeAST { " << (is_void ? "void" : "int") << " }";
}

void StmtAST::DumpAST() const {
    std::cout << "StmtAST { ";
    if (expr != nullptr) {
        expr->DumpAST();
    }
    std::cout << " }";
}

void BlockAST::DumpAST() const {
    std::cout << "BlockAST { ";
    for (const auto& item : items) {
        item->DumpAST();
        std::cout << " ";
    }
    std::cout << " }";
}

void FuncDefAST::DumpAST() const {
    std::cout << "FuncDefAST { ";
    func_type->DumpAST();
    std::cout << ", " << ident;
    std::cout << ", params: [ ";
    for (const auto& param : params) {
        param->DumpAST();
        std::cout << " ";
    }
    std::cout << "], ";
    block->DumpAST();
    std::cout << " }";
}

void CallExprAST::DumpAST() const {
    std::cout << "CallExprAST { ";
    std::cout << "ident: " << ident << ", args: [ ";
    for (const auto& arg : args) {
        arg->DumpAST();
        std::cout << " ";
    }
    std::cout << "] }";
}

void CompUnitAST::DumpAST() const {
    std::cout << "CompUnitAST { ";
    for (const auto& item : items) {
        item->DumpAST();
        std::cout << " ";
    }
    std::cout << " }";
}
