// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Recursive-descent parser producing a small AST.
//!
//! Grammar:
//!   program   := stmt*
//!   stmt      := 'print' expr ';'
//!              | 'let' IDENT '=' expr ';'
//!              | target '=' expr ';'               (target: IDENT or IDENT/postfix index)
//!              | 'if' expr block ('else' (if_stmt | block))?
//!              | 'while' expr block
//!              | 'fn' IDENT '(' (IDENT (',' IDENT)*)? ')' block
//!              | 'return' expr? ';'
//!              | block
//!              | expr ';'
//!   block     := '{' stmt* '}'
//!   expr      := additive (('==' | '!=' | '<' | '<=' | '>' | '>=') additive)?
//!   additive  := term (('+' | '-') term)*
//!   term      := unary ('*' unary)*
//!   unary     := ('-' | '!') unary | postfix
//!   postfix   := primary ('[' expr ']')*
//!   primary   := INT | STRING | IDENT ('(' args ')')? | 'len' '(' expr ')'
//!              | 'repeat' '(' expr ',' expr ')'
//!              | '[' (expr (',' expr)*)? ']' | '(' expr ')'

use std::fmt;

use crate::lexer::{Pos, Spanned, Token};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BinOp {
    Add,
    Sub,
    Mul,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum UnOp {
    Neg,
    Not,
}

#[derive(Debug, Clone, PartialEq)]
pub enum Expr {
    Int(i64),
    Str(String),
    Var { name: String, pos: Pos },
    Unary { op: UnOp, expr: Box<Expr> },
    Binary { op: BinOp, lhs: Box<Expr>, rhs: Box<Expr> },
    List(Vec<Expr>),
    Index { target: Box<Expr>, index: Box<Expr> },
    Len(Box<Expr>),
    Repeat { value: Box<Expr>, count: Box<Expr> },
    Call { name: String, pos: Pos, args: Vec<Expr> },
}

pub type Block = Vec<Stmt>;

#[derive(Debug, Clone, PartialEq)]
pub enum Stmt {
    Print(Expr),
    Expr(Expr),
    Let { name: String, pos: Pos, init: Expr },
    Assign { name: String, pos: Pos, value: Expr },
    IndexAssign { target: Expr, index: Expr, value: Expr },
    If { cond: Expr, then_body: Block, else_body: Option<Block> },
    While { cond: Expr, body: Block },
    Block(Block),
    Fn { name: String, pos: Pos, params: Vec<(String, Pos)>, body: Block },
    Return { pos: Pos, value: Option<Expr> },
}

pub type Program = Vec<Stmt>;

#[derive(Debug, Clone, PartialEq)]
pub struct ParseError {
    pub line: usize,
    pub col: usize,
    pub msg: String,
}

impl fmt::Display for ParseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}:{}: {}", self.line, self.col, self.msg)
    }
}

struct Parser<'a> {
    toks: &'a [Spanned],
    pos: usize,
}

pub fn parse(tokens: &[Spanned]) -> Result<Program, ParseError> {
    let mut p = Parser {
        toks: tokens,
        pos: 0,
    };
    let mut program = Vec::new();
    while p.pos < tokens.len() {
        program.push(p.statement()?);
    }
    Ok(program)
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<&'a Token> {
        self.toks.get(self.pos).map(|s| &s.tok)
    }

    /// Position of the current token, or of the last one at end of input.
    fn here(&self) -> Pos {
        match self.toks.get(self.pos).or(self.toks.last()) {
            Some(t) => Pos {
                line: t.line,
                col: t.col,
            },
            None => Pos { line: 1, col: 1 },
        }
    }

    fn error<T>(&self, msg: String) -> Result<T, ParseError> {
        let p = self.here();
        Err(ParseError {
            line: p.line,
            col: p.col,
            msg,
        })
    }

    fn eat(&mut self, want: &Token) -> bool {
        if self.peek() == Some(want) {
            self.pos += 1;
            true
        } else {
            false
        }
    }

    fn expect(&mut self, want: &Token, what: &str) -> Result<(), ParseError> {
        if self.eat(want) {
            Ok(())
        } else {
            self.error(format!("expected {what}"))
        }
    }

    fn ident(&mut self, what: &str) -> Result<(String, Pos), ParseError> {
        let pos = self.here();
        if let Some(Token::Ident(name)) = self.peek() {
            self.pos += 1;
            Ok((name.clone(), pos))
        } else {
            self.error(format!("expected {what}"))
        }
    }

    fn block(&mut self) -> Result<Block, ParseError> {
        self.expect(&Token::LBrace, "'{'")?;
        let mut body = Vec::new();
        while self.peek() != Some(&Token::RBrace) {
            if self.peek().is_none() {
                return self.error("expected '}' to close block".to_string());
            }
            body.push(self.statement()?);
        }
        self.pos += 1;
        Ok(body)
    }

    fn statement(&mut self) -> Result<Stmt, ParseError> {
        match self.peek() {
            Some(Token::Print) => {
                self.pos += 1;
                let e = self.expr()?;
                self.expect(&Token::Semi, "';' after expression")?;
                Ok(Stmt::Print(e))
            }
            Some(Token::Let) => {
                self.pos += 1;
                let (name, pos) = self.ident("a variable name after 'let'")?;
                self.expect(&Token::Assign, "'=' after variable name")?;
                let init = self.expr()?;
                self.expect(&Token::Semi, "';' after expression")?;
                Ok(Stmt::Let { name, pos, init })
            }
            Some(Token::If) => {
                self.pos += 1;
                self.if_rest()
            }
            Some(Token::While) => {
                self.pos += 1;
                let cond = self.expr()?;
                let body = self.block()?;
                Ok(Stmt::While { cond, body })
            }
            Some(Token::Fn) => {
                self.pos += 1;
                let (name, pos) = self.ident("a function name after 'fn'")?;
                self.expect(&Token::LParen, "'(' after function name")?;
                let mut params = Vec::new();
                if self.peek() != Some(&Token::RParen) {
                    loop {
                        params.push(self.ident("a parameter name")?);
                        if !self.eat(&Token::Comma) {
                            break;
                        }
                    }
                }
                self.expect(&Token::RParen, "')' after parameters")?;
                let body = self.block()?;
                Ok(Stmt::Fn {
                    name,
                    pos,
                    params,
                    body,
                })
            }
            Some(Token::Return) => {
                let pos = self.here();
                self.pos += 1;
                let value = if self.peek() == Some(&Token::Semi) {
                    None
                } else {
                    Some(self.expr()?)
                };
                self.expect(&Token::Semi, "';' after return")?;
                Ok(Stmt::Return { pos, value })
            }
            Some(Token::LBrace) => Ok(Stmt::Block(self.block()?)),
            _ => {
                let start = self.here();
                let e = self.expr()?;
                if self.eat(&Token::Assign) {
                    let value = self.expr()?;
                    self.expect(&Token::Semi, "';' after expression")?;
                    match e {
                        Expr::Var { name, pos } => Ok(Stmt::Assign { name, pos, value }),
                        Expr::Index { target, index } => Ok(Stmt::IndexAssign {
                            target: *target,
                            index: *index,
                            value,
                        }),
                        _ => Err(ParseError {
                            line: start.line,
                            col: start.col,
                            msg: "invalid assignment target".to_string(),
                        }),
                    }
                } else {
                    self.expect(&Token::Semi, "';' after expression")?;
                    Ok(Stmt::Expr(e))
                }
            }
        }
    }

    /// Parses what follows the `if` keyword.
    fn if_rest(&mut self) -> Result<Stmt, ParseError> {
        let cond = self.expr()?;
        let then_body = self.block()?;
        let else_body = if self.eat(&Token::Else) {
            if self.eat(&Token::If) {
                Some(vec![self.if_rest()?])
            } else {
                Some(self.block()?)
            }
        } else {
            None
        };
        Ok(Stmt::If {
            cond,
            then_body,
            else_body,
        })
    }

    fn expr(&mut self) -> Result<Expr, ParseError> {
        let lhs = self.additive()?;
        let op = match self.peek() {
            Some(Token::EqEq) => BinOp::Eq,
            Some(Token::NotEq) => BinOp::Ne,
            Some(Token::Lt) => BinOp::Lt,
            Some(Token::Le) => BinOp::Le,
            Some(Token::Gt) => BinOp::Gt,
            Some(Token::Ge) => BinOp::Ge,
            _ => return Ok(lhs),
        };
        self.pos += 1;
        let rhs = self.additive()?;
        Ok(Expr::Binary {
            op,
            lhs: Box::new(lhs),
            rhs: Box::new(rhs),
        })
    }

    fn additive(&mut self) -> Result<Expr, ParseError> {
        let mut lhs = self.term()?;
        loop {
            let op = match self.peek() {
                Some(Token::Plus) => BinOp::Add,
                Some(Token::Minus) => BinOp::Sub,
                _ => break,
            };
            self.pos += 1;
            let rhs = self.term()?;
            lhs = Expr::Binary {
                op,
                lhs: Box::new(lhs),
                rhs: Box::new(rhs),
            };
        }
        Ok(lhs)
    }

    fn term(&mut self) -> Result<Expr, ParseError> {
        let mut lhs = self.unary()?;
        while let Some(Token::Star) = self.peek() {
            self.pos += 1;
            let rhs = self.unary()?;
            lhs = Expr::Binary {
                op: BinOp::Mul,
                lhs: Box::new(lhs),
                rhs: Box::new(rhs),
            };
        }
        Ok(lhs)
    }

    fn unary(&mut self) -> Result<Expr, ParseError> {
        let op = match self.peek() {
            Some(Token::Minus) => UnOp::Neg,
            Some(Token::Bang) => UnOp::Not,
            _ => return self.postfix(),
        };
        self.pos += 1;
        let expr = self.unary()?;
        Ok(Expr::Unary {
            op,
            expr: Box::new(expr),
        })
    }

    fn postfix(&mut self) -> Result<Expr, ParseError> {
        let mut e = self.primary()?;
        while self.eat(&Token::LBracket) {
            let index = self.expr()?;
            self.expect(&Token::RBracket, "']' after index")?;
            e = Expr::Index {
                target: Box::new(e),
                index: Box::new(index),
            };
        }
        Ok(e)
    }

    /// Parses comma-separated expressions up to and including `close`.
    fn expr_list(&mut self, close: &Token, what: &str) -> Result<Vec<Expr>, ParseError> {
        let mut items = Vec::new();
        if self.eat(close) {
            return Ok(items);
        }
        loop {
            items.push(self.expr()?);
            if !self.eat(&Token::Comma) {
                break;
            }
        }
        self.expect(close, what)?;
        Ok(items)
    }

    fn primary(&mut self) -> Result<Expr, ParseError> {
        let pos = self.here();
        match self.peek() {
            Some(Token::Int(n)) => {
                self.pos += 1;
                Ok(Expr::Int(*n))
            }
            Some(Token::Str(s)) => {
                self.pos += 1;
                Ok(Expr::Str(s.clone()))
            }
            Some(Token::Ident(name)) => {
                self.pos += 1;
                if self.eat(&Token::LParen) {
                    let args = self.expr_list(&Token::RParen, "')' after arguments")?;
                    Ok(Expr::Call {
                        name: name.clone(),
                        pos,
                        args,
                    })
                } else {
                    Ok(Expr::Var {
                        name: name.clone(),
                        pos,
                    })
                }
            }
            Some(Token::Len) => {
                self.pos += 1;
                self.expect(&Token::LParen, "'(' after 'len'")?;
                let e = self.expr()?;
                self.expect(&Token::RParen, "')' after argument of 'len'")?;
                Ok(Expr::Len(Box::new(e)))
            }
            Some(Token::Repeat) => {
                self.pos += 1;
                self.expect(&Token::LParen, "'(' after 'repeat'")?;
                let value = self.expr()?;
                self.expect(&Token::Comma, "',' between repeat arguments")?;
                let count = self.expr()?;
                self.expect(&Token::RParen, "')' after repeat arguments")?;
                Ok(Expr::Repeat {
                    value: Box::new(value),
                    count: Box::new(count),
                })
            }
            Some(Token::LBracket) => {
                self.pos += 1;
                Ok(Expr::List(self.expr_list(&Token::RBracket, "']' after list")?))
            }
            Some(Token::LParen) => {
                self.pos += 1;
                let e = self.expr()?;
                self.expect(&Token::RParen, "')'")?;
                Ok(e)
            }
            _ => self.error("expected an expression".to_string()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::lexer::tokenize;

    fn parse_src(src: &str) -> Result<Program, ParseError> {
        parse(&tokenize(src).unwrap())
    }

    #[test]
    fn multiplication_binds_tighter_than_addition() {
        let prog = parse_src("print 1 + 2 * 3;").unwrap();
        let expected = Stmt::Print(Expr::Binary {
            op: BinOp::Add,
            lhs: Box::new(Expr::Int(1)),
            rhs: Box::new(Expr::Binary {
                op: BinOp::Mul,
                lhs: Box::new(Expr::Int(2)),
                rhs: Box::new(Expr::Int(3)),
            }),
        });
        assert_eq!(prog, vec![expected]);
    }

    #[test]
    fn addition_is_left_associative() {
        let prog = parse_src("print 10 - 4 - 3;").unwrap();
        let Stmt::Print(Expr::Binary { lhs, .. }) = &prog[0] else {
            panic!("expected a binary print statement");
        };
        assert!(matches!(**lhs, Expr::Binary { op: BinOp::Sub, .. }));
    }

    #[test]
    fn missing_semicolon_is_an_error() {
        let err = parse_src("print 1").unwrap_err();
        assert_eq!(err.msg, "expected ';' after expression");
    }

    #[test]
    fn else_if_chains_nest() {
        let prog = parse_src("if 1 { } else if 2 { } else { }").unwrap();
        let Stmt::If { else_body: Some(eb), .. } = &prog[0] else {
            panic!("expected an if with else");
        };
        assert!(matches!(eb[0], Stmt::If { else_body: Some(_), .. }));
    }

    #[test]
    fn index_assignment_and_calls_parse() {
        let prog = parse_src("xs[0][1] = f(2, 3);").unwrap();
        assert!(matches!(prog[0], Stmt::IndexAssign { .. }));
    }

    #[test]
    fn invalid_assignment_target_is_rejected() {
        let err = parse_src("1 = 2;").unwrap_err();
        assert_eq!((err.line, err.col), (1, 1));
        assert_eq!(err.msg, "invalid assignment target");
    }
}
