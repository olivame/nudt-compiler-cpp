// SysY 完整语法文法
// 支持完整的 SysY 语言子集，包括：
// - int/float/void 类型
// - 全局/局部变量和常量声明
// - 数组声明和初始化（一维和多维）
// - 函数定义和调用
// - if-else, while, break, continue
// - 各种运算符（算术、关系、逻辑、一元）
// - 库函数调用

// SysY 子集语法：支持形如
// int main() { int a = 1; int b = 2; return a + b; }
// 的最小返回表达式编译。

// 后续需要自行添加

grammar SysY;

/*===-------------------------------------------===*/
/* Lexer rules                                     */
/*===-------------------------------------------===*/

CONST: 'const';
INT: 'int';
FLOAT: 'float';
VOID: 'void';
IF: 'if';
ELSE: 'else';
WHILE: 'while';
BREAK: 'break';
CONTINUE: 'continue';
RETURN: 'return';

LE: '<=';
GE: '>=';
EQ: '==';
NE: '!=';
AND: '&&';
OR: '||';

ASSIGN: '=';
LT: '<';
GT: '>';
ADD: '+';
SUB: '-';
MUL: '*';
DIV: '/';
MOD: '%';
NOT: '!';
SUB: '-';
MUL: '*';
DIV: '/';
MOD: '%';
EQ: '==';
NEQ: '!=';
LT: '<';
GT: '>';
LE: '<=';
GE: '>=';
NOT: '!';
AND: '&&';
OR: '||';

LPAREN: '(';
RPAREN: ')';
LBRACK: '[';
RBRACK: ']';
LBRACK: '[';
RBRACK: ']';
LBRACE: '{';
RBRACE: '}';
COMMA: ',';
COMMA: ',';
SEMICOLON: ';';

ID: [a-zA-Z_][a-zA-Z_0-9]*;

ILITERAL
    : '0' | [1-9][0-9]* // Decimal
    | '0' [0-7]+        // Octal
    | ('0x' | '0X') [0-9a-fA-F]+ // Hex
    ;

FLITERAL
    : ([0-9]* '.' [0-9]+ | [0-9]+ '.') ([eE] [+-]? [0-9]+)?
    | [0-9]+ [eE] [+-]? [0-9]+
    | ('0x'|'0X') ([0-9a-fA-F]* '.' [0-9a-fA-F]+ | [0-9a-fA-F]+ '.') ([pP] [+-]? [0-9]+)?
    | ('0x'|'0X') [0-9a-fA-F]+ [pP] [+-]? [0-9]+
    ;

WS: [ \t\r\n]+ -> skip;
LINECOMMENT: '//' ~[\r\n]* -> skip;
BLOCKCOMMENT: '/*' .*? '*/' -> skip;

fragment DEC_DIGIT: [0-9];
fragment OCT_DIGIT: [0-7];
fragment HEX_DIGIT: [0-9a-fA-F];
fragment DEC_EXPONENT: [eE] [+-]? DEC_DIGIT+;
fragment BINARY_EXPONENT: [pP] [+-]? DEC_DIGIT+;

/*===-------------------------------------------===*/
/* Syntax rules                                    */
/*===-------------------------------------------===*/

compUnit
    : topLevelItem (topLevelItem)* EOF
    ;

topLevelItem
    : decl
    | funcDef
    ;

decl
    : constDecl
    | varDecl
    ;

constDecl
    : CONST bType constDef (COMMA constDef)* SEMICOLON
    ;

varDecl
    : bType varDef (COMMA varDef)* SEMICOLON
    ;

bType
    : INT
    | FLOAT
    ;

constDef
    : ID (LBRACK constExp RBRACK)* ASSIGN constInitVal
    ;

constInitVal
    : constExp
    | LBRACE (constInitVal (COMMA constInitVal)*)? RBRACE
    ;

varDecl
    : btype varDef (COMMA varDef)* SEMICOLON
    ;

varDef
    : ID constIndex* (ASSIGN initVal)?
    ;

constIndex
    : LBRACK constExp RBRACK
    ;

constInitVal
    : constExp
    | LBRACE (constInitVal (COMMA constInitVal)*)? RBRACE
    ;

initVal
    : exp
    | LBRACE (initValue (COMMA initValue)*)? RBRACE
    ;

funcDef
    : funcType ID LPAREN funcFParams? RPAREN blockStmt
    ;

funcType
    : VOID
    | INT
    | FLOAT
    ;

funcFParams
    : funcFParam (COMMA funcFParam)*
    ;

funcFParam
    : btype ID (LBRACK RBRACK (LBRACK exp RBRACK)*)?
    ;

block
    : LBRACE blockItem* RBRACE
    ;

blockItem
    : decl
    | stmt
    ;

stmt
    : lValue ASSIGN exp SEMICOLON            # assignStmt
    | exp? SEMICOLON                         # exprStmt
    | blockStmt                              # blockStmtStmt
    | IF LPAREN cond RPAREN stmt (ELSE stmt)? # ifStmt
    | WHILE LPAREN cond RPAREN stmt          # whileStmt
    | BREAK SEMICOLON                        # breakStmt
    | CONTINUE SEMICOLON                     # continueStmt
    | RETURN exp? SEMICOLON                  # returnStmt
    ;

exp
    : LPAREN exp RPAREN                      # parenExp
    | lValue                                 # lvalExp
    | number                                 # numberExp
    | ID LPAREN funcRParams? RPAREN          # callExp
    | unaryOp exp                            # unaryExp
    | exp (MUL | DIV | MOD) exp              # mulExp
    | exp (ADD | SUB) exp                    # addExp
    | exp (LT | GT | LE | GE) exp            # relExp
    | exp (EQ | NEQ) exp                     # eqExp
    | exp AND exp                            # lAndExp
    | exp OR exp                             # lOrExp
    ;

cond
    : exp
    ;

lValue
    : ID (LBRACK exp RBRACK)*
    ;

number
    : ILITERAL                               # intConst
    | FLITERAL                               # floatConst
    ;

unaryOp
    : ADD
    | SUB
    | NOT
    ;

funcRParams
    : exp (COMMA exp)*
    ;

constExp
    : exp
    ;
