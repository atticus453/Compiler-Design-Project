%{
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "yystype.h"    
#include "code.h"
extern int yylex();
extern int yyerror(const char *s);
#undef  YYDEBUG
#define YYDEBUG 0


static void append_child(Node* parent, Node* child);
static Node *rootNode = nullptr;


static Node* ensure_expr_node(Node* n) {
    if (n && n->tag != EXPR && n->token != nullptr && n->child[0] == nullptr) {
        // Check if n is a leaf node (has a token, is not already EXPR, and has no children)
        Node* wrapper = nullptr; // set will allocate
        set(wrapper, EXPR, n);   // Create <expr> n </expr>
        return wrapper;
    }
    return n; // Return original if already EXPR or not a simple leaf
}


%}

%union {
  Node *node;
}


%token <node> ID STRING_LITERAL CHAR_LITERAL
%token <node> INTEGER_LITERAL FLOAT_LITERAL MACRO
%token <node> INC_OP DEC_OP LEQ_OP GEQ_OP EQ_OP NEQ_OP RSHIFT_OP LSHIFT_OP LAND_OP LOR_OP


%token       '<' '>' '[' ']' '(' ')' '{' '}' ';' ',' '=' '!'


%token <node> CONST INT CHAR FLOAT DOUBLE VOID SIGNED UNSIGNED LONG SHORT
%token <node> IF ELSE SWITCH CASE DEFAULT WHILE DO FOR RETURN BREAK CONTINUE STATIC EXTERN
%token <node> VOLATILE

%right  '='
%right  '!'  // Consider if this is unary or needs different precedence
%nonassoc ELSE // For dangling else
%left   LOR_OP
%left   LAND_OP
%left   '|'
%left   '^'
%left   '&'
%left   EQ_OP NEQ_OP
%left   '<' LEQ_OP '>' GEQ_OP
%left   LSHIFT_OP RSHIFT_OP
%left   '+' '-'
%left   '*' '/' '%'

%right P_DECL_POINTER // Precedence for '*' in declarators
%left  P_DECL_ARRAY '['
%left  P_DECL_FUNC '('


%start program


%type <node> program translation_unit external_declaration
%type <node> declaration declaration_specifiers type_specifier
%type <node> init_declarator_list init_declarator declarator
%type <node> initializer initializer_list
%type <node> function_declaration parameter_list_opt parameter_list parameter_declaration
%type <node> function_definition
%type <node> compound_statement statement_list statement
%type <node> expression_statement switch_list switch_case
%type <node> iteration_statement opt_expr jump_statement
%type <node> expression assignment_expression logical_or_expression logical_and_expression
%type <node> bitwise_or_expression bitwise_xor_expression bitwise_and_expression
%type <node> equality_expression relational_expression shift_expression
%type <node> additive_expression multiplicative_expression
%type <node> prefix_expression postfix_expression argument_list primary_expression
%type <node> matched_stmt unmatched_stmt
%type <node> type_name pointer_stars maybe_statements

%%


program
    : translation_unit    
     { 
      
         //print_and_bye($1);
    
          /* 把 parse tree 的根存到 rootNode */
          rootNode = $1;

          /* ① 初始化 code generator，輸出到 output.s */
          init_code_generator("codegen.S");

          /* ② 交給 gen_program，把每一個 FDEF 都印成組合碼 */
          gen_program(rootNode);

          /* ③ 結束 (關檔案) */
          finish_code_generator();

          /* 最後 exit */
          std::exit(0);
    
     }
    ;


translation_unit
    : external_declaration            { $$ = $1; }
    | translation_unit external_declaration
                                      { set($$, NOTAG, $1, $2); }
    ;

external_declaration
    : declaration ';'
      {
          Node* semi = new Node(strdup(";"));
          append_child($1, semi); // $1 is SDEC node from declaration
          $$ = $1;
      }
    | function_declaration ';'
      {
          Node* semi = new Node(strdup(";"));
          append_child($1, semi); // $1 is FDEC node
          $$ = $1;
      }
    | function_definition          { $$ = $1; }
    ;

declaration
  : declaration_specifiers init_declarator_list
      {
        Tag final_node_tag = SDEC;      
        Tag final_node_hint = NOTAG;   

        if ($2 != nullptr) { 
            if ($2->hint == ADEC) {
                final_node_tag = ADEC; 
                final_node_hint = ADEC;
            }
            else if ($2->hint != NOTAG) {
                final_node_hint = $2->hint;
            }
            else if ($2->child[0] != nullptr && $2->child[0]->hint == ADEC) {
                 final_node_tag = ADEC;
                 final_node_hint = ADEC;
            } else if ($2->child[0] != nullptr && $2->child[0]->hint != NOTAG) {
                 final_node_hint = $2->child[0]->hint;
            }
        }

        set($$, final_node_tag, $1, $2); 

        if ($$ != nullptr) { 
             $$->hint = final_node_hint;
        }
      }
  ;

declaration_specifiers
    : type_specifier                       { $$ = $1; }
    | CONST                                { $$ = $1; } 
    | declaration_specifiers type_specifier
                                          { set($$, NOTAG, $1, $2); }
    | declaration_specifiers CONST
                                          { set($$, NOTAG, $1, $2); }
    ;

type_specifier
  : INT     { $$ = new Node(strdup("int"));    }
  | CHAR    { $$ = new Node(strdup("char"));   }
  | FLOAT   { $$ = new Node(strdup("float"));  }
  | DOUBLE  { $$ = new Node(strdup("double")); }
  | VOID    { $$ = new Node(strdup("void"));   }
  | SIGNED  { $$ = new Node(strdup("signed")); }
  | UNSIGNED{ $$ = new Node(strdup("unsigned")); }
  | LONG    { $$ = new Node(strdup("long"));   }
  | SHORT   { $$ = new Node(strdup("short"));  }
  ;

init_declarator_list
  : init_declarator
      { $$ = $1; }
  | init_declarator_list ',' init_declarator
      {
        Node* comma = new Node(strdup(","));
        set($$, NOTAG, $1, comma, $3);
        // Propagate hint if necessary, e.g. from the first declarator
        if ($1 && $1->hint != NOTAG) $$->hint = $1->hint;
      }
  ;

init_declarator
  : declarator  
      { 
        $$ = $1; 
        if ($1) { 
            $$->hint = $1->hint; 
        } else {
            // Handle case where $1 might be NULL, though unlikely for declarator
            // $$->hint = NOTAG; // Or some other default if necessary
        }
      }
  | declarator '=' initializer
      {
        Node *eq_node = new Node(strdup("="));
        set($$, NOTAG, $1, eq_node, $3); 
        if ($1) { 
            $$->hint = $1->hint; 
        } else {
            // Handle case where $1 might be NULL
            // $$->hint = NOTAG; 
        }
      }
  ;

declarator
  : ID
      { $$ = $1; $$->hint = NOTAG; /* Simple ID, not a pointer */ }
  | '*' declarator %prec P_DECL_POINTER// Changed from '*' ID to allow multiple pointers like **ID
      {
        Node *star_node = new Node(strdup("*"));
        set($$, NOTAG, star_node, $2);
        $$->hint = FDEC; // Using FDEC as a generic "pointer-like" hint for now.
      }
  | declarator '[' opt_expr ']' %prec P_DECL_ARRAY
      {
        Node *lbr = new Node(strdup("["));
        Node *rbr = new Node(strdup("]"));
        set($$, NOTAG, $1, lbr, $3, rbr);
        $$->hint = ADEC; // Assuming ADEC is the hint for Array Declarator
      }
  ;

initializer
  : assignment_expression // This will be an EXPR node due to 'expression' rule modifications
      {

          if ($1->tag != EXPR && $1->token != nullptr && $1->child[0] == nullptr) {
              Node* expr_wrapper = new Node();
              set(expr_wrapper, EXPR, $1); // $1 is the leaf token node
              $$ = expr_wrapper;
          } else {
              $$ = $1; // Already an EXPR node or a complex structure.
          }
      }
  | '{' initializer_list '}'
      {
        Node* lbrace = new Node(strdup("{"));
        Node* rbrace = new Node(strdup("}"));
        set($$, NOTAG, lbrace, $2, rbrace); // $2 is initializer_list
      }
  ;

initializer_list
  : initializer
      { $$ = $1; }
  | initializer_list ',' initializer
      {
        Node* comma = new Node(strdup(","));
        set($$, NOTAG, $1, comma, $3);
      }
  ;

function_declaration // This is a function prototype
  : declaration_specifiers declarator '(' parameter_list_opt ')'
      {
                 fprintf(stderr, ">> got a FDEC for %s\n", $2->token);
          Node* lparen = new Node(strdup("("));
          Node* rparen = new Node(strdup(")"));
          // $1 declaration_specifiers (type), $2 declarator (name, possibly with *), $4 parameters
          if ($4)  set($$, FDEC, $1, $2, lparen, $4, rparen);
          else     set($$, FDEC, $1, $2, lparen,        rparen);
      }
  ;

parameter_list_opt
  : /* empty */
      { $$ =  nullptr; } 
  | parameter_list
      { $$ = $1; }
  ;

parameter_list
    : parameter_declaration
        { $$ = $1; }
    | parameter_list ',' parameter_declaration
      {
          Node* comma = new Node(strdup(","));
          set($$, NOTAG, $1, comma, $3);
      }
    ;

parameter_declaration // e.g. int x, const char *p
  : declaration_specifiers declarator
      { set($$, NOTAG, $1, $2); }
  ;

function_definition
  : declaration_specifiers declarator '(' parameter_list_opt ')' compound_statement
      {
          fprintf(stderr, ">> got a FDEF for %s\n", $2->token);
          if ($6 == NULL) {
              fprintf(stderr, "   !!! At function_definition action: compound_statement ($6) is NULL !!!\n");
          } else {
              fprintf(stderr, "   *** At function_definition action: compound_statement->tag=%d ***\n",
                      $6->tag);
          }
          Node *lpar = new Node(strdup("("));
          Node *rpar = new Node(strdup(")"));
          //if ($4)  set($$, FDEF, $1, $2, lpar, $4, rpar, $6);
          //else   set($$, FDEF, $1, $2, lpar,    rpar, $6);
          set($$, FDEF, $1, $2, lpar, $4, rpar, $6);
      }
  ;



 maybe_statements
     : /* empty */ { $$ = NULL; }
     | statement_list { $$ = $1; }
     ;

 compound_statement
     : '{' maybe_statements '}'
         {
             if ($2 == NULL) {
                 /* 真的 “空体” {} */
                 fprintf(stderr, ">>> matched compound: empty {}\n");
                 Node *lbrace = new Node(strdup("{"));
                 Node *rbrace = new Node(strdup("}"));
                 set($$, NOTAG, lbrace, rbrace);
             } else {
                 /* 真正含有语句的 { statement_list } */
                 fprintf(stderr, ">>> matched compound: { statement_list }\n");
                 Node *lbrace = new Node(strdup("{"));
                 Node *rbrace = new Node(strdup("}"));
                 set($$, NOTAG, lbrace, $2, rbrace);
             }
         }
     ;

statement_list
  : statement
      { $$ = $1; } 
  | statement_list statement
      { set($$, NOTAG, $1, $2); } 
  ;

statement
  : matched_stmt    
    { $$ = $1; }
  | unmatched_stmt  { $$ = $1; } 
  | iteration_statement { $$ = $1; } 
  | declaration ';' 
      {
        Node *semi = new Node(strdup(";"));
        append_child($1, semi); 
        $$ = $1; 
      }
  ;

matched_stmt
  : expression_statement          { $$ = $1; } 
  | jump_statement                { $$ = $1; } 
  | compound_statement            { set($$, STMT, $1); } 
                                             
  | IF '(' expression ')' compound_statement ELSE compound_statement
      {
        Node *if_tok = $1;
        Node *else_tok = $6;
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        set($$, STMT, if_tok, lpar, $3, rpar, $5, else_tok, $7);
      }
  | SWITCH '(' expression ')' '{' switch_list '}'
        {
            Node *switch_tok = $1; // This is the SWITCH token itself
            Node *lpar  = new Node(strdup("("));
            Node *rpar  = new Node(strdup(")"));
            Node *lbr   = new Node(strdup("{"));
            Node *rbr   = new Node(strdup("}"));
            // $1 is SWITCH, $3 is expression, $6 is switch_list
            set($$, STMT, switch_tok, lpar, $3, rpar, lbr, $6, rbr);
        }
  ;



unmatched_stmt
  : IF '(' expression ')' compound_statement // 'statement' could be an if without else
      {
        Node *if_tok = $1;
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        set($$, STMT, if_tok, lpar, $3, rpar, $5);
      }
  | IF '(' expression ')' compound_statement ELSE unmatched_stmt
      {
        Node *if_tok = $1;
        Node *else_tok = $6;
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        set($$, STMT, if_tok, lpar, $3, rpar, $5, else_tok, $7);
      }
  ;

iteration_statement
    : WHILE '(' expression ')' statement
        {
          Node *while_tok = $1;
          Node *lp = new Node(strdup("("));
          Node *rp = new Node(strdup(")"));
          set($$, STMT, while_tok, lp, $3, rp, $5); // $5 is the statement/body
        }
    | DO statement WHILE '(' expression ')' ';'
        {
          Node *do_tok = $1;
          Node *while_tok = $3;
          Node *lp = new Node(strdup("("));
          Node *rp = new Node(strdup(")"));
          Node *sm = new Node(strdup(";"));
          set($$, STMT, do_tok, $2, while_tok, lp, $5, rp, sm);
        }
    | FOR '(' opt_expr ';' opt_expr ';' opt_expr ')' statement
        {
          Node *for_tok = $1;
          Node *lp  = new Node(strdup("("));
          Node *s1  = new Node(strdup(";"));
          Node *s2  = new Node(strdup(";"));
          Node *rp  = new Node(strdup(")"));
          set($$, STMT, for_tok, lp, $3, s1, $5, s2, $7, rp, $9);
        }
    ;

expression_statement
    : expression ';'
        {
            fprintf(stderr, ">>> matched expression_statement → making STMT (expr + ';')\n");
            Node *semi = new Node(strdup(";"));
            set($$, STMT, $1, semi);
        }
    | ';' 
        {
        fprintf(stderr, ">>> matched empty ';' as STMT\n");
            Node *semi = new Node(strdup(";"));
            set($$, STMT, semi);
        }  
    ;

switch_list
  : /* empty */
      { $$ = nullptr;  }
  | switch_list switch_case
      { set($$, NOTAG, $1, $2); }
  ;

switch_case
  : CASE expression ':' statement_list
      {
        Node *case_tok = $1;
        Node *colon = new Node(strdup(":"));
        set($$, NOTAG, case_tok, $2, colon, $4);
      }
  | CASE expression ':' /* No statements after case */
      {
        Node *case_tok = $1;
        Node *colon = new Node(strdup(":"));
        set($$, NOTAG, case_tok, $2, colon);
      }
  | DEFAULT ':' statement_list
      {
        Node *def_tok = $1;
        Node *colon = new Node(strdup(":"));
        set($$, NOTAG, def_tok, colon, $3);
      }
  | DEFAULT ':' /* No statements after default */
      {
        Node *def_tok = $1;
        Node *colon = new Node(strdup(":"));
        set($$, NOTAG, def_tok, colon);
      }
  ;

opt_expr
  : /* empty */
      { $$ = new Node; $$->token = strdup(""); /* Represent empty expression explicitly if needed for FOR loop */ }
  | expression
      { $$ = $1; } // $1 is EXPR node
  ;

jump_statement
  : RETURN ';'
      {
        Node *ret_tok = $1;
        Node *semi = new Node(strdup(";"));
        set($$, STMT, ret_tok, semi);
      }
  | RETURN expression ';'
      {
        Node *ret_tok = $1;
        Node *semi = new Node(strdup(";"));
        // $2 is EXPR node
        set($$, STMT, ret_tok, $2, semi);
      }
  | BREAK ';'
      {
        Node *break_tok = $1;
        Node *semi = new Node(strdup(";"));
        set($$, STMT, break_tok, semi);
      }
  | CONTINUE ';'
      {
        Node *cont_tok = $1;
        Node *semi = new Node(strdup(";"));
        set($$, STMT, cont_tok, semi);
      }
  ;

expression
  : assignment_expression
      {
          if ($1->tag != EXPR && $1->token != nullptr && $1->child[0] == nullptr) {
              Node* expr_wrapper = new Node();
              set(expr_wrapper, EXPR, $1); // $1 is the leaf token node
              $$ = expr_wrapper;
          } else {
              $$ = $1; // It's already an EXPR node from an operator, or a complex structure like (EXPR).
          }
      }
  ;

assignment_expression
  : logical_or_expression // Changed from conditional_expression to match user's grammar
      { $$ = $1; } // Pass up. Wrapping to EXPR handled by 'expression' rule if this is a lone leaf.
  | logical_or_expression '=' assignment_expression
      {
        Node *eq_op = new Node(strdup("="));
        // Ensure $1 (LHS) is wrapped if it's a simple leaf.
        // $3 is assignment_expression, which will recursively ensure it's EXPR if it bottoms out.
        set($$, EXPR, ensure_expr_node($1), eq_op, ensure_expr_node($3));
      }
  ;



logical_or_expression
  : logical_and_expression
      { $$ = $1; } // Pass up
  | logical_or_expression LOR_OP logical_and_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); }
  ;

logical_and_expression
  : bitwise_or_expression
      { $$ = $1; } // Pass up
  | logical_and_expression LAND_OP bitwise_or_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); }
  ;

bitwise_or_expression
  : bitwise_xor_expression
      { $$ = $1; } // Pass up
  | bitwise_or_expression '|' bitwise_xor_expression
      {
        Node *op = new Node(strdup("|"));
        set($$, EXPR, ensure_expr_node($1), op, ensure_expr_node($3));
      }
  ;

bitwise_xor_expression
  : bitwise_and_expression
      { $$ = $1; } // Pass up
  | bitwise_xor_expression '^' bitwise_and_expression
      {
        Node *op = new Node(strdup("^"));
        set($$, EXPR, ensure_expr_node($1), op, ensure_expr_node($3));
      }
  ;

bitwise_and_expression
  : equality_expression
      { $$ = $1; } // Pass up
  | bitwise_and_expression '&' equality_expression
      {
        Node *op = new Node(strdup("&"));
        set($$, EXPR, ensure_expr_node($1), op, ensure_expr_node($3));
      }
  ;

equality_expression
  : relational_expression
      { $$ = $1; } // Pass up
  | equality_expression EQ_OP relational_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); } // $2 is EQ_OP node
  | equality_expression NEQ_OP relational_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); } // $2 is NEQ_OP node
  ;

relational_expression
  : shift_expression
      { $$ = $1; } // Pass up
  | relational_expression '<' shift_expression
      { Node *op = new Node(strdup("<")); set($$, EXPR,  ensure_expr_node($1), op,  ensure_expr_node($3)); }
  | relational_expression '>' shift_expression
      { Node *op = new Node(strdup(">")); set($$, EXPR, ensure_expr_node($1), op,  ensure_expr_node($3)); }
  | relational_expression LEQ_OP shift_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); } // $2 is LEQ_OP node
  | relational_expression GEQ_OP shift_expression
      { set($$, EXPR, ensure_expr_node($1), $2, ensure_expr_node($3)); } // $2 is GEQ_OP node
  ;

shift_expression
  : additive_expression
      { $$ = $1; } // Pass up
  | shift_expression LSHIFT_OP additive_expression
      { set($$, EXPR,  ensure_expr_node($1), $2,  ensure_expr_node($3)); } // $2 is LSHIFT_OP node
  | shift_expression RSHIFT_OP additive_expression
      { set($$, EXPR,  ensure_expr_node($1), $2,  ensure_expr_node($3)); } // $2 is RSHIFT_OP node
  ;

additive_expression
  : multiplicative_expression
      { $$ = $1; } // Pass up
  | additive_expression '+' multiplicative_expression
      { Node *op = new Node(strdup("+")); set($$, EXPR,  ensure_expr_node($1), op,  ensure_expr_node($3)); }
  | additive_expression '-' multiplicative_expression
      { Node *op = new Node(strdup("-")); set($$, EXPR,  ensure_expr_node($1), op,  ensure_expr_node($3)); }
  ;

multiplicative_expression
  : prefix_expression  // Changed from cast_expression to prefix_expression to match user's structure
      { $$ = $1; } // Pass up
  | multiplicative_expression '*' prefix_expression
      { Node *op = new Node(strdup("*")); set($$, EXPR,  ensure_expr_node($1), op,  ensure_expr_node($3)); }
  | multiplicative_expression '/' prefix_expression
      { Node *op = new Node(strdup("/")); set($$, EXPR,  ensure_expr_node($1), op,  ensure_expr_node($3)); }
  | multiplicative_expression '%' prefix_expression
      { Node *op = new Node(strdup("%")); set($$, EXPR, ensure_expr_node($1), op, ensure_expr_node($3)); }
  ;

prefix_expression // Renamed from unary_expression to match user's naming
  : postfix_expression
      { $$ = $1; } // Pass up. If $1 is a leaf, 'expression' rule will wrap it.
  | INC_OP prefix_expression // ++operand
      { set($$, EXPR, $1, ensure_expr_node($2)); }
  | DEC_OP prefix_expression // --operand
      { set($$, EXPR, $1, ensure_expr_node($2)); } // $1 is DEC_OP node
  | '&' prefix_expression // Address-of. User had '&' prefix_expression
      { Node *op = new Node(strdup("&")); set($$, EXPR, op, ensure_expr_node($2)); }
  | '*' prefix_expression // Dereference. User had '*' prefix_expression
      { Node *op = new Node(strdup("*")); set($$, EXPR, op, ensure_expr_node($2)); }
  | '+' prefix_expression // Unary plus. User had '+' prefix_expression
      { Node *op = new Node(strdup("+")); set($$, EXPR, op, ensure_expr_node($2)); }
  | '-' prefix_expression // Unary minus. User had '-' prefix_expression
      { Node *op = new Node(strdup("-")); set($$, EXPR, op, ensure_expr_node($2)); }
  | '~' prefix_expression // Bitwise NOT. User had '~' prefix_expression
      { Node *op = new Node(strdup("~")); set($$, EXPR, op, ensure_expr_node($2)); }
  | '!' prefix_expression // Logical NOT. User had '!' prefix_expression
      { Node *op = new Node(strdup("!")); set($$, EXPR, op, ensure_expr_node($2)); }
  // Cast expression: ( type_name ) cast_expression
  | '(' type_name ')' prefix_expression // Changed from type_specifier
      {
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        // $2 is now type_name node, $4 is the expression being cast
        set($$, EXPR, lpar, $2, rpar, ensure_expr_node($4));
      }
  ;

postfix_expression
  : primary_expression
      { $$ = $1; } // $1 is a leaf token (ID, literal) or an EXPR node for ( expression )
  | postfix_expression '[' expression ']' // Array subscript
      { /* arr[idx]  ==>  *(arr + idx) */
        /* 1. 產生 ‘+’ 節點： (arr + idx) */
        Node *plus = new Node(strdup("+"));
        Node *inner = nullptr;
        set(inner, EXPR,
                 ensure_expr_node($1),   /* base array 名 */
                 plus,
                 ensure_expr_node($3));  /* index */

        /* 2. 再在外面包一層 ‘*’ 節點： *( … ) */
        Node *star = new Node(strdup("*"));
        set($$, EXPR,
                 star,           /* child[0] 是 '*' token */
                 inner);         /* child[1] 是剛剛的 (arr+idx) EXPR */
      }
  | postfix_expression '(' ')' // Function call, no arguments
      {
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        // Apply ensure_expr_node to $1 (the function name part)
        set($$, EXPR, ensure_expr_node($1), lpar, rpar);
      }
  | postfix_expression '(' argument_list ')' // Function call with arguments
      {
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        // Apply ensure_expr_node to $1 (the function name part)
        set($$, EXPR, ensure_expr_node($1), lpar, $3, rpar);
      }
  | postfix_expression INC_OP // operand++
      { set($$, EXPR, ensure_expr_node($1), $2); }
  | postfix_expression DEC_OP // operand--
      { set($$, EXPR, ensure_expr_node($1), $2); }
  ;

argument_list // Used in function calls
  : assignment_expression // Single argument
      { $$ = ensure_expr_node($1); } // Ensure the argument is EXPR if it's a simple leaf
  | argument_list ',' assignment_expression // Multiple arguments
      {
        Node *comma = new Node(strdup(","));
        // $1 is previous args (already correctly wrapped), $3 is new arg (ensure it's EXPR)
        set($$, NOTAG, $1, comma, ensure_expr_node($3));
      }
  ;
  
primary_expression
  : ID                          { $$ = $1; } // $1 is a leaf node with token 'ID'
  | INTEGER_LITERAL             { $$ = $1; } // $1 is a leaf node
  | FLOAT_LITERAL               { $$ = $1; }
  | CHAR_LITERAL                { $$ = $1; }
  | STRING_LITERAL              { $$ = $1; }
  | MACRO                       { $$ = $1; } // Assuming MACRO token is like an ID leaf
  | '(' expression ')'
      {
        Node *lpar = new Node(strdup("("));
        Node *rpar = new Node(strdup(")"));
        set($$, EXPR, lpar, $2, rpar);
      }
  ;


type_name
    : declaration_specifiers                { $$ = $1; }
    | declaration_specifiers pointer_stars  { set($$, NOTAG, $1, $2); $$->hint = FDEC; /* Optional: hint it's a pointer type */ }
    ;

pointer_stars
    : '*'                                   { $$ = new Node(strdup("*")); } // Single pointer
    | pointer_stars '*'                     { Node *s = new Node(strdup("*")); set($$, NOTAG, $1, s); } // Multiple pointers, e.g., **
    ;

%%

int main() { 
//    extern int yydebug;
//    yydebug = 1; // Enable YACC debugging
  return yyparse();
}

int yyerror(const char *s) {
  std::fprintf(stderr, "Error: %s\n", s);
  return 1;
}

static void append_child(Node* parent, Node* child_to_append) {
    if (!parent || !child_to_append) return;
    int idx = 0;
    while (idx < MAX_CHILDREN && parent->child[idx] != nullptr) {
        idx++;
    }
    if (idx < MAX_CHILDREN) {
        parent->child[idx] = child_to_append;
    } else {
        // Handle error: too many children, though MAX_CHILDREN is quite large (15)
        std::fprintf(stderr, "Error: MAX_CHILDREN reached for a node.\n");
        // Potentially reallocate or error out
    }
}

