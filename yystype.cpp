#include <string>
#include <iostream>
#include <cstring>
#include <cassert>
#include <unordered_set>
#include <cctype>
#include <cstdlib>          
#include "yystype.h"

/* =========================================================
 * 1. enum 轉字串
 * =========================================================*/
std::string tag2str(Tag t) {
    switch (t) {
    case SDEC:  return "scalar_decl";
    case ADEC:  return "array_decl";
    case FDEC:  return "func_decl";
    case FDEF:  return "func_def";
    case EXPR:  return "expr";
    case STMT:  return "stmt";
    case NOTAG: return "X";
    default:
        std::cerr << "unknown tag " << t << '\n';
        std::abort();
    }
}


static bool is_hidden_punc_leaf(const Node *nd)
{
    if (nd->tag != NOTAG || nd->token == nullptr) return false;

    static const std::unordered_set<std::string> skip = {  };
    return skip.count(nd->token) != 0;
}

/* =========================================================
 * 3. 遞迴列印成 XML＋人眼友善 token 串
 * =========================================================*/
static void _print_xml(Node *nd)
{
    if (!nd) return;

    /* --- A. 純標點葉子直接丟掉 --- */
    if (is_hidden_punc_leaf(nd)) return;

    /* --- B. NOTAG + 無 token 的「透明中繼點」 --- */
    if (nd->tag == NOTAG && nd->token == nullptr) {
        for (int i = 0; i < MAX_CHILDREN; ++i)
            if (nd->child[i]) _print_xml(nd->child[i]);
        return;
    }


    bool leaf = true;
    for (auto ch : nd->child)
        if (ch) { leaf = false; break; }

    if (leaf) {
        if (nd->token) {

            std::cout << nd->token;


        }
        return;
    }

    
    std::cout << '<' << tag2str(nd->tag) << '>';
    if (nd->token) std::cout << nd->token;   // 例如函式名稱
    for (int i = 0; i < MAX_CHILDREN; ++i)
        if (nd->child[i]) _print_xml(nd->child[i]);
    std::cout << "</" << tag2str(nd->tag) << '>';
}


void print_and_bye(Node *root) {
    _print_xml(root);
    std::exit(0);
}


Node::Node() : token(nullptr), tag(NOTAG), hint(NOTAG)
{
    std::memset(child, 0, sizeof(child));
}

Node::Node(char *yytext) : token(nullptr), tag(NOTAG), hint(NOTAG)
{
    size_t len = std::strlen(yytext) + 1;
    token = new char[len];
    std::memcpy(token, yytext, len);
    std::memset(child, 0, sizeof(child));
}

Node::~Node()
{
    delete[] token;
}

std::ostream &operator<<(std::ostream &out, Node &nd)
{
    if (nd.token) out << nd.token;
    return out;
}

void set(Node *&dest, Tag t, std::initializer_list<Node*> kids)
{
    dest = new Node;
    dest->tag = t;
    int idx = 0;
    for (auto k : kids)
        if (idx < MAX_CHILDREN) dest->child[idx++] = k;
}
