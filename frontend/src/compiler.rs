// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Lowers the AST to the stack bytecode described in include/kiv/opcodes.h.
//!
//! Name resolution happens here: every variable becomes a frame slot, and
//! every function call becomes a jump to a known entry offset. Integer
//! expressions are constant-folded, so `print 2 * 3 + 1;` emits one PUSH_INT.

use std::collections::HashMap;

use crate::lexer::Pos;
use crate::opcodes::*;
use crate::parser::{BinOp, Block, Expr, Program, Stmt, UnOp};

/// Most arguments a call may pass (the argument count is one byte).
const MAX_ARGS: usize = 255;

struct FnSig {
    arity: usize,
    entry: Option<usize>,
}

struct Compiler {
    code: Vec<u8>,
    sigs: HashMap<String, FnSig>,
    /// (offset of a CALL's target field, callee name, call position).
    call_fixups: Vec<(usize, String, Pos)>,
    /// Lexical scopes of the function being compiled, innermost last.
    scopes: Vec<HashMap<String, u32>>,
    /// Slots used by the function being compiled.
    nlocals: u32,
    in_fn: bool,
}

fn err<T>(pos: Pos, msg: impl Into<String>) -> Result<T, String> {
    Err(format!("{}:{}: {}", pos.line, pos.col, msg.into()))
}

fn u32_of(n: usize) -> Result<u32, String> {
    u32::try_from(n).map_err(|_| "program too large".to_string())
}

pub fn compile(program: &Program) -> Result<Vec<u8>, String> {
    let mut sigs = HashMap::new();
    collect_fns(program, &mut sigs)?;

    let mut c = Compiler {
        code: Vec::new(),
        sigs,
        call_fixups: Vec::new(),
        scopes: vec![HashMap::new()],
        nlocals: 0,
        in_fn: false,
    };

    // The top level runs as a function with no parameters.
    c.code.push(OP_ENTER);
    let enter_at = c.code.len();
    c.emit_u32(0);
    c.stmts(program)?;
    c.code.push(OP_HALT);
    c.patch_u32(enter_at, c.nlocals);

    c.resolve_calls()?;
    Ok(c.code)
}

/// Registers every function declaration, wherever it appears, so calls may
/// refer to functions declared later in the source.
fn collect_fns(stmts: &[Stmt], sigs: &mut HashMap<String, FnSig>) -> Result<(), String> {
    for s in stmts {
        match s {
            Stmt::Fn {
                name,
                pos,
                params,
                body,
            } => {
                if sigs.contains_key(name) {
                    return err(*pos, format!("function '{name}' is already defined"));
                }
                if params.len() > MAX_ARGS {
                    return err(*pos, format!("a function takes at most {MAX_ARGS} parameters"));
                }
                sigs.insert(
                    name.clone(),
                    FnSig {
                        arity: params.len(),
                        entry: None,
                    },
                );
                collect_fns(body, sigs)?;
            }
            Stmt::If {
                then_body,
                else_body,
                ..
            } => {
                collect_fns(then_body, sigs)?;
                if let Some(b) = else_body {
                    collect_fns(b, sigs)?;
                }
            }
            Stmt::While { body, .. } | Stmt::Block(body) => collect_fns(body, sigs)?,
            _ => {}
        }
    }
    Ok(())
}

/// Evaluates an integer expression at compile time. Arithmetic wraps, as it
/// does at run time, so folding never changes a result.
fn fold(e: &Expr) -> Option<i64> {
    match e {
        Expr::Int(n) => Some(*n),
        Expr::Unary {
            op: UnOp::Neg,
            expr,
        } => fold(expr).map(i64::wrapping_neg),
        Expr::Unary {
            op: UnOp::Not,
            expr,
        } => fold(expr).map(|v| i64::from(v == 0)),
        Expr::Binary { op, lhs, rhs } => {
            let (a, b) = (fold(lhs)?, fold(rhs)?);
            Some(match op {
                BinOp::Add => a.wrapping_add(b),
                BinOp::Sub => a.wrapping_sub(b),
                BinOp::Mul => a.wrapping_mul(b),
                BinOp::Eq => i64::from(a == b),
                BinOp::Ne => i64::from(a != b),
                BinOp::Lt => i64::from(a < b),
                BinOp::Le => i64::from(a <= b),
                BinOp::Gt => i64::from(a > b),
                BinOp::Ge => i64::from(a >= b),
            })
        }
        _ => None,
    }
}

impl Compiler {
    fn emit_u32(&mut self, v: u32) {
        self.code.extend_from_slice(&v.to_le_bytes());
    }

    fn push_int(&mut self, v: i64) {
        self.code.push(OP_PUSH_INT);
        self.code.extend_from_slice(&v.to_le_bytes());
    }

    /// Emits an opcode with a u32 operand to be patched later; returns the operand's offset.
    fn placeholder(&mut self, op: u8) -> usize {
        self.code.push(op);
        let at = self.code.len();
        self.emit_u32(0);
        at
    }

    fn here(&self) -> usize {
        self.code.len()
    }

    fn patch_u32(&mut self, at: usize, v: u32) {
        self.code[at..at + 4].copy_from_slice(&v.to_le_bytes());
    }

    fn patch_to_here(&mut self, at: usize) -> Result<(), String> {
        let target = u32_of(self.here())?;
        self.patch_u32(at, target);
        Ok(())
    }

    fn lookup(&self, name: &str) -> Option<u32> {
        self.scopes
            .iter()
            .rev()
            .find_map(|scope| scope.get(name).copied())
    }

    fn declare(&mut self, name: &str, pos: Pos) -> Result<u32, String> {
        let scope = self.scopes.last_mut().expect("at least one scope");
        if scope.contains_key(name) {
            return err(pos, format!("'{name}' is already declared in this scope"));
        }
        let slot = self.nlocals;
        self.nlocals = slot
            .checked_add(1)
            .ok_or_else(|| "too many variables".to_string())?;
        scope.insert(name.to_string(), slot);
        Ok(slot)
    }

    fn resolve_calls(&mut self) -> Result<(), String> {
        for (at, name, pos) in std::mem::take(&mut self.call_fixups) {
            let entry = self
                .sigs
                .get(&name)
                .and_then(|s| s.entry)
                .ok_or_else(|| format!("{}:{}: undefined function '{name}'", pos.line, pos.col))?;
            self.patch_u32(at, u32_of(entry)?);
        }
        Ok(())
    }

    fn stmts(&mut self, stmts: &[Stmt]) -> Result<(), String> {
        for s in stmts {
            self.stmt(s)?;
        }
        Ok(())
    }

    fn block(&mut self, stmts: &[Stmt]) -> Result<(), String> {
        self.scopes.push(HashMap::new());
        let result = self.stmts(stmts);
        self.scopes.pop();
        result
    }

    fn stmt(&mut self, s: &Stmt) -> Result<(), String> {
        match s {
            Stmt::Print(e) => {
                self.expr(e)?;
                self.code.push(OP_PRINT);
            }
            Stmt::Expr(e) => {
                self.expr(e)?;
                self.code.push(OP_POP);
            }
            Stmt::Let { name, pos, init } => {
                self.expr(init)?;
                let slot = self.declare(name, *pos)?;
                self.code.push(OP_STORE_LOCAL);
                self.emit_u32(slot);
            }
            Stmt::Assign { name, pos, value } => {
                let Some(slot) = self.lookup(name) else {
                    return err(*pos, format!("undefined variable '{name}'"));
                };
                self.expr(value)?;
                self.code.push(OP_STORE_LOCAL);
                self.emit_u32(slot);
            }
            Stmt::IndexAssign {
                target,
                index,
                value,
            } => {
                self.expr(target)?;
                self.expr(index)?;
                self.expr(value)?;
                self.code.push(OP_STORE_INDEX);
            }
            Stmt::If {
                cond,
                then_body,
                else_body,
            } => {
                self.expr(cond)?;
                let to_else = self.placeholder(OP_JUMP_IF_FALSE);
                self.block(then_body)?;
                match else_body {
                    Some(eb) => {
                        let to_end = self.placeholder(OP_JUMP);
                        self.patch_to_here(to_else)?;
                        self.block(eb)?;
                        self.patch_to_here(to_end)?;
                    }
                    None => self.patch_to_here(to_else)?,
                }
            }
            Stmt::While { cond, body } => {
                let start = u32_of(self.here())?;
                self.expr(cond)?;
                let to_end = self.placeholder(OP_JUMP_IF_FALSE);
                self.block(body)?;
                self.code.push(OP_JUMP);
                self.emit_u32(start);
                self.patch_to_here(to_end)?;
            }
            Stmt::Block(body) => self.block(body)?,
            Stmt::Fn {
                name,
                pos: _,
                params,
                body,
            } => self.function(name, params, body)?,
            Stmt::Return { pos, value } => {
                if !self.in_fn {
                    return err(*pos, "'return' outside of a function");
                }
                match value {
                    Some(e) => self.expr(e)?,
                    None => self.push_int(0),
                }
                self.code.push(OP_RETURN);
            }
        }
        Ok(())
    }

    fn function(&mut self, name: &str, params: &[(String, Pos)], body: &Block) -> Result<(), String> {
        // Skip the body when control reaches the declaration.
        let over = self.placeholder(OP_JUMP);

        let entry = self.here();
        if let Some(sig) = self.sigs.get_mut(name) {
            sig.entry = Some(entry);
        }

        self.code.push(OP_ENTER);
        let enter_at = self.here();
        self.emit_u32(0);

        // A function sees only its own locals: no closures.
        let saved_scopes = std::mem::replace(&mut self.scopes, vec![HashMap::new()]);
        let saved_nlocals = std::mem::replace(&mut self.nlocals, 0);
        let saved_in_fn = std::mem::replace(&mut self.in_fn, true);

        for (p, ppos) in params {
            self.declare(p, *ppos)?;
        }
        self.block(body)?;
        // Falling off the end returns 0.
        self.push_int(0);
        self.code.push(OP_RETURN);

        let frame_slots = self.nlocals;
        self.patch_u32(enter_at, frame_slots);

        self.scopes = saved_scopes;
        self.nlocals = saved_nlocals;
        self.in_fn = saved_in_fn;

        self.patch_to_here(over)
    }

    fn expr(&mut self, e: &Expr) -> Result<(), String> {
        if let Some(v) = fold(e) {
            self.push_int(v);
            return Ok(());
        }
        match e {
            // Integer literals are folded above; this arm keeps the match exhaustive.
            Expr::Int(n) => self.push_int(*n),
            Expr::Str(s) => {
                let len = u32::try_from(s.len())
                    .map_err(|_| "string literal longer than 4 GiB".to_string())?;
                self.code.push(OP_PUSH_STR);
                self.emit_u32(len);
                self.code.extend_from_slice(s.as_bytes());
            }
            Expr::Var { name, pos } => {
                let Some(slot) = self.lookup(name) else {
                    return err(*pos, format!("undefined variable '{name}'"));
                };
                self.code.push(OP_LOAD_LOCAL);
                self.emit_u32(slot);
            }
            Expr::Unary { op, expr } => {
                self.expr(expr)?;
                self.code.push(match op {
                    UnOp::Neg => OP_NEG,
                    UnOp::Not => OP_NOT,
                });
            }
            Expr::Binary { op, lhs, rhs } => {
                self.expr(lhs)?;
                self.expr(rhs)?;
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
            Expr::List(items) => {
                for item in items {
                    self.expr(item)?;
                }
                self.code.push(OP_MAKE_LIST);
                self.emit_u32(u32_of(items.len())?);
            }
            Expr::Index { target, index } => {
                self.expr(target)?;
                self.expr(index)?;
                self.code.push(OP_INDEX);
            }
            Expr::Len(inner) => {
                self.expr(inner)?;
                self.code.push(OP_LEN);
            }
            Expr::Repeat { value, count } => {
                self.expr(value)?;
                self.expr(count)?;
                self.code.push(OP_REPEAT);
            }
            Expr::Call { name, pos, args } => {
                let arity = match self.sigs.get(name) {
                    Some(sig) => sig.arity,
                    None => return err(*pos, format!("undefined function '{name}'")),
                };
                if args.len() != arity {
                    return err(
                        *pos,
                        format!(
                            "'{name}' takes {arity} argument(s) but {} were given",
                            args.len()
                        ),
                    );
                }
                for a in args {
                    self.expr(a)?;
                }
                self.code.push(OP_CALL);
                let at = self.here();
                self.emit_u32(0);
                self.code.push(args.len() as u8);
                self.call_fixups.push((at, name.clone(), *pos));
            }
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::compile_source;

    fn bytes(parts: &[&[u8]]) -> Vec<u8> {
        parts.concat()
    }

    fn push(n: i64) -> Vec<u8> {
        let mut v = vec![OP_PUSH_INT];
        v.extend(n.to_le_bytes());
        v
    }

    fn u32b(n: u32) -> Vec<u8> {
        n.to_le_bytes().to_vec()
    }

    #[test]
    fn constant_expressions_are_folded() {
        let code = compile_source("print 1 + 2 * 3;").unwrap();
        let expected = bytes(&[&[OP_ENTER], &u32b(0), &push(7), &[OP_PRINT, OP_HALT]]);
        assert_eq!(code, expected);
    }

    #[test]
    fn folding_keeps_string_operations_at_run_time() {
        let code = compile_source("print 1 + \"a\";").unwrap();
        assert!(code.contains(&OP_ADD));
    }

    #[test]
    fn string_literal_is_length_prefixed() {
        let code = compile_source("print \"hi\";").unwrap();
        let expected = bytes(&[
            &[OP_ENTER],
            &u32b(0),
            &[OP_PUSH_STR],
            &u32b(2),
            b"hi",
            &[OP_PRINT, OP_HALT],
        ]);
        assert_eq!(code, expected);
    }

    #[test]
    fn variables_become_frame_slots() {
        // let x = "s"; print x; — x is slot 0, so the frame has one local.
        let code = compile_source("let x = \"s\"; print x;").unwrap();
        assert_eq!(code[..5], [OP_ENTER, 1, 0, 0, 0]);
        assert!(code.windows(5).any(|w| w == [OP_STORE_LOCAL, 0, 0, 0, 0]));
        assert!(code.windows(5).any(|w| w == [OP_LOAD_LOCAL, 0, 0, 0, 0]));
    }

    #[test]
    fn comments_and_empty_program() {
        assert_eq!(
            compile_source("# nothing here\n").unwrap(),
            bytes(&[&[OP_ENTER], &u32b(0), &[OP_HALT]])
        );
    }

    #[test]
    fn if_jumps_past_the_then_branch() {
        let code = compile_source("if 1 < 2 { print 1; }").unwrap();
        // Condition folds to 1, so the jump target is the HALT at the end.
        let jif = code.iter().position(|&b| b == OP_JUMP_IF_FALSE).unwrap();
        let target = u32::from_le_bytes(code[jif + 1..jif + 5].try_into().unwrap());
        assert_eq!(target as usize, code.len() - 1);
    }

    #[test]
    fn functions_are_resolved_before_use() {
        // g is called before it is declared; the call must point at its entry.
        let code = compile_source("print g(); fn g() { return 7; }").unwrap();
        let call = code.iter().position(|&b| b == OP_CALL).unwrap();
        let target = u32::from_le_bytes(code[call + 1..call + 5].try_into().unwrap()) as usize;
        assert_eq!(code[target], OP_ENTER);
    }

    #[test]
    fn undefined_variable_reports_position() {
        let err = compile_source("print 1;\nprint y;").unwrap_err();
        assert_eq!(err, "2:7: undefined variable 'y'");
    }

    #[test]
    fn assignment_to_undeclared_variable_is_an_error() {
        let err = compile_source("x = 1;").unwrap_err();
        assert_eq!(err, "1:1: undefined variable 'x'");
    }

    #[test]
    fn redeclaration_in_one_scope_is_an_error() {
        let err = compile_source("let x = 1; let x = 2;").unwrap_err();
        assert_eq!(err, "1:16: 'x' is already declared in this scope");
    }

    #[test]
    fn shadowing_in_a_nested_block_is_allowed() {
        assert!(compile_source("let x = 1; { let x = 2; print x; }").is_ok());
    }

    #[test]
    fn functions_cannot_see_outer_variables() {
        let err = compile_source("let x = 1; fn f() { return x; }").unwrap_err();
        assert_eq!(err, "1:28: undefined variable 'x'");
    }

    #[test]
    fn wrong_argument_count_is_an_error() {
        let err = compile_source("fn f(a) { return a; } print f(1, 2);").unwrap_err();
        assert_eq!(err, "1:29: 'f' takes 1 argument(s) but 2 were given");
    }

    #[test]
    fn undefined_function_is_an_error() {
        let err = compile_source("print nope();").unwrap_err();
        assert_eq!(err, "1:7: undefined function 'nope'");
    }

    #[test]
    fn return_outside_function_is_an_error() {
        let err = compile_source("return 1;").unwrap_err();
        assert_eq!(err, "1:1: 'return' outside of a function");
    }

    #[test]
    fn duplicate_function_is_an_error() {
        let err = compile_source("fn f() { } fn f() { }").unwrap_err();
        assert_eq!(err, "1:15: function 'f' is already defined");
    }
}
