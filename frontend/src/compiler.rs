// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Lowers the AST to the stack bytecode described in include/kiv/opcodes.h.

use std::collections::HashMap;

use crate::opcodes::*;
use crate::parser::{BinOp, Expr, Name, Program, Stmt};

struct Compiler<'a> {
    code: Vec<u8>,
    scopes: Vec<HashMap<&'a str, u32>>,
    locals: u32,
}

pub fn compile(program: &Program) -> Result<Vec<u8>, String> {
    let mut compiler = Compiler {
        code: Vec::new(),
        scopes: vec![HashMap::new()],
        locals: 0,
    };
    compiler.emit_program(program)?;
    compiler.code.push(OP_HALT);
    Ok(compiler.code)
}

impl<'a> Compiler<'a> {
    fn emit_u32(&mut self, op: u8, operand: u32) {
        self.code.push(op);
        self.code.extend_from_slice(&operand.to_le_bytes());
    }

    fn offset(&self) -> Result<u32, String> {
        u32::try_from(self.code.len()).map_err(|_| "bytecode exceeds 4 GiB".to_string())
    }

    fn emit_jump(&mut self, op: u8) -> usize {
        let operand = self.code.len() + 1;
        self.emit_u32(op, 0);
        operand
    }

    fn patch_jump(&mut self, operand: usize) -> Result<(), String> {
        let target = self.offset()?.to_le_bytes();
        self.code[operand..operand + target.len()].copy_from_slice(&target);
        Ok(())
    }

    fn name_error(name: &Name, message: &str) -> String {
        format!("{}:{}: {message} '{}'", name.line, name.col, name.text)
    }

    fn resolve(&self, name: &Name) -> Result<u32, String> {
        self.scopes
            .iter()
            .rev()
            .find_map(|scope| scope.get(name.text.as_str()).copied())
            .ok_or_else(|| Self::name_error(name, "undefined variable"))
    }

    fn emit_block(&mut self, body: &'a Program) -> Result<(), String> {
        let outer = self.locals;
        self.scopes.push(HashMap::new());
        self.emit_program(body)?;
        self.scopes.pop();
        if self.locals != outer {
            self.emit_u32(OP_TRUNCATE_LOCALS, outer);
            self.locals = outer;
        }
        Ok(())
    }

    fn emit_program(&mut self, program: &'a Program) -> Result<(), String> {
        for stmt in program {
            match stmt {
                Stmt::Print(expr) => {
                    self.emit_expr(expr)?;
                    self.code.push(OP_PRINT);
                }
                Stmt::Let(name, expr) => {
                    if self.scopes.last().unwrap().contains_key(name.text.as_str()) {
                        return Err(Self::name_error(name, "duplicate declaration of"));
                    }
                    // Resolve the initializer before the new name enters scope.
                    self.emit_expr(expr)?;
                    let slot = self.locals;
                    self.locals = slot
                        .checked_add(1)
                        .ok_or_else(|| "too many local variables".to_string())?;
                    self.scopes.last_mut().unwrap().insert(&name.text, slot);
                    self.code.push(OP_DECLARE_LOCAL);
                }
                Stmt::Assign(name, expr) => {
                    let slot = self.resolve(name)?;
                    self.emit_expr(expr)?;
                    self.emit_u32(OP_STORE_LOCAL, slot);
                }
                Stmt::If(cond, body, fallback) => {
                    self.emit_expr(cond)?;
                    let skip_body = self.emit_jump(OP_JUMP_IF_FALSE);
                    self.emit_block(body)?;
                    if fallback.is_empty() {
                        self.patch_jump(skip_body)?;
                    } else {
                        let skip_fallback = self.emit_jump(OP_JUMP);
                        self.patch_jump(skip_body)?;
                        self.emit_block(fallback)?;
                        self.patch_jump(skip_fallback)?;
                    }
                }
                Stmt::While(cond, body) => {
                    let start = self.offset()?;
                    self.emit_expr(cond)?;
                    let exit = self.emit_jump(OP_JUMP_IF_FALSE);
                    self.emit_block(body)?;
                    self.emit_u32(OP_JUMP, start);
                    self.patch_jump(exit)?;
                }
                Stmt::Block(body) => self.emit_block(body)?,
            }
        }
        Ok(())
    }

    fn emit_expr(&mut self, expr: &Expr) -> Result<(), String> {
        match expr {
            Expr::Int(n) => {
                self.code.push(OP_PUSH_INT);
                self.code.extend_from_slice(&n.to_le_bytes());
            }
            Expr::Str(s) => {
                let len = u32::try_from(s.len())
                    .map_err(|_| "string literal longer than 4 GiB".to_string())?;
                self.emit_u32(OP_PUSH_STR, len);
                self.code.extend_from_slice(s.as_bytes());
            }
            Expr::Local(name) => self.emit_u32(OP_LOAD_LOCAL, self.resolve(name)?),
            Expr::Neg(expr) => {
                self.emit_expr(expr)?;
                self.code.push(OP_NEG);
            }
            Expr::Chain(first, rest) => {
                self.emit_expr(first)?;
                for (op, rhs) in rest {
                    self.emit_expr(rhs)?;
                    self.code.push(match op {
                        BinOp::Add => OP_ADD,
                        BinOp::Sub => OP_SUB,
                        BinOp::Mul => OP_MUL,
                        BinOp::Eq => OP_EQ,
                        BinOp::Ne => OP_NE,
                        BinOp::Lt => OP_LT,
                        BinOp::Le => OP_LE,
                        BinOp::Gt => OP_GT,
                        BinOp::Ge => OP_GE,
                    });
                }
            }
        }
        Ok(())
    }
}
