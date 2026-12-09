// 头文件
%code requires {
  #include <memory>
  #include <string>
  #include "front/ast.hpp"
}

// %{ ... %} 中放的是普通 C++ 代码，Bison 会把它复制到生成的 Parser 实现文件中。
%{

#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include "front/ast.hpp"

// 声明 lexer 函数和错误处理函数
// yylex() 是 Flex 生成的词法分析函数。
int yylex();

// Parser 发现不符合语法，就会调用 yyerror() 报错。
void yyerror(std::unique_ptr<BaseAST> &ast, const char *s);

using namespace std;

%}


// 定义 parser 函数和错误处理函数的附加参数
// 我们需要返回一个字符串作为 AST, 所以我们把附加参数定义成字符串的智能指针
// 解析完成后, 我们要手动修改这个参数, 把它设置成解析得到的字符串
%parse-param { std::unique_ptr<BaseAST> &ast }

// yylval 的定义, 我们把它定义成了一个联合体 (union)
// 因为 token 的值有的是字符串指针, 有的是整数
// 之前我们在 lexer 中用到的 str_val 和 int_val 就是在这里被定义的
// 至于为什么要用字符串指针而不直接用 string 或者 unique_ptr<string>?
// 请自行 STFW 在 union 里写一个带析构函数的类会出现什么情况
%union {
  std::string *str_val;
  int int_val;
  BaseAST *ast_val;
  std::vector<std::unique_ptr<FuncFParamAST>> *params_val; // 形参列表
  std::vector<std::unique_ptr<ExprAST>> *args_val; // 表达式列表
  std::vector<std::unique_ptr<InitValAST>> *init_list_val; // 初始化器列表
}

%start Start

// lexer 返回的所有 token 种类的声明
// 注意 IDENT 和 INT_CONST 会返回 token 的值, 分别对应 str_val 和 int_val
%token INT RETURN LE GE EQ NE LAND LOR CONST IF ELSE WHILE BREAK CONTINUE VOID
%token <str_val> IDENT
%token <int_val> INT_CONST

// 越靠后的优先级越高
%precedence IF_WITHOUT_ELSE
%precedence ELSE

// 非终结符的类型定义
%type <ast_val> CompUnit
%type <ast_val> FuncDef FuncType Block Stmt // 函数定义 函数返回类型 代码块 语句
%type <ast_val> Exp PrimaryExp UnaryExp MulExp AddExp // 表达式 基本表达式 一元表达式 乘除取余表达式 加减法表达式
%type <ast_val> RelExp EqExp LAndExp LOrExp // 关系表达式 相等性表达式 逻辑与表达式 逻辑或表达式
%type <ast_val> Decl ConstDecl ConstDefList ConstDef // 声明 常量声明 常量定义列表 单个常量定义
%type <ast_val> ConstInitVal ConstExp // 常量初始化值 常量表达式
%type <ast_val> BlockItem BlockItems LVal// 块内项 块内列表 左值
%type <ast_val> VarDecl VarDefList VarDef InitVal // 变量声明 变量定义列表 单个变量定义 初始化表达式
%type <ast_val> FuncFParam // 函数形参
%type <params_val> FuncFParams FuncFParamsOpt // 函数形参列表
%type <args_val> FuncRParams FuncRParamsOpt // 表达式列表
%type <args_val> ArrayDimsOpt LValIndicesOpt // 数组维度和数组下标
%type <init_list_val> InitValList ConstInitValList // 初始化器列表
%type <int_val> Number UnaryOp MulOp AddOp // 整数 一元运算符 乘除取余运算符 加减法运算符

// 语法错误时释放被丢弃的指针
%destructor { delete $$; } <str_val> <ast_val> <params_val> <args_val> <init_list_val>

%%


Start
    : CompUnit {
        ast.reset($1);
    }
    ;

CompUnit
    : Decl {
        auto unit = new CompUnitAST();
        unit->items.emplace_back($1);
        $$ = unit;
    }
    | FuncDef {
        auto unit = new CompUnitAST();
        unit->items.emplace_back($1);
        $$ = unit;
    }
    | CompUnit Decl {
        auto unit = static_cast<CompUnitAST*>($1);
        unit->items.emplace_back($2);
        $$ = unit;
    }
    | CompUnit FuncDef {
        auto unit = static_cast<CompUnitAST*>($1);
        unit->items.emplace_back($2);
        $$ = unit;
    }
    ;

// FuncDef ::= FuncType IDENT '(' ')' Block;
// 我们这里可以直接写 '(' 和 ')', 因为之前在 lexer 里已经处理了单个字符的情况
// 解析完成后, 把这些符号的结果收集起来, 然后拼成一个新的字符串, 作为结果返回
// $$ 表示非终结符的返回值, 我们可以通过给这个符号赋值的方法来返回结果
// 你可能会问, FuncType, IDENT 之类的结果已经是字符串指针了
// 为什么还要用 unique_ptr 接住它们, 然后再解引用, 把它们拼成另一个字符串指针呢
// 因为所有的字符串指针都是我们 new 出来的, new 出来的内存一定要 delete
// 否则会发生内存泄漏, 而 unique_ptr 这种智能指针可以自动帮我们 delete
// 虽然此处你看不出用 unique_ptr 和手动 delete 的区别, 但当我们定义了 AST 之后
// 这种写法会省下很多内存管理的负担
// 函数定义
FuncDef
    : BType IDENT '(' FuncFParamsOpt ')' Block {
        auto func = new FuncDefAST();
        auto type = new FuncTypeAST();
        type->is_void = false;
        func->func_type.reset(type);
        func->ident = *$2;
        delete $2;
        func->params = std::move(*$4);
        delete $4;
        func->block.reset($6);
        $$ = func;
    }
    | VOID IDENT '(' FuncFParamsOpt ')' Block {
        auto func = new FuncDefAST();
        auto type = new FuncTypeAST();
        type->is_void = true;
        func->func_type.reset(type);
        func->ident = *$2;
        delete $2;
        func->params = std::move(*$4);
        delete $4;
        func->block.reset($6);
        $$ = func;
    }
    ;

// 块
Block
    : '{' BlockItems '}' {
        $$ = $2;
    }
    ;

// 块列表
BlockItems
    : %empty {
        $$ = new BlockAST();
    }
    | BlockItems BlockItem {
        auto block = static_cast<BlockAST*>($1);

        block->items.emplace_back($2);

        $$ = block;
    }
    ;

// 块项
BlockItem
    : Decl {
        $$ = $1;
    }
    | Stmt {
        $$ = $1;
    }
    ;

// 表达式语句
Stmt
    : RETURN Exp ';' {
        auto stmt = new StmtAST();
        stmt->expr.reset(
            static_cast<ExprAST*>($2)
        );
        $$ = stmt;
    }
    | RETURN ';' {
        auto stmt = new StmtAST();
        $$ = stmt;
    }
    | LVal '=' Exp ';' {
        auto stmt = new AssignStmtAST();
        stmt->lval.reset(
            static_cast<LValAST*>($1)
        );
        stmt->expr.reset(
            static_cast<ExprAST*>($3)
        );
        $$ = stmt;
    }
    | Exp ';' {
        auto stmt = new ExprStmtAST();
        stmt->expr.reset(static_cast<ExprAST*>($1));
        $$ = stmt;
    }
    | ';' {
        auto stmt = new ExprStmtAST();
        $$ = stmt;
    }
    | Block {
        $$ = $1;
    }
    | IF '(' Exp ')' Stmt %prec IF_WITHOUT_ELSE {
        auto stmt = new IfStmtAST();
        stmt->cond.reset( // 设置条件表达式
            static_cast<ExprAST*>($3)
        );
        stmt->then_stmt.reset($5); // 设置真分支
        // else_stmt 默认是 nullptr
        $$ = stmt; 
    }
    | IF '(' Exp ')' Stmt ELSE Stmt {
        auto stmt = new IfStmtAST();
        stmt->cond.reset(
            static_cast<ExprAST*>($3)
        );
        stmt->then_stmt.reset($5); // 真分支
        stmt->else_stmt.reset($7); // 假分支
        $$ = stmt;
    }
    | WHILE '(' Exp ')' Stmt {
        auto stmt = new WhileStmtAST();
        stmt->cond.reset(static_cast<ExprAST*>($3));
        stmt->body.reset($5);
        $$ = stmt;
    }
    | BREAK ';' {
        $$ = new BreakStmtAST();
    }
    | CONTINUE ';' {
        $$ = new ContinueStmtAST();
    }
    ;

// 表达式 - LOrExp 现在是整个表达式语法的最外层。
Exp
  : LOrExp {
    $$ = $1;
  }
  ;

// 基本表达式：括号或者整数
PrimaryExp
    : '(' Exp ')' {
        $$ = $2;
    }
    | LVal {
        $$ = $1;
    }
    | Number {
        $$ = new NumberAST($1);
    }
    ; 

// 一元表达式
UnaryExp
  : PrimaryExp {
    $$ = $1;
  }
  | UnaryOp UnaryExp {
    auto unary = new UnaryExprAST();
    unary->op = static_cast<char>($1);
    unary->operand.reset(
        static_cast<ExprAST*>($2)
    );
    $$ = unary;
  }
  | IDENT '(' FuncRParamsOpt ')' {
      auto call = new CallExprAST();

      call->ident = *$1;
      delete $1;

      call->args = std::move(*$3);
      delete $3;

      $$ = call;
  }
  ;

// 一元运算符
UnaryOp
  : '+' {
    $$ = '+';
  }
  | '-' {
    $$ = '-';
  }
  | '!' {
    $$ = '!';
  }
  ;

// 整数常量
Number
  : INT_CONST {
    $$ = $1;
  }
  ;

// 乘除取余

MulExp
  : UnaryExp {
    $$ = $1;
  }
  | MulExp MulOp UnaryExp {
    auto binary = new BinaryExprAST();

    binary->op = static_cast<char>($2);
    binary->lhs.reset(static_cast<ExprAST*>($1));
    binary->rhs.reset(static_cast<ExprAST*>($3));

    $$ = binary;
  }
  ;

MulOp
  : '*' { $$ = '*'; }
  | '/' { $$ = '/'; }
  | '%' { $$ = '%'; }
  ;

// 加减法
AddExp
  : MulExp {
    $$ = $1;
  }
  | AddExp AddOp MulExp {
    auto binary = new BinaryExprAST();

    binary->op = static_cast<char>($2);
    binary->lhs.reset(static_cast<ExprAST*>($1));
    binary->rhs.reset(static_cast<ExprAST*>($3));

    $$ = binary;
  }
  ;

AddOp
  : '+' { $$ = '+'; }
  | '-' { $$ = '-'; }
  ;

// 大小比较
RelExp
  : AddExp {
      $$ = $1;
    }
  | RelExp '<' AddExp {
      auto binary = new BinaryExprAST();
      binary->op = "<";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  | RelExp '>' AddExp {
      auto binary = new BinaryExprAST();
      binary->op = ">";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  | RelExp LE AddExp {
      auto binary = new BinaryExprAST();
      binary->op = "<=";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  | RelExp GE AddExp {
      auto binary = new BinaryExprAST();
      binary->op = ">=";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  ;

// 相等比较
EqExp
  : RelExp {
      $$ = $1;
    }
  | EqExp EQ RelExp {
      auto binary = new BinaryExprAST();
      binary->op = "==";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  | EqExp NE RelExp {
      auto binary = new BinaryExprAST();
      binary->op = "!=";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  ;

// 逻辑与
LAndExp
  : EqExp {
      $$ = $1;
    }
  | LAndExp LAND EqExp {
      auto binary = new BinaryExprAST();
      binary->op = "&&";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  ;

// 逻辑或
LOrExp
  : LAndExp {
      $$ = $1;
    }
  | LOrExp LOR LAndExp {
      auto binary = new BinaryExprAST();
      binary->op = "||";
      binary->lhs.reset(static_cast<ExprAST*>($1));
      binary->rhs.reset(static_cast<ExprAST*>($3));
      $$ = binary;
    }
  ;

// 声明
Decl
    : ConstDecl {// 常量声明
        $$ = $1;
    }
    | VarDecl {// 变量声明
        $$ = $1;
    }
    ;

// 常量声明
ConstDecl
    : CONST BType ConstDefList ';' {
        $$ = $3;
    }
    ;

// 数组维度，可为空
ArrayDimsOpt
    : %empty {
        $$ = new std::vector<std::unique_ptr<ExprAST>>();
    }
    | ArrayDimsOpt '[' ConstExp ']' {
        $1->emplace_back(static_cast<ExprAST*>($3));
        $$ = $1;
    }
    ;

// 变量声明
VarDecl
    : BType VarDefList ';' {
        $$ = $2;
    }
    ;

// 变量定义列表
VarDefList
    : VarDef {
        auto decl = new VarDeclAST();
        decl->defs.emplace_back(static_cast<VarDefAST*>($1));
        $$ = decl;
    }
    | VarDefList ',' VarDef {
        auto decl = static_cast<VarDeclAST*>($1);
        decl->defs.emplace_back(
            static_cast<VarDefAST*>($3)
        );
        $$ = decl;
    }
    ;

// 单个变量定义
VarDef
    : IDENT ArrayDimsOpt {
        auto def = new VarDefAST();
        def->ident = *$1;
        delete $1;
        def->dimensions = std::move(*$2);
        delete $2;
        $$ = def;
    }
    | IDENT ArrayDimsOpt '=' InitVal {
        auto def = new VarDefAST();
        def->ident = *$1;
        delete $1;
        def->dimensions = std::move(*$2);
        delete $2;
        def->init.reset(
            static_cast<InitValAST*>($4)
        );
        $$ = def;
    }
    ;

// 普通初始化器
InitVal
    : Exp {
        auto init = new InitValAST();
        init->is_list = false;
        init->expr.reset(static_cast<ExprAST*>($1));
        $$ = init;
    }
    | '{' '}' {
        auto init = new InitValAST();
        init->is_list = true;
        $$ = init;
    }
    | '{' InitValList '}' {
        auto init = new InitValAST();
        init->is_list = true;
        init->elements = std::move(*$2);
        delete $2;
        $$ = init;
    }
    ;

// 初始化器列表
InitValList
    : InitVal {
        auto list = new std::vector<std::unique_ptr<InitValAST>>();
        list->emplace_back(static_cast<InitValAST*>($1));
        $$ = list;
    }
    | InitValList ',' InitVal {
        $1->emplace_back(static_cast<InitValAST*>($3));
        $$ = $1;
    }
    ;

// 基本类型
BType
    : INT {
        // 当前只有 int 类型，不需要额外构建 AST
    }
    ;

// 常量定义列表
ConstDefList
    : ConstDef {
        auto decl = new ConstDeclAST();
        decl->defs.emplace_back(
            static_cast<ConstDefAST*>($1)
        );
        $$ = decl;
    }
    | ConstDefList ',' ConstDef {
        auto decl = static_cast<ConstDeclAST*>($1);
        decl->defs.emplace_back(
            static_cast<ConstDefAST*>($3)
        );
        $$ = decl;
    }
    ;

// 单个常量定义
ConstDef
    : IDENT ArrayDimsOpt '=' ConstInitVal {
        auto def = new ConstDefAST();
        def->ident = *$1;
        delete $1;
        def->dimensions = std::move(*$2);
        delete $2;
        def->init.reset(static_cast<InitValAST*>($4));
        $$ = def;
    }
    ;

// 常量初始化器
ConstInitVal
    : ConstExp {
        auto init = new InitValAST();
        init->is_list = false;
        init->expr.reset(static_cast<ExprAST*>($1));
        $$ = init;
    }
    | '{' '}' {
        auto init = new InitValAST();
        init->is_list = true;
        $$ = init;
    }
    | '{' ConstInitValList '}' {
        auto init = new InitValAST();
        init->is_list = true;
        init->elements = std::move(*$2);
        delete $2;
        $$ = init;
    }
    ;

// 常量初始化器列表
ConstInitValList
    : ConstInitVal {
        auto list = new std::vector<std::unique_ptr<InitValAST>>();
        list->emplace_back(static_cast<InitValAST*>($1));
        $$ = list;
    }
    | ConstInitValList ',' ConstInitVal {
        $1->emplace_back(static_cast<InitValAST*>($3));
        $$ = $1;
    }
    ;

// 常量表达式
ConstExp
    : Exp {
        $$ = $1;
    }
    ;

// 左值
LVal
    : IDENT LValIndicesOpt {
        auto lval = new LValAST();
        lval->ident = *$1;
        delete $1;
        lval->indices = std::move(*$2);
        delete $2;
        $$ = lval;
    }
    ;

// 数组下标列表
LValIndicesOpt
    : %empty {
        $$ = new std::vector<std::unique_ptr<ExprAST>>();
    }
    | LValIndicesOpt '[' Exp ']' {
        $1->emplace_back(static_cast<ExprAST*>($3));
        $$ = $1;
    }
    ;

// 函数参数
FuncFParam
    : BType IDENT {
        auto param = new FuncFParamAST();
        param->ident = *$2;
        delete $2;
        param->is_array = false;
        $$ = param;
    }
    | BType IDENT '[' ']' ArrayDimsOpt {
        auto param = new FuncFParamAST();
        param->ident = *$2;
        delete $2;
        param->is_array = true;
        param->dimensions = std::move(*$5);
        delete $5;
        $$ = param;
    }
    ;

// 函数形参列表
FuncFParams
    : FuncFParam {
        auto params = new std::vector<std::unique_ptr<FuncFParamAST>>();
        params->emplace_back(static_cast<FuncFParamAST*>($1));
        $$ = params;
    }
    | FuncFParams ',' FuncFParam {
        $1->emplace_back(static_cast<FuncFParamAST*>($3));
        $$ = $1;
    }
    ;

// 无形参或有形参
FuncFParamsOpt
    : %empty {
        $$ = new std::vector<std::unique_ptr<FuncFParamAST>>();
    }
    | FuncFParams {
        $$ = $1;
    }
    ;

// 函数实参列表
FuncRParams
    : Exp {
        auto args =
            new std::vector<std::unique_ptr<ExprAST>>();

        args->emplace_back(static_cast<ExprAST*>($1));

        $$ = args;
    }
    | FuncRParams ',' Exp {
        $1->emplace_back(static_cast<ExprAST*>($3));

        $$ = $1;
    }
    ;

// 无实参情况
FuncRParamsOpt
    : %empty {
        $$ = new std::vector<std::unique_ptr<ExprAST>>();
    }
    | FuncRParams {
        $$ = $1;
    }
    ;
%%

// 定义错误处理函数, 其中第二个参数是错误信息
// parser 如果发生错误 (例如输入的程序出现了语法错误), 就会调用这个函数
void yyerror(unique_ptr<BaseAST> &ast, const char *s) {
  cerr << "error: " << s << endl;
}
