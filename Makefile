# === Build tools ===
YACC     = byacc
YFLAGS   = -d            # 產生 y.tab.c 以及 y.tab.h
FLEX     = flex
CXX      = g++
CXXFLAGS = -std=c++17 -Wall -Wextra
LDFLAGS  = -lfl          # Flex 所需的 libfl

# === Output ===
TARGET   = codegen
OBJS     = y.tab.o lex.yy.o yystype.o code.o

.PHONY: all yacc-only scanner clean

# -------- 主目標 (編譯器) --------
all: $(TARGET)

# -------- 1. 用 YACC(byacc) 產生 y.tab.c / y.tab.h --------
y.tab.c y.tab.h: parser.y
	$(YACC) $(YFLAGS) $<

# -------- 2. 用 FLEX 產生 lex.yy.c --------
# Flex 會依賴 y.tab.h（因為 scanner.l 裡面通常會 include token 定義）
lex.yy.c: scanner.l y.tab.h
	$(FLEX) $<

# -------- 3. 編譯各個 .c/.cpp 成為 .o --------
# 3.1 編譯 parser (y.tab.c)
y.tab.o: y.tab.c yystype.h code.h
	$(CXX) $(CXXFLAGS) -c y.tab.c -o y.tab.o

# 3.2 編譯 scanner (lex.yy.c)
lex.yy.o: lex.yy.c y.tab.h yystype.h code.h
	$(CXX) $(CXXFLAGS) -c lex.yy.c -o lex.yy.o

# 3.3 編譯 yystype（定義 Node 結構與列印工具）
yystype.o: yystype.cpp yystype.h
	$(CXX) $(CXXFLAGS) -c yystype.cpp -o yystype.o

# 3.4 編譯 code_gen 介面 (code.c)
code.o: code.c code.h yystype.h
	$(CXX) $(CXXFLAGS) -c code.c -o code.o

# -------- 4. 連結出最終執行檔 --------
$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LDFLAGS)

# -------- 額外功能 --------
# 僅產生 parser (y.tab.c / y.tab.h)，不真正編譯
yacc-only: y.tab.c y.tab.h
	@echo "YACC complete: y.tab.c, y.tab.h"

# 僅產生 scanner (lex.yy.c)，不真正編譯
scanner: lex.yy.c
	@echo "FLEX complete: lex.yy.c"

# 顯示 YACC 的 shift/reduce 衝突（debug 用）
conflict:
	$(YACC) -v -t parser.y

# -------- 清理 --------
clean:
	rm -f $(TARGET) y.tab.c y.tab.h lex.yy.c y.output $(OBJS) output.s
