#include "backend/riscv.hpp"
#include "front/ast.hpp"
#include "ir/ir.hpp"
#include <cstdlib>
#include <stdexcept>
#include <sys/stat.h>
#include <sstream>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

using namespace std;

// 声明 lexer 的输入, 以及 parser 函数
// 为什么不引用 sysy.tab.hpp 呢? 因为首先里面没有 yyin 的定义
// 其次, 因为这个文件不是我们自己写的, 而是被 Bison 生成出来的
// 你的代码编辑器/IDE 很可能找不到这个文件, 然后会给你报错 (虽然编译不会出错)
// 看起来会很烦人, 于是干脆采用这种看起来 dirty 但实际很有效的手段
extern FILE* yyin;
extern int yyparse(unique_ptr<BaseAST>& ast);

namespace {
struct Options {
    string input, output, mode, level;
    bool promote = false, native = false;
};

void Enable(const char* name) {
    if (setenv(name, "1", 1))
        throw runtime_error(string("cannot set ") + name);
}

Options Parse(int argc, const char* argv[]) {
    Options opts;
    for (int i = 1; i < argc; ++i) {
        string arg = argv[i];
        if (arg == "-o") {
            if (!opts.output.empty() || ++i == argc || argv[i][0] == '-')
                throw invalid_argument("expected one output file after -o");
            opts.output = argv[i];
        } else if (arg == "-koopa" || arg == "-riscv" || arg == "-perf" ||
                   arg == "-S" || arg == "--emit-ir") {
            if (!opts.mode.empty())
                throw invalid_argument("conflicting output modes");
            opts.mode = arg;
        } else if (arg == "-O0" || arg == "-O1" || arg == "-O2") {
            if (!opts.level.empty())
                throw invalid_argument("multiple optimization levels");
            opts.level = arg;
        } else if (arg == "--mem2reg") opts.promote = true;
        else if (arg == "--native-ssa") opts.native = true;
        else if (arg == "--verify-ir") Enable("SYSY_VERIFY_IR");
        else if (arg == "--dump-ir") Enable("SYSY_DUMP_IR");
        else if (arg == "--dump-passes") Enable("SYSY_DUMP_PASSES");
        else if (arg == "--stats") {
            Enable("SYSY_DUMP_MEM2REG_STATS");
            Enable("SYSY_DUMP_STACK");
        } else if (arg.empty() || arg.front() == '-')
            throw invalid_argument("unknown option: " + arg);
        else if (opts.input.empty()) opts.input = arg;
        else throw invalid_argument("multiple input files");
    }
    if (opts.input.empty() || opts.output.empty() || opts.mode.empty())
        throw invalid_argument("expected mode, input and -o output (see --help)");
    if (opts.mode != "-S" && !opts.level.empty())
        throw invalid_argument("-O requires -S");
    if (opts.mode == "-S") {
        if (opts.level == "-O2") {
            Enable("SYSY_USE_LSRA");
            Enable("SYSY_USE_MIXED_LSRA");
        } else if (opts.level == "-O1") {
            unsetenv("SYSY_USE_LSRA");
            unsetenv("SYSY_USE_MIXED_LSRA");
        }
        opts.mode = opts.level.empty() || opts.level == "-O0" ? "-riscv" : "-perf";
    }
    if ((opts.promote || opts.native) && opts.mode != "-perf")
        throw invalid_argument("SSA options require -perf or -S -O1/-O2");
    if (opts.promote) Enable("SYSY_ENABLE_MEM2REG");
    if (opts.native) Enable("SYSY_ENABLE_NATIVE_SSA");
    if (opts.mode == "-perf" && !getenv("SYSY_DISABLE_PASSES") &&
        getenv("SYSY_ENABLE_NATIVE_SSA") &&
        (!getenv("SYSY_ENABLE_MEM2REG") || !getenv("SYSY_USE_LSRA")))
        throw invalid_argument("Native SSA requires SYSY_ENABLE_MEM2REG and SYSY_USE_LSRA");
    return opts;
}
} // namespace

int main(int argc, const char* argv[]) try {
    if (argc == 2 && string(argv[1]) == "--version") {
        cout << "SysY compiler v1.0.0 (RV32IM)\n";
        return 0;
    }
    if (argc == 2 && string(argv[1]) == "--help") {
        cout << "Usage: compiler MODE INPUT -o OUTPUT [OPTIONS]\n"
             << "  -koopa | --emit-ir       frontend Koopa IR\n"
             << "  -riscv | -perf           course assembly modes\n"
             << "  -S [-O0|-O1|-O2]         stack (default), local cache, Mixed LSRA\n"
             << "  --mem2reg                promote eligible scalars at O1/O2\n"
             << "  --native-ssa             requires Mem2Reg and LSRA (O2)\n"
             << "  --verify-ir --dump-ir --dump-passes --stats  assembly diagnostics\n"
             << "  --help --version\n";
        return 0;
    }
    auto opts = Parse(argc, argv);
    struct stat in{}, dest{};
    if (stat(opts.input.c_str(), &in) || !S_ISREG(in.st_mode))
        throw runtime_error("invalid input file: " + opts.input);
    if (!stat(opts.output.c_str(), &dest) && in.st_dev == dest.st_dev && in.st_ino == dest.st_ino)
        throw runtime_error("input and output refer to the same file");
    unique_ptr<FILE, decltype(&fclose)> input(fopen(opts.input.c_str(), "r"), fclose);
    if (!input) throw runtime_error("cannot open input: " + opts.input);
    yyin = input.get();
    unique_ptr<BaseAST> ast;
    if (yyparse(ast) || !ast || ferror(yyin))
        throw runtime_error("cannot parse input: " + opts.input);
    if (string(argv[1]) == "-koopa" || string(argv[1]) == "-perf" ||
        string(argv[1]) == "-riscv") {
        ast->DumpAST();
        cout << endl;
    }
    auto ir_text = ir::GenerateIR(*ast);
    ostringstream assembly;
    bool emit_ir = opts.mode == "-koopa" || opts.mode == "--emit-ir";
    if (!emit_ir)
        riscv_backend::GenerateRiscv(ir_text, assembly, opts.mode == "-perf");
    ofstream out(opts.output);
    if (!out) throw runtime_error("cannot open output: " + opts.output);
    out << (emit_ir ? ir_text : assembly.str());
    out.close();
    if (!out) throw runtime_error("cannot write output: " + opts.output);
    return 0;
} catch (const exception& e) {
    cerr << "compiler: " << e.what() << '\n';
    return 1;
}
