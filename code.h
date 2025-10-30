// code.h
#ifndef CODE_H
#define CODE_H

#include <cstdio>
#include "yystype.h"    // 让我们直接用 yystype::Node 这个 parse-tree 节点

// ----------------------------------------------------------------------
// 1. 初始化 + 结束函数
// ----------------------------------------------------------------------
void init_code_generator(const char *output_filename);
void finish_code_generator();

// ----------------------------------------------------------------------
// 2. 主程序调用接口：给整棵 parse tree 的 root，做一次遍历，把所有 function_def 都打印汇编
// ----------------------------------------------------------------------
void gen_program(Node *root);

// ----------------------------------------------------------------------
// 3. RISC-V 指令生成辅助接口
// ----------------------------------------------------------------------
void emit_function_header(const char *func_name);
void emit_function_epilogue();
void emit_call(const char *func_name);
void emit_li(const char *dest_reg, int immediate);
void emit_comment(const char *str);
void emit_raw(const char *fmt, ...);

#endif // CODE_H
