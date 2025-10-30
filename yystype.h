#ifndef YYSTYPE_H_
#define YYSTYPE_H_

#include <string>
#include <iostream>
#include <initializer_list>


struct Node;


static const int MAX_CHILDREN = 150;



enum Tag {
    NOTAG,  
    SDEC,   
    ADEC,   
    FDEC,   
    FDEF,   
    EXPR,   
    STMT    
};


std::string tag2str(Tag t);


void print_and_bye(Node* root);


struct Node {
    char*   token;                 
    Tag     tag;                   
    Tag     hint;                  
    Node*   child[MAX_CHILDREN];   

    Node();                        
    Node(char* yytext);           
    ~Node();                       
};


std::ostream& operator<<(std::ostream& out, Node& nd);


void set(Node*& dest, Tag t, std::initializer_list<Node*> kids);



template<typename... Ts>
inline void set(Node*& dest, Tag t, Ts... kids) {
    set(dest, t, {kids...});          
}


inline void set_hint(Node* dest, Node* src) {
    if (dest && src) dest->hint = src->tag;   
}

#endif 
