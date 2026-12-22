// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Lowers the AST to the stack bytecode described in include/kiv/opcodes.h.

use std::collections::HashMap;

use crate::opcodes::*;
use crate::parser::{BinOp, Expr, Location, Name, Program, Stmt};

struct FunctionLabel {
    arity: u32,
    entry: u32,
}

struct LoopScope {
    start: u32,
    locals: u32,
    exits: Vec<usize>,
}

struct Compiler<'a> {
    code: Vec<u8>,
    scopes: Vec<HashMap<&'a str, u32>>,
    locals: u32,
    functions: HashMap<&'a str, FunctionLabel>,
    calls: Vec<(&'a str, usize)>,
    in_function: bool,
    loops: Vec<LoopScope>,
}

pub fn compile(program: &Program) -> Result<Vec<u8>, String> {
    let mut functions = HashMap::new();
    for stmt in program {
        if let Stmt::Function(name, params, _) = stmt {
            let arity = u32::try_from(params.len())
                .map_err(|_| Compiler::name_error(name, "too many parameters for"))?;
            if functions
                .insert(name.text.as_str(), FunctionLabel { arity, entry: 0 })
                .is_some()
            {
                return Err(Compiler::name_error(name, "duplicate function"));
            }
        }
    }

    let mut compiler = Compiler {
        code: Vec::new(),
        scopes: vec![HashMap::new()],
        locals: 0,
        functions,
        calls: Vec::new(),
        in_function: false,
        loops: Vec::new(),
    };
    for stmt in program {
        if !matches!(stmt, Stmt::Function(..)) {
            compiler.emit_stmt(stmt)?;
        }
    }
    compiler.code.push(OP_HALT);
    compiler.in_function = true;
    for stmt in program {
        if let Stmt::Function(name, params, body) = stmt {
            compiler.emit_function(name, params, body)?;
        }
    }
    for (name, operand) in std::mem::take(&mut compiler.calls) {
        compiler.patch_target(operand, compiler.functions[name].entry);
    }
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

    fn emit_label_operand(&mut self, op: u8) -> usize {
        let operand = self.code.len() + 1;
        self.emit_u32(op, 0);
        operand
    }

    fn patch_jump(&mut self, operand: usize) -> Result<(), String> {
        self.patch_target(operand, self.offset()?);
        Ok(())
    }

    fn patch_target(&mut self, operand: usize, target: u32) {
        let target = target.to_le_bytes();
        self.code[operand..operand + target.len()].copy_from_slice(&target);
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

    fn emit_function(
        &mut self,
        name: &Name,
        params: &'a [Name],
        body: &'a Program,
    ) -> Result<(), String> {
        let entry = self.offset()?;
        let label = self.functions.get_mut(name.text.as_str()).unwrap();
        label.entry = entry;
        let arity = label.arity;
        self.emit_u32(OP_FUNCTION, arity);

        let mut bindings = HashMap::new();
        for (slot, param) in (0..arity).zip(params) {
            if bindings.insert(param.text.as_str(), slot).is_some() {
                return Err(Self::name_error(param, "duplicate parameter"));
            }
        }
        self.scopes.clear();
        self.scopes.push(bindings);
        self.locals = arity;
        for stmt in body {
            self.emit_stmt(stmt)?;
        }
        self.emit_return(None)
    }

    fn emit_return(&mut self, expr: Option<&'a Expr>) -> Result<(), String> {
        if let Some(expr) = expr {
            self.emit_expr(expr)?;
        } else {
            self.emit_int(0);
        }
        self.code.push(OP_RETURN);
        Ok(())
    }

    fn emit_call(&mut self, name: &'a Name, args: &'a [Expr]) -> Result<(), String> {
        let arity = self
            .functions
            .get(name.text.as_str())
            .ok_or_else(|| Self::name_error(name, "undefined function"))?
            .arity;
        if args.len() != arity as usize {
            return Err(format!(
                "{}:{}: function '{}' expects {} argument(s), got {}",
                name.line,
                name.col,
                name.text,
                arity,
                args.len()
            ));
        }
        for expr in args {
            self.emit_expr(expr)?;
        }
        let operand = self.emit_label_operand(OP_CALL);
        self.code.extend_from_slice(&arity.to_le_bytes());
        self.calls.push((&name.text, operand));
        Ok(())
    }

    fn emit_loop_transfer(&mut self, at: Location, is_break: bool) -> Result<(), String> {
        let Some(context) = self.loops.last() else {
            let keyword = if is_break { "break" } else { "continue" };
            return Err(format!(
                "{}:{}: '{keyword}' outside a loop",
                at.line, at.col
            ));
        };
        let (start, locals) = (context.start, context.locals);
        // This path skips the normal block epilogue. Keep the static slot
        // count for compiling any statements on the other paths.
        if self.locals != locals {
            self.emit_u32(OP_TRUNCATE_LOCALS, locals);
        }
        if is_break {
            let exit = self.emit_label_operand(OP_JUMP);
            self.loops.last_mut().unwrap().exits.push(exit);
        } else {
            self.emit_u32(OP_JUMP, start);
        }
        Ok(())
    }

    fn emit_block(&mut self, body: &'a Program) -> Result<(), String> {
        let outer = self.locals;
        self.scopes.push(HashMap::new());
        for stmt in body {
            self.emit_stmt(stmt)?;
        }
        self.scopes.pop();
        if self.locals != outer {
            self.emit_u32(OP_TRUNCATE_LOCALS, outer);
            self.locals = outer;
        }
        Ok(())
    }

    fn emit_stmt(&mut self, stmt: &'a Stmt) -> Result<(), String> {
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
                let skip_body = self.emit_label_operand(OP_JUMP_IF_FALSE);
                self.emit_block(body)?;
                if fallback.is_empty() {
                    self.patch_jump(skip_body)?;
                } else {
                    let skip_fallback = self.emit_label_operand(OP_JUMP);
                    self.patch_jump(skip_body)?;
                    self.emit_block(fallback)?;
                    self.patch_jump(skip_fallback)?;
                }
            }
            Stmt::While(cond, body) => {
                let start = self.offset()?;
                self.emit_expr(cond)?;
                let exit = self.emit_label_operand(OP_JUMP_IF_FALSE);
                self.loops.push(LoopScope {
                    start,
                    locals: self.locals,
                    exits: vec![exit],
                });
                self.emit_block(body)?;
                self.emit_u32(OP_JUMP, start);
                let target = self.offset()?;
                for operand in self.loops.pop().unwrap().exits {
                    self.patch_target(operand, target);
                }
            }
            Stmt::Block(body) => self.emit_block(body)?,
            Stmt::Function(name, ..) => {
                return Err(Self::name_error(name, "nested declaration of function"));
            }
            Stmt::Return(at, expr) => {
                if !self.in_function {
                    return Err(format!(
                        "{}:{}: 'return' outside a function",
                        at.line, at.col
                    ));
                }
                self.emit_return(expr.as_ref())?;
            }
            Stmt::Break(at) => self.emit_loop_transfer(*at, true)?,
            Stmt::Continue(at) => self.emit_loop_transfer(*at, false)?,
            Stmt::Call(name, args) => {
                self.emit_call(name, args)?;
                self.code.push(OP_POP);
            }
        }
        Ok(())
    }

    fn emit_int(&mut self, value: i64) {
        self.code.push(OP_PUSH_INT);
        self.code.extend_from_slice(&value.to_le_bytes());
    }

    fn emit_expr(&mut self, expr: &'a Expr) -> Result<(), String> {
        match expr {
            Expr::Int(n) => self.emit_int(*n),
            Expr::Str(s) => {
                let len = u32::try_from(s.len())
                    .map_err(|_| "string literal longer than 4 GiB".to_string())?;
                self.emit_u32(OP_PUSH_STR, len);
                self.code.extend_from_slice(s.as_bytes());
            }
            Expr::Local(name) => self.emit_u32(OP_LOAD_LOCAL, self.resolve(name)?),
            Expr::Call(name, args) => self.emit_call(name, args)?,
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
