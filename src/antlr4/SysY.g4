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

ASSIGN: '=';
ADD: '+';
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
LBRACE: '{';
RBRACE: '}';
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

/*===-------------------------------------------===*/
/* Syntax rules                                    */
/*===-------------------------------------------===*/

compUnit
    : (decl | funcDef)+ EOF
    ;

decl
    : constDecl
    | varDecl
    ;

constDecl
    : CONST btype constDef (COMMA constDef)* SEMICOLON
    ;

btype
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
    : ID (LBRACK constExp RBRACK)*
    | ID (LBRACK constExp RBRACK)* ASSIGN initValue
    ;

initValue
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

blockStmt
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
