// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Recursive-descent parser with precedence climbing for expressions.

use std::fmt;

use crate::lexer::{Spanned, Token};

const MAX_NESTING: usize = 128;

#[derive(Debug, Clone, Copy, PartialEq)]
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

impl BinOp {
    fn from_token(token: &Token) -> Option<(Self, u8)> {
        Some(match token {
            Token::Eq => (Self::Eq, 1),
            Token::Ne => (Self::Ne, 1),
            Token::Lt => (Self::Lt, 2),
            Token::Le => (Self::Le, 2),
            Token::Gt => (Self::Gt, 2),
            Token::Ge => (Self::Ge, 2),
            Token::Plus => (Self::Add, 3),
            Token::Minus => (Self::Sub, 3),
            Token::Star => (Self::Mul, 4),
            _ => return None,
        })
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct Name {
    pub text: String,
    pub line: usize,
    pub col: usize,
}

#[derive(Debug, Clone, PartialEq)]
pub enum Expr {
    Int(i64),
    Str(String),
    Local(Name),
    Call(Name, Vec<Expr>),
    Neg(Box<Expr>),
    // A flat chain keeps long, left-associative expressions off the call stack.
    Chain(Box<Expr>, Vec<(BinOp, Expr)>),
}

#[derive(Debug, Clone, PartialEq)]
pub enum Stmt {
    Print(Expr),
    Let(Name, Expr),
    Assign(Name, Expr),
    If(Expr, Program, Program),
    While(Expr, Program),
    Block(Program),
    Function(Name, Vec<Name>, Program),
    Return(Location, Option<Expr>),
    Break(Location),
    Continue(Location),
    Call(Name, Vec<Expr>),
}

pub type Program = Vec<Stmt>;

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Location {
    pub line: usize,
    pub col: usize,
}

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
    while p.peek().is_some() {
        program.push(p.statement(0)?);
    }
    Ok(program)
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<&'a Token> {
        self.toks.get(self.pos).map(|s| &s.tok)
    }

    fn location(&self) -> Location {
        self.toks
            .get(self.pos)
            .or(self.toks.last())
            .map_or(Location { line: 1, col: 1 }, |token| Location {
                line: token.line,
                col: token.col,
            })
    }

    fn error(&self, msg: impl Into<String>) -> ParseError {
        let Location { line, col } = self.location();
        ParseError {
            line,
            col,
            msg: msg.into(),
        }
    }

    fn check_depth(&self, depth: usize) -> Result<(), ParseError> {
        if depth >= MAX_NESTING {
            return Err(self.error("syntax nesting limit exceeded"));
        }
        Ok(())
    }

    fn take(&mut self, token: &Token) -> bool {
        if self.peek() == Some(token) {
            self.pos += 1;
            return true;
        }
        false
    }

    fn expect(&mut self, token: &Token, what: &str) -> Result<(), ParseError> {
        if self.take(token) {
            return Ok(());
        }
        Err(self.error(format!("expected {what}")))
    }

    fn name(&mut self, what: &str) -> Result<Name, ParseError> {
        match self.toks.get(self.pos) {
            Some(Spanned {
                tok: Token::Ident(text),
                line,
                col,
            }) => {
                self.pos += 1;
                Ok(Name {
                    text: text.clone(),
                    line: *line,
                    col: *col,
                })
            }
            _ => Err(self.error(format!("expected {what}"))),
        }
    }

    fn parenthesized_list<T>(
        &mut self,
        mut item: impl FnMut(&mut Self) -> Result<T, ParseError>,
    ) -> Result<Vec<T>, ParseError> {
        self.expect(&Token::LParen, "'('")?;
        let mut items = Vec::new();
        while !self.take(&Token::RParen) {
            items.push(item(self)?);
            if !self.take(&Token::Comma) {
                self.expect(&Token::RParen, "',' or ')'")?;
                break;
            }
        }
        Ok(items)
    }

    fn block(&mut self, depth: usize) -> Result<Program, ParseError> {
        self.expect(&Token::LBrace, "'{'")?;
        let mut body = Vec::new();
        while !self.take(&Token::RBrace) {
            if self.peek().is_none() {
                return Err(self.error("expected '}'"));
            }
            body.push(self.statement(depth + 1)?);
        }
        Ok(body)
    }

    fn statement(&mut self, depth: usize) -> Result<Stmt, ParseError> {
        self.check_depth(depth)?;
        let stmt = match self.peek() {
            Some(Token::Print) => {
                self.pos += 1;
                Stmt::Print(self.expr(1, depth)?)
            }
            Some(Token::Let) => {
                self.pos += 1;
                let name = self.name("a variable name")?;
                self.expect(&Token::Assign, "'=' after variable name")?;
                Stmt::Let(name, self.expr(1, depth)?)
            }
            Some(Token::Ident(_)) => {
                let name = self.name("a name")?;
                if self.take(&Token::Assign) {
                    Stmt::Assign(name, self.expr(1, depth)?)
                } else {
                    Stmt::Call(name, self.parenthesized_list(|p| p.expr(1, depth + 1))?)
                }
            }
            Some(Token::Fn) => {
                if depth != 0 {
                    return Err(self.error("functions must be declared at top level"));
                }
                self.pos += 1;
                let name = self.name("a function name")?;
                let params = self.parenthesized_list(|p| p.name("a parameter name"))?;
                return Ok(Stmt::Function(name, params, self.block(depth)?));
            }
            Some(Token::Return) => {
                let at = self.location();
                self.pos += 1;
                if self.take(&Token::Semi) {
                    return Ok(Stmt::Return(at, None));
                }
                Stmt::Return(at, Some(self.expr(1, depth)?))
            }
            Some(Token::Break | Token::Continue) => {
                let at = self.location();
                let is_break = self.take(&Token::Break);
                if !is_break {
                    self.pos += 1;
                }
                self.expect(&Token::Semi, "';' after loop control")?;
                return Ok(if is_break {
                    Stmt::Break(at)
                } else {
                    Stmt::Continue(at)
                });
            }
            Some(Token::If) => {
                self.pos += 1;
                let cond = self.expr(1, depth)?;
                let body = self.block(depth)?;
                let fallback = if self.take(&Token::Else) {
                    self.block(depth)?
                } else {
                    Vec::new()
                };
                return Ok(Stmt::If(cond, body, fallback));
            }
            Some(Token::While) => {
                self.pos += 1;
                let cond = self.expr(1, depth)?;
                return Ok(Stmt::While(cond, self.block(depth)?));
            }
            Some(Token::LBrace) => return Ok(Stmt::Block(self.block(depth)?)),
            _ => return Err(self.error("expected a statement")),
        };
        self.expect(&Token::Semi, "';' after expression")?;
        Ok(stmt)
    }

    fn expr(&mut self, min_precedence: u8, depth: usize) -> Result<Expr, ParseError> {
        let mut first = self.primary(depth)?;
        while let Some((_, precedence)) = self.peek().and_then(BinOp::from_token) {
            if precedence < min_precedence {
                break;
            }
            let mut rest = Vec::new();
            while let Some((op, next_precedence)) = self.peek().and_then(BinOp::from_token) {
                if next_precedence != precedence {
                    break;
                }
                self.pos += 1;
                rest.push((op, self.expr(precedence + 1, depth)?));
            }
            first = Expr::Chain(Box::new(first), rest);
        }
        Ok(first)
    }

    fn primary(&mut self, depth: usize) -> Result<Expr, ParseError> {
        self.check_depth(depth)?;
        match self.peek() {
            Some(Token::Int(n)) => {
                self.pos += 1;
                Ok(Expr::Int(*n))
            }
            Some(Token::Str(s)) => {
                self.pos += 1;
                Ok(Expr::Str(s.clone()))
            }
            Some(Token::Ident(_)) => {
                let name = self.name("a name")?;
                if self.peek() == Some(&Token::LParen) {
                    Ok(Expr::Call(
                        name,
                        self.parenthesized_list(|p| p.expr(1, depth + 1))?,
                    ))
                } else {
                    Ok(Expr::Local(name))
                }
            }
            Some(Token::Minus) => {
                self.pos += 1;
                Ok(Expr::Neg(Box::new(self.primary(depth + 1)?)))
            }
            Some(Token::LParen) => {
                self.pos += 1;
                let expr = self.expr(1, depth + 1)?;
                self.expect(&Token::RParen, "')'")?;
                Ok(expr)
            }
            _ => Err(self.error("expected an expression")),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::lexer::tokenize;

    #[test]
    fn multiplication_binds_tighter_than_addition() {
        let prog = parse(&tokenize("print 1 + 2 * 3;").unwrap()).unwrap();
        let multiply = Expr::Chain(Box::new(Expr::Int(2)), vec![(BinOp::Mul, Expr::Int(3))]);
        let add = Expr::Chain(Box::new(Expr::Int(1)), vec![(BinOp::Add, multiply)]);
        assert_eq!(prog, vec![Stmt::Print(add)]);
    }

    #[test]
    fn subtraction_chain_preserves_source_order() {
        let prog = parse(&tokenize("print 10 - 4 - 3;").unwrap()).unwrap();
        let chain = Expr::Chain(
            Box::new(Expr::Int(10)),
            vec![(BinOp::Sub, Expr::Int(4)), (BinOp::Sub, Expr::Int(3))],
        );
        assert_eq!(prog, vec![Stmt::Print(chain)]);
    }

    #[test]
    fn missing_semicolon_is_an_error() {
        let err = parse(&tokenize("print 1").unwrap()).unwrap_err();
        assert_eq!(err.msg, "expected ';' after expression");
    }
}
