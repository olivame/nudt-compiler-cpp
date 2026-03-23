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
LBRACKET: '[';
RBRACKET: ']';
LBRACE: '{';
RBRACE: '}';
COMMA: ',';
SEMICOLON: ';';

ID: [a-zA-Z_][a-zA-Z_0-9]*;

ILITERAL: DEC_LIT | OCT_LIT | HEX_LIT;
fragment DEC_LIT: [1-9][0-9]* | '0';
fragment OCT_LIT: '0'[0-7]+;
fragment HEX_LIT: ('0x' | '0X') [0-9a-fA-F]+;

FLITERAL: DEC_FLOAT_LIT | HEX_FLOAT_LIT;
fragment DEC_FLOAT_LIT
    : [0-9]+ '.' [0-9]* EXPONENT?
    | '.' [0-9]+ EXPONENT?
    | [0-9]+ EXPONENT
    ;
fragment EXPONENT: ('e'|'E') ('+'|'-')? [0-9]+;

fragment HEX_FLOAT_LIT
    : ('0x'|'0X') HEX_MANTISSA HEX_EXPONENT
    ;
fragment HEX_MANTISSA
    : [0-9a-fA-F]+ '.' [0-9a-fA-F]*
    | '.' [0-9a-fA-F]+
    | [0-9a-fA-F]+
    ;
fragment HEX_EXPONENT: ('p'|'P') ('+'|'-')? [0-9]+;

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
    : ID (LBRACKET constExp RBRACKET)* ASSIGN constInitVal
    ;

constInitVal
    : constExp
    | LBRACE (constInitVal (COMMA constInitVal)*)? RBRACE
    ;

varDecl
    : btype varDef (COMMA varDef)* SEMICOLON
    ;

varDef
    : ID (LBRACKET constExp RBRACKET)*
    | ID (LBRACKET constExp RBRACKET)* ASSIGN initVal
    ;

initVal
    : exp
    | LBRACE (initVal (COMMA initVal)*)? RBRACE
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
    : btype ID (LBRACKET RBRACKET (LBRACKET exp RBRACKET)*)?
    ;

blockStmt
    : LBRACE blockItem* RBRACE
    ;

blockItem
    : decl
    | stmt
    ;

stmt
    : lValue ASSIGN exp SEMICOLON                # assignStmt
    | exp? SEMICOLON                             # exprStmt
    | blockStmt                                  # blockStmtNode
    | IF LPAREN cond RPAREN stmt (ELSE stmt)?    # ifStmt
    | WHILE LPAREN cond RPAREN stmt              # whileStmt
    | BREAK SEMICOLON                            # breakStmt
    | CONTINUE SEMICOLON                         # continueStmt
    | RETURN exp? SEMICOLON                      # returnStmt
    ;

exp
    : LPAREN exp RPAREN                          # parenExp
    | lValue                                     # lvalExp
    | number                                     # numberExp
    | ID LPAREN funcRParams? RPAREN              # funcCallExp
    | unaryOp exp                                # unaryOpExp
    | exp (MUL | DIV | MOD) exp                  # mulExp
    | exp (ADD | SUB) exp                        # addExp
    | exp (LT | GT | LE | GE) exp                # relExp
    | exp (EQ | NEQ) exp                         # eqExp
    | exp AND exp                                # lAndExp
    | exp OR exp                                 # lOrExp
    ;

cond
    : exp
    ;

lValue
    : ID (LBRACKET exp RBRACKET)*
    ;

number
    : ILITERAL
    | FLITERAL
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
