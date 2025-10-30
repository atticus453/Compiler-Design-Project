// code.c
#include "code.h"
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <string>

// 用来记录当前正在生成的函数，有哪些参数，以及它们是第 0/1/... 个
static std::unordered_map<std::string,int> param_index;
static std::vector<char*> break_labels;
static std::vector<char*> continue_labels;
// 每次进一个函数就把 frameSize 存下来，return 时好用
static int current_frame_size = 0;
static long INS_CNT = 0;
static int indent = 0;
// ==== 新增：寄存器分配栈，避免嵌套二元运算覆盖父层寄存器 ====
static std::vector<std::string> reg_stack;
static const char* reg_candidates[] = {"t1","t2","t3"};
static const int reg_candidate_count = sizeof(reg_candidates)/sizeof(reg_candidates[0]);
// =================
#define DBG_ENTER(fmt, ...)                                             \
    do {                                                                \
        for (int _ = 0; _ < indent; ++_) fputc(' ', stderr);            \
        fprintf(stderr, ">>> " fmt "\n", ##__VA_ARGS__);                \
        ++indent;                                                       \
    } while (0)

#define DBG_LEAVE()  do { --indent; } while (0)

#define ENTER_FUNC(fname, fmt, ...) DBG_ENTER(fname ": " fmt, ##__VA_ARGS__)
#define LEAVE_FUNC()               DBG_LEAVE()

#define DBG(msg, ...) fprintf(stderr, msg "\n", ##__VA_ARGS__)
#define TRACE_NODE(n,label)                                                     \
    do {                                                                       \
        if (n && n->token)                                                     \
            DBG("   %s tag=%d token=%s", label, n->tag, n->token);           \
        else if (n)                                                            \
            DBG("   %s tag=%d <null-token>", label, n->tag);                 \
    } while (0)


// ** 注意：这里先声明，再在下面真正“定义” gen_expr/gen_stmt/gen_stmt_list。 **
static void gen_expr(Node *expr_node);
static void gen_stmt(Node *stmt_node);
static void gen_stmt_list(Node *p);
static bool expr_is_pure_const(Node *n);
static int local_bytes = 0;          // ← 放在檔案開頭（全域）, 以 bytes 為單位
static int get_array_len(Node *adec);
static inline bool is_func_call(Node *n);
static inline bool is_const_plus_call(Node *n);
static void collect_decls(Node *p);
static FILE *out = nullptr;    // 全域檔案指標，會指向 "output.s"
static std::unordered_map<std::string,int> const_table;
static std::unordered_map<std::string, std::string> pointer_table;
static std::unordered_map<std::string,int> var_offset;
// 记录指针变量在栈帧(fp)上的偏移量，以及它实际“指向哪个变量”
static std::unordered_map<std::string,int> ptr_offset;
static std::unordered_map<std::string,std::string> ptr_to_var;
// for jump
static int label_cnt = 0;
static char* new_label(const char *prefix) {
  char *buf = (char*)malloc(16);
  snprintf(buf, 16, "%s_%d", prefix, label_cnt++);
  return buf;
}

// 判断是不是一个函数调用表达式 foo(...)
static inline bool is_func_call(Node *n) {
    return n
        && n->tag == EXPR
        && n->child[1] && n->child[1]->token
        && strcmp(n->child[1]->token, "(") == 0;
}

// 判断是不是“常量 + 函数调用”或“函数调用 + 常量”
static inline bool is_const_plus_call(Node *n) {
    if (!n || n->tag != EXPR) return false;
    Node *op = n->child[1];
    if (!op || !op->token || strcmp(op->token, "+") != 0) return false;
    Node *L = n->child[0];
    Node *R = n->child[2];
    bool A = expr_is_pure_const(L) && is_func_call(R);
    bool B = expr_is_pure_const(R) && is_func_call(L);
    return A || B;
}

static Node* find_init_rhs(Node *n) {
    if (!n) return NULL;
    // 看这一层的 child[]：如果 child[i] 是“=”节点，就返回 child[i+1]
    for (int i = 0; i + 1 < MAX_CHILDREN; i++) {
        Node *c = n->child[i];
        if (c && c->token && strcmp(c->token, "=") == 0) {
            return n->child[i+1];
        }
    }
    // 递归到下一层
    for (int i = 0; i < MAX_CHILDREN; i++) {
        Node *c = n->child[i];
        Node *r = find_init_rhs(c);
        if (r) return r;
    }
    return NULL;
}

static Node* find_equal(Node *n) {
    if (!n) return NULL;
    if (n->token && strcmp(n->token, "=") == 0) return n;
    for (int i = 0; i < MAX_CHILDREN; i++) {
        Node *r = find_equal(n->child[i]);
        if (r) return r;
    }
    return NULL;
}

/* --- 粗略 AST dump (巢狀縮排) --- */
static void dump(Node *n,int d=0){
    if(!n) return;
    for(int i=0;i<d;i++) fputc(' ', stderr);
    fprintf(stderr,"(%d)%s\n", n->tag,
            n->token ? n->token : "<null>");
    for(int i=0;i<MAX_CHILDREN;i++) dump(n->child[i], d+1);
}



static inline void strip_unary_wrapper(Node *&n)
{
    bool changed;
    do {
        changed = false;

        /* ① 只有一個孩子的 EXPR  */
        if (n && n->tag==EXPR &&
            n->child[0] && n->child[1]==nullptr)
        {
            n = n->child[0];
            changed = true;
        }

        /* ② ( … ) 這種括號包裝 */
        else if (n && n->tag==EXPR &&
                 n->child[0] && n->child[0]->token &&
                 strcmp(n->child[0]->token, "(")==0 &&
                 n->child[2] && n->child[2]->token &&
                 strcmp(n->child[2]->token, ")")==0)
        {
            n = n->child[1];             // 把內層 expr 抽出來
            changed = true;
        }
    } while (changed);
}


// 判断是否是指针/数组加法表达式
static bool is_pointer_add(Node *n) {
    strip_unary_wrapper(n);

    if (n->tag != EXPR)                       {  return false; }
    if (!n->child[1] || !n->child[1]->token)  {  return false; }
    if (strcmp(n->child[1]->token, "+") != 0 &&
        strcmp(n->child[1]->token, "-") != 0) {
        // fprintf(stderr,"[IPA] op != '+' or '-'  (token=%s)\n", n->child[1]->token);
        return false;
    }

    Node *L = n;
    while (L->tag == EXPR && L->child[0])
        L = L->child[0];
    if (!L->token)                            {  return false; }
    if (!pointer_table.count(L->token))       {  return false; }

    // fprintf(stderr,"[IPA] %s + idx  ← OK\n", L->token);
    return true;
}

// 寻找简单变量标识符
static Node* find_simple_id(Node *x) {
    Node *res = nullptr;
    std::function<void(Node*)> f = [&](Node *y) {
        if (res) return;
        if (y->token && isalpha(y->token[0])) { res = y; return; }
        for (int i = 0; i < MAX_CHILDREN; ++i) if (y->child[i]) f(y->child[i]);
    };
    f(x);
    return res;
}


static const std::unordered_set<std::string> type_kw = {
    "int","char","float","double","void",
    "long","short","signed","unsigned","const"
};

static Node* find_real_id(Node *x) {
    Node *res = nullptr;
    std::function<void(Node*)> dfs = [&](Node *y) {
        if (res || !y) return;
        if (y->token && isalpha(y->token[0])
            && !type_kw.count(y->token)) {      // ←★ 不在關鍵字表
            res = y; return;
        }
        for (int i = 0; i < MAX_CHILDREN; ++i) dfs(y->child[i]);
    };
    dfs(x);
    return res;
}

// 放在 file 頭或 gen_load_leaf 之前
static bool expr_is_pure_const(Node *n)
{
    if (!n) return true;

    // 1. 任何「非 EXPR」且不是數字字面 / HIGH / LOW → 非常量
    if (n->tag != EXPR && n->token) {
        const char *tok = n->token;
        if (strcmp(tok, "HIGH") == 0 || strcmp(tok, "LOW") == 0) return true;
        for (const char *c = tok; *c; ++c)
            if (!isdigit(*c))        // 遇到識別字母
                return false;        // -> 變數、函式名 … 非常量
        return true;                 // 全是數字 → OK
    }

    // 2. 指標解引用或陣列/指標加法，不管裡面是啥，一律視為「非常量」
    if (n->tag == EXPR && n->child[0] && n->child[0]->token) {
        if (strcmp(n->child[0]->token, "*") == 0) return false; // *ptr
        if (strcmp(n->child[0]->token, "&") == 0) return false; // &x
    }
    if (is_pointer_add(n)) return false;

    // 3. 遞迴檢查所有子結點
    for (int i = 0; i < MAX_CHILDREN; ++i)
        if (n->child[i] && !expr_is_pure_const(n->child[i]))
            return false;

    return true;
}


/**********************************************************************
 * eval_const_expr(...)：保留原来的常数折叠＋“前缀 *” 处理逻辑
 **********************************************************************/
static int eval_const_expr(Node *n) {
    if (!n) return 0;

    if (n && n->token) {
        fprintf(stderr,"[ECE] try %s\n", n->token);
    }
     while (n->tag == EXPR && n->child[0] && n->child[1] == nullptr) {
         n = n->child[0];
     }

    // —— (0) 前缀 * 解引用 ——  
    if (n->tag == EXPR 
        && n->child[0] && n->child[0]->token
        && strcmp(n->child[0]->token, "*") == 0
        && n->child[1])
    {
        Node *inner = n->child[1];
        while (inner->tag == EXPR && inner->child[0] && inner->child[1] == nullptr) {
            inner = inner->child[0];
        }
        if (inner->tag != EXPR && inner->token) {
            std::string ptrName(inner->token);
            auto pit = pointer_table.find(ptrName);
            if (pit != pointer_table.end()) {
                const std::string &varName = pit->second;
                auto cit = const_table.find(varName);
                if (cit != const_table.end()) {
                    // fprintf(stderr,
                    //     "EVAL: deref *%s → const_table[%s]=%d\n",
                    //     ptrName.c_str(), varName.c_str(), cit->second);
                    return cit->second;
                }
            }
        } else{
            // fprintf(stderr, "EVAL[*]: not simple *ID, inner->tag=%d token=`%s`\n",
            //         inner->tag,
            //         inner->token ? inner->token : "<null>");
        }
        // fprintf(stderr, "EVAL: prefix-* but not simple *ID\n");
    }

    // —— (1) 二元运算 + - * / % ——  
    if (n->tag == EXPR 
        && n->child[0] && n->child[1] && n->child[2]
        && n->child[1]->token
        && (strcmp(n->child[1]->token,"+")==0  || strcmp(n->child[1]->token,"-")==0 ||
            strcmp(n->child[1]->token,"*")==0  || strcmp(n->child[1]->token,"/")==0 ||
            strcmp(n->child[1]->token,"%")==0  ||
            strcmp(n->child[1]->token,"==")==0 || strcmp(n->child[1]->token,"!=")==0 ||
            strcmp(n->child[1]->token,"<")==0  || strcmp(n->child[1]->token,">")==0 ||
            strcmp(n->child[1]->token,"<=")==0 || strcmp(n->child[1]->token,">=")==0))
    {
        const char *op = n->child[1]->token;
        int L = eval_const_expr(n->child[0]);
        int R = eval_const_expr(n->child[2]);
        int res = 0;
        if      (strcmp(op, "+") == 0) res = L + R;
        else if (strcmp(op, "-") == 0) res = L - R;
        else if (strcmp(op, "*") == 0) res = L * R;
        else if (strcmp(op, "/") == 0) res = L / R;
        else if (strcmp(op, "%")  == 0) res = L % R;
        else if (strcmp(op, "==") == 0) res = (L == R);
        else if (strcmp(op, "!=") == 0) res = (L != R);
        else if (strcmp(op, "<")  == 0) res = (L  < R);
        else if (strcmp(op, ">")  == 0) res = (L  > R);
        else if (strcmp(op, "<=") == 0) res = (L <= R);
        else if (strcmp(op, ">=") == 0) res = (L >= R);
        //fprintf(stderr, "EVAL: binary %d %s %d = %d\n", L, op, R, res);
        return res;
    }

    // —— (2) 拆单子节点 EXPR ——  
    if (n->tag == EXPR && n->child[0] && n->child[1] == nullptr) {
        //fprintf(stderr, "EVAL: strip EXPR→child[0]\n");
        return eval_const_expr(n->child[0]);
    }

    // —— (3) 前缀负号 ——  
    if (n->tag == EXPR
        && n->child[0] && n->child[0]->token
        && strcmp(n->child[0]->token, "-") == 0
        && n->child[1])
    {
        int v = eval_const_expr(n->child[1]);
        //fprintf(stderr, "EVAL: unary - %d = %d\n", v, -v);
        return -v;
    }

    // —— (4) 叶节点 ——  
    if (n->tag != EXPR && n->token) {
        const char *tok = n->token;
        bool isNum = true;


        for (const char *c = tok; *c; ++c) {
            if (!isdigit(*c)) { isNum = false; break; }
        }
        if (isNum) {
            int v = std::atoi(tok);
            //fprintf(stderr, "EVAL: leaf number %d\n", v);
            return v;
        }
        if (strcmp(tok, "HIGH") == 0) { fprintf(stderr, "EVAL: HIGH=1\n"); return 1; }
        if (strcmp(tok, "LOW")  == 0) { fprintf(stderr, "EVAL: LOW=0\n"); return 0; }
        auto it = const_table.find(std::string(tok));
        if (it != const_table.end()) {
            // fprintf(stderr, "EVAL: leaf const %s=%d\n",
                    // tok, it->second);
            return it->second;
        }
        // fprintf(stderr, "EVAL: leaf %s not found, return 0\n", tok);
        return 0;
    }

    // —— (5) 拆括号 ——  
    if (n->tag == EXPR 
        && n->child[0] && n->child[0]->token && strcmp(n->child[0]->token, "(") == 0
        && n->child[2] && n->child[2]->token && strcmp(n->child[2]->token, ")") == 0)
    {
        // fprintf(stderr, "EVAL: strip ( )\n");
        return eval_const_expr(n->child[1]);
    }

    return 0;
}


// gen_load_leaf —— 把一个“数字字面”或“简单变量”装到 reg
static void gen_load_leaf(Node *n, const char *reg) {

  // —— special case: constant + function-call —— 
  if (is_const_plus_call(n)) {
      Node *L = n->child[0];
      Node *R = n->child[2];
      // 情况 A: L 是常量，R 是函数调用
      if (expr_is_pure_const(L) && is_func_call(R)) {
          // ① 防止嵌套调用干扰 a1
          fprintf(out, "    addi sp, sp, -8\n");
          fprintf(out, "    sd   a1,  0(sp)\n");
          // ② 真正做函数调用
          gen_expr(R);
          // ③ 恢复 a1
          fprintf(out, "    ld   a1,  0(sp)\n");
          fprintf(out, "    addi sp, sp,  8\n");
          // ④ 把返回值 a0 → reg
          if (strcmp(reg, "a0") != 0)
              fprintf(out, "    mv   %s, a0\n", reg);
          // ⑤ 加上常量 L
          int c = eval_const_expr(L);
          fprintf(out, "    addi %s, %s, %d\n", reg, reg, c);
      }
      // 情况 B: R 是常量，L 是函数调用
      else {
          // ① 调用 L
          gen_expr(L);
          if (strcmp(reg, "a0") != 0)
              fprintf(out, "    mv   %s, a0\n", reg);
          // ② 加上常量 R
          int c = eval_const_expr(R);
          fprintf(out, "    addi %s, %s, %d\n", reg, reg, c);
      }
      return;
  }

    // —— 调用 foo(...) 并把返回值放到 reg
    if (n->tag == EXPR && n->child[1] && n->child[1]->token
        && strcmp(n->child[1]->token, "(") == 0)
    {
        gen_expr(n);               // 先把 a0,a1… call foo 都干了
        if (strcmp(reg, "a0") != 0) // 如果目标寄存器不是 a0，就 mv 一下
            fprintf(out, "    mv %s, a0\n", reg);
        return;
    }

    // —— 直接从寄存器拿参数（第 0 个 in a0，第 1 个 in a1）
    if (n->token && param_index.count(n->token)) {
        int idx = param_index[n->token];
        if      (idx == 0) fprintf(out, "    mv %s, a0\n", reg);
        else if (idx == 1) fprintf(out, "    mv %s, a1\n", reg);
        // 如果有第三个参数，就得改用 stack spill/reload；目前只处理前两个
        return;
    }

    // 拆掉单子 EXPR 包
    ENTER_FUNC("gen_load_leaf", "reg=%s", reg);
    strip_unary_wrapper(n);
    while (n->tag == EXPR && n->child[0] && n->child[1] == nullptr)
        n = n->child[0];


    /* —— prefix '&' —— 直接生成地址 —— */
    if (n->tag == EXPR
        && n->child[0] && n->child[0]->token
        && strcmp(n->child[0]->token, "&") == 0
        && n->child[1])
    {
        Node *inner = n->child[1];
        while (inner->tag == EXPR
               && inner->child[0] && inner->child[1] == nullptr)
            inner = inner->child[0];
        if (inner->token && var_offset.count(inner->token)) {
            int off = var_offset[inner->token];
            fprintf(out, "    addi %s, s0, %d\n", reg, off);
            return;
        }
    }

    // —— 特殊常量 HIGH/LOW ——  
    if (n->token) {
        if (strcmp(n->token, "HIGH") == 0) {
            fprintf(out, "    li %s, 1\n", reg);
            return;
        }
        if (strcmp(n->token, "LOW") == 0) {
            fprintf(out, "    li %s, 0\n", reg);
            return;
        }
    }


    // —— pointer/array offset: handles both (fib + i) - k and fib ± idx
   if (is_pointer_add(n) ||
      (n->child[0] && n->child[0]->tag == EXPR && is_pointer_add(n->child[0]) &&
       (strcmp(n->child[1]->token, "+") == 0 ||
        strcmp(n->child[1]->token, "-") == 0)))
    {
        const char *op = n->child[1]->token;
        const char *tmp = strcmp(reg, "t1")==0 ? "t2" : "t1";

        // 情况 1: 左侧也是一次 pointer_add：(ptr + idx) - k
        if (n->child[0]->tag == EXPR && is_pointer_add(n->child[0])) {
            // 1) 先算 (ptr + idx)
            gen_load_leaf(n->child[0], reg);
            // 2) 再算常量 k
            gen_load_leaf(n->child[2], tmp);
            // 3) k * sizeof(int)
            fprintf(out, "    slli %s, %s, 2\n", tmp, tmp);
            // 4) reg ±= tmp
            if (strcmp(op, "+") == 0)
                fprintf(out, "    add  %s, %s, %s\n", reg, reg, tmp);
            else
                fprintf(out, "    sub  %s, %s, %s\n", reg, reg, tmp);
            return;
        }

        // 情况 2: 直接 ptr ± idx
        // 1) 找到最左边的 base 指针
        Node *base = n;
        while (base->tag == EXPR && base->child[0])
            base = base->child[0];
        int off = var_offset[base->token];
        fprintf(out, "    addi %s, s0, %d\n", reg, off);
        // 2) 生成 idx
        gen_load_leaf(n->child[2], tmp);
        // 3) idx * sizeof(int)
        fprintf(out, "    slli %s, %s, 2\n", tmp, tmp);
        // 4) reg ±= idx*4
        if (strcmp(op, "+") == 0)
            fprintf(out, "    add  %s, %s, %s\n", reg, reg, tmp);
        else
            fprintf(out, "    sub  %s, %s, %s\n", reg, reg, tmp);
        return;
    }
        /* 0.  *expr  —  dereference */
    if (n->tag == EXPR &&
        n->child[0] && n->child[0]->token &&
        strcmp(n->child[0]->token, "*") == 0) {
        /* 先把 “*右邊” 當成地址算到 reg */
        gen_load_leaf(n->child[1], reg);   // 地址放在 reg
        /* 再真正取值 —— 32-bit 資料，用 lw；若你用 64-bit 可改 ld */
        fprintf(out, "    lw %s, 0(%s)\n", reg, reg);
        return;
    }

    /* —— (unary -) ——————————————————————————————— */
    if (n->tag == EXPR &&
        n->child[0] && n->child[0]->token &&
        strcmp(n->child[0]->token, "-") == 0 &&   /* child[0] 是 '-' */
        n->child[2] == nullptr)                   /* 確定是單目而非 a-b */
    {
        /* 先把右側運算式算到 reg 裡 */
        gen_load_leaf(n->child[1], reg);

        /* 取負：RISC-V 有現成的 neg / negw 指令（RV64 用 neg）*/
        fprintf(out, "    neg  %s, %s\n", reg, reg);
        return;
    }
    // —— 运行时二元运算 ——  
    if (n->tag == EXPR
        && n->child[0] && n->child[1] && n->child[2]
        && n->child[1]->token
        && (strcmp(n->child[1]->token,"+")==0  || strcmp(n->child[1]->token,"-")==0 ||
            strcmp(n->child[1]->token,"*")==0  || strcmp(n->child[1]->token,"/")==0 ||
            strcmp(n->child[1]->token,"%")==0  ||
            strcmp(n->child[1]->token,"==")==0 || strcmp(n->child[1]->token,"!=")==0 ||
            strcmp(n->child[1]->token,"<")==0  || strcmp(n->child[1]->token,">")==0 ||
            strcmp(n->child[1]->token,"<=")==0 || strcmp(n->child[1]->token,">=")==0))
    {

        // —— 分配一个不在 reg_stack 中的寄存器给右操作数
        reg_stack.push_back(reg);
        const char *rhs_reg = nullptr;
        for (int i = 0; i < reg_candidate_count; ++i) {
            const char *cand = reg_candidates[i];
            bool used = false;
            for (auto &u : reg_stack) {
                if (u == cand) { used = true; break; }
            }
            if (!used) { rhs_reg = cand; break; }
        }
        if (!rhs_reg) {
            // 万一用完了，就回退到原来的两寄存器策略
            rhs_reg = (strcmp(reg, "t1") == 0 ? "t2" : "t1");
        }
        /* ── 左操作数直接放进目标寄存器 ── */
        gen_load_leaf(n->child[0], reg);
        /* ── 右操作数放进 rhs_reg ── */
        gen_load_leaf(n->child[2], rhs_reg);
        // 执行运算，结果留在 reg
        const char *op = n->child[1]->token;
        if      (strcmp(op,"+")==0) fprintf(out, "    add  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,"-")==0) fprintf(out, "    sub  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,"*")==0) fprintf(out, "    mul  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,"/")==0) fprintf(out, "    div  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,"%")==0)  fprintf(out,"    rem  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,"==")==0) {
            fprintf(out,"    sub  t3, %s, %s\n", reg, rhs_reg);
            fprintf(out,"    seqz %s, t3\n", reg);            /* 相等 →1 */
        }
        else if (strcmp(op,"!=")==0) {
            fprintf(out,"    sub  t3, %s, %s\n", reg, rhs_reg);
            fprintf(out,"    snez %s, t3\n", reg);            /* 不等 →1 */
        }
        else if (strcmp(op,"<")==0)  fprintf(out,"    slt  %s, %s, %s\n", reg, reg, rhs_reg);
        else if (strcmp(op,">")==0)  fprintf(out,"    slt  %s, %s, %s\n", reg, rhs_reg, reg);
        else if (strcmp(op,"<=")==0) {
            fprintf(out,"    slt  %s, %s, %s\n", reg, rhs_reg, reg); /* rhs<lhs? */
            fprintf(out,"    xori %s, %s, 1\n", reg, reg);           /* 取反 */
        }
        else if (strcmp(op,">=")==0) {
            fprintf(out,"    slt  %s, %s, %s\n", reg, reg, rhs_reg); /* lhs<rhs? */
            fprintf(out,"    xori %s, %s, 1\n", reg, reg);
        }
        reg_stack.pop_back();
        return;
    }
    /* 1. 可折疊純常量 —— 直接 li */
    if (!n->token && expr_is_pure_const(n)) {
        /* 確認 eval_const_expr 真能算出來，否則不要折疊 */
        bool ok = expr_is_pure_const(n);
        if (ok) {
            int v = eval_const_expr(n);
            fprintf(out, "    li %s, %d\n", reg, v);
            return;
        }
    }
    /* 2. 數字字面量 —— 直接 li */
    if (n->token && isdigit(n->token[0])) {
        fprintf(out, "    li %s, %d\n", reg, atoi(n->token));
        return;
    }

    /* 3. 真正的「變數」── 必須是識別字開頭，而且出現在 var_offset */
    if (n->token &&
        isalpha(static_cast<unsigned char>(n->token[0])) &&   // 第 1 個字元是 a-z/A-Z
        var_offset.count(n->token))                           // 已宣告過
    {
        int off = var_offset[n->token];
        fprintf(out, "    ld %s, %d(s0)\n", reg, off);
        return;
    }

    /* 4. 還是不行？保守做法：遞迴 fallback 成 run-time 運算。 */
    fprintf(stderr, "WARN: gen_load_leaf fallback to run-time eval\n");

    Node *next = (n ? (n->child[0] ? n->child[0] : n->child[1]) : nullptr);
    if (next)
        gen_load_leaf(next, reg);           // 還有子結點，就再遞迴
    else
        fprintf(out, "    li %s, 0\n", reg); // 空了，保守給 0

    LEAVE_FUNC();
}



// ===================================================================





/**********************************************************************
 * 1. init / finish
 **********************************************************************/
void init_code_generator(const char *output_filename) {
    out = fopen(output_filename, "w");
    if (!out) {
        // fprintf(stderr, "Error: 无法打开 %s 来写 assembly\n", output_filename);
        std::exit(1);
    }
    // 先把 .text 输出
    fprintf(out, "    .text\n");
}

void finish_code_generator() {
    if (out) {
        fclose(out);
        out = nullptr;
    }
}

/**********************************************************************
 * 2. emit() 辅助
 **********************************************************************/
void emit_comment(const char *str) {
    fprintf(out, "    # %s\n", str);
}

void emit_raw(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(out, "    # %05ld  ", INS_CNT++);  /* <- add running index */
    vfprintf(out, fmt, ap);
    fprintf(out, "\n");
    va_end(ap);
}

void emit_li(const char *dest_reg, int immediate) {
    fprintf(out, "    li %s, %d\n", dest_reg, immediate);
}

void emit_call(const char *func_name) {
    fprintf(out, "    call %s\n", func_name);
}

static void gen_function_def(Node *fdef_node)
{
    const char *func_name = fdef_node->child[1]->token;

    /* ─── ❶ Reset 狀態 ─── */
    local_bytes = 0;
    var_offset.clear();
    const_table.clear();
    ptr_offset.clear();
    ptr_to_var.clear();
    pointer_table.clear();

    // ——— ① 先把旧的清空
    param_index.clear();

    // ——— ② 从 AST 拆出参数名，按顺序编号 0,1,2…
    Node *plist = fdef_node->child[3];  // 第 3 个 child 就是 parameter_list_opt
    std::function<void(Node*)> collect_params = [&](Node *n) {
        if (!n) return;
        // “a, b, c” 这种逗号树
        if (n->child[1] && n->child[1]->token
            && strcmp(n->child[1]->token, ",") == 0)
        {
            collect_params(n->child[0]);
            collect_params(n->child[2]);
        } else {
            // 单个 parameter_declaration，拿到它的名字
            Node *id = find_real_id(n);
            if (id && id->token) {
                param_index[id->token] = param_index.size();
            }
        }
    };
    collect_params(plist);

    /* ─── ❷ 先掃宣告，只累加 local_bytes ─── */
    Node *compound = fdef_node->child[5];

    // ==========================================================
    //  ★☆★ 請在這裡加入以下兩行偵錯程式碼 ★☆★
    // ==========================================================
    // fprintf(stderr, "--- AST DUMP for function '%s' ---\n", func_name);
    // dump(compound); // 印出函式主體 {...} 的完整 AST 結構
    // ==========================================================

    if (compound) {
        collect_decls(compound);
    }

    // ─── ❸ 为每个参数也分配“局部变量”槽位 ───
    //     保证后续对它们的访问走 var_offset + ld/sw
    for (auto &kv : param_index) {
        // 8 字节对齐
        if (local_bytes & 7) local_bytes = (local_bytes + 7) & ~7;
        int off = -(16 + local_bytes + 8);
        var_offset[kv.first] = off;
        local_bytes += 8;
    }
    // ... 後續程式碼不變 ...
    int frameSize = 16 + ((local_bytes + 15) & ~15); 
    current_frame_size = frameSize;
    /* ─── ❸ Prologue ─── */
    fprintf(out, "    .globl %s\n", func_name);
    fprintf(out, "%s:\n", func_name);

    fprintf(out, "    addi sp, sp, -%d\n", frameSize);
    /* 把 ra、s0 存在 frame 最上面兩格 (對齊 8 bytes) */
    fprintf(out, "    sd   ra,  %d(sp)\n", frameSize - 8);
    fprintf(out, "    sd   s0,  %d(sp)\n", frameSize - 16);
    fprintf(out, "    addi s0,  sp,  %d\n", frameSize);  // s0 指向 caller-sp

    // ─── ❺ 把寄存器 a0,a1 存到它们对应的槽位 ───
    for (auto &kv : param_index) {
        const char *reg = (kv.second == 0 ? "a0"
                              : kv.second == 1 ? "a1"
                              : "a0" /* 第三+个暂不支持 */);
        int off = var_offset[kv.first];
        fprintf(out, "    sd   %s, %d(s0)\n", reg, off);
    }

    /* ─── ❹ 生成函式主體 ─── */
    if (compound) {
        gen_stmt_list(compound);
    }

    /* ─── ❺ Epilogue ───  (順序要與 prologue 配對) */
    fprintf(out, "    nop\n");
    fprintf(out, "    ld   ra,  %d(sp)\n", frameSize - 8);
    fprintf(out, "    ld   s0,  %d(sp)\n", frameSize - 16);
    fprintf(out, "    addi sp, sp,  %d\n", frameSize);
    fprintf(out, "    jr   ra\n");
}


/**********************************************************************
 * 4. gen_expr：把 “foo( expr_list )” 这种 EXPR 拆成
 *    eval_const_expr → li a0,…; li a1,…; call foo
 **********************************************************************/
static void gen_expr(Node *expr_node) {
    if (!expr_node) return;
    if (expr_node->tag != EXPR) return;
    if (!expr_node->child[1] || !expr_node->child[1]->token) return;
    if (strcmp(expr_node->child[1]->token, "(") != 0) return;

    // 先找到最底层的函数名叶子
    Node *fn = expr_node->child[0];
    while (fn && fn->tag == EXPR && fn->token == nullptr && fn->child[0]) {
        fn = fn->child[0];
    }
    if (!fn || !fn->token) return;
    const char *func_name = fn->token;



    // argument_list 子树
    Node *args_root = expr_node->child[2];
    if (!args_root) {
        // 没参数，直接 call
        emit_call(func_name);
        return;
    }

   // —— 新的参数传递：不走 eval_const_expr 了，全部用 gen_load_leaf ——  
   // 收集一下真正的参数节点
   std::vector<Node*> params;
   std::function<void(Node*)> collect = [&](Node *p) {
     if (!p) return;
     // arg-list 中如果遇到 “,”，先拆左再拆右
     if (p->tag == NOTAG
         && p->child[1] && p->child[1]->token
         && strcmp(p->child[1]->token, ",") == 0) {
       collect(p->child[0]);
       collect(p->child[2]);
     } else {
       params.push_back(p);
     }
   };
   collect(args_root);

    if (strcmp(func_name, "delay") == 0) {
        /* --- DEBUG: 印出參數 AST 形狀 --- */
        // fprintf(stderr,"=== delay arg dump ===\n");
        // dump(params[0]);                 // <--- 第 0 個參數

        /* --- DEBUG: 常量判斷 & 折疊結果 --- */
        // fprintf(stderr,"expr_is_pure_const = %d\n",
                // expr_is_pure_const(params[0]));
        // fprintf(stderr,"eval_const_expr    = %d\n",
                // eval_const_expr(params[0]));

        /* 若想一次看兩個參數，就把上面兩行改成 for 迴圈 */
    }


   // 最多 two args → a0,a1
//    for (int i = 0; i < (int)params.size() && i < 2; ++i) {

//      char reg = '0' + i; // '0'->a0, '1'->a1
//      //int v = eval_const_expr(params[i]);
//      //fprintf(stderr, "[DEBUG gen_expr] 参数 %d 的 eval_const_expr=%d\n", i, v);
//      char buf[3] = { 'a', reg, 0 };
//      gen_load_leaf(params[i], buf);
//    }

   // 最多 two args → a0,a1，改为“右到左”评估，避免嵌套调用覆盖
   int arg_cnt = params.size() < 2 ? params.size() : 2;
   for (int i = arg_cnt - 1; i >= 0; --i) {
     // i==1 → a1, i==0 → a0
     char reg = '0' + i;
     char buf[3] = { 'a', reg, 0 };
     gen_load_leaf(params[i], buf);
   }
   // 真正调用
   emit_call(func_name);
}

/**********************************************************************
 * 5. gen_stmt：分三种情况处理
 *   (1) “int x = <expr>;” 或 “x = <expr>;” → 折叠常量，li+sw 写内存，更新 const_table
 *   (2) “int *b = &a;” → 给 b 分配栈偏移，把 (s0+offset_of_a) 存到 b 的 slot，更新 ptr_offset/ptr_to_var
 *   (3) “*b = <expr>;” → 把 b 从栈里 load 出来到 t0，eval_const_expr(rhs) 到 t1，sw t1,0(t0)，更新 const_table
 *   其余情况：没找到 “=” → 去子树里找 EXPR → gen_expr
 **********************************************************************/

/*-----------------------------------------------------------
 * FINAL & POLISHED: gen_stmt
 *----------------------------------------------------------*/
/*-----------------------------------------------------------
 * FINAL CORRECTED (FULL VERSION): gen_stmt
 *----------------------------------------------------------*/
static void gen_stmt(Node *stmt_node)
{
    if (!stmt_node) return;

    // —— break; —— 
    if (stmt_node->child[0] && stmt_node->child[0]->token &&
        strcmp(stmt_node->child[0]->token, "break") == 0)
    {
        if (!break_labels.empty()) {
            fprintf(out, "    j    %s\n", break_labels.back());
        }
        return;
    }

    // —— continue; —— 
    if (stmt_node->child[0] && stmt_node->child[0]->token &&
        strcmp(stmt_node->child[0]->token, "continue") == 0)
    {
        if (!continue_labels.empty()) {
            fprintf(out, "    j    %s\n", continue_labels.back());
        }
        return;
    }

    // —— return expr; —— 
    if (stmt_node->child[0] && stmt_node->child[0]->token
        && strcmp(stmt_node->child[0]->token, "return") == 0)
    {
        // child[1] 就是要返回的表达式 AST
        Node *expr = stmt_node->child[1];
        if (expr) gen_load_leaf(expr, "a0");
        // 立刻做 epilogue，跳出函数
        fprintf(out, "    # return epilogue\n");
        fprintf(out, "    ld   ra,  %d(sp)\n", current_frame_size - 8);
        fprintf(out, "    ld   s0,  %d(sp)\n", current_frame_size - 16);
        fprintf(out, "    addi sp, sp,  %d\n", current_frame_size);
        fprintf(out, "    jr   ra\n");
        return;
    }

    // —— unwrap “STMT wrapper” for a compound block —— 
    // 如果这个 STMT 的 child[0] 是一个 compound_statement （child0->child0 token="{"}）
    // 就直接把 compound_statement 传给 gen_stmt_list，跳过后面的 if/do/for/expr 分支
    if (stmt_node->tag == STMT
        && stmt_node->child[0]
        && stmt_node->child[0]->child[0]
        && stmt_node->child[0]->child[0]->token
        && strcmp(stmt_node->child[0]->child[0]->token, "{") == 0)
    {
        // child[0] 就是 compound_statement，gen_stmt_list 会 dive into { … }
        gen_stmt_list(stmt_node->child[0]);
        return;
    }

    // ────── Case X: do … while ──────
    if (stmt_node->child[0] && stmt_node->child[0]->token
        && strcmp(stmt_node->child[0]->token, "do") == 0)
    {
        // 子节点：[0]=“do”, [1]=body, [2]=“while”, [3]="(", [4]=cond, [5]=")", [6]=";"
        Node *body = stmt_node->child[1];
        Node *cond = stmt_node->child[4];

        char *L_top = new_label("L_do_top");
        // —— 标记 this do…while 循环头/尾 —— 
        continue_labels.push_back(L_top);
        // 我们用 L_do_end 来表示 do…while 的退出点
        char *L_do_end = new_label("L_do_end");
        break_labels.push_back(L_do_end);


        fprintf(out, "%s:\n", L_top);
        gen_stmt_list(body);
        gen_load_leaf(cond, "t0");
        // 如果 t0 != 0，就跳回顶
        fprintf(out, "    bne  t0, x0, %s\n", L_top);

        // do…while 并没有显式 L_do_end 标签打印，因为条件跳转后会自然 fall-through
        // 让 break 跳到这里
        fprintf(out, "%s:\n", L_do_end);
        // —— 离开 do…while 循环，弹出标签 —— 
        continue_labels.pop_back();
        break_labels   .pop_back();
        return;
    }
    // ────

    // --- 新增：處理带初始化值的多变量声明（支持逗号列表） ---
    if (stmt_node->tag == ADEC || stmt_node->tag == SDEC) {
        // child[1] 是 init_declarator_list，可能是单个 init_declarator，也可能是 “list , list”
        Node *list = stmt_node->child[1];
        // 递归处理每个 init_declarator 子树
        std::function<void(Node*)> handle_init = [&](Node *n) {
            if (!n) return;
            // 如果这是一个逗号节点：child[1] 的 token 是 ","
            if (n->child[1] && n->child[1]->token
                && strcmp(n->child[1]->token, ",") == 0)
            {
                handle_init(n->child[0]);
                handle_init(n->child[2]);
                return;
            }
            // 否则 n 就是单个 declarator（可能带 initializer）
            Node *id_node = find_real_id(n);
            Node *rhs     = find_init_rhs(n);
            if (!id_node || !rhs) return;
            // 1) 计算 RHS 到 t1
            gen_load_leaf(rhs, "t1");
            // 2) 存储到栈帧
            int off = var_offset[id_node->token];
            fprintf(out, "    sd   t1, %d(s0)\n", off);
            // 3) 更新 const_table（用于后续常量折叠）
            if (expr_is_pure_const(rhs)) {
                const_table[id_node->token] = eval_const_expr(rhs);
            }
        };
        handle_init(list);
        return;
    }




    // Case 1: 'if' statement
    if (stmt_node->child[0] && stmt_node->child[0]->token &&
        strcmp(stmt_node->child[0]->token, "if") == 0)
    {
        Node *cond    = stmt_node->child[2];
        Node *thenBlk = stmt_node->child[4];
        Node *elseBlk = (stmt_node->child[5] && stmt_node->child[5]->token &&
                         strcmp(stmt_node->child[5]->token, "else") == 0)
                        ? stmt_node->child[6] : nullptr;

        char *L_else = new_label("L_else");
        char *L_end  = new_label("L_end");

        gen_load_leaf(cond, "t0");
        fprintf(out, "    beq  t0, x0, %s\n", elseBlk ? L_else : L_end);

        gen_stmt_list(thenBlk);
        if (elseBlk) fprintf(out, "    j    %s\n", L_end);

        if (elseBlk) {
            fprintf(out, "%s:\n", L_else);
            gen_stmt_list(elseBlk);
        }
        fprintf(out, "%s:\n", L_end);
        return;
    }

    // Case 2: 'while' statement
    if (stmt_node->child[0] && stmt_node->child[0]->token &&
        strcmp(stmt_node->child[0]->token, "while") == 0)
    {
        Node *cond = stmt_node->child[2];
        Node *body = stmt_node->child[4];
        char *L_top = new_label("L_while_top");
        char *L_end = new_label("L_while_end");
        // 标记这个循环的头/尾
        continue_labels.push_back(L_top);
        break_labels.push_back(L_end);

        fprintf(out, "%s:\n", L_top);
        gen_load_leaf(cond, "t0");
        fprintf(out, "    beq  t0, x0, %s\n", L_end);
        gen_stmt_list(body);
        fprintf(out, "    j    %s\n", L_top);
        fprintf(out, "%s:\n", L_end);
        continue_labels.pop_back();
        break_labels.pop_back();
        return;
    }


    // Case 3: 'for' statement
    if (stmt_node->child[0] && stmt_node->child[0]->token
        && strcmp(stmt_node->child[0]->token, "for") == 0)
    {
        Node *init = stmt_node->child[2];
        Node *cond = stmt_node->child[4];
        Node *iter = stmt_node->child[6];
        Node *body = stmt_node->child[8];

        char *L_cond = new_label("L_for_cond");
        char *L_body = new_label("L_for_body");
        char *L_end  = new_label("L_for_end");

        // —— 标记这个 for 循环的头/尾 —— 
        continue_labels.push_back(L_cond);
        break_labels   .push_back(L_end);
        // 1) 初始化
        if (init && init->tag == EXPR) gen_stmt(init);
        // 2) 跳到条件
        fprintf(out, "    j    %s\n", L_cond);

        // 3) 循环体
        fprintf(out, "%s:\n", L_body);
        gen_stmt_list(body);
        // 4) 迭代
        if (iter && iter->tag == EXPR) gen_stmt(iter);

        // 5) 条件判断
        fprintf(out, "%s:\n", L_cond);
        gen_load_leaf(cond, "t0");
        fprintf(out, "    beq  t0, x0, %s\n", L_end);
        fprintf(out, "    j    %s\n", L_body);

        // 6) 结束
        fprintf(out, "%s:\n", L_end);

        // —— 离开 for 循环，弹出标签 —— 
        continue_labels.pop_back();
        break_labels   .pop_back();

        return;
    }
    // --- FIX: Correctly handle expression statements ---
    Node *expr_node = nullptr;
    if (stmt_node->tag == STMT && stmt_node->child[0]) {
        expr_node = stmt_node->child[0];
    } else if (stmt_node->tag == EXPR) {
        expr_node = stmt_node;
    }

    if (!expr_node) return;

    // --- All subsequent logic is based on expr_node ---

    // Case 4: Assignment Expression
    if (expr_node->child[1] && expr_node->child[1]->token &&
        strcmp(expr_node->child[1]->token, "=") == 0)
    {
        Node *lhs = expr_node->child[0];
        Node *rhs = expr_node->child[2];

        // Case 4.1a (SPECIAL): Pointer address assignment (p = &a)
        if (rhs->child[0] && rhs->child[0]->token && strcmp(rhs->child[0]->token, "&") == 0)
        {
            Node* p_id_node = find_simple_id(lhs);
            Node* a_id_node = find_simple_id(rhs);
            if (p_id_node && a_id_node) {
                const char* p_name = p_id_node->token;
                const char* a_name = a_id_node->token;
                int p_off = var_offset[p_name];
                int a_off = var_offset[a_name];
                fprintf(out, "    addi t0, s0, %d\n", a_off);
                fprintf(out, "    sd   t0, %d(s0)\n", p_off);
                pointer_table[p_name] = a_name;
                ptr_to_var[p_name] = a_name;
            }
        }
        // Case 4.1b: Pointer/array element assignment and general assignment
        else
        {
            if (is_pointer_add(lhs)) {
                // 先算地址 arr+idx*4 放到 t0
                gen_load_leaf(lhs, "t0");
                // 再计算 RHS 到 t1
                gen_load_leaf(rhs, "t1");
                fprintf(out, "    sw   t1, 0(t0)\n");
            }
            else if (lhs->child[0] && lhs->child[0]->token
                     && strcmp(lhs->child[0]->token, "*") == 0)
            {
                // 先算 *ptr 的地址放到 t0
                gen_load_leaf(lhs->child[1], "t0");
                // 再计算 RHS 到 t1
                gen_load_leaf(rhs, "t1");
                fprintf(out, "    sw   t1, 0(t0)\n");
            }
            else {
                // 普通变量赋值
                Node *id = find_simple_id(lhs);
                if (id) {
                    // 先把 RHS 计算到 t1
                    gen_load_leaf(rhs, "t1");
                    int off = var_offset[id->token];
                    fprintf(out, "    sw   t1, %d(s0)\n", off);
                    if (expr_is_pure_const(rhs)) {
                        const_table[id->token] = eval_const_expr(rhs);
                    } else {
                        const_table.erase(id->token);
                    }
                }
            }
        }
        return;
    }

    // Case 5: Standalone function call, etc.
    else
    {
        gen_expr(expr_node);
        return;
    }
}
/*-----------------------------------------------------------
 * helper：掃宣告、記位移；支援陣列長度
 *----------------------------------------------------------*/

/* ---------- utils ---------- */
static int get_array_len(Node *adec)
{
    /* 在 ADEC 子樹裡找 [...] 中第一個數字常量 */
    int len = 0;
    bool inside_brack = false;

    std::function<void(Node*)> dfs = [&](Node *n) {
        if (!n || len) return;

        if (n->token) {
            if (strcmp(n->token, "[") == 0) inside_brack = true;
            else if (strcmp(n->token, "]") == 0) inside_brack = false;
            /* 進到 [] 內且碰到純數字 → 長度 */
            else if (inside_brack && isdigit(n->token[0])) {
                len = std::atoi(n->token);
                return;
            }
        }
        for (int i = 0; i < MAX_CHILDREN; ++i) dfs(n->child[i]);
    };
    dfs(adec);
    return len ? len : 1;          // 沒寫長度就先給 1
}


/*-----------------------------------------------------------
 * helper：掃宣告、記位移；支援陣列長度 + 8-byte 對齊
 *----------------------------------------------------------*/
static void collect_decls(Node *p)
{
    if (!p) return;

    // 如果这是一个声明节点（可能带多个逗号分隔的 declarator）
    if (p->tag == ADEC || p->tag == SDEC) {
        // p->child[1] 就是 init_declarator_list 子树
        Node *list = p->child[1];

        // 递归遍历可能的 “list , list” 结构
        std::function<void(Node*)> dfs = [&](Node *n) {
            if (!n) return;
            // 如果这是一个逗号节点——child[1] 的 token 是 ","
            if (n->child[1] && n->child[1]->token &&
                strcmp(n->child[1]->token, ",") == 0)
            {
                dfs(n->child[0]);
                dfs(n->child[2]);
                return;
            }
            // 否则 n 就是单个 declarator 子树（可能带 initializer）
            Node *id = find_real_id(n);
            if (!id || !id->token) return;
            std::string name(id->token);

            // 如果已经分配过，就跳过
            if (var_offset.count(name)) {
                fprintf(stderr, "[DECL-SKIP] %s (already done)\n",
                        name.c_str());
                return;
            }

            // 计算占用字节数：标量 8 字节，数组 len*4
            int bytes = 8;
            if (p->tag == ADEC) {
                // 对于数组声明，用 n 这棵子树来获取长度
                int len = get_array_len(n);
                bytes  = len * 4;
                // 让 is_pointer_add 能识别出这是“数组”
                pointer_table[name] = name;
            }

            // 8 字节对象做 8 字节对齐
            if (bytes == 8 && (local_bytes & 7))
                local_bytes = (local_bytes + 7) & ~7;

            // 计算偏移并记录
            int off = -(16 + local_bytes + bytes);  // 16 = ra+s0
            var_offset[name] = off;
            local_bytes    += bytes;

            fprintf(stderr,
                    "[DECL] %-12s tag=%d  bytes=%d  → offset %d\n",
                    name.c_str(), p->tag, bytes, off);
        };

        // 从列表根开始遍历
        dfs(list);
        // 跳过下面对子节点的重复扫描
        return;
    }

    // 其他节点继续递归
    for (int i = 0; i < MAX_CHILDREN; ++i) {
        if (p->child[i]) collect_decls(p->child[i]);
    }
}


/*-----------------------------------------------------------
 * FINAL & CORRECTED: gen_stmt_list, using the logic from dump()
 * dump() 的成功證明了用 for 迴圈遍歷子節點是正確的處理方式。
 *----------------------------------------------------------*/
// 修正後的 gen_stmt_list
static void gen_stmt_list(Node *p) {
    if (!p) return;

    // 如果是“{ … }”包着的，就 dive into 里面的 statement_list
    if (p->child[0] && p->child[0]->token
        && strcmp(p->child[0]->token, "{") == 0) {
        gen_stmt_list(p->child[1]);
        return;
    }

    // 只要是 STMT（表达式语句）或者 ADEC/SDEC（带 initializer 的声明），
    // 都交给 gen_stmt 处理
    if (p->tag == STMT || p->tag == ADEC || p->tag == SDEC) {
        gen_stmt(p);
    } else {
        // 其他的就继续往下找
        for (int i = 0; i < MAX_CHILDREN; i++) {
            if (p->child[i]) gen_stmt_list(p->child[i]);
        }
    }
}

/**********************************************************************
 * 7. gen_program：顶层递归，碰到 FDEF 就 gen_function_def
 **********************************************************************/
void gen_program(Node *root) {
    if (!root) return;
    if (root->tag == FDEF) {
        gen_function_def(root);
    }
    for (int i = 0; i < MAX_CHILDREN; ++i) {
        Node *ch = root->child[i];
        if (ch) gen_program(ch);
    }
}
