%option nounput
%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <climits>
#include <stdint.h>
#include <stdlib.h>
/* 先宣告 Node，再讓 y.tab.h 用得到 */
#include "yystype.h"
#include "y.tab.h"

extern YYSTYPE yylval;

static char *strdup_yy(const char *s) {
    char *p = strdup(s);
    if (!p) { perror("strdup"); exit(1); }
    return p;
}

static Node *make_leaf(const char *text) {
    return new Node(strdup_yy(text));
}
%}

%x COMMENT

%%

[ \t\r\f]+                ;   /* 跳過空白 */

"//".*                     ;   /* 單行註解 */
"/\*"                      { BEGIN(COMMENT); }
<COMMENT>"\*/"             { BEGIN(INITIAL); }
<COMMENT>\n                  ;
<COMMENT>.                   ;   /* 吞註解內容 */

[A-Za-z_][A-Za-z0-9_]*      {
    /* 關鍵字優先 */
#define Kw(str,tok) if(strcmp(yytext,(str))==0){ yylval.node = make_leaf(yytext); return tok; }

    Kw("if",       IF)
    Kw("else",     ELSE)
    Kw("switch",   SWITCH)   Kw("case",  CASE)    Kw("default", DEFAULT)
    Kw("while",    WHILE)    Kw("do",    DO)      Kw("for",     FOR)
    Kw("return",   RETURN)   Kw("break", BREAK)   Kw("continue", CONTINUE)

/* type & storage */
    Kw("const",    CONST)    Kw("int",      INT)      Kw("char",  CHAR)
    Kw("float",    FLOAT)    Kw("double",   DOUBLE)   Kw("void",  VOID)
    Kw("signed",   SIGNED)   Kw("unsigned", UNSIGNED)
    Kw("long",     LONG)     Kw("short",    SHORT)
    Kw("extern",   EXTERN)   Kw("static",   STATIC)
#undef Kw
    if (strcmp(yytext, "NULL") == 0) {
        yylval.node = make_leaf("0");        /* 把 NULL 當數字 0 */
        return INTEGER_LITERAL;
    }
    /* 其他視為識別字 */
    yylval.node = make_leaf(yytext);
    return ID;
}

[0-9]+\.[0-9]*([eE][+-]?[0-9]+)? {
    //yylval.node = make_leaf(yytext);
    double v = strtod(yytext, NULL);
    char buf[32];
    sprintf(buf, "%.6f", v);         
    yylval.node = make_leaf(buf);
    return FLOAT_LITERAL;
}

\.[0-9]+([eE][+-]?[0-9]+)? {
    double v = strtod(yytext, NULL);
    char buf[32];
    sprintf(buf, "%.6f", v);
    yylval.node = make_leaf(buf);
    return FLOAT_LITERAL;
}

[0-9]+ {
    /* parse full precision */
    unsigned long long uv = strtoull(yytext, NULL, 10);
    /* simulate 32-bit unsigned long wrap‐around */
    uint32_t uv32 = (uint32_t)uv;
    int32_t  v32  = (int32_t)uv32;

    char buf[16];
    /* print the wrapped 32-bit signed value */
    sprintf(buf, "%d", v32);
    yylval.node = make_leaf(buf);
    return INTEGER_LITERAL;
}

\'([^\\']|\\.)*\' {
    yylval.node = make_leaf(yytext);
    return CHAR_LITERAL;
}
\"([^\\"]|\\.)*\" {
    yylval.node = make_leaf(yytext);
    return STRING_LITERAL;
}

"\+\+"   { yylval.node = make_leaf(yytext); return INC_OP; }
"--"      { yylval.node = make_leaf(yytext); return DEC_OP; }
"<="      { yylval.node = make_leaf(yytext); return LEQ_OP; }
">="      { yylval.node = make_leaf(yytext); return GEQ_OP; }
"=="      { yylval.node = make_leaf(yytext); return EQ_OP; }
"!="      { yylval.node = make_leaf(yytext); return NEQ_OP; }
"<<"      { yylval.node = make_leaf(yytext); return LSHIFT_OP; }
">>"      { yylval.node = make_leaf(yytext); return RSHIFT_OP; }
"&&"      { yylval.node = make_leaf(yytext); return LAND_OP; }
"||"      { yylval.node = make_leaf(yytext); return LOR_OP; }
"!"           { return '!';      }
[+\-*/%<>=&|^~] { return yytext[0]; }

[,;:\[\](){}] { return yytext[0]; }

\n                  ;
.                    ;   /* 其他單字元直接忽略或回報 */

%%

int yywrap(void) { return 1; }
